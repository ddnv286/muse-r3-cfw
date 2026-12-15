/* netfile.c: see netfile.h. The addresses carry the Jamendo identifier: nothing here logs them. */
#define _GNU_SOURCE
#include "app.h"
#include "netfile.h"
#include "stream.h"                      /* SS_* */
#include "web.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <pthread.h>
#include <time.h>
#include "../third_party/dr_libs/dr_flac.h"         /* implemented in audio.c */
#include "../third_party/dr_libs/dr_mp3.h"
#include "ffdec.h"
#include "netcache.h"

#define RING_MIN   (768 * 1024)          /* about 7 s of FLAC; larger with the buffer setting (up to 2 MB) */
#define RING_MAX   (2048 * 1024)
#define BPS_FLAC   (110 * 1024)
#define PREBUF     (192 * 1024)          /* FLAC: about 1.7 s */
#define PREBUF_MP3 (48 * 1024)
#define PCM_FRAMES 32768
#define GIVE_UP_S  90.0
#define BLOCK      2048

struct nf {
    pthread_mutex_t m;
    pthread_cond_t cv;
    int refs;
    volatile int stop;
    webcancel_t cancel;
    char url[2][320];
    uint32_t start_ms, dur_ms, real_ms;
    int mp3;
    int cbr_kbps;                        /* transcoded on the fly (address 1): known constant bitrate */
    int ffmode, fmtv;                    /* file of another format (FFmpeg, netcache.c): fmtv = real FMT_* */
    /* compressed buffer */
    unsigned char *ring;
    size_t rd, fill, prebuf, rsz;
    long long cursor;                    /* bytes handed to the decoder */
    long long base;                      /* byte of the file the buffer started from */
    int positioned;                      /* format and start position settled: the decoder may open */
    int net_done, failed, gone, rebuffer;
    int net_state;
    /* PCM buffer */
    int *pcm;
    unsigned prd, pfill, rate;
    int primed, dec_done, bits;
    int starves, slow;
    unsigned long long played;
};

static void release(nf_t *s)
{
    pthread_mutex_lock(&s->m);
    int left = --s->refs;
    pthread_mutex_unlock(&s->m);
    if (left) return;
    pthread_mutex_destroy(&s->m);
    pthread_cond_destroy(&s->cv);
    free(s->ring);
    free(s->pcm);
    free(s);
}
static void wait_ms(nf_t *s, int ms)      /* lock held */
{
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    t.tv_nsec += (long)ms * 1000000L;
    while (t.tv_nsec >= 1000000000L) { t.tv_nsec -= 1000000000L; t.tv_sec++; }
    pthread_cond_timedwait(&s->cv, &s->m, &t);
}
static void pause_ms(nf_t *s, int ms)
{
    double end = mono() + ms / 1000.0;
    pthread_mutex_lock(&s->m);
    while (!s->stop && mono() < end) wait_ms(s, 200);
    pthread_mutex_unlock(&s->m);
}
static void net_state(nf_t *s, int st)
{
    pthread_mutex_lock(&s->m);
    s->net_state = st;
    pthread_cond_broadcast(&s->cv);
    pthread_mutex_unlock(&s->m);
}
static int wifi_up(void)
{
    char b[16] = "";
    FILE *f = fopen("/sys/class/net/wlan0/operstate", "r");
    if (!f) return 1;
    if (!fgets(b, sizeof b, f)) b[0] = 0;
    fclose(f);
    return strncmp(b, "down", 4) != 0;
}

/* Storage address and size of the last opened tracks: a seek or a reconnection then takes a single
 * connection instead of four (redirect included). An expired address is forgotten at the first refusal. */
