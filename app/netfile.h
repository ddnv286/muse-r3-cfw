/* netfile.h: playback of a remote track of known duration (Jamendo). One thread receives, one thread decodes; the audio engine
 * only takes the frames that are ready and never waits for the network. No function here blocks.
 * Fast forward: HTTP "Range" request at the estimated position, then alignment on the frame (exact position in FLAC,
 * approximate in MP3). After a cut, the reception resumes at the next byte. */
#ifndef NETFILE_H
#define NETFILE_H
#include <stdint.h>

typedef struct nf nf_t;
typedef struct {
    int state;                           /* SS_* of stream.h */
    int fmt, bits;
    uint32_t start_ms;                   /* real position of the first returned sample */
    int ended;                           /* everything has been returned */
    int failed;                          /* given up: nothing more will come */
    int gone;                            /* the service refuses this track: go to the next one */
    int downloaded;                      /* the file is fully received: the next one may be prepared */
    int slow;                            /* unreadable FLAC or network too weak: to be taken again in MP3 */
} nfinfo_t;

nf_t    *nf_open(const char *url_flac, const char *url_mp3, uint32_t start_ms, uint32_t dur_ms, int mp3);
/* same thing, when the "mp3" address is transcoded on the fly: unknown size, but constant bitrate (kbit/s), which
 * makes it possible to aim at a position */
nf_t    *nf_open_cbr(const char *url_flac, const char *url_mp3, uint32_t start_ms, uint32_t dur_ms, int mp3, int kbps);
/* file of a format other than FLAC / MP3 (WAV, AAC, ALAC, OGG, WMA...): read in random access, exact seeking (start_ms) */
nf_t    *nf_open_ff(const char *url, uint32_t start_ms, uint32_t dur_ms);
unsigned nf_rate(nf_t *s);                               /* 0: no frames ready yet */
unsigned nf_read(nf_t *s, int *out, unsigned n);         /* stereo S24 frames ready; 0 if nothing */
void     nf_info(nf_t *s, nfinfo_t *o);
void     nf_close(nf_t *s);                              /* frees itself when its threads have finished */
#endif
