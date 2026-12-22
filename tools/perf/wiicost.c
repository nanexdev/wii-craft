/*
 * QEMU TCG plugin: a rough cost model of the Wii's Broadway CPU, plus a recorder for what the game sends to the GPU.
 *
 * It charges every PowerPC instruction a fixed cost, runs instruction fetches, loads and stores through a model of the
 * 32 KB 8-way L1 caches and the 256 KB 2-way L2, and adds a penalty per miss that depends on MEM1 or MEM2. The numbers are
 * estimates for comparing two builds of this game with each other. They are not Wii timings.
 *
 * The guest (stubs.c) talks to the plugin by storing words to the page at 0xCC00A000.
 */
#include <glib.h>
#include <inttypes.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <qemu-plugin.h>

QEMU_PLUGIN_EXPORT int qemu_plugin_version = QEMU_PLUGIN_VERSION;

#define TEXT_BASE 0x80000000u
#define TEXT_WORDS (1u << 19) /* 2 MB of code addresses */
#define REGIONS 32
#define WG_PIPE 0xCC008000u
#define MAGIC 0xCC00A000u

/* Costs are in quarter cycles. */
#define Q(c) ((uint32_t)((c) * 4))
#define L2_HIT Q(12)
#define MEM1_MISS Q(70)
#define MEM2_MISS Q(110)

typedef struct {
	uint32_t pc, n, cost, lines[34], line_count;
	int is_free;
	uint64_t runs[REGIONS];
	uint8_t insn_cost[512];
} Block;

static GPtrArray *blocks;
static uint64_t now_q, insns, l1d_miss, l1i_miss, l2_miss, loads, stores;
static uint32_t *miss_cost[REGIONS];
static uint32_t free_lo, free_hi;
static const char *out_path = "wiicost.txt";
static const char *stream_path;
static int stream_nth = -1, stream_resets; /* save only what follows this reset of the hash, that is one view */
static int model = 1; /* 0: record the GPU stream only, which is much faster */
static FILE *stream_file;

static struct { uint64_t start, total, max, count, insns0, insns, l2_0, l2, l1_0, l1; } region[REGIONS];
static int stack[64], depth;

typedef struct { uint32_t tag[8]; uint32_t age[8]; } Set8;
typedef struct { uint32_t tag[2]; uint32_t age[2]; } Set2;
static Set8 l1d[128], l1i[128];
static Set2 l2[2048];
static uint32_t tick;

static int l1_access(Set8 *cache, uint32_t line)
{
	Set8 *s = &cache[line & 127];
	int i, victim = 0;
	++tick;
	for (i = 0; i < 8; ++i) if (s->tag[i] == line + 1) { s->age[i] = tick; return 1; }
	for (i = 1; i < 8; ++i) if (s->age[i] < s->age[victim]) victim = i;
	s->tag[victim] = line + 1;
	s->age[victim] = tick;
	return 0;
}

static int l2_access(uint32_t line)
{
	uint32_t wide = line >> 1;
	Set2 *s = &l2[wide & 2047];
	int i, victim;
	for (i = 0; i < 2; ++i) if (s->tag[i] == wide + 1) { s->age[i] = tick; return 1; }
	victim = s->age[0] <= s->age[1] ? 0 : 1;
	s->tag[victim] = wide + 1;
	s->age[victim] = tick;
	return 0;
}

static uint32_t miss(uint32_t addr)
{
	if (l2_access(addr >> 5)) return L2_HIT;
	++l2_miss;
	return addr >= 0x90000000u && addr < 0xA0000000u ? MEM2_MISS : MEM1_MISS;
}

static uint32_t op_cost(uint32_t w)
{
	uint32_t op = w >> 26, xo = (w >> 1) & 1023, xo5 = (w >> 1) & 31;
	switch (op) {
	case 7: return Q(3); /* mulli */
	case 16: return Q(1.5); /* bc: some are mispredicted */
	case 18: return Q(0.5);
	case 19: return Q(1.5);
	case 46: case 47: return Q(1) * (32 - ((w >> 21) & 31));
	case 48: case 49: case 50: case 51: return Q(1);
	case 52: case 53: case 54: case 55: return Q(1);
	case 59: return xo5 == 18 ? Q(17) : xo5 == 24 ? Q(10) : Q(1.5);
	case 63:
		if (xo5 == 18) return Q(31);
		if (xo5 == 25 || (xo5 >= 28)) return Q(2.5);
		if (xo5 == 26) return Q(2);
		return Q(1.5);
	case 31:
		if (xo == 491 || xo == 459) return Q(19); /* divw, divwu */
		if (xo == 235 || xo == 75 || xo == 11) return Q(4);
		if (xo == 1014) return Q(4); /* dcbz */
		if (xo == 339 || xo == 467) return Q(2); /* mfspr, mtspr */
		return Q(0.6);
	default:
		return op >= 32 && op <= 45 ? Q(1) : Q(0.6);
	}
}