static pthread_mutex_t known_mx = PTHREAD_MUTEX_INITIALIZER;
static struct { char req[320], to[1024]; long long size; } known[3];
static int known_next;
static int known_get(const char *req, char *to, size_t n, long long *size)
{
    int found = 0;
    pthread_mutex_lock(&known_mx);
    for (int i = 0; i < 3 && !found; i++)
        if (known[i].to[0] && !strcmp(known[i].req, req)) {
            snprintf(to, n, "%s", known[i].to);
            *size = known[i].size;
            found = 1;
        }
    pthread_mutex_unlock(&known_mx);
    return found;
}
static void known_put(const char *req, const char *to, long long size)
{
    if (!to[0] || strlen(to) >= sizeof known[0].to || size <= 0) return;
    pthread_mutex_lock(&known_mx);
    int i = 0;
    while (i < 3 && strcmp(known[i].req, req)) i++;
    if (i == 3) { i = known_next; known_next = (known_next + 1) % 3; }
    snprintf(known[i].req, sizeof known[i].req, "%s", req);
    snprintf(known[i].to, sizeof known[i].to, "%s", to);
    known[i].size = size;
    pthread_mutex_unlock(&known_mx);
}
static void known_drop(const char *req)
{
    pthread_mutex_lock(&known_mx);
    for (int i = 0; i < 3; i++) if (!strcmp(known[i].req, req)) known[i].to[0] = 0;
    pthread_mutex_unlock(&known_mx);
}

/* ------------------------------------------------------------------ aiming at a position in a FLAC
 * The bitrate of a FLAC varies a lot: a proportional estimate may land more than 10 s away. So
 * the number carried by the first received frame is read, and the aim is taken again if it is after the requested position. */
#define PROBE     (48 * 1024)            /* larger than a frame */
#define SHOTS     5
#define MARGIN_MS 3000                   /* aim: a little before, the decoder catches up exactly */
#define EARLY_MS  10000                  /* beyond this, too much to download for nothing */
static unsigned char crc8(const unsigned char *p, int n)
{
    unsigned c = 0;
    while (n--) {
        c ^= *p++;
        for (int i = 0; i < 8; i++) c = (c & 0x80 ? (c << 1) ^ 0x07 : c << 1) & 0xFF;
    }
    return (unsigned char)c;
}
/* time of the first FLAC frame found in p, -1 if none */
static long long frame_ms(const unsigned char *p, size_t n)
{
    static const unsigned RATE[12] = {44100, 88200, 176400, 192000, 8000, 16000, 22050, 24000, 32000, 44100, 48000, 96000};
    for (size_t i = 0; i + 16 < n; i++) {
        if (p[i] != 0xFF || (p[i + 1] & 0xFE) != 0xF8) continue;
        const unsigned char *h = p + i;
        unsigned bs_code = h[2] >> 4, sr_code = h[2] & 15;
        if (!bs_code || sr_code > 11 || (h[3] >> 4) > 10 || (h[3] & 1)) continue;
        int k = 4, extra = 0;
        unsigned long long num = h[k];
        if (num & 0x80) {                                    /* number coded as in UTF-8 */
            while (extra < 7 && (h[4] & (0x80 >> extra))) extra++;
            if (extra < 2) continue;
            num = h[4] & (0x7F >> extra);
            extra--;
            int bad = 0;
            for (int j = 0; j < extra; j++) {
                if ((h[5 + j] & 0xC0) != 0x80) { bad = 1; break; }
                num = num << 6 | (h[5 + j] & 0x3F);
            }
            if (bad) continue;
        }
        k += 1 + extra;
        unsigned bs = bs_code == 1 ? 192 : bs_code < 6 ? 576u << (bs_code - 2) : bs_code < 8 ? 0 : 256u << (bs_code - 8);
        if (bs_code == 6) bs = h[k++] + 1u;
        else if (bs_code == 7) { bs = ((unsigned)h[k] << 8 | h[k + 1]) + 1u; k += 2; }
        if (crc8(h, k) != h[k]) continue;
        unsigned long long sample = p[i + 1] & 1 ? num : num * bs;
        return (long long)(sample * 1000 / RATE[sr_code]);
    }
    return -1;
}
typedef struct { long long lo_off, hi_off, lo_ms, hi_ms; int shots, aimed; } aim_t;
/* 0: right position; 1: aim at *off again */
static int aim_again(aim_t *a, const nf_t *s, long long at_ms, long long *off)
{
    if (at_ms < 0 || (at_ms <= (long long)s->start_ms && at_ms >= (long long)s->start_ms - EARLY_MS)) return 0;
    L("jamendo : tombe a %lld s pour %u s, nouvelle visee", at_ms / 1000, s->start_ms / 1000);
    if (at_ms > (long long)s->start_ms) { a->hi_off = *off; a->hi_ms = at_ms; }
    else { a->lo_off = *off; a->lo_ms = at_ms; }
    if (++a->shots >= SHOTS) {
        if (at_ms <= (long long)s->start_ms) return 0;
        *off = a->lo_off;                                    /* last resort: a known point before the target */
        return 1;
    }
    long long want = (long long)s->start_ms - MARGIN_MS - a->shots * 1000, span = a->hi_ms - a->lo_ms;
    long long next = span > 0 && want > a->lo_ms ? a->lo_off + (long long)((double)(a->hi_off - a->lo_off) * (double)(want - a->lo_ms) / (double)span) : a->lo_off;
    *off = next > 0 ? next : 0;
    return 1;
}

