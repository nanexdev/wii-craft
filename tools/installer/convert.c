/*
 * The sound converter of the installer page, built to WebAssembly by build.py: one Ogg Vorbis file in, one at the rate and with the channels the game wants out.
 * Decoding is stb_vorbis, encoding libvorbis, the encoder tools/prepare_sounds.py reaches through ffmpeg.
 */
#include <math.h>
#include <stdlib.h>
#include <string.h>
#include <vorbis/vorbisenc.h>

int stb_vorbis_decode_memory(const unsigned char *mem, int len, int *channels, int *sample_rate, short **output);
void wasm_heap_reset(void);

static unsigned char *out_bytes;
static size_t out_size, out_room;

static int out_put(const void *data, size_t n)
{
	if (out_size + n > out_room) {
		size_t room = (out_size + n) * 2;
		unsigned char *more = realloc(out_bytes, room);
		if (!more) return 0;
		out_bytes = more;
		out_room = room;
	}
	memcpy(out_bytes + out_size, data, n);
	out_size += n;
	return 1;
}

static int out_page(const ogg_page *page) { return out_put(page->header, (size_t)page->header_len) && out_put(page->body, (size_t)page->body_len); }

/* One sample of a channel, or the mean of both for one channel out of two. */
static inline float sample(const short *pcm, long at, int channels, int side, int mix)
{
	return mix ? (pcm[at * 2] + pcm[at * 2 + 1]) / 65536.0f : pcm[at * channels + side] / 32768.0f;
}

/* A windowed sinc of HALF zero crossings each side, stepped through a table of its phases. */
#define HALF 24
static float *resample_table(int from, int to, int *taps_out)
{
	const double cut = (to < from ? (double)to / from : 1.0) * 0.97, reach = HALF / cut;
	const int taps = (int)(reach * 2) + 2;
	float *table = malloc((size_t)to * (size_t)taps * sizeof *table);
	int phase, k;
	if (!table) return NULL;
	for (phase = 0; phase < to; ++phase) {
		double sum = 0.0;
		for (k = 0; k < taps; ++k) {
			const double at = (k - taps / 2 + 1) - (double)phase / to, w = at / reach;
			const double s = at == 0.0 ? 1.0 : sin(M_PI * at * cut) / (M_PI * at * cut);
			const double v = fabs(w) >= 1.0 ? 0.0 : s * (0.42 + 0.5 * cos(M_PI * w) + 0.08 * cos(2.0 * M_PI * w));
			table[phase * taps + k] = (float)v;
			sum += v;
		}
		for (k = 0; k < taps; ++k) table[phase * taps + k] = (float)(table[phase * taps + k] / sum);
	}
	*taps_out = taps;
	return table;
}

/* Returns the size of the converted file, or 0. seconds cuts it short, 0 keeps all. The result is at convert_result() until the next call. */
__attribute__((export_name("convert"))) int convert(const unsigned char *file, int size, int channels, float quality, int rate, int seconds)
{
	short *pcm;
	float *table = NULL;
	int from_channels, from_rate, from, to, taps = 0, c, k, eos = 0;
	long count, total, at = 0, i;
	vorbis_info info;
	vorbis_comment comment;
	vorbis_dsp_state dsp;
	vorbis_block block;
	ogg_stream_state stream;
	ogg_packet head[3], packet;
	ogg_page page;
	out_bytes = NULL;
	out_size = out_room = 0;
	count = stb_vorbis_decode_memory(file, size, &from_channels, &from_rate, &pcm);
	if (count <= 0 || from_channels < 1 || from_channels > 2) return 0;
	if (seconds && count > (long)seconds * from_rate) count = (long)seconds * from_rate;
	/* output n sits at n * from / to */
	for (from = from_rate, to = rate; to;) { k = from % to; from = to; to = k; }
	to = rate / from;
	from = from_rate / from;
	total = (long)(((long long)count * to + from - 1) / from);
	if (from != to && !(table = resample_table(from, to, &taps))) return 0;
	vorbis_info_init(&info);
	if (vorbis_encode_init_vbr(&info, channels, rate, quality)) return 0;
	vorbis_comment_init(&comment);
	vorbis_analysis_init(&dsp, &info);
	vorbis_block_init(&dsp, &block);
	ogg_stream_init(&stream, 1);
	vorbis_analysis_headerout(&dsp, &comment, &head[0], &head[1], &head[2]);
	for (i = 0; i < 3; ++i) ogg_stream_packetin(&stream, &head[i]);
	while (ogg_stream_flush(&stream, &page)) if (!out_page(&page)) return 0;
	while (!eos) {
		const long n = total - at < 4096 ? total - at : 4096;
		if (n > 0) {
			float **room = vorbis_analysis_buffer(&dsp, (int)n);
			for (c = 0; c < channels; ++c)
				for (i = 0; i < n; ++i) {
					const int side = from_channels == 2 ? c : 0, mix = channels == 1 && from_channels == 2;
					const long long pos = (long long)(at + i) * from;
					const long first = (long)(pos / to) - taps / 2 + 1;
					const float *row = table + (pos % to) * taps;
					const int lo = first < 0 ? (int)-first : 0, hi = first + taps > count ? (int)(count - first) : taps;
					float sum = 0.0f;
					if (!table) sum = sample(pcm, at + i, from_channels, side, mix);
					else for (k = lo; k < hi; ++k) sum += row[k] * sample(pcm, first + k, from_channels, side, mix);
					room[c][i] = sum;
				}
			at += n;
		}
		vorbis_analysis_wrote(&dsp, (int)n);
		while (vorbis_analysis_blockout(&dsp, &block) == 1) {
			vorbis_analysis(&block, NULL);
			vorbis_bitrate_addblock(&block);
			while (vorbis_bitrate_flushpacket(&dsp, &packet)) {
				ogg_stream_packetin(&stream, &packet);
				while (!eos && ogg_stream_pageout(&stream, &page)) {
					if (!out_page(&page)) return 0;
					eos = ogg_page_eos(&page);
				}
			}
		}
		if (n <= 0) {
			while (!eos && ogg_stream_flush(&stream, &page)) {
				if (!out_page(&page)) return 0;
				eos = ogg_page_eos(&page);
			}
			break;
		}
	}
	return (int)out_size;
}

__attribute__((export_name("convert_result"))) unsigned char *convert_result(void) { return out_bytes; }

/* Forgets everything of the last file and makes room for the next. */
__attribute__((export_name("begin"))) unsigned char *begin(int size)
{
	wasm_heap_reset();
	return malloc((size_t)size);
}