static qemu_plugin_id_t plugin_id;
static void set_model(int on);

/* The stream sent to the GPU, hashed. A display list being recorded goes into its own buffer. */
static uint64_t stream_hash = 1469598103934665603ull;
static uint64_t stream_bytes;
static int in_list;
static uint8_t list_buf[1 << 21];
static uint32_t list_len, range_ptr;

static void stream_put(const uint8_t *p, uint32_t n)
{
	uint32_t i;
	for (i = 0; i < n; ++i) stream_hash = (stream_hash ^ p[i]) * 1099511628211ull;
	stream_bytes += n;
	if (stream_file && (stream_nth < 0 || stream_nth == stream_resets)) fwrite(p, 1, n, stream_file);
}

static void guest_put32(uint32_t addr, uint32_t v)
{
	GByteArray *b = g_byte_array_new();
	uint8_t be[4] = { v >> 24, v >> 16, v >> 8, v };
	g_byte_array_append(b, be, 4);
	qemu_plugin_write_memory_vaddr(addr, b);
	g_byte_array_free(b, TRUE);
}

static uint32_t guest_get32(uint32_t addr)
{
	GByteArray *b = g_byte_array_new();
	uint32_t v = 0;
	if (qemu_plugin_read_memory_vaddr(addr, b, 4)) v = (uint32_t)b->data[0] << 24 | b->data[1] << 16 | b->data[2] << 8 | b->data[3];
	g_byte_array_free(b, TRUE);
	return v;
}

static int cur_region(void) { return depth ? stack[depth - 1] : 0; }

static void magic(uint32_t reg, uint32_t v)
{
	switch (reg) {
	case 0x00:
		if (depth < 64) stack[depth++] = v & (REGIONS - 1);
		region[v].start = now_q; region[v].insns0 = insns; region[v].l2_0 = l2_miss; region[v].l1_0 = l1d_miss;
		break;
	case 0x04: {
		uint64_t t = now_q - region[v].start;
		if (depth) --depth;
		region[v].total += t; ++region[v].count;
		region[v].insns += insns - region[v].insns0;
		region[v].l2 += l2_miss - region[v].l2_0;
		region[v].l1 += l1d_miss - region[v].l1_0;
		if (t > region[v].max) region[v].max = t;
		break;
	}
	case 0x08: {
		uint64_t tb = now_q / 48; /* 729 MHz cycles to the 60.75 MHz time base */
		guest_put32(v, (uint32_t)(tb >> 32)); guest_put32(v + 4, (uint32_t)tb);
		break;
	}
	case 0x10: now_q += (uint64_t)v * 4; break;
	case 0x14: { uint8_t be[4] = { v >> 24, v >> 16, v >> 8, v }; stream_put(be, 4); break; }
	case 0x18: range_ptr = v; break;
	case 0x1C: {
		GByteArray *b = g_byte_array_new();
		if (v && qemu_plugin_read_memory_vaddr(range_ptr, b, v)) stream_put(b->data, v);
		g_byte_array_free(b, TRUE);
		break;
	}
	case 0x20: in_list = 1; list_len = 0; break;
	case 0x24: {
		/* v points at { destination, capacity, size out } */
		uint32_t dst = guest_get32(v), cap = guest_get32(v + 4), size = (list_len + 31) & ~31u;
		in_list = 0;
		if (size > cap) size = 0;
		else {
			GByteArray *b = g_byte_array_new();
			memset(list_buf + list_len, 0, size - list_len);
			g_byte_array_append(b, list_buf, size);
			if (size) qemu_plugin_write_memory_vaddr(dst, b);
			g_byte_array_free(b, TRUE);
		}
		guest_put32(v + 8, size);
		break;
	}
	case 0x28: stream_hash = 1469598103934665603ull; stream_bytes = 0; ++stream_resets; break;
	case 0x2C: guest_put32(v, (uint32_t)(stream_hash >> 32)); guest_put32(v + 4, (uint32_t)stream_hash); guest_put32(v + 8, (uint32_t)stream_bytes); break;
	case 0x30: { int i; for (i = 0; i < REGIONS; ++i) { uint64_t s = region[i].start; memset(&region[i], 0, sizeof region[i]); region[i].start = s; } for (guint k = 0; k < blocks->len; ++k) memset(((Block *)blocks->pdata[k])->runs, 0, sizeof ((Block *)0)->runs); for (i = 0; i < REGIONS; ++i) if (miss_cost[i]) memset(miss_cost[i], 0, TEXT_WORDS * 4); break; }
	case 0x34: { /* {region, out ptr}: last sample is total microseconds; used by the harness for tables */
		uint32_t id = guest_get32(v); guest_put32(v + 4, (uint32_t)(region[id].total / 4 / 729)); guest_put32(v + 8, (uint32_t)(region[id].max / 4 / 729)); guest_put32(v + 12, (uint32_t)region[id].count); break; }
	case 0x38: set_model((int)v); break;
	default: break;
	}
}