/* ------------------------------------------------------------------ reception */
static void push(nf_t *s, const unsigned char *p, size_t n)
{
    pthread_mutex_lock(&s->m);
    while (n && !s->stop) {
        while (s->fill == s->rsz && !s->stop) wait_ms(s, 500);
        if (s->stop) break;
        size_t w = (s->rd + s->fill) % s->rsz, c = s->rsz - s->fill;
        if (c > s->rsz - w) c = s->rsz - w;
        if (c > n) c = n;
        memcpy(s->ring + w, p, c);
        s->fill += c; p += c; n -= c;
        pthread_cond_broadcast(&s->cv);
    }
    pthread_mutex_unlock(&s->m);
}
static void *net_thread(void *arg)
{
    nf_t *s = arg;
    static const int BACKOFF[] = {1, 2, 4, 8, 16};
    long long off = 0, size = 0;
    int tries = 0, pushed_any = 0;
    double last_data = mono();
    unsigned char buf[4096], *probe = NULL;
    aim_t aim = {0};
    while (!s->stop) {
        if (mono() - last_data > GIVE_UP_S) break;
        if (!wifi_up()) { net_state(s, SS_OFFLINE); pause_ms(s, 2000); continue; }
        net_state(s, pushed_any ? SS_RECONNECT : SS_CONNECT);
        web_hold(8000);
        char direct[1024];
        long long ksize = 0;
        int shortcut = known_get(s->url[s->mp3], direct, sizeof direct, &ksize);
        if (shortcut && !size) size = ksize;
        long long from_ms = (long long)s->start_ms - (s->mp3 ? 0 : MARGIN_MS);     /* start in the middle */
        int mid = from_ms > 0 && s->dur_ms > s->start_ms;
        if (!s->positioned && !aim.aimed && mid && size <= 0 && s->mp3 && s->cbr_kbps) {      /* the server ignores "Range": read and discard */
            off = from_ms * s->cbr_kbps / 8;
            aim.aimed = 1;
        }
        if (!s->positioned && !aim.aimed && mid && size > 0) {
            off = (long long)((double)size * (double)from_ms / s->dur_ms);
            aim = (aim_t){0, size, 0, s->dur_ms, 0, 1};
        }
        webresp_t r;
        memset(&r, 0, sizeof r);
        web_t *w = web_open(shortcut ? direct : s->url[s->mp3], off, 0, &r, &s->cancel);
        if (!w) {
            L("jamendo : connexion manquee (%d), nouvel essai", r.status);
            if (shortcut && r.status >= 400) { known_drop(s->url[s->mp3]); continue; }
            if (r.status >= 400 && r.status < 500 && !s->mp3 && !pushed_any && s->url[1][0]) {    /* no FLAC for this track */
                pthread_mutex_lock(&s->m); s->mp3 = 1; s->prebuf = PREBUF_MP3; s->positioned = 0; s->base = 0; pthread_mutex_unlock(&s->m);
                off = 0; size = 0; aim.aimed = 0;
                continue;
            }
            if (r.status >= 400 && r.status < 500 && !pushed_any) {           /* track unavailable */
                pthread_mutex_lock(&s->m); s->gone = 1; pthread_mutex_unlock(&s->m);
                break;
            }
            pause_ms(s, BACKOFF[tries < 4 ? tries : 4] * 1000);
            tries++;
            continue;
        }
        if (!size && r.length > 0) size = (r.status == 206 ? off : 0) + r.length;
        known_put(s->url[s->mp3], web_url(w), size);
        long long skip = off && r.status != 206 ? off : 0;                    /* server that ignores "Range" */
        size_t got = 0;
        if (!s->positioned) {
            if (mid && !aim.aimed && size > 0) { web_close(w); continue; }          /* size learnt: aim */
            if (!s->mp3 && off > 0 && !skip && (probe || (probe = malloc(PROBE)))) {
                net_state(s, SS_BUFFER);
                while (got < PROBE && !s->stop) {
                    int k = web_read(w, probe + got, (int)(PROBE - got));
                    if (k <= 0) break;
                    got += (size_t)k;
                }
                if (s->stop || got < PROBE / 2) {                                    /* cut: the aim is taken again */
                    web_close(w);
                    pause_ms(s, BACKOFF[tries < 4 ? tries : 4] * 1000);
                    tries++;
                    continue;
                }
                last_data = mono();
                if (aim_again(&aim, s, frame_ms(probe, got), &off)) { web_close(w); continue; }
            }
            pthread_mutex_lock(&s->m); s->base = off; s->positioned = 1; pthread_cond_broadcast(&s->cv); pthread_mutex_unlock(&s->m);
        }
        net_state(s, SS_BUFFER);
        if (got) {                                                                  /* what was used to aim is read too */
            push(s, probe, got);
            off += (long long)got;
            pushed_any = 1;
            tries = 0;
        }
        free(probe);
        probe = NULL;
        int n = 0;
        for (;;) {
            n = web_read(w, buf, sizeof buf);
            if (n <= 0 || s->stop) break;
            last_data = mono();
            if (skip >= n) { skip -= n; continue; }
            push(s, buf + skip, (size_t)(n - skip));
            last_data = mono();                          /* waiting for room in the buffer is not a cut */
            off += n - skip;
            skip = 0;
            pushed_any = 1;
            tries = 0;
        }
        web_close(w);
        if (s->stop) break;
        if (size ? off >= size : (n == 0 && pushed_any)) {
            pthread_mutex_lock(&s->m);
            s->net_done = 1;
            pthread_cond_broadcast(&s->cv);
            pthread_mutex_unlock(&s->m);
            free(probe);
            release(s);
            return NULL;
        }
        net_state(s, SS_RECONNECT);
        pause_ms(s, BACKOFF[tries < 4 ? tries : 4] * 1000);
        tries++;
    }
    if (!s->stop) {
        L("jamendo : abandon du titre (%s)", pushed_any ? "coupure" : "indisponible");
        pthread_mutex_lock(&s->m);
        s->failed = 1;
        s->net_state = SS_FAILED;
        pthread_cond_broadcast(&s->cv);
        pthread_mutex_unlock(&s->m);
    }
    free(probe);
    release(s);
    return NULL;
}

