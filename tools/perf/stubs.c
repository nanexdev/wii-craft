/*
 * The parts of the Wii the game needs in order to run under qemu-ppc: program start, a few Linux system calls behind
 * newlib, and stand-ins for libogc. The GX calls record their arguments, so two builds can be compared by the hash of
 * everything they send to the GPU.
 */
#include <errno.h>
#include <fcntl.h>
#include <gccore.h>
#include <math.h>
#include <reent.h>
#include <string.h>
#include <sys/stat.h>
#include <malloc.h>
#include <dirent.h>
#include <stdio.h>
#include <stdlib.h>
#include "stub.h"

int harness_main(int argc, char **argv);

static long sys(long n, long a, long b, long c, long d, long e, long f)
{
	register long r0 __asm__("0") = n, r3 __asm__("3") = a, r4 __asm__("4") = b, r5 __asm__("5") = c, r6 __asm__("6") = d, r7 __asm__("7") = e, r8 __asm__("8") = f;
	long failed;
	__asm__ volatile("sc\n\tmfcr %0" : "=&r"(failed), "+r"(r0), "+r"(r3), "+r"(r4), "+r"(r5), "+r"(r6), "+r"(r7), "+r"(r8) : : "memory", "cr0", "ctr", "r9", "r10", "r11", "r12");
	return (failed & 0x10000000) ? -r3 : r3;
}

void _exit(int code) { for (;;) sys(234, code, 0, 0, 0, 0, 0); }

static void map(u32 at, u32 size) { if (sys(90, (long)at, (long)size, 3, 0x32, -1, 0) != (long)at) _exit(99); }

#define ARENA1_END 0x81700000u
#define STACK_TOP 0x817F0000u
#define ARENA2_LO 0x90002000u
#define ARENA2_HI 0x933E0000u
extern u8 __Arena1Lo[];
static u32 heap_at;

/* r1 holds the Linux start stack: argc, then argv. The game stack is moved to MEM1, where the Wii has it. */
__asm__(".globl _start\n_start:\n\tmr 3,1\n\tlis 13,_SDA_BASE_@h\n\tori 13,13,_SDA_BASE_@l\n\tlis 2,_SDA2_BASE_@h\n\tori 2,2,_SDA2_BASE_@l\n\tstwu 1,-32(1)\n\tb start_c\n");
static int saved_argc;
static char **saved_argv;
static void on_game_stack(void) { exit(harness_main(saved_argc, saved_argv)); }
__attribute__((used)) void start_c(u32 *sp)
{
	u32 end = ((u32)__Arena1Lo + 0xFFFFu) & ~0xFFFFu;
	saved_argc = (int)sp[0];
	saved_argv = (char **)&sp[1];
	map(end, 0x81800000u - end);
	map(0x90000000u, 0x04000000u);
	map(0xCC000000u, 0x00010000u);
	heap_at = end;
	__asm__ volatile("mr 1,%0\n\tbctrl" : : "r"(STACK_TOP - 64), "c"(on_game_stack) : "memory");
}
void __eabi(void) {}
void __fini(void) {}

void *_sbrk_r(struct _reent *r, ptrdiff_t n)
{
	u32 was = heap_at;
	if (heap_at + (u32)n > ARENA1_END) { r->_errno = ENOMEM; return (void *)-1; }
	heap_at += (u32)n;
	return (void *)was;
}
void *sbrk(ptrdiff_t n) { return _sbrk_r(_REENT, n); }