static void on_mem(unsigned int cpu, qemu_plugin_meminfo_t info, uint64_t vaddr, void *udata)
{
	uint32_t addr = (uint32_t)vaddr, pc = (uint32_t)(uintptr_t)udata;
	int store = qemu_plugin_mem_is_store(info);
	(void)cpu;
	if ((addr & 0xFFFF0000u) == 0xCC000000u) {
		qemu_plugin_mem_value val;
		uint8_t be[8];
		int n = 0, i;
		uint64_t v = 0;
		if (!store) return;
		val = qemu_plugin_mem_get_value(info);
		switch (val.type) {
		case QEMU_PLUGIN_MEM_VALUE_U8: v = val.data.u8; n = 1; break;
		case QEMU_PLUGIN_MEM_VALUE_U16: v = val.data.u16; n = 2; break;
		case QEMU_PLUGIN_MEM_VALUE_U32: v = val.data.u32; n = 4; break;
		case QEMU_PLUGIN_MEM_VALUE_U64: v = val.data.u64; n = 8; break;
		default: return;
		}
		if (addr >= MAGIC && addr < MAGIC + 0x100) { magic(addr - MAGIC, (uint32_t)v); return; }
		if (addr != WG_PIPE) return;
		for (i = 0; i < n; ++i) be[i] = (uint8_t)(v >> (8 * (n - 1 - i)));
		if (in_list) { if (list_len + n < sizeof list_buf - 64) { memcpy(list_buf + list_len, be, n); list_len += n; } }
		else stream_put(be, n);
		return;
	}
	if (!model || (pc >= free_lo && pc < free_hi)) return;
	if (store) ++stores; else ++loads;
	if (!l1_access(l1d, addr >> 5)) {
		uint32_t c = miss(addr);
		int r = cur_region();
		++l1d_miss;
		if (store) c = c * 3 / 5; /* the store queue hides part of a store miss */
		now_q += c;
		if (miss_cost[r]) miss_cost[r][(pc - TEXT_BASE) / 4] += c;
	}
}

static void on_block(unsigned int cpu, void *udata)
{
	Block *b = udata;
	uint32_t i;
	int r = cur_region();
	(void)cpu;
	if (b->is_free) return;
	insns += b->n;
	now_q += b->cost;
	++b->runs[r];
	for (i = 0; i < b->line_count; ++i)
		if (!l1_access(l1i, b->lines[i])) {
			uint32_t c = miss(b->lines[i] << 5);
			++l1i_miss;
			now_q += c;
			if (miss_cost[r]) miss_cost[r][(b->pc - TEXT_BASE) / 4] += c;
		}
}