/* ------------------------------------------------------------------ reading of the buffer by the decoder */
static size_t take(void *u, void *out, size_t n)
{
    nf_t *s = u;
    size_t got = 0;
    pthread_mutex_lock(&s->m);
    while (got < n && !s->stop) {
        while ((!s->fill || (s->rebuffer && s->fill < s->prebuf)) && !s->net_done && !s->failed && !s->stop) wait_ms(s, 500);
        s->rebuffer = 0;
        if (!s->fill || s->stop) break;
        size_t c = s->fill;
        if (c > n - got) c = n - got;
        if (c > s->rsz - s->rd) c = s->rsz - s->rd;
        if (out) memcpy((unsigned char *)out + got, s->ring + s->rd, c);
        s->rd = (s->rd + c) % s->rsz;
        s->fill -= c;
        got += c;
        pthread_cond_broadcast(&s->cv);
    }
    s->cursor += (long long)got;
    pthread_mutex_unlock(&s->m);
    return got;
}
/* the stream only goes forward: skipping a metadata block (cover) means reading it */
static drflac_bool32 fl_seek(void *u, int offset, drflac_seek_origin origin)
{
    nf_t *s = u;
    long long to = origin == DRFLAC_SEEK_SET ? offset : origin == DRFLAC_SEEK_CUR ? s->cursor + offset : -1;
    if (to < s->cursor) return DRFLAC_FALSE;
    size_t n = (size_t)(to - s->cursor);
    return take(s, NULL, n) == n;
}
static drflac_bool32 fl_tell(void *u, drflac_int64 *pos)
{
    *pos = ((nf_t *)u)->cursor;
    return DRFLAC_TRUE;
}
static size_t mp3_take(void *u, void *out, size_t n) { return take(u, out, n); }

