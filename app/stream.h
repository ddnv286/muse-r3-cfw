/* stream.h: playback of a live radio. One thread receives, one thread decodes; the audio engine only takes the frames
 * that are ready and never waits for the network. No function here blocks. */
#ifndef STREAM_H
#define STREAM_H

#define STREAM_QUALS 3

typedef struct stream stream_t;
enum { SS_CONNECT = 1, SS_BUFFER, SS_PLAY, SS_RECONNECT, SS_OFFLINE, SS_FAILED };   /* SS_FAILED: gives up after 3 minutes */
typedef struct {
    int state;
    int quality;                         /* address in use (0 = the best one) */
    int fmt, bits;                       /* FMT_* of the decoded stream */
    unsigned title_rev;                  /* increases at each new title heard */
    char title[200];                     /* "Artist - Title" (ICY metadata), empty if the station sends none */
    char art[160];                       /* address of the cover (StreamUrl, Radio Paradise), empty otherwise */
} sinfo_t;

stream_t *stream_start(const char *const *urls, int n, const unsigned *bps);   /* addresses from the best to the lightest; bps: bytes/s of each one (0: unknown) */
unsigned  stream_rate(stream_t *s);                          /* rate of the frames that are ready (0: not yet) */
unsigned  stream_read(stream_t *s, int *out, unsigned n);    /* stereo S24 frames ready; 0 if nothing */
void      stream_info(stream_t *s, sinfo_t *o);
void      stream_stop(stream_t *s);                          /* the stream frees itself when its threads have finished */
#endif