static const char *sd_root = ".";
void harness_sd_root(const char *path) { sd_root = path; }
static const char *host_path(const char *path, char *out)
{
	if (strncmp(path, "sd:", 3)) return path;
	strcpy(out, sd_root);
	strcat(out, path + 3);
	return out;
}
static int result(struct _reent *r, long v) { if (v < 0) { r->_errno = (int)-v; return -1; } return (int)v; }
int _open_r(struct _reent *r, const char *path, int flags, int mode)
{
	char full[512];
	int f = flags & 3;
	if (flags & O_CREAT) f |= 0100;
	if (flags & O_TRUNC) f |= 01000;
	if (flags & O_APPEND) f |= 02000;
	(void)mode;
	return result(r, sys(5, (long)host_path(path, full), f, 0644, 0, 0, 0));
}
_ssize_t _read_r(struct _reent *r, int fd, void *p, size_t n) { return result(r, sys(3, fd, (long)p, (long)n, 0, 0, 0)); }
_ssize_t _write_r(struct _reent *r, int fd, const void *p, size_t n) { return result(r, sys(4, fd, (long)p, (long)n, 0, 0, 0)); }
int _close_r(struct _reent *r, int fd) { return result(r, sys(6, fd, 0, 0, 0, 0, 0)); }
_off_t _lseek_r(struct _reent *r, int fd, _off_t at, int whence) { return result(r, sys(19, fd, (long)at, whence, 0, 0, 0)); }
int _fstat_r(struct _reent *r, int fd, struct stat *st) { (void)r; memset(st, 0, sizeof *st); st->st_mode = fd < 3 ? S_IFCHR : S_IFREG; st->st_blksize = 4096; return 0; }
int _isatty_r(struct _reent *r, int fd) { (void)r; return fd < 3; }
int _unlink_r(struct _reent *r, const char *path) { char full[512]; return result(r, sys(10, (long)host_path(path, full), 0, 0, 0, 0, 0)); }
int remove(const char *path) { return _unlink_r(_REENT, path); }
int _rename_r(struct _reent *r, const char *from, const char *to)
{
	char a[512], b[512];
	struct { char pad; } st;
	(void)st;
	host_path(from, a);
	host_path(to, b);
	/* FAT refuses to rename onto a name that exists, so this does too */
	if (sys(33, (long)b, 0, 0, 0, 0, 0) == 0) { r->_errno = EEXIST; return -1; }
	return result(r, sys(38, (long)a, (long)b, 0, 0, 0, 0));
}
int rename(const char *from, const char *to) { return _rename_r(_REENT, from, to); }
int mkdir(const char *path, mode_t mode) { char full[512]; return result(_REENT, sys(39, (long)host_path(path, full), mode, 0, 0, 0, 0)); }
int _kill_r(struct _reent *r, int pid, int sig) { (void)r; (void)pid; _exit(128 + sig); return 0; }
int _getpid_r(struct _reent *r) { (void)r; return 1; }
int fsync(int fd) { return result(_REENT, sys(118, fd, 0, 0, 0, 0, 0)); }
/* No directory listing: the harness never opens the world menu. */
DIR *opendir(const char *path) { (void)path; return NULL; }
struct dirent *readdir(DIR *d) { (void)d; return NULL; }
int closedir(DIR *d) { (void)d; return 0; }

/* Time: the modelled clock, or a fixed one the harness moves by hand so that two builds see the same times. */
int harness_fixed_clock;
u64 harness_clock;
u64 harness_ticks(void)
{
	u64 out;
	if (harness_fixed_clock) return harness_clock;
	MAGIC_REG(0x08) = (u32)&out;
	__asm__ volatile("" : : : "memory");
	return *(volatile u64 *)&out;
}

static WGPipe *const pipe_address = (WGPipe *)0xCC008000;
__asm__(".globl wgPipe\n.section .sdata2\n.align 2\nwgPipe: .long 0xCC008000\n.text\n");

void PPCDCacheFlushAsync(const volatile void *p, size_t n) { (void)p; (void)pipe_address; CHARGE((n + 31) / 32 * 8); }
void PPCDCacheStoreAsync(const volatile void *p, size_t n) { (void)p; CHARGE((n + 31) / 32 * 8); }
void PPCDCacheZero(const volatile void *p, size_t n) { u8 *q = (u8 *)p; for (; n; n -= 32, q += 32) __asm__ volatile("dcbz 0,%0" : : "r"(q) : "memory"); }
void PPCDCacheInvalidate(const volatile void *p, size_t n) { (void)p; CHARGE((n + 31) / 32 * 4); }