/* ------------------------------------------------------------------ PCM buffer */
static void pcm_push(nf_t *s, const int *p, unsigned n)
{
    pthread_mutex_lock(&s->m);
    while (n && !s->stop) {
        while (s->pfill == PCM_FRAMES && !s->stop) wait_ms(s, 100);
        if (s->stop) break;
        unsigned w = (s->prd + s->pfill) % PCM_FRAMES, c = PCM_FRAMES - s->pfill;
        if (c > PCM_FRAMES - w) c = PCM_FRAMES - w;
        if (c > n) c = n;
        memcpy(s->pcm + 2 * w, p, (size_t)c * 2 * sizeof(int));
        s->pfill += c; p += 2 * c; n -= c;
        if (s->pfill >= PCM_FRAMES / 2) s->primed = 1;
    }
    pthread_mutex_unlock(&s->m);
}
static void set_format(nf_t *s, unsigned rate, int bits, uint32_t real_ms)
{
    pthread_mutex_lock(&s->m);
    s->rate = rate; s->bits = bits; s->real_ms = real_ms;
    pthread_mutex_unlock(&s->m);
}
static void decode_flac(nf_t *s, int *in, int *out)
{
    drflac *f = s->base ? drflac_open_relaxed(take, fl_seek, fl_tell, drflac_container_native, s, NULL)
                        : drflac_open(take, fl_seek, fl_tell, s, NULL);
    if (!f || f->channels < 1 || f->channels > 2 || f->sampleRate < 8000 || f->sampleRate > 192000) {
        if (!s->stop && !s->failed) {
            pthread_mutex_lock(&s->m); s->slow = 1; pthread_mutex_unlock(&s->m);      /* unreadable FLAC: taken again in MP3 */
        }
        if (f) drflac_close(f);
        return;
    }
    unsigned ch = f->channels, rate = f->sampleRate;
    uint64_t pos = 0, target = (uint64_t)s->start_ms * rate / 1000;
    if (s->base && drflac_read_pcm_frames_s32(f, 1, in) == 1) {
        const drflac_frame_header *h = &f->currentFLACFrame.header;
        uint64_t first = h->pcmFrameNumber ? h->pcmFrameNumber : (uint64_t)h->flacFrameNumber * h->blockSizeInPCMFrames;
        pos = first + h->blockSizeInPCMFrames - f->currentFLACFrame.pcmFramesRemaining;
    }
    while (pos < target && !s->stop) {                          /* catching up to the requested position */
        uint64_t k = target - pos > BLOCK ? BLOCK : target - pos;
        uint64_t n = drflac_read_pcm_frames_s32(f, k, in);
        if (!n) break;
        pos += n;
    }
    set_format(s, rate, f->bitsPerSample, (uint32_t)(pos * 1000 / rate));
    while (!s->stop) {
        unsigned n = (unsigned)drflac_read_pcm_frames_s32(f, BLOCK, in);
        if (!n) break;
        for (unsigned i = 0; i < n; i++) {
            out[2 * i] = in[i * ch] >> 8;
            out[2 * i + 1] = in[i * ch + ch - 1] >> 8;
        }
        pcm_push(s, out, n);
    }
    drflac_close(f);
}
static void decode_mp3(nf_t *s, int *out)
{
    drmp3 *m = malloc(sizeof *m);
    drmp3_int16 *in = malloc(sizeof *in * BLOCK * 2);
    if (m && in && drmp3_init(m, mp3_take, NULL, NULL, NULL, s, NULL)) {
        unsigned ch = m->channels;
        set_format(s, m->sampleRate, 16, s->start_ms);
        while (!s->stop) {
            unsigned n = (unsigned)drmp3_read_pcm_frames_s16(m, BLOCK, in);
            if (!n) break;
            for (unsigned i = 0; i < n; i++) {
                out[2 * i] = in[i * ch] * 256;
                out[2 * i + 1] = in[i * ch + (ch > 1)] * 256;
            }
            pcm_push(s, out, n);
        }
        drmp3_uninit(m);
    }
    free(in);
    free(m);
}
static void *dec_thread(void *arg)
{
    nf_t *s = arg;
    int *in = malloc(sizeof(int) * 2 * BLOCK), *out = malloc(sizeof(int) * 2 * BLOCK);
    pthread_mutex_lock(&s->m);
    while ((!s->positioned || s->fill < s->prebuf) && !s->net_done && !s->failed && !s->stop) wait_ms(s, 500);
    int mp3 = s->mp3;
    pthread_mutex_unlock(&s->m);
    if (in && out && !s->stop) {
        if (mp3) decode_mp3(s, out); else decode_flac(s, in, out);
    }
    pthread_mutex_lock(&s->m);
    s->dec_done = 1;
    if (s->pfill) s->primed = 1;
    pthread_cond_broadcast(&s->cv);
    pthread_mutex_unlock(&s->m);
    free(in);
    free(out);
    release(s);
    return NULL;
}