static void on_translate(struct qemu_plugin_tb *tb, void *udata)
{
	size_t n = qemu_plugin_tb_n_insns(tb), i;
	uint32_t pc = (uint32_t)qemu_plugin_tb_vaddr(tb);
	Block *b = g_new0(Block, 1);
	(void)udata;
	b->pc = pc;
	b->n = (uint32_t)n;
	b->is_free = pc >= free_lo && pc < free_hi;
	g_ptr_array_add(blocks, b);
	for (i = 0; i < n; ++i) {
		struct qemu_plugin_insn *insn = qemu_plugin_tb_get_insn(tb, i);
		uint32_t at = (uint32_t)qemu_plugin_insn_vaddr(insn), cost;
		uint8_t raw[4] = { 0 };
		qemu_plugin_insn_data(insn, raw, 4);
		cost = op_cost((uint32_t)raw[0] << 24 | raw[1] << 16 | raw[2] << 8 | raw[3]);
		if (i < 512) b->insn_cost[i] = (uint8_t)(cost > 255 ? 255 : cost);
		b->cost += cost;
		if ((!b->line_count || b->lines[b->line_count - 1] != at >> 5) && b->line_count < 34) b->lines[b->line_count++] = at >> 5;
		qemu_plugin_register_vcpu_mem_cb(insn, on_mem, QEMU_PLUGIN_CB_NO_REGS, model ? QEMU_PLUGIN_MEM_RW : QEMU_PLUGIN_MEM_W, (void *)(uintptr_t)at);
	}
	if (model) qemu_plugin_register_vcpu_tb_exec_cb(tb, on_block, QEMU_PLUGIN_CB_NO_REGS, b);
}

/* One line per region, then "P region pc cost missCost" per instruction, in quarter cycles. */
static void on_exit_plugin(void *udata)
{
	FILE *f = fopen(out_path, "w");
	int r;
	(void)udata;
	if (stream_file) fclose(stream_file);
	if (!f) return;
	for (r = 0; r < REGIONS; ++r)
		if (region[r].count) fprintf(f, "R %d %" PRIu64 " %" PRIu64 " %" PRIu64 " %" PRIu64 " %" PRIu64 " %" PRIu64 "\n", r, region[r].count, region[r].total, region[r].max, region[r].insns, region[r].l1, region[r].l2);
	for (r = 0; r < REGIONS; ++r) {
		uint64_t *cost = g_new0(uint64_t, TEXT_WORDS);
		guint k;
		uint32_t i;
		for (k = 0; k < blocks->len; ++k) {
			Block *b = blocks->pdata[k];
			if (!b->runs[r]) continue;
			for (i = 0; i < b->n && i < 512; ++i) cost[(b->pc - TEXT_BASE) / 4 + i] += b->runs[r] * b->insn_cost[i];
		}
		for (i = 0; i < TEXT_WORDS; ++i)
			if (cost[i] || (miss_cost[r] && miss_cost[r][i])) fprintf(f, "P %d %x %" PRIu64 " %u\n", r, TEXT_BASE + i * 4, cost[i], miss_cost[r] ? miss_cost[r][i] : 0);
		g_free(cost);
	}
	fclose(f);
}

static void start(void *udata)
{
	(void)udata;
	qemu_plugin_register_vcpu_tb_trans_cb(plugin_id, on_translate, NULL);
	qemu_plugin_register_atexit_cb(plugin_id, on_exit_plugin, NULL);
}

/* Loading a world is long and not always the thing to measure, so the guest can switch the model on later. */
static void set_model(int on)
{
	if (on == model) return;
	model = on;
	qemu_plugin_reset(plugin_id, start, NULL);
}

QEMU_PLUGIN_EXPORT int qemu_plugin_install(qemu_plugin_id_t id, const qemu_info_t *info, int argc, char **argv)
{
	int i;
	(void)info;
	for (i = 0; i < argc; ++i) {
		if (!strncmp(argv[i], "free_lo=", 8)) free_lo = (uint32_t)strtoul(argv[i] + 8, NULL, 0);
		else if (!strncmp(argv[i], "free_hi=", 8)) free_hi = (uint32_t)strtoul(argv[i] + 8, NULL, 0);
		else if (!strncmp(argv[i], "model=", 6)) model = atoi(argv[i] + 6);
		else if (!strncmp(argv[i], "out=", 4)) out_path = g_strdup(argv[i] + 4);
		else if (!strncmp(argv[i], "nth=", 4)) stream_nth = atoi(argv[i] + 4);
		else if (!strncmp(argv[i], "stream=", 7)) stream_path = g_strdup(argv[i] + 7);
	}
	if (stream_path) stream_file = fopen(stream_path, "wb");
	blocks = g_ptr_array_new();
	for (i = 0; i < REGIONS; ++i) miss_cost[i] = g_new0(uint32_t, TEXT_WORDS);
	plugin_id = id;
	start(NULL);
	return 0;
}
