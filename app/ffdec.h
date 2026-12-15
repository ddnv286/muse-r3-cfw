/* ffdec.h: minimal FFmpeg decoder for the formats other than FLAC / MP3 / WAV */
#ifndef FFDEC_H
#define FFDEC_H
#include <stdint.h>
#include <stddef.h>
#include "dsp.h"

typedef struct ffd ffd_t;
typedef struct {
    int fmt;                                   /* FMT_* */
    unsigned rate, ch, bits, trackno, disc, year;
    int kbps;
    uint32_t dur_ms;
    char title[160], artist[160], album[160], aartist[160], genre[96];
} ffinfo_t;

int      ffd_probe(const char *path, ffinfo_t *o);                 /* tags + parameters (scan); 0 ok */
uint8_t *ffd_cover(const char *path, size_t *len);                 /* embedded cover (malloc) or NULL */
ffd_t   *ffd_open(const char *path, ffinfo_t *o, rg_t *rg);        /* NULL if unreadable */
/* same thing for a file read through functions (rd: bytes read, 0 = end, <0 = failure; sk: seeking, whence 0x10000 = size) */
ffd_t   *ffd_open_io(void *u, int (*rd)(void *, uint8_t *, int), int64_t (*sk)(void *, int64_t, int), ffinfo_t *o, rg_t *rg);
unsigned ffd_read(ffd_t *d, int *out, unsigned n);                 /* stereo S24 frames (32-bit container), or raw DSD after ffd_raw */
unsigned ffd_raw(ffd_t *d);                                        /* DSD without conversion: returns the DSD clock (Hz), 0 if impossible */
void     ffd_seek(ffd_t *d, uint64_t frame);
void     ffd_close(ffd_t *d);
int      ffd_lyrics(const char *path, char *out, size_t n);        /* lyrics of the FFmpeg tags: UTF-8, final NUL, truncated to n-1; length, 0 = none */
#endif