/* Other format (WAV, AAC/M4A, ALAC, OGG, WMA, Opus, AIFF...): a single thread opens the remote file (netcache), decodes it with FFmpeg
 * and fills the same PCM buffer. The file is read in random access ("moov" index at the end of the file, exact seeking). */
static void *ff_thread(void *arg)
{
    nf_t *s = arg;
    int *out = malloc(sizeof(int) * 2 * BLOCK);
    nc_t *c = NULL;
    ffd_t *d = NULL;
    int unreadable = 0;
    for (int t = 0; t < 3 && !s->stop && !c; t++) {
        net_state(s, SS_CONNECT);
        web_hold(8000);
        if (!wifi_up()) { net_state(s, SS_OFFLINE); pause_ms(s, 2000); t--; continue; }
        c = nc_open(s->url[0], &s->cancel);
        if (!c) {
            int st = web_last_status();
            if (st >= 400 && st < 500) { pthread_mutex_lock(&s->m); s->gone = 1; pthread_mutex_unlock(&s->m); break; }
            pause_ms(s, 2000 << t);
        }
    }
    if (c && !s->stop && out) {
        ffinfo_t fi;
        rg_t rg;
        net_state(s, SS_BUFFER);
        d = ffd_open_io(c, nc_read, nc_seek, &fi, &rg);
        if (!d || fi.fmt == FMT_DSD || fi.rate < 8000 || fi.rate > 384000 || fi.ch < 1) {
            if (d && !s->stop) L("dlna : format non lu");
            unreadable = !s->stop;
        } else {
            pthread_mutex_lock(&s->m); s->fmtv = fi.fmt; pthread_mutex_unlock(&s->m);
            set_format(s, fi.rate, fi.bits ? (int)fi.bits : 16, s->start_ms);
            if (s->start_ms) ffd_seek(d, (uint64_t)s->start_ms * fi.rate / 1000);
            nc_playing(c);
            while (!s->stop) {
                unsigned n = ffd_read(d, out, BLOCK);
                if (!n) break;
                pcm_push(s, out, n);
            }
        }
    }
    int cut = c && !s->stop && !unreadable && nc_failed(c);
    ffd_close(d);
    nc_close(c);
    pthread_mutex_lock(&s->m);
    if (unreadable) s->slow = 1;
    else if (!s->stop && (!c || !d || cut) && !s->gone) { s->failed = 1; s->net_state = SS_FAILED; }
    s->net_done = 1;
    s->dec_done = 1;
    if (s->pfill) s->primed = 1;
    pthread_cond_broadcast(&s->cv);
    pthread_mutex_unlock(&s->m);
    free(out);
    release(s);
    return NULL;
}