/* Matrices and lists are recorded by content. Texture objects carry a number, since their addresses differ between builds. */
void GX_LoadPosMtxImm(Mtx m, u32 id) { REC(id); REC_RANGE(m, 48); CHARGE(60); }
void GX_LoadTexMtxImm(Mtx m, u32 id, u8 type) { REC(id); REC_RANGE(m, type == GX_MTX2x4 ? 32 : 48); CHARGE(60); }
void GX_LoadProjectionMtx(Mtx44 m, u8 type) { REC(type); REC_RANGE(m, 64); CHARGE(60); }
void GX_LoadTexObj(GXTexObj *obj, u8 map_id) { REC(obj->val[0]); REC(map_id); CHARGE(50); }
void GX_InitTexObjFilterMode(GXTexObj *obj, u8 a, u8 b) { (void)obj; (void)a; (void)b; }
void GX_InitTexObjWrapMode(GXTexObj *obj, u8 a, u8 b) { (void)obj; (void)a; (void)b; }
u32 harness_list_calls, harness_list_bytes;
void GX_CallDispList(void *list, u32 n) { ++harness_list_calls; harness_list_bytes += n; REC_RANGE(list, n); CHARGE(70); }
void GX_Begin(u8 prim, u8 fmt, u16 count) { wgPipe->U8 = prim | (fmt & 7); wgPipe->U16 = count; CHARGE(30); }
static struct { const void *list; u32 cap, size; } recording;
void GX_BeginDispList(void *list, u32 n) { recording.list = list; recording.cap = n; MAGIC_REG(0x20) = 1; CHARGE(900); }
u32 GX_EndDispList(void) { MAGIC_REG(0x24) = (u32)&recording; CHARGE(900); __asm__ volatile("" : : : "memory"); return *(volatile u32 *)&recording.size; }
GXDrawSyncCallback GX_SetDrawSyncCallback(GXDrawSyncCallback cb) { (void)cb; return NULL; }
void GX_SetDrawSync(u16 t) { (void)t; }
void GX_DrawDone(void) {}
GXFifoObj *GX_Init(void *base, u32 size) { (void)base; (void)size; return NULL; }
f32 GX_GetYScaleFactor(u16 a, u16 b) { (void)a; (void)b; return 1.0f; }

static u32 next_texture = 1;
s32 TPL_OpenTPLFromMemory(TPLFile *f, void *p, u32 n) { (void)f; (void)p; (void)n; return 0; }
s32 TPL_GetTexture(TPLFile *f, s32 id, GXTexObj *obj) { (void)f; (void)id; memset(obj, 0, sizeof *obj); obj->val[0] = next_texture++; return 0; }

void ps_guMtxIdentity(Mtx m) { memset(m, 0, sizeof(Mtx)); m[0][0] = m[1][1] = m[2][2] = 1.0f; }
void ps_guMtxCopy(const Mtx a, Mtx b) { memcpy(b, a, sizeof(Mtx)); }
void ps_guMtxConcat(const Mtx a, const Mtx b, Mtx ab)
{
	Mtx t;
	int i, j;
	for (i = 0; i < 3; ++i)
		for (j = 0; j < 4; ++j) t[i][j] = a[i][0] * b[0][j] + a[i][1] * b[1][j] + a[i][2] * b[2][j] + (j == 3 ? a[i][3] : 0.0f);
	memcpy(ab, t, sizeof t);
	CHARGE(60);
}
void ps_guMtxScale(Mtx m, f32 x, f32 y, f32 z) { memset(m, 0, sizeof(Mtx)); m[0][0] = x; m[1][1] = y; m[2][2] = z; }
void ps_guMtxTrans(Mtx m, f32 x, f32 y, f32 z) { ps_guMtxIdentity(m); m[0][3] = x; m[1][3] = y; m[2][3] = z; }
void ps_guMtxTransApply(const Mtx a, Mtx b, f32 x, f32 y, f32 z) { ps_guMtxCopy(a, b); b[0][3] += x; b[1][3] += y; b[2][3] += z; }
void ps_guMtxRotRad(Mtx m, const char axis, f32 rad)
{
	f32 s = sinf(rad), c = cosf(rad);
	ps_guMtxIdentity(m);
	if (axis == 'x' || axis == 'X') { m[1][1] = c; m[1][2] = -s; m[2][1] = s; m[2][2] = c; }
	else if (axis == 'y' || axis == 'Y') { m[0][0] = c; m[0][2] = s; m[2][0] = -s; m[2][2] = c; }
	else { m[0][0] = c; m[0][1] = -s; m[1][0] = s; m[1][1] = c; }
}
void guPerspective(Mtx44 m, f32 fovy, f32 aspect, f32 n, f32 f)
{
	f32 cot = 1.0f / tanf(fovy * 0.5f * 0.017453292f), t = 1.0f / (f - n);
	memset(m, 0, sizeof(Mtx44));
	m[0][0] = cot / aspect; m[1][1] = cot; m[2][2] = -n * t; m[2][3] = -(f * n) * t; m[3][2] = -1.0f;
}
void guLookAt(Mtx m, const guVector *p, const guVector *u, const guVector *t)
{
	f32 l[3] = { p->x - t->x, p->y - t->y, p->z - t->z }, r[3], v[3], k = 1.0f / sqrtf(l[0] * l[0] + l[1] * l[1] + l[2] * l[2]);
	l[0] *= k; l[1] *= k; l[2] *= k;
	r[0] = u->y * l[2] - u->z * l[1]; r[1] = u->z * l[0] - u->x * l[2]; r[2] = u->x * l[1] - u->y * l[0];
	k = 1.0f / sqrtf(r[0] * r[0] + r[1] * r[1] + r[2] * r[2]);
	r[0] *= k; r[1] *= k; r[2] *= k;
	v[0] = l[1] * r[2] - l[2] * r[1]; v[1] = l[2] * r[0] - l[0] * r[2]; v[2] = l[0] * r[1] - l[1] * r[0];
	m[0][0] = r[0]; m[0][1] = r[1]; m[0][2] = r[2]; m[0][3] = -(p->x * r[0] + p->y * r[1] + p->z * r[2]);
	m[1][0] = v[0]; m[1][1] = v[1]; m[1][2] = v[2]; m[1][3] = -(p->x * v[0] + p->y * v[1] + p->z * v[2]);
	m[2][0] = l[0]; m[2][1] = l[1]; m[2][2] = l[2]; m[2][3] = -(p->x * l[0] + p->y * l[1] + p->z * l[2]);
}