/* ------------------------------------------------------------------ interface */
unsigned nf_rate(nf_t *s)
{
    pthread_mutex_lock(&s->m);
    unsigned r = s->primed ? s->rate : 0;
    pthread_mutex_unlock(&s->m);
    return r;
}
unsigned nf_read(nf_t *s, int *out, unsigned n)
{
    pthread_mutex_lock(&s->m);
    unsigned got = 0;
    while (s->primed && got < n && s->pfill) {
        unsigned c = s->pfill;
        if (c > n - got) c = n - got;
        if (c > PCM_FRAMES - s->prd) c = PCM_FRAMES - s->prd;
        memcpy(out + 2 * got, s->pcm + 2 * s->prd, (size_t)c * 2 * sizeof(int));
        s->prd = (s->prd + c) % PCM_FRAMES;
        s->pfill -= c; got += c;
    }
    s->played += got;
    if (!s->net_done && s->fill < s->rsz / 2) web_hold(1500);
    if (!s->pfill && s->primed && !s->dec_done) {
        s->primed = 0;
        /* the first 3 seconds do not count: the output fills its own buffer at once */
        if (s->played > 3ULL * s->rate && !s->fill && !s->net_done && !s->rebuffer) {
            s->rebuffer = 1;
            L("jamendo : tampon vide");
            if (++s->starves >= 2 && !s->mp3 && s->url[1][0]) s->slow = 1;
        }
    }
    pthread_cond_broadcast(&s->cv);
    pthread_mutex_unlock(&s->m);
    return got;
}
void nf_info(nf_t *s, nfinfo_t *o)
{
    pthread_mutex_lock(&s->m);
    o->state = s->primed ? SS_PLAY : s->net_state;
    o->fmt = s->fmtv ? s->fmtv : s->mp3 ? FMT_MP3 : FMT_FLAC;
    o->bits = s->bits;
    o->start_ms = s->real_ms;
    o->downloaded = s->net_done;
    o->failed = s->failed && !s->pfill && s->dec_done;
    o->ended = s->dec_done && !s->pfill && !s->failed && !(s->slow && !s->rate);      /* slow without a rate: unreadable FLAC */
    o->slow = s->slow;
    o->gone = s->gone;
    pthread_mutex_unlock(&s->m);
}

nf_t *nf_open(const char *url_flac, const char *url_mp3, uint32_t start_ms, uint32_t dur_ms, int mp3)
{
    return nf_open_cbr(url_flac, url_mp3, start_ms, dur_ms, mp3, 0);
}
nf_t *nf_open_cbr(const char *url_flac, const char *url_mp3, uint32_t start_ms, uint32_t dur_ms, int mp3, int kbps)
{
    nf_t *s = calloc(1, sizeof *s);
    if (!s) return NULL;
    size_t want = (size_t)net_buffer_get() * BPS_FLAC * 17 / 10;     /* the buffer setting makes the reserve longer, not the start */
    size_t rsz = want < RING_MIN ? RING_MIN : want > RING_MAX ? RING_MAX : want;
    s->rsz = rsz;
    s->ring = malloc(rsz);
    s->pcm = malloc(sizeof(int) * 2 * PCM_FRAMES);
    if (!s->ring || !s->pcm) { free(s->ring); free(s->pcm); free(s); return NULL; }
    snprintf(s->url[0], sizeof s->url[0], "%s", url_flac);
    snprintf(s->url[1], sizeof s->url[1], "%s", url_mp3);
    s->mp3 = mp3 != 0;
    s->cbr_kbps = kbps;
    s->prebuf = s->mp3 ? PREBUF_MP3 : PREBUF;
    s->start_ms = start_ms;
    s->real_ms = start_ms;
    s->dur_ms = dur_ms;
    pthread_condattr_t ca;
    pthread_condattr_init(&ca);
    pthread_condattr_setclock(&ca, CLOCK_MONOTONIC);
    pthread_cond_init(&s->cv, &ca);
    pthread_condattr_destroy(&ca);
    pthread_mutex_init(&s->m, NULL);
    web_cancel_init(&s->cancel);
    s->net_state = SS_CONNECT;
    s->refs = 3;
    /* detached threads, at normal priority even if the caller is the real time audio thread */
    pthread_attr_t at;
    pthread_attr_init(&at);
    pthread_attr_setdetachstate(&at, PTHREAD_CREATE_DETACHED);
    pthread_attr_setstacksize(&at, 256 * 1024);
    pthread_attr_setinheritsched(&at, PTHREAD_EXPLICIT_SCHED);
    pthread_attr_setschedpolicy(&at, SCHED_OTHER);
    struct sched_param sp = {.sched_priority = 0};
    pthread_attr_setschedparam(&at, &sp);
    pthread_t t;
    if (pthread_create(&t, &at, net_thread, s)) { s->refs--; s->failed = 1; }
    if (pthread_create(&t, &at, dec_thread, s)) { s->refs--; s->failed = 1; s->dec_done = 1; }
    pthread_attr_destroy(&at);
    return s;
}
nf_t *nf_open_ff(const char *url, uint32_t start_ms, uint32_t dur_ms)
{
    nf_t *s = calloc(1, sizeof *s);
    if (!s) return NULL;
    s->pcm = malloc(sizeof(int) * 2 * PCM_FRAMES);
    if (!s->pcm) { free(s); return NULL; }
    snprintf(s->url[0], sizeof s->url[0], "%s", url);
    s->ffmode = 1;
    s->start_ms = start_ms;
    s->real_ms = start_ms;
    s->dur_ms = dur_ms;
    pthread_condattr_t ca;
    pthread_condattr_init(&ca);
    pthread_condattr_setclock(&ca, CLOCK_MONOTONIC);
    pthread_cond_init(&s->cv, &ca);
    pthread_condattr_destroy(&ca);
    pthread_mutex_init(&s->m, NULL);
    web_cancel_init(&s->cancel);
    s->net_state = SS_CONNECT;
    s->refs = 2;
    pthread_attr_t at;
    pthread_attr_init(&at);
    pthread_attr_setdetachstate(&at, PTHREAD_CREATE_DETACHED);
    pthread_attr_setstacksize(&at, 512 * 1024);
    pthread_attr_setinheritsched(&at, PTHREAD_EXPLICIT_SCHED);
    pthread_attr_setschedpolicy(&at, SCHED_OTHER);
    struct sched_param sp = {.sched_priority = 0};
    pthread_attr_setschedparam(&at, &sp);
    pthread_t t;
    if (pthread_create(&t, &at, ff_thread, s)) { s->refs--; s->failed = 1; s->dec_done = 1; }
    pthread_attr_destroy(&at);
    return s;
}
void nf_close(nf_t *s)
{
    if (!s) return;
    pthread_mutex_lock(&s->m);
    s->stop = 1;
    pthread_cond_broadcast(&s->cv);
    pthread_mutex_unlock(&s->m);
    web_abort(&s->cancel);
    release(s);
}