void VIDEO_Init(void) {}
void VIDEO_Configure(GXRModeObj *m) { (void)m; }
void VIDEO_Flush(void) {}
void VIDEO_SetBlack(bool b) { (void)b; }
void VIDEO_SetNextFramebuffer(void *p) { (void)p; }
void VIDEO_WaitVSync(void) {}
static GXRModeObj mode = { .viTVMode = 0, .fbWidth = 640, .efbHeight = 480, .xfbHeight = 480, .viXOrigin = 0, .viYOrigin = 0, .viWidth = 640, .viHeight = 480 };
GXRModeObj *VIDEO_GetPreferredMode(GXRModeObj *m) { (void)m; return &mode; }
void *SYS_AllocateFramebuffer(GXRModeObj *m) { (void)m; return memalign(32, 640 * 528 * 2); }
void *SYS_GetArena1Hi(void) { return (void *)ARENA1_END; }
void *SYS_GetArena2Lo(void) { return (void *)ARENA2_LO; }
void *SYS_GetArena2Hi(void) { return (void *)ARENA2_HI; }
u32 SYS_GetArena1Size(void) { return ARENA1_END - heap_at; }
void CON_Init(void *a, int b, int c, int d, int e, int f) { (void)a; (void)b; (void)c; (void)d; (void)e; (void)f; }
s32 CONF_GetAspectRatio(void) { return 0; }
bool fatInitDefault(void) { return true; }
u32 PAD_Init(void) { return 1; }
u32 PAD_ScanPads(void) { return 0; }
u16 PAD_ButtonsDown(int p) { (void)p; return 0; }
u16 PAD_ButtonsHeld(int p) { (void)p; return 0; }
s8 PAD_StickX(int p) { (void)p; return 0; }
s8 PAD_StickY(int p) { (void)p; return 0; }
s8 PAD_SubStickX(int p) { (void)p; return 0; }
s8 PAD_SubStickY(int p) { (void)p; return 0; }
u8 PAD_TriggerL(int p) { (void)p; return 0; }
u8 PAD_TriggerR(int p) { (void)p; return 0; }
s32 WPAD_Init(void) { return 0; }
s32 WPAD_ScanPads(void) { return 0; }
void *WPAD_Data(int c) { (void)c; return NULL; }
u32 WPAD_ButtonsDown(int c) { (void)c; return 0; }
u32 WPAD_ButtonsHeld(int c) { (void)c; return 0; }
