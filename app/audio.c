/* audio.c: audio engine (dedicated thread): tinyalsa + dr_flac/dr_mp3/dr_wav, HiBy sequence (RAPPORT §14/§15).
 *  - command queue (play/pause/stop/seek/volume/next/prev); a single state structure published under a mutex
 *  - gapless: same PCM kept open as long as the rate does not change; otherwise clean close/reopen
 *  - pause = Hardware Mute + pcm_stop (DROP) like HiBy; the unplayed tail is played again on resume (history)
 *  - volume: ATTENUATION (255 = silence, 0 = max), cap `cap`, back to 255 on stop
 */
#define _GNU_SOURCE
#include "app.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <errno.h>
#include <math.h>
#include <fcntl.h>
#include <unistd.h>
#include <pthread.h>
#include <sched.h>
#include <sys/resource.h>
#include <sys/wait.h>
#include <sys/stat.h>
#include <signal.h>
#include <poll.h>
#include <time.h>

#define DR_FLAC_IMPLEMENTATION
#include "../third_party/dr_libs/dr_flac.h"
#define DR_MP3_IMPLEMENTATION
#include "../third_party/dr_libs/dr_mp3.h"
#define DR_WAV_IMPLEMENTATION
#include "../third_party/dr_libs/dr_wav.h"

#include "ffdec.h"
#include "dsp.h"
#include "volscale.h"
#include "mp3idx.h"
#include "hang.h"
#include "btlow.h"
#include "stream.h"
#include "radio.h"
#include "netfile.h"
#include "jamendo.h"
#include "dlna.h"
#include "subsonic.h"
#include "reach.h"
#include "i18n.h"
#include <tinyalsa/asoundlib.h>
#include <sound/asound.h>
#include <sys/ioctl.h>
#include <limits.h>

#define PAUSE_CLOSE_S 30.0
#define DAC_OFF_S 5.0
#define HIST_FR 65536                 /* at least the output buffer: 8 periods of 8192 in DSD256 and 512 */
#define MAXBLK 4096

/* ------------------------------------------------------------------ decoder */
typedef struct {
    int kind;                      /* FMT_*; 0 = closed */
    drflac *fl; drmp3 mp3; drwav wav;
    ffd_t *ff;                     /* FMT_ALAC..FMT_DSD */
    nf_t *nf;                      /* online track (netfile.c): rate = 0 until something is ready */
    rg_t rg;
    unsigned ch, rate, bits;
    uint64_t total, pos;           /* total: UINT64_MAX if unknown */
    int dsd;                       /* DSD without conversion: rate = DSD clock / 32, one frame = 32 bits per channel */
} dec_t;
static int dsd_refused;            /* DSD128 and above requested over Bluetooth or coaxial */
static int native_ok(void);        /* does the current output accept raw DSD (jacks, not Bluetooth nor coaxial) */

static void dec_close(dec_t *d)
{
    if (d->nf) nf_close(d->nf);
    else if (d->kind == FMT_FLAC) drflac_close(d->fl);
    else if (d->kind == FMT_MP3) drmp3_uninit(&d->mp3);
    else if (d->kind == FMT_WAV) drwav_uninit(&d->wav);
    else if (d->ff) ffd_close(d->ff);
    memset(d, 0, sizeof *d);
}
static int dec_open(dec_t *d, const char *path)
{
    const char *e = strrchr(path, '.');
    memset(d, 0, sizeof *d);
    d->total = UINT64_MAX;
    if (e && !strcasecmp(e, ".flac")) {
        d->fl = drflac_open_file(path, NULL);
        if (!d->fl) return -1;
        d->kind = FMT_FLAC; d->ch = d->fl->channels; d->rate = d->fl->sampleRate; d->bits = d->fl->bitsPerSample;
        d->total = d->fl->totalPCMFrameCount ? d->fl->totalPCMFrameCount : UINT64_MAX;
    } else if (e && !strcasecmp(e, ".mp3")) {
        if (!drmp3_init_file(&d->mp3, path, NULL)) return -1;
        d->kind = FMT_MP3; d->ch = d->mp3.channels; d->rate = d->mp3.sampleRate; d->bits = 16;
        d->total = d->mp3.totalPCMFrameCount;
    } else if (e && !strcasecmp(e, ".wav")) {
        if (!drwav_init_file(&d->wav, path, NULL)) return -1;
        d->kind = FMT_WAV; d->ch = d->wav.channels; d->rate = d->wav.sampleRate; d->bits = d->wav.bitsPerSample;
        d->total = d->wav.totalPCMFrameCount ? d->wav.totalPCMFrameCount : UINT64_MAX;
    } else if (fmt_is_ff(fmt_by_ext(path))) {
        ffinfo_t fi;
        d->ff = ffd_open(path, &fi, &d->rg);
        if (!d->ff) return -1;
        d->kind = fi.fmt; d->ch = fi.ch; d->rate = fi.rate; d->bits = fi.bits;
        if (fi.fmt == FMT_DSD) {
            unsigned clk = fi.rate * 8;                        /* DSD64 to 512: the clock of the R3 only knows the 44.1 family */
            if (native_ok() && (clk == 2822400 || clk == 5644800 || clk == 11289600 || clk == 22579200) && ffd_raw(d->ff) == clk) {
                d->dsd = 1; d->rate = clk / 32; d->bits = 1;
                d->total = fi.dur_ms ? (uint64_t)fi.dur_ms * d->rate / 1000 : UINT64_MAX;
                if (d->ch < 1) { dec_close(d); return -1; }
                return 0;
            }
            /* otherwise converted to PCM: the processor only keeps up with DSD64 (above that, refused below) */
            if (d->rate > 384000 && !native_ok()) dsd_refused = 1;
        }
        d->total = fi.dur_ms ? (uint64_t)fi.dur_ms * d->rate / 1000 : UINT64_MAX;
        if (d->rate < 8000 || d->rate > 384000 || d->ch < 1) { dec_close(d); return -1; }
        return 0;
    } else
        return -1;
    if (d->ch < 1 || d->ch > 2 || d->rate < 8000 || d->rate > 384000) { dec_close(d); return -1; }
    return 0;
}

static int tmp32[MAXBLK * 2];
/* reads n frames -> stereo, 24-bit integers in a 32-bit container (S24_LE), returns the number of frames */
static unsigned dec_read(dec_t *d, int *out, unsigned n)
{
    unsigned got = 0;
    if (d->nf) {
        got = nf_read(d->nf, out, n);
        d->pos += got;
        return got;
    }
    if (d->ff) {
        got = ffd_read(d->ff, out, n);
        d->pos += got;
        return got;
    }
    if (d->kind == FMT_FLAC) got = (unsigned)drflac_read_pcm_frames_s32(d->fl, n, tmp32);
    else if (d->kind == FMT_WAV) got = (unsigned)drwav_read_pcm_frames_s32(&d->wav, n, tmp32);
    else if (d->kind == FMT_MP3) got = (unsigned)drmp3_read_pcm_frames_f32(&d->mp3, n, (float *)tmp32);
    if (!got) return 0;
    unsigned ch = d->ch;
    if (d->kind == FMT_MP3) {
        const float *f = (const float *)tmp32;
        for (unsigned i = 0; i < got; i++) {
            float l = f[i * ch], r = f[i * ch + ch - 1];
            long a = lrintf(l * 8388607.0f), b = lrintf(r * 8388607.0f);
            out[2 * i] = a > 8388607 ? 8388607 : a < -8388608 ? -8388608 : (int)a;
            out[2 * i + 1] = b > 8388607 ? 8388607 : b < -8388608 ? -8388608 : (int)b;
        }
    } else {
        for (unsigned i = 0; i < got; i++) {
            out[2 * i] = tmp32[i * ch] >> 8;
            out[2 * i + 1] = tmp32[i * ch + ch - 1] >> 8;
        }
    }
    d->pos += got;
    return got;
}
/* MP3: without a table, dr_mp3 decodes everything from the start of the file. A single mark, computed for the target, makes it start
 * MP3IDX_LEAD frames before. Irregular stream: original method, slow but exact */
static void mp3_seek(drmp3 *m, uint64_t fr, const char *path)
{
    static drmp3_seek_point sp;
    uint64_t byte, first, frame, pcm = fr + m->delayInPCMFrames;
    unsigned spf;
    int ok = path && !mp3idx_find(path, m->streamStartOffset, pcm, &byte, &first, &frame, &spf);
    if (ok) {
        sp.seekPosInBytes = byte;
        sp.pcmFrameIndex = frame * spf;
        sp.mp3FramesToDiscard = (drmp3_uint16)(frame - first);
        sp.pcmFramesToDiscard = 0;
        drmp3_bind_seek_table(m, 1, &sp);
    } else L("mp3 : saut sans index (%llu)", (unsigned long long)fr);
    drmp3_seek_to_pcm_frame(m, fr);
    if (ok) drmp3_bind_seek_table(m, 0, NULL);
}
static void dec_seek(dec_t *d, uint64_t fr, const char *path)
{
    dsp_reset();
    if (d->nf) return;                       /* an online track is reopened at the wanted position */
    if (d->ff) ffd_seek(d->ff, fr);
    else if (d->kind == FMT_FLAC) drflac_seek_to_pcm_frame(d->fl, fr);
    else if (d->kind == FMT_MP3) mp3_seek(&d->mp3, fr, path);
    else if (d->kind == FMT_WAV) drwav_seek_to_pcm_frame(&d->wav, fr);
    d->pos = fr;
}

/* ---------------------------------------------------------------- commands */
enum { C_PLAY, C_PAUSE, C_RESUME, C_TOGGLE, C_STOP, C_NEXT, C_PREV, C_SEEK, C_VOL, C_QUIT, C_SHUF, C_REP, C_CAP, C_LOCK, C_RESTORE, C_JUMP, C_QADD, C_QDEL, C_QMOVE, C_QCLEAR, C_ROUTE, C_BTLOW, C_RADIO, C_TIMER, C_BTCODEC, C_VOLSET, C_FILTER, C_OUT };
typedef struct { int type, a; uint32_t u; lib_t *lib; int *idx; int n; int *rank; } cmd_t;
static cmd_t cq[32];
static int cq_h, cq_t;
static pthread_mutex_t cmx = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t ccv = PTHREAD_COND_INITIALIZER;
static pthread_t th;
static int g_evfd[2] = {-1, -1}, g_rt, g_started;
static int g_btlow;                       /* requested value, read by the interface */
static volatile int g_btcodec_fell;       /* the forced codec failed: the interface says it once */
static volatile int g_btcodec;            /* requested Bluetooth codec (0 = automatic), read by the interface */

static astatus_t S;
static pthread_mutex_t smx = PTHREAD_MUTEX_INITIALIZER;
static int seeks_due;                     /* seeks requested and not yet taken by the engine (under smx). While some remain, S.pos_ms shows the
                                           * target: the engine, still on the old passage, must not put the old position back */

static int push_cmd(cmd_t c)                   /* 0: queue full, command lost */
{
    pthread_mutex_lock(&cmx);
    int nt = (cq_t + 1) & 31;
    int ok = nt != cq_h;
    if (ok) { cq[cq_t] = c; cq_t = nt; pthread_cond_signal(&ccv); }
    else { if (c.lib) lib_unref(c.lib); free(c.idx); free(c.rank); }
    pthread_mutex_unlock(&cmx);
    return ok;
}
static int simple(int type, int a, uint32_t u) { cmd_t c = {type, a, u, NULL, NULL, 0, NULL}; return push_cmd(c); }

void audio_play_queue(lib_t *l, const int *idx, int n, int start)
{
    if (n <= 0) return;
    cmd_t c = {C_PLAY, start, 0, l, malloc(sizeof(int) * n), n, NULL};
    memcpy(c.idx, idx, sizeof(int) * n);
    lib_ref(l);
    push_cmd(c);
}
void audio_play_station(int station) { simple(C_RADIO, station, 0); }
void audio_radio_leave(void) { simple(C_RADIO, -1, 0); }
void audio_set_timer(int seconds) { simple(C_TIMER, seconds, 0); }
void audio_set_shuffle(int on) { simple(C_SHUF, on ? 1 : 0, 0); }
void audio_set_repeat(int mode) { simple(C_REP, mode, 0); }
void audio_set_cap(int cap) { simple(C_CAP, cap, 0); }
void audio_lock(int on)
{
    simple(C_LOCK, on, 0);
    for (int i = 0; i < 400; i++) {                    /* waits for the acknowledgement (<= 4 s): files closed, PCM closed */
        astatus_t s;
        audio_get_status(&s);
        if (s.locked == on && (!on || s.state == AS_IDLE)) return;
        usleep(10000);
    }
    L("audio_lock(%d) : pas d'acquittement", on);
}
void audio_restore(lib_t *l, const int *idx, const int *rank, int n, int qpos, uint32_t pos_ms)
{
    if (n <= 0) return;
    cmd_t c = {C_RESTORE, qpos, pos_ms, l, malloc(sizeof(int) * n), n, malloc(sizeof(int) * n)};
    memcpy(c.idx, idx, sizeof(int) * n);
    memcpy(c.rank, rank, sizeof(int) * n);
    lib_ref(l);
    push_cmd(c);
}
void audio_queue_add(lib_t *l, const int *idx, int n, int next)
{
    if (n <= 0 || !l) return;
    cmd_t c = {C_QADD, next ? 1 : 0, 0, l, malloc(sizeof(int) * n), n, NULL};
    if (!c.idx) return;
    memcpy(c.idx, idx, sizeof(int) * n);
    lib_ref(l);
    push_cmd(c);
}
void audio_queue_remove(int qpos) { simple(C_QDEL, qpos, 0); }
void audio_queue_move(int from, int to) { simple(C_QMOVE, from, (uint32_t)to); }
void audio_queue_clear_next(void) { simple(C_QCLEAR, 0, 0); }
void audio_toggle(void) { simple(C_TOGGLE, 0, 0); }
void audio_pause(void) { simple(C_PAUSE, 0, 0); }
void audio_resume(void) { simple(C_RESUME, 0, 0); }
void audio_stop(void) { simple(C_STOP, 0, 0); }
void audio_next(void) { simple(C_NEXT, 0, 0); }
void audio_prev(void) { simple(C_PREV, 0, 0); }
void audio_jump(int qpos) { simple(C_JUMP, qpos, 0); }
static void seek_taken(void) { pthread_mutex_lock(&smx); if (seeks_due) seeks_due--; pthread_mutex_unlock(&smx); }
void audio_seek_ms(uint32_t ms)
{
    pthread_mutex_lock(&smx);                /* the bar shows the requested position at once, even if the seek takes time */
    if (S.state != AS_IDLE && !S.radio && (!S.dur_ms || ms <= S.dur_ms)) S.pos_ms = ms;
    seeks_due++;
    pthread_mutex_unlock(&smx);
    if (!simple(C_SEEK, 0, ms)) seek_taken();
}
void audio_vol_step(int steps) { simple(C_VOL, steps, 0); }
void audio_vol_set(int a) { simple(C_VOLSET, a, 0); }
void audio_get_status(astatus_t *s) { pthread_mutex_lock(&smx); *s = S; pthread_mutex_unlock(&smx); }
int audio_event_fd(void) { return g_evfd[0]; }
void audio_drain_events(void) { char b[32]; while (read(g_evfd[0], b, sizeof b) > 0) {} }

/* ------------------------------------------------------ engine state (audio thread) */
typedef struct { int qpos; uint64_t start; uint32_t base_ms, rate; } seg_t;
static lib_t *qlib;
static int *qidx, *qrank, qn;
static int shuffle_on, repeat_mode, locked;
static uint32_t rest_ms;                 /* resume position when st==PAUSED without an open PCM */
static double paused_since;
static unsigned queue_rev;
static pthread_mutex_t qmx = PTHREAD_MUTEX_INITIALIZER;
static dec_t dec;
static int dec_qpos = -1, aud_qpos = -1;
static struct mixer *mxr;
static struct pcm *pcm;
/* Bluetooth output (milestone 6): the engine writes S16 into a pipe to `aplay -D <bluetooth pcm>`; position from a virtual clock */
static int bt_on, bt_open, bt_att = 255, bt_fd = -1;
static int bt_low;                        /* lower AAC bitrate (experimental setting, btlow.c) */
static int bt_codec;                      /* codec forced on the Bluetooth module (0 = the module chooses), as seen by the audio thread */
static char bt_mac[18], bt_dev[24], route_mac[18];
static pid_t bt_pid;
static double bt_end, bt_t0;
static unsigned bt_rate_o;
static uint32_t bt_rng = 0x2468ace1u;
static volatile unsigned bt_frames;       /* what was really sent to aplay, for the Bluetooth log */
static volatile int bt_peak;
#define SNK_OK() (pcm || bt_open)
static unsigned pcm_rate, pcm_period;
static int pcm_dsd;                        /* DSD output open: one engine frame = 2 ALSA frames */
static int dsd_sil[MAXBLK * 2];            /* DSD silence (pattern 0x69): zeros would be a DC voltage */
static int att = 160, cap = 90, st = AS_IDLE;
static int att_alt = -1;                   /* volume of the output not in use: Bluetooth and the jacks each keep their own */
void audio_set_bt_att(int a) { if (a >= 0 && a <= 255) att_alt = a; }
static volatile int g_gain = VG_LOW;       /* volume scale (volscale.h), read by the interface */
static int dfilter = 1;                    /* DAC filter: 0 sharp, 1 slow, 2 minimum phase */
static int outm = AOUT_PHONES;             /* headphones, line output or coaxial; never remembered */
static int native_ok(void) { return !bt_on && outm != AOUT_COAX; }
static void unmute(void);
static int jack_ref;                       /* were headphones plugged in (coaxial) */
static volatile int g_out_msg, g_dfilter = 1;
static uint64_t written;
static seg_t segs[16];
static int nsegs;
static int *hist, hist_n, hist_pos, *tailbuf, tail_n;
static int obuf[MAXBLK * 2], silence[MAXBLK * 2];
/* live radio (stream.c): when radio_on >= 0, the local queue waits underneath */
static stream_t *rs;
static int radio_on = -1, radio_idle;      /* radio_idle: PCM stopped for lack of data */
static sinfo_t rsi;
/* online track: the next one is prepared as soon as the current one is fully received */
static nf_t *pre;
static char pre_path[320];
static int net_ss, net_idle, net_gone;     /* published state; PCM stopped for lack of data; refusals in a row */
static double mp3_until;                   /* network too weak: MP3 for ten minutes */
/* sleep timer: the volume goes down during the last 30 seconds, then playback stops */
#define SLEEP_FADE_S 30.0
#define SLEEP_FADE_STEPS 90                /* attenuation steps of 0.5 dB: 45 dB */
static double sleep_at;
static int sleep_fade;

static void notify(void) { if (g_evfd[1] >= 0 && write(g_evfd[1], "a", 1) < 0) {} }

static void rt_on(void)
{
    if (!g_rt) return;
    struct sched_param sp = {.sched_priority = 10};
    pthread_setschedparam(pthread_self(), SCHED_RR, &sp);
}
static void rt_off(void)
{
    if (!g_rt) return;
    struct sched_param sp = {.sched_priority = 0};
    pthread_setschedparam(pthread_self(), SCHED_OTHER, &sp);
}

static void ctl(const char *name, int v)
{
    if (bt_on) return;                       /* Bluetooth output: the DAC is not used */
    struct mixer_ctl *c = mxr ? mixer_get_ctl_by_name(mxr, name) : NULL;
    if (!c) { L("mixer : controle %s absent", name); return; }
    if (mixer_ctl_set_value(c, 0, v)) L("mixer : echec %s=%d", name, v);
}
static void hw_vol(int v)
{
    if (!bt_on && v < 255) {                 /* line: fixed, full level; coaxial: the DAC stays muted */
        if (outm == AOUT_LINE) v = 0;
        else if (outm == AOUT_COAX) v = 255;
        else if (v < vs_floor(g_gain, cap)) v = vs_floor(g_gain, cap);       /* 100 % of the scale, e.g. coming back from Bluetooth */
    }
    if (v < 255 && sleep_fade) v = v + sleep_fade > 255 ? 255 : v + sleep_fade;
    if (bt_on) { bt_att = v; return; }
    ctl("Left Playback Volume", v); ctl("Right Playback Volume", v);
}

static void set_err(const char *m)
{
    pthread_mutex_lock(&smx);
    snprintf(S.err, sizeof S.err, "%s", m);
    S.rev++;
    pthread_mutex_unlock(&smx);
    notify();
}

static void publish_state(void)
{
    pthread_mutex_lock(&smx);
    S.state = st; S.qlen = qn; S.qpos = aud_qpos; S.att = att; S.att_cap = cap; S.rev++;
    S.shuffle = shuffle_on; S.repeat = repeat_mode; S.locked = locked;
    if (!S.radio) S.rstate = st == AS_PLAYING && dec.nf ? net_ss : 0;
    pthread_mutex_unlock(&smx);
    notify();
}

static void publish_track(int qpos, uint32_t pos_ms)
{
    pthread_mutex_lock(&smx);
    S.title[0] = S.artist[0] = S.album[0] = S.path[0] = 0;
    S.radio = S.rstate = S.rqual = S.rsong = 0;
    S.art[0] = 0;
    S.dur_ms = 0;
    if (qlib && qpos >= 0 && qpos < qn) {
        const track_t *t = &qlib->tr[qidx[qpos]];
        snprintf(S.title, sizeof S.title, "%s", LS(qlib, t->title));
        snprintf(S.artist, sizeof S.artist, "%s", LS(qlib, t->aartist && !t->artist ? t->aartist : t->artist));
        snprintf(S.album, sizeof S.album, "%s", LS(qlib, t->album));
        snprintf(S.path, sizeof S.path, "%s", LS(qlib, t->path));
        S.dur_ms = t->dur_ms;
        S.rate = t->rate; S.bits = t->bits; S.fmt = t->fmt;
    }
    if (qlib && qpos >= 0 && qpos < qn && lib_is_online(S.path)) {
        const track_t *t = &qlib->tr[qidx[qpos]];
        snprintf(S.artist, sizeof S.artist, "%s", LS(qlib, t->artist));       /* aartist holds the track page here */
        snprintf(S.art, sizeof S.art, "%s", LS(qlib, t->genre));              /* and genre the address of the cover */
        S.rstate = st == AS_PLAYING ? net_ss : 0;
    }
    if (dec.kind && dec_qpos == qpos) {
        S.rate = dec.dsd ? dec.rate * 32 : dec.rate; S.bits = dec.bits; S.fmt = dec.kind;
        S.rg_db = dec.dsd ? 0 : dsp_current_gain_db();
        if (dec.total != UINT64_MAX && dec.kind != FMT_MP3) S.dur_ms = (uint32_t)(dec.total * 1000 / dec.rate);
    }
    if (!seeks_due) S.pos_ms = pos_ms;
    S.qpos = qpos; S.qlen = qn; S.state = st; S.att = att; S.att_cap = cap; S.err[0] = 0; S.rev++;
    S.shuffle = shuffle_on; S.repeat = repeat_mode; S.locked = locked;
    pthread_mutex_unlock(&smx);
    notify();
}

/* ------------------------------------------------------------- queue / shuffle */
static void shuffle_tail(int from)
{
    for (int i = qn - 1; i > from; i--) {
        int j = from + rand() % (i - from + 1);
        int t = qidx[i]; qidx[i] = qidx[j]; qidx[j] = t;
        t = qrank[i]; qrank[i] = qrank[j]; qrank[j] = t;
    }
}
static int cmp_pair(const void *a, const void *b)
{
    const int *x = a, *y = b;
    return x[1] < y[1] ? -1 : x[1] > y[1];
}
static void unshuffle_tail(int from)
{
    int n = qn - from;
    if (n < 2) return;
    int *p = malloc(sizeof(int) * 2 * n);
    if (!p) return;
    for (int i = 0; i < n; i++) { p[2 * i] = qidx[from + i]; p[2 * i + 1] = qrank[from + i]; }
    qsort(p, n, 2 * sizeof(int), cmp_pair);
    for (int i = 0; i < n; i++) { qidx[from + i] = p[2 * i]; qrank[from + i] = p[2 * i + 1]; }
    free(p);
}
/* installs a queue (takes ownership of idx and rank) */
static void set_queue(lib_t *l, int *idx, int *rank, int n)
{
    pthread_mutex_lock(&qmx);
    if (qlib) lib_unref(qlib);
    free(qidx); free(qrank);
    qlib = l; qidx = idx; qrank = rank; qn = n;
    queue_rev++;
    pthread_mutex_unlock(&qmx);
}
unsigned audio_queue_rev(void)
{
    pthread_mutex_lock(&qmx);
    unsigned r = queue_rev;
    pthread_mutex_unlock(&qmx);
    return r;
}

int audio_get_queue(int **idx, int **rank, unsigned *rev, lib_t **l)
{
    pthread_mutex_lock(&qmx);
    *l = qlib;
    if (qlib) lib_ref(qlib);
    int n = qn;
    *idx = malloc(sizeof(int) * (n ? n : 1));
    *rank = malloc(sizeof(int) * (n ? n : 1));
    if (n) { memcpy(*idx, qidx, sizeof(int) * n); memcpy(*rank, qrank, sizeof(int) * n); }
    if (rev) *rev = queue_rev;
    pthread_mutex_unlock(&qmx);
    return n;
}

/* ------------------------------------------------------------------- Bluetooth output */
static void bt_kill(void)
{
    if (bt_pid > 0) {
        kill(bt_pid, SIGTERM);                /* aplay: drops the PCM (drop) then quits */
        if (bt_fd >= 0) { close(bt_fd); bt_fd = -1; }
        for (int i = 0; i < 40; i++) {
            if (waitpid(bt_pid, NULL, WNOHANG) == bt_pid) { bt_pid = 0; break; }
            usleep(10000);
        }
        if (bt_pid > 0) { kill(bt_pid, SIGKILL); waitpid(bt_pid, NULL, 0); bt_pid = 0; }
    }
    if (bt_fd >= 0) { close(bt_fd); bt_fd = -1; }
    bt_end = 0;
}
static int bt_mac_valid(const char *m)
{
    if (!strcmp(m, "TEST")) return 1;                  /* test bench: aplay to the local DAC, to check the pipe and the position */
    if (strlen(m) != 17) return 0;
    for (int i = 0; i < 17; i++) {
        if (i % 3 == 2) { if (m[i] != ':') return 0; }
        else if (!((m[i] >= '0' && m[i] <= '9') || (m[i] >= 'A' && m[i] <= 'F') || (m[i] >= 'a' && m[i] <= 'f'))) return 0;
    }
    return 1;
}
const char *audio_bt_codec_name(int c)           /* name expected by the module and by /usr/bin/bt_codec; NULL for "automatic" */
{
    static const char *const n[] = {NULL, "SBC", "AAC", "APTX", "LDAC_ABR", "LDAC_HQ"};
    return c > 0 && c < BTC_N ? n[c] : NULL;
}
/* copy of /etc/bluetooth/audio.conf into /tmp with DefaultCodec= (after MPEG12Sources=, as /usr/bin/bt_codec does) */
static int bt_write_conf(const char *codec)
{
    FILE *in = fopen(BTMOD_CONF_ORIG, "r"), *out = fopen(BTMOD_CONF ".tmp", "w");
    int ok = in && out, done = 0;
    char ln[256];
    while (ok && fgets(ln, sizeof ln, in)) {
        if (!strncmp(ln, "DefaultCodec", 12)) continue;
        if (fputs(ln, out) == EOF) ok = 0;
        if (!done && !strncmp(ln, "MPEG12Sources=", 14)) { done = 1; if (fprintf(out, "DefaultCodec=%s\n", codec) < 0) ok = 0; }
    }
    if (ok && !done) ok = 0;                                  /* unexpected file: nothing is forced */
    if (in) fclose(in);
    if (out && fclose(out)) ok = 0;
    if (ok && !rename(BTMOD_CONF ".tmp", BTMOD_CONF)) return 0;
    unlink(BTMOD_CONF ".tmp");
    return -1;
}
static int bt_start(unsigned rate)
{
    mkdir("/tmp/hibyui_home", 0700);
    const char *cn = audio_bt_codec_name(bt_codec);
    int conf = cn && bt_write_conf(cn) == 0;
    if (cn && !conf) L("bt : codec %s impossible a imposer, choix du module", cn);
    char mod[256] = "";
    int low = 0, own = 0;
    if (bt_low || conf) {
        btmod_path(bt_low, conf, mod, sizeof mod);
        own = btmod_make(BTLOW_SRC, mod, bt_low, conf) == 0;
        low = own && bt_low;
        conf = own && conf;
        if (bt_low && !low) L("bt : debit reduit impossible, module d'origine");
        if (cn && !conf) L("bt : codec %s impossible a imposer (module different de celui attendu)", cn);
    }
    if (!bt_low && !cn) for (int l = 0; l < 2; l++) for (int c = 0; c < 2; c++) { char o[256]; btmod_path(l, c, o, sizeof o); unlink(o); }   /* no copy any more (1 MB of memory each) */
    FILE *f = fopen("/tmp/hibyui_home/.asoundrc", "w");
    if (!f) return -1;
    if (own) fprintf(f, "pcm_type.bluetooth { lib \"%s\" }\n", mod);
    fprintf(f, "pcm.hibybt {\n  type plug\n  slave.pcm { type bluetooth device \"%s\" profile \"a2dp\" }\n}\n", bt_mac);
    fclose(f);
    int p[2];
    if (pipe(p)) return -1;
    pid_t pid = fork();
    if (pid < 0) { close(p[0]); close(p[1]); return -1; }
    if (pid == 0) {
        struct sched_param sp = {.sched_priority = 0};
        sched_setscheduler(0, SCHED_OTHER, &sp);       /* the audio thread is real time: the child must not inherit it */
        struct rlimit rl = {RLIM_INFINITY, RLIM_INFINITY};
        setrlimit(RLIMIT_RTTIME, &rl);
        setsid();
        dup2(p[0], 0);
        int nul = open("/dev/null", O_WRONLY), lg = open("/tmp/hibyui_aplay.log", O_WRONLY | O_CREAT | O_TRUNC, 0644);
        if (nul >= 0) dup2(nul, 1);
        dup2(lg >= 0 ? lg : nul, 2);
        for (int fd = 3; fd < 64; fd++) close(fd);
        setenv("PATH", "/sbin:/usr/sbin:/bin:/usr/bin", 1);
        setenv("HOME", "/tmp/hibyui_home", 1);
        char r[16];
        snprintf(r, sizeof r, "%u", rate);
        execl("/usr/bin/aplay", "aplay", "-q", "-D", bt_dev, "-t", "raw", "-f", "S16_LE", "-r", r, "-c", "2", "-B", "250000", "-F", "50000", (char *)NULL);
        _exit(127);
    }
    close(p[0]);
    fcntl(p[1], 1031, 4096);                           /* F_SETPIPE_SZ: short pipe, the engine stays at the pace of playback */
    fcntl(p[1], F_SETFL, fcntl(p[1], F_GETFL) | O_NONBLOCK);
    bt_fd = p[1]; bt_pid = pid; bt_t0 = mono(); bt_end = 0;
    L("bt : aplay -D %s %u Hz S16 (pid %d)%s%s%s", bt_dev, rate, pid, low ? ", debit reduit" : "", conf ? ", codec impose : " : "", conf ? cn : "");
    return 0;
}
static void bt_fail(const char *why)
{
    char b[400] = "";
    for (int k = 0; k < 10 && bt_pid > 0; k++) {                  /* leaves aplay time to write its whole message */
        int s;
        if (waitpid(bt_pid, &s, WNOHANG) == bt_pid) { bt_pid = 0; break; }
        usleep(50000);
    }
    FILE *f = fopen("/tmp/hibyui_aplay.log", "r");
    if (f) { size_t n = fread(b, 1, sizeof b - 1, f); b[n] = 0; fclose(f); }
    for (char *p = b; *p; p++) if (*p == '\n') *p = ' ';
    L("bt : %s (%s)", why, b);
    int early = bt_fd >= 0 && mono() - bt_t0 < 5.0 && b[0] && !strstr(b, "BT_GET_CAPABILITIES");   /* failure right at opening, with a message from the module, but not unreachable headphones */
    bt_kill();
    if (early && bt_codec) {                                       /* the headphones do not accept the forced codec: back to the automatic choice */
        L("bt : codec %s refuse, retour au choix automatique", audio_bt_codec_name(bt_codec));
        bt_codec = 0; g_btcodec = 0;
        g_btcodec_fell = 1;
    }
}
/* writes n int frames (S24 in 32 bits): digital volume (0.5 dB per step like the DAC, 0 dB at the cap) + TPDF dither -> S16 */
static int bt_write(const int *b, unsigned n)
{
    static int16_t o[MAXBLK * 2];
    if (bt_fd < 0 && bt_start(bt_rate_o)) { bt_fail("demarrage impossible"); return -1; }
    float g = 0.0f;
    if (bt_att < 255) g = powf(10.0f, -0.5f * (float)(bt_att > cap ? bt_att - cap : 0) / 20.0f) / 256.0f;
    for (unsigned i = 0; i < 2 * n; i++) {
        if (g == 0.0f) { o[i] = 0; continue; }
        bt_rng = bt_rng * 1664525u + 1013904223u; int r1 = (int)(bt_rng >> 16);
        bt_rng = bt_rng * 1664525u + 1013904223u; int r2 = (int)(bt_rng >> 16);
        long v = lrintf((float)b[i] * g + (float)(r1 - r2) * (1.0f / 65536.0f));
        o[i] = v > 32767 ? 32767 : v < -32768 ? -32768 : (int16_t)v;
    }
    int pk = bt_peak;
    for (unsigned i = 0; i < 2 * n; i++) { int a = abs(o[i]); if (a > pk) pk = a; }
    bt_peak = pk;
    const char *p = (const char *)o;
    size_t left = (size_t)n * 4;
    double t0 = mono();
    while (left) {
        struct pollfd pf = {bt_fd, POLLOUT, 0};
        int r = poll(&pf, 1, 200);
        if (r < 0 && errno != EINTR) { bt_fail("poll"); return -1; }
        if (r > 0) {
            if (pf.revents & (POLLERR | POLLHUP)) { bt_fail("aplay ferme le tube"); return -1; }
            ssize_t w = write(bt_fd, p, left);
            if (w > 0) { p += w; left -= (size_t)w; continue; }
            if (w < 0 && errno != EAGAIN && errno != EINTR) { bt_fail("ecriture"); return -1; }
        }
        int s;
        if (waitpid(bt_pid, &s, WNOHANG) == bt_pid) { bt_pid = 0; bt_fail("aplay a quitte"); return -1; }
        if (mono() - t0 > (mono() - bt_t0 < 10 ? 8.0 : 4.0)) { bt_fail("sortie bloquee"); return -1; }
    }
    double now = mono();
    if (bt_end < now) bt_end = now;
    bt_end += (double)n / bt_rate_o;
    bt_frames += n;
    return 0;
}
/* main thread; approximate on purpose (no lock): only for the log */
void audio_bt_diag(int *alive, int *a, int *c, unsigned *frames, int *peak)
{
    static unsigned last;
    unsigned f = bt_frames;
    *alive = bt_pid > 0; *a = bt_att; *c = cap; *frames = f - last; *peak = bt_peak;
    last = f; bt_peak = 0;
}
static long snk_delay(void)
{
    if (bt_open) { double d = (bt_end - mono()) * bt_rate_o; return d > 0 ? (long)d : 0; }
    if (!pcm) return 0;
    long d = pcm_get_delay(pcm);
    return pcm_dsd && d > 0 ? d / 2 : d;
}

/* ------------------------------------------------------------------- PCM */
/* Wired output from the jack in use. Driver table: 0 S/PDIF, 1 LineOut, 2 Headset (3.5 mm), 3 Balance (2.5 mm balanced).
 * Both jacks in use: the last one plugged; plugged together or before the start: the 3.5 mm one (lower voltage). */
#ifndef JACK_DIR
#define JACK_DIR "/sys/class/switch"
#endif
static int jack_in(const char *name)
{
    char p[64];
    snprintf(p, sizeof p, JACK_DIR "/%s/state", name);
    FILE *f = fopen(p, "r");
    if (!f) return 0;
    int v = fgetc(f);
    fclose(f);
    return v > '0';
}
static pthread_mutex_t jmx = PTHREAD_MUTEX_INITIALIZER;
static struct { int hs, bal, last, ask; double t; } J = {.last = 2};     /* jacks as last seen, last one plugged, question due for the 3.5 mm cable plugged at t */
static int jack_scan(void)               /* called by the engine, the main loop and the USB DAC mode; returns the port to use */
{
    pthread_mutex_lock(&jmx);
    int h = jack_in("headset"), b = jack_in("balance");
    if (h && !J.hs) { J.last = 2; J.ask = 1; J.t = mono(); }
    else if (b && !J.bal) J.last = 3;
    J.hs = h; J.bal = b;
    int p = b && (!h || J.last == 3) ? 3 : 2;
    if (!h || p == 3) J.ask = 0;
    pthread_mutex_unlock(&jmx);
    return p;
}
static void jack_line(void) { pthread_mutex_lock(&jmx); J.last = 2; J.ask = 0; pthread_mutex_unlock(&jmx); }     /* line output chosen: the 3.5 mm jack */
int audio_out_port(void) { return jack_scan(); }
int audio_jack_ask(void)
{
    int p = jack_scan();
    pthread_mutex_lock(&smx); int ok = !S.bt && !S.locked && S.outm == AOUT_PHONES; pthread_mutex_unlock(&smx);
    pthread_mutex_lock(&jmx);
    int r = !ok || p != 2 || !J.hs ? 0 : J.ask ? (mono() - J.t >= 0.4 ? 2 : 0) : 1;      /* 0.4 s: a plug going in bounces */
    pthread_mutex_unlock(&jmx);
    return r;
}
void audio_jack_asked(void) { pthread_mutex_lock(&jmx); J.ask = 0; pthread_mutex_unlock(&jmx); }
int audio_line_ready(void) { return jack_in("headset"); }
static int cur_port;
static const char *port_name(int p) { return p == 3 ? "symetrique 2,5 mm" : p == 2 ? "casque 3,5 mm" : p == 1 ? "ligne 3,5 mm" : "coaxial"; }
/* Closing the stream only mutes: the DAC and the amplifier stay powered (about 50 mA more) until the next deep sleep. They are powered off
 * a few seconds after the output closes, not at once: the next track or a new rate may open it again. From the 2.5 mm jack the driver takes 2 s. */
static int dac_up;                         /* powered since the last opening */
static double dac_t;                       /* output closed since */
static int dac_idle(void) { return dac_up && !pcm && !bt_on && !locked; }      /* locked: the USB DAC mode may be using the card */
static void dac_off(void)
{
    if (!dac_up || pcm) return;
    ctl("Output Port Switch", DAC_PORT_OFF);
    dac_up = 0;
    L("sortie : DAC et ampli eteints");
}
static void dac_silent(void) { ctl("Left Playback Volume", 255); ctl("Right Playback Volume", 255); }
static void out_apply(int m, int pause);
/* jacks: on line output, the slightest removal of the cable goes back to headphones (usual volume), and so does plugging balanced
 * headphones in, without stopping; on coaxial, so does plugging headphones in.
 * In headphone mode, a jack changed while the output is open switches the port, with the sound cut. */
static void port_check(void)
{
    static double t;
    if (bt_on || mono() - t < (outm == AOUT_PHONES ? 0.5 : 0.2)) return;
    t = mono();
    if (outm == AOUT_LINE) {
        int p = jack_scan();
        if (!jack_in("headset")) { out_apply(AOUT_PHONES, 1); g_out_msg = 1; notify(); }
        else if (p == 3) { out_apply(AOUT_PHONES, 0); g_out_msg = 2; notify(); }
        return;
    }
    if (outm == AOUT_COAX) {
        int in = jack_in("headset") || jack_in("balance");
        if (in && !jack_ref) { out_apply(AOUT_PHONES, 1); g_out_msg = 2; notify(); }
        jack_ref = in;
        return;
    }
    if (!pcm) return;
    int p = audio_out_port();
    if (p == cur_port) return;
    ctl("Hardware Mute", 1);
    usleep(30000);
    ctl("Output Port Switch", p);
    cur_port = p;
    usleep(50000);
    if (st == AS_PLAYING) ctl("Hardware Mute", 0);
    L("sortie : %s", port_name(p));
}
static void close_pcm(void)
{
    if (bt_open) { bt_kill(); bt_open = 0; return; }
    if (!pcm) return;
    ctl("Hardware Mute", 1);
    usleep(30000);
    pcm_stop(pcm);
    pcm_close(pcm);
    pcm = NULL;
    dac_t = mono();
}
/* The DSD of the R3 goes through the second path (pcmC0D1p) in ALSA format number 53, unknown to tinyalsa: the path is opened
 * in 16 bits (same frame size) then reconfigured directly. Rate = DSD clock / 32. */
static int dsd_force(int fd, unsigned rate, unsigned period, unsigned periods)
{
    struct snd_pcm_hw_params p;
    memset(&p, 0, sizeof p);
    for (int n = SNDRV_PCM_HW_PARAM_FIRST_MASK; n <= SNDRV_PCM_HW_PARAM_LAST_MASK; n++)
        memset(&p.masks[n - SNDRV_PCM_HW_PARAM_FIRST_MASK], 0xff, sizeof(struct snd_mask));
    for (int n = SNDRV_PCM_HW_PARAM_FIRST_INTERVAL; n <= SNDRV_PCM_HW_PARAM_LAST_INTERVAL; n++)
        p.intervals[n - SNDRV_PCM_HW_PARAM_FIRST_INTERVAL].max = ~0u;
    p.rmask = p.info = ~0u;
    const struct { int n; unsigned v; } mk[2] = {{SNDRV_PCM_HW_PARAM_ACCESS, SNDRV_PCM_ACCESS_RW_INTERLEAVED}, {SNDRV_PCM_HW_PARAM_FORMAT, 53}},
          iv[4] = {{SNDRV_PCM_HW_PARAM_CHANNELS, 2}, {SNDRV_PCM_HW_PARAM_RATE, rate}, {SNDRV_PCM_HW_PARAM_PERIOD_SIZE, period}, {SNDRV_PCM_HW_PARAM_PERIODS, periods}};
    for (int i = 0; i < 2; i++) {
        struct snd_mask *m = &p.masks[mk[i].n - SNDRV_PCM_HW_PARAM_FIRST_MASK];
        memset(m, 0, sizeof *m);
        m->bits[mk[i].v >> 5] = 1u << (mk[i].v & 31);
    }
    for (int i = 0; i < 4; i++) {
        struct snd_interval *x = &p.intervals[iv[i].n - SNDRV_PCM_HW_PARAM_FIRST_INTERVAL];
        x->min = x->max = iv[i].v; x->integer = 1;
    }
    ioctl(fd, SNDRV_PCM_IOCTL_HW_FREE);
    if (ioctl(fd, SNDRV_PCM_IOCTL_HW_PARAMS, &p)) return -1;
    struct snd_pcm_sw_params s;                              /* reset by HW_PARAMS */
    memset(&s, 0, sizeof s);
    s.period_step = 1; s.avail_min = 1;
    s.start_threshold = 2 * period; s.stop_threshold = periods * period;
    s.boundary = periods * period;
    while (s.boundary * 2 <= INT_MAX - periods * period) s.boundary *= 2;
    return ioctl(fd, SNDRV_PCM_IOCTL_SW_PARAMS, &s) ? -1 : 0;
}
static int open_pcm(unsigned rate, int dsd)
{
    if (bt_on) {
        bt_open = 1; bt_rate_o = rate; pcm_rate = rate; bt_end = 0; pcm_dsd = 0;
        pcm_period = rate > 48000 ? 8192 : 4096;
        hw_vol(att);
        L("sortie Bluetooth ouverte : %u Hz (tube vers aplay, demarrage a la premiere ecriture)", rate);
        return 0;
    }
    ctl("Hardware Mute", 1);
    cur_port = outm == AOUT_COAX ? 0 : outm == AOUT_LINE ? 1 : audio_out_port();
    ctl("Output Port Switch", cur_port);
    dac_up = 1; dac_t = mono();
    L("sortie : %s", port_name(cur_port));
    ctl("Digital Filter", dfilter);
    hw_vol(att);
    pcm_period = rate > 48000 ? 8192 : 4096;
    struct pcm_config c;
    memset(&c, 0, sizeof c);
    unsigned per = dsd ? 2 * pcm_period : pcm_period;
    /* DSD256 / 512: 4 periods are only 46 ms, and the card may take 22 ms to answer: 8 periods */
    unsigned nper = dsd && rate >= 352800 ? 8 : 4;
    c.channels = 2; c.rate = rate; c.period_size = per; c.period_count = nper; c.format = dsd ? PCM_FORMAT_S16_LE : PCM_FORMAT_S24_LE;
    c.start_threshold = 2 * per; c.stop_threshold = nper * per; c.avail_min = 1;
    pcm = pcm_open(outm == AOUT_COAX ? 1 : 0, dsd ? 1 : 0, PCM_OUT | PCM_NORESTART, &c);
    if (!pcm || !pcm_is_ready(pcm)) {
        L("pcm_open %u Hz : %s", rate, pcm ? pcm_get_error(pcm) : "?");
        if (pcm) pcm_close(pcm);
        pcm = NULL;
        return -1;
    }
    if (dsd && dsd_force(pcm_get_file_descriptor(pcm), rate, per, nper)) {
        L("dsd : format refuse (errno %d)", errno);
        pcm_close(pcm);
        pcm = NULL;
        return -1;
    }
    pcm_rate = rate; pcm_dsd = dsd;
    if (pcm_prepare(pcm)) L("pcm_prepare : %s", pcm_get_error(pcm));
    if (dsd) L("pcm : DSD%u sans conversion (%u x 32), periode %u x%u", rate * 32 / 44100, rate, per, nper);
    else L("pcm : %u Hz S24_LE periode %u x4", rate, pcm_period);
    return 0;
}

static void hist_push(const int *b, int n)
{
    for (int i = 0; i < n; i++) {
        hist[2 * hist_pos] = b[2 * i];
        hist[2 * hist_pos + 1] = b[2 * i + 1];
        hist_pos = (hist_pos + 1) % HIST_FR;
    }
    hist_n += n;
    if (hist_n > HIST_FR) hist_n = HIST_FR;
}
static void hist_tail(int n, int *out)
{
    int p = (hist_pos - n + HIST_FR) % HIST_FR;
    for (int i = 0; i < n; i++) {
        out[2 * i] = hist[2 * p];
        out[2 * i + 1] = hist[2 * p + 1];
        p = (p + 1) % HIST_FR;
    }
}
static void hist_drop_tail(int n)
{
    if (n > hist_n) n = hist_n;
    hist_pos = (hist_pos - n + HIST_FR) % HIST_FR;
    hist_n -= n;
}

static uint64_t audible(void)
{
    long d = snk_delay();
    if (d < 0) d = 0;
    return written > (uint64_t)d ? written - (uint64_t)d : 0;
}

static int cur_seg(uint64_t aud)
{
    int k = 0;
    for (int i = 0; i < nsegs; i++) if (segs[i].start <= aud) k = i;
    return k;
}

static void update_pos(void)
{
    if (!SNK_OK() || !nsegs) return;
    uint64_t aud = audible();
    int k = cur_seg(aud);
    if (k > 0) { memmove(segs, segs + k, (nsegs - k) * sizeof(seg_t)); nsegs -= k; }
    uint32_t ms = segs[0].base_ms + (uint32_t)((aud - segs[0].start) * 1000 / segs[0].rate);
    if (segs[0].qpos != aud_qpos) {
        aud_qpos = segs[0].qpos;
        publish_track(aud_qpos, ms);
        return;
    }
    pthread_mutex_lock(&smx);
    if (!seeks_due) S.pos_ms = ms;
    pthread_mutex_unlock(&smx);
}

/* writes n frames; handles the underrun (EPIPE); returns -1 on a fatal error */
static int wr(const int *b, unsigned n)
{
    if (bt_open) {
        if (bt_write(b, n)) { set_err(N_("Bluetooth interrompu")); return -1; }
        hist_push(b, n);
        written += n;
        return 0;
    }
    for (;;) {
        int w = pcm_writei(pcm, b, pcm_dsd ? 2 * n : n);
        if (w >= 0) break;
        if (errno == EPIPE) {
            pthread_mutex_lock(&smx); S.xruns++; pthread_mutex_unlock(&smx);
            L("UNDERRUN (EPIPE) a %.1f s, piste %d", segs[0].base_ms / 1000.0, aud_qpos);
            pcm_prepare(pcm);
            /* everything buffered is lost: start again from the decoder position */
            written = 0; hist_n = 0;
            uint32_t ms = dec.rate ? (uint32_t)((dec.pos > n ? dec.pos - n : 0) * 1000 / dec.rate) : 0;
            segs[0].qpos = dec_qpos; segs[0].start = 0; segs[0].base_ms = ms; segs[0].rate = dec.rate; nsegs = 1;
            continue;
        }
        L("pcm_writei : %s (errno %d)", pcm_get_error(pcm), errno);
        set_err(N_("erreur d'ecriture audio"));
        return -1;
    }
    hist_push(b, n);
    written += n;
    return 0;
}

static void pre_drop(void)
{
    nf_close(pre);
    pre = NULL;
    pre_path[0] = 0;
}
static nf_t *net_new(const char *path, uint32_t start_ms, uint32_t dur_ms)
{
    char flac[320], mp3[320];
    if (path[0] == 'n') {                              /* Navidrome "nv:<kind>:<id>": the server can always transcode */
        const char *id = path + 5;
        int kind = path[3], low = kind == 't' || mono() < mp3_until;
        if (nv_stream_url(id, 0, flac, sizeof flac) || nv_stream_url(id, 1, mp3, sizeof mp3)) return NULL;
        if (kind == 'm') return nf_open(flac, flac, start_ms, dur_ms, 1);
        if (kind == 'o' && !low) return nf_open_ff(flac, start_ms, dur_ms);
        return nf_open_cbr(flac, mp3, start_ms, dur_ms, low, 320);
    }
    if (path[0] == 'd') {                              /* DLNA: a file of the local network, no fallback */
        int kind;
        if (dn_track_url(path, flac, sizeof flac, &kind)) return NULL;
        if (kind == 'o') return nf_open_ff(flac, start_ms, dur_ms);          /* WAV, AAC/M4A, ALAC, OGG, WMA... */
        return nf_open(flac, kind == 'm' ? flac : "", start_ms, dur_ms, kind == 'm');
    }
    if (path[0] == 'a') {                              /* Audius: a single file, MP3 */
        if (au_stream_url(path + 3, mp3, sizeof mp3)) return NULL;
        return nf_open(mp3, mp3, start_ms, dur_ms, 1);
    }
    if (jm_file_url(path + 3, 0, 0, flac, sizeof flac) || jm_file_url(path + 3, 1, 0, mp3, sizeof mp3)) return NULL;
    return nf_open(flac, mp3, start_ms, dur_ms, mono() < mp3_until);
}
static void stop_all(void)
{
    rest_ms = 0;
    pre_drop();
    net_idle = 0;
    close_pcm();
    if (mxr) hw_vol(255);
    dec_close(&dec);
    dec_qpos = -1;
    st = AS_IDLE;
    nsegs = 0;
    publish_state();
}
/* cannot send. Bluetooth headphones gone: stay paused at the same position; otherwise stop */
static void radio_pause(void);
static void output_lost(void)
{
    if (radio_on >= 0) { radio_pause(); return; }
    if (!bt_open) { stop_all(); return; }
    pthread_mutex_lock(&smx); rest_ms = S.pos_ms; pthread_mutex_unlock(&smx);
    close_pcm();
    if (mxr) hw_vol(255);
    st = AS_PAUSED;
    nsegs = 0;
    publish_state();
}

/* net_ms: start position of an online track (a local file is positioned after opening) */
static int open_dec(int qpos, uint32_t net_ms)
{
    dec_close(&dec);
    dec_qpos = -1;
    net_ss = 0;
    if (!qlib || qpos < 0 || qpos >= qn) return -1;
    const char *p = LS(qlib, qlib->tr[qidx[qpos]].path);
    if (lib_is_online(p)) {
        rt_off();
        if (pre && !net_ms && !strcmp(pre_path, p)) { dec.nf = pre; pre = NULL; pre_path[0] = 0; }
        else { pre_drop(); dec.nf = net_new(p, net_ms, qlib->tr[qidx[qpos]].dur_ms); }
        rt_on();
        if (!dec.nf) return -1;
        dec.kind = FMT_FLAC; dec.ch = 2; dec.total = UINT64_MAX;
        dec_qpos = qpos;
        if (p[0] == 'n' || p[0] == 'd') reach_ask(p);
        net_ss = SS_CONNECT;
        dsp_track_open(NULL);                          /* no ReplayGain tag online */
        if (p[0] == 'd') L("dlna : titre%s", net_ms ? " (reprise)" : "");
        else if (p[0] == 'n') L("navidrome : titre %c%s", p[3], net_ms ? " (reprise)" : "");
        else L("jamendo : titre %s%s", p + 3, net_ms ? " (reprise)" : "");
        return 0;
    }
    rt_off();
    pre_drop();                                      /* a prepared track that is no longer the next one */
    hang_note("ouverture", p, 0);
    int r = dec_open(&dec, p);
    rt_on();
    if (r) { L("lecture impossible : %s", p); return -1; }
    dec_qpos = qpos;
    if (!dec.ff) rg_probe(p, dec.kind, &dec.rg);              /* FLAC / MP3: ReplayGain tags; FFmpeg: already read at opening */
    dsp_track_open(&dec.rg);
    return 0;
}

/* cuts what is still playing at once (DAC closed, buffer empty), ready for what follows */
static void cut_sound(void)
{
    ctl("Hardware Mute", 1);
    usleep(30000);
    pcm_stop(pcm);
    if (pcm_prepare(pcm)) L("pcm_prepare : %s", pcm_get_error(pcm));
    hw_vol(att);
}
static void seek_dec(int qpos, uint32_t ms)
{
    const char *p = LS(qlib, qlib->tr[qidx[qpos]].path);
    double t0 = mono();
    hang_note("saut", p, ms);
    rt_off();
    dec_seek(&dec, (uint64_t)ms * dec.rate / 1000, p);
    rt_on();
    if (mono() - t0 > 0.5) L("saut a %u ms : %.1f s", ms, mono() - t0);
    hang_note("lecture", p, ms);
}
/* output empty and decoder in place at ms: playback (re)starts from there */
static void begin_at(int qpos, uint32_t ms, int paused_after)
{
    written = 0; hist_n = 0; hist_pos = 0; tail_n = 0;
    segs[0].qpos = qpos; segs[0].start = 0; segs[0].base_ms = ms; segs[0].rate = dec.rate; nsegs = 1;
    aud_qpos = qpos;
    if (paused_after) st = AS_PAUSED;
    else { unmute(); st = AS_PLAYING; }
    publish_track(qpos, ms);
}
/* seek in the file already open, without reopening it or reading its tags again. The old passage keeps coming out of the buffer
 * while the card is searching, and is only cut once the new one is ready. 0: not possible here, use start_track. */
static int seek_here(uint32_t ms, int paused_after)
{
    if (dec.nf || !dec.kind || dec_qpos < 0 || dec_qpos != aud_qpos || !qlib) return 0;
    if (!SNK_OK() || bt_open || pcm_rate != dec.rate || pcm_dsd != dec.dsd) return 0;
    if (dec.dsd) { cut_sound(); seek_dec(dec_qpos, ms); }     /* DSD: buffer too short, and a buffer that runs dry clicks */
    else { seek_dec(dec_qpos, ms); cut_sound(); }
    begin_at(dec_qpos, ms, paused_after);
    return 1;
}

/* (re)starts track qpos at seek_ms; paused_after: stays paused (mute) */
static void start_track(int qpos, uint32_t seek_ms, int paused_after)
{
    int tries = 0;
    net_idle = 0;
    dsd_refused = 0;
    while (open_dec(qpos, seek_ms)) {
        if (dsd_refused) { g_out_msg = 4; notify(); }
        set_err(N_("fichier illisible"));
        if (++qpos >= qn || ++tries > 20) { stop_all(); return; }
        seek_ms = 0;
    }
    dsp_reset();                                     /* manual start or seek (no gapless): filters reset */
    if (dec.nf) {                                    /* online: the output will open with the first frames (net_step) */
        close_pcm();
        written = 0; hist_n = 0; hist_pos = 0; tail_n = 0; nsegs = 0;
        aud_qpos = qpos; rest_ms = seek_ms;
        st = paused_after ? AS_PAUSED : AS_PLAYING;
        paused_since = mono();
        publish_track(qpos, seek_ms);
        return;
    }
    if (SNK_OK() && (pcm_rate != dec.rate || pcm_dsd != dec.dsd)) close_pcm();
    if (!SNK_OK()) {
        if (open_pcm(dec.rate, dec.dsd)) { set_err(N_("PCM indisponible")); stop_all(); return; }
    } else if (bt_open) {
        bt_kill();                                  /* start again with an empty pipe: aplay is relaunched at the first write */
        hw_vol(att);
    } else cut_sound();
    if (seek_ms) seek_dec(qpos, seek_ms);
    begin_at(qpos, seek_ms, paused_after);
}

/* reopens the DAC. In DSD, the silence pattern must already be flowing: it is written outside the count (`written`), the position
 * stays at zero while it plays */
static void unmute(void)
{
    if (pcm && pcm_dsd) {
        /* DSD256 / 512: more silence in advance (46 to 93 ms), the first reads after a seek are slow */
        for (unsigned left = (pcm_rate >= 352800 ? 4 : 2) * pcm_period; left; ) {
            unsigned c = left > MAXBLK ? MAXBLK : left;
            if (pcm_writei(pcm, dsd_sil, 2 * c) < 0) break;
            left -= c;
        }
        usleep(10000);
    }
    ctl("Hardware Mute", 0);
}

static void do_pause(void)
{
    if (st == AS_PLAYING && !SNK_OK() && dec.nf) {           /* paused during buffering */
        pthread_mutex_lock(&smx); rest_ms = S.pos_ms; pthread_mutex_unlock(&smx);
        st = AS_PAUSED;
        paused_since = mono();
        publish_state();
        return;
    }
    if (st != AS_PLAYING || !SNK_OK()) return;
    update_pos();
    long d = snk_delay();
    if (d < 0) d = 0;
    uint64_t aud = audible();
    int unpl = (int)d;
    if (unpl > hist_n) unpl = hist_n;
    /* moves the segments to the moment of the pause */
    int k = cur_seg(aud);
    uint32_t ms = segs[k].base_ms + (uint32_t)((aud - segs[k].start) * 1000 / segs[k].rate);
    seg_t ns[16];
    int nn = 0;
    ns[nn++] = (seg_t){segs[k].qpos, 0, ms, segs[k].rate};
    for (int j = k + 1; j < nsegs && nn < 16; j++) ns[nn++] = (seg_t){segs[j].qpos, segs[j].start - aud, segs[j].base_ms, segs[j].rate};
    memcpy(segs, ns, sizeof(seg_t) * nn);
    nsegs = nn;
    hist_tail(unpl, tailbuf);
    tail_n = unpl;
    ctl("Hardware Mute", 1);
    usleep(50000);
    if (bt_open) bt_kill(); else pcm_stop(pcm);
    st = AS_PAUSED;
    paused_since = mono();
    L("pause a %.2f s, %d trames non jouees conservees", ms / 1000.0, unpl);
    publish_state();
}

static void do_resume(void)
{
    if (st != AS_PAUSED || !SNK_OK()) return;
    if (!bt_open && pcm_prepare(pcm)) L("pcm_prepare : %s", pcm_get_error(pcm));
    hw_vol(att);
    written = 0;
    hist_drop_tail(tail_n);
    unmute();
    st = AS_PLAYING;
    int off = 0;
    while (off < tail_n) {
        int c = tail_n - off > MAXBLK ? MAXBLK : tail_n - off;
        if (wr(tailbuf + 2 * off, c)) { output_lost(); return; }
        off += c;
    }
    tail_n = 0;
    publish_state();
}

/* waits for the real data to be played: `pad` frames of silence were added after it */
static void drain_with_pad(void)
{
    if (!SNK_OK()) return;                     /* an online track may end before the output was opened */
    unsigned pad = 2 * pcm_period;
    unsigned left = pad;
    while (left) {
        unsigned c = left > MAXBLK ? MAXBLK : left;
        if (wr(pcm_dsd ? dsd_sil : silence, c)) return;
        left -= c;
    }
    double t0 = mono();
    for (;;) {
        long d = snk_delay();
        if (d < 0 || (unsigned long)d <= pad || mono() - t0 > 2.0) break;
        usleep(10000);
        update_pos();
    }
}

static void finish_queue(void)
{
    drain_with_pad();
    int last = aud_qpos;
    close_pcm();
    if (mxr) hw_vol(255);
    dec_close(&dec);
    dec_qpos = -1;
    st = AS_IDLE;
    nsegs = 0;
    L("fin de file de lecture");
    pthread_mutex_lock(&smx);
    S.pos_ms = 0;
    pthread_mutex_unlock(&smx);
    aud_qpos = last;
    publish_state();
}

/* ------------------------------------------------------------------- radio */
static int radio_qoff;                                /* first address used: the adaptation stays between this one and the lightest */
static void publish_radio(void)
{
    const station_t *x = radio_station(radio_on);
    if (!x) return;
    pthread_mutex_lock(&smx);
    S.radio = radio_on + 1;
    S.rstate = st == AS_PLAYING ? rsi.state : 0;
    S.rqual = rsi.quality + radio_qoff;
    S.rsong = !rsi.title[0] ? 0 : strstr(rsi.title, " - ") ? 1 : 2;
    snprintf(S.art, sizeof S.art, "%s", rsi.art);
    const char *dash = strstr(rsi.title, " - ");
    if (rsi.title[0] && dash) {                    /* "Artist - Title" */
        snprintf(S.title, sizeof S.title, "%s", dash + 3);
        snprintf(S.artist, sizeof S.artist, "%.*s", (int)(dash - rsi.title), rsi.title);
        snprintf(S.album, sizeof S.album, "%s", x->name);
    } else {
        snprintf(S.title, sizeof S.title, "%s", rsi.title[0] ? rsi.title : x->name);
        snprintf(S.artist, sizeof S.artist, "%s", rsi.title[0] ? x->name : radio_group_name(x->group));
        S.album[0] = 0;
    }
    snprintf(S.path, sizeof S.path, "radio:%s:%u", x->id, rsi.title_rev);
    S.dur_ms = S.pos_ms = 0;
    S.rate = pcm_rate; S.bits = rsi.bits; S.fmt = rsi.fmt; S.rg_db = 0;
    S.qlen = qn; S.qpos = aud_qpos; S.state = st; S.att = att; S.att_cap = cap; S.err[0] = 0; S.rev++;
    S.shuffle = shuffle_on; S.repeat = repeat_mode; S.locked = locked;
    pthread_mutex_unlock(&smx);
    notify();
}
static void radio_halt(void)                /* cuts the stream and the output, without changing station */
{
    radio_meta_want(-1);
    stream_stop(rs);
    rs = NULL;
    close_pcm();
    if (mxr) hw_vol(255);
    radio_idle = 0;
}
static void radio_pause(void)               /* a live stream cannot be paused: disconnect */
{
    L("radio : arretee");
    radio_halt();
    st = AS_PAUSED;
    paused_since = mono();
    publish_radio();
}
/* "radio quality" setting: 0 Max (the best address), 1 High (without lossless), 2 Saver (the lightest) */
static volatile int rq_mode;
void audio_set_rq(int m) { rq_mode = m < 0 || m > 2 ? 0 : m; }
static unsigned qual_bps(const char *label)
{
    if (!label) return 0;
    if (!strncmp(label, "FLAC", 4)) return 110 * 1024;
    const char *p = strchr(label, ' ');
    return p ? (unsigned)atoi(p + 1) * 125u : 0;
}
static void radio_start(int i)
{
    const station_t *x = radio_station(i);
    if (!x) return;
    if (radio_on < 0) {                      /* the local music steps aside; its position is kept */
        pthread_mutex_lock(&smx); rest_ms = st != AS_IDLE ? S.pos_ms : 0; pthread_mutex_unlock(&smx);
    }
    radio_halt();
    dec_close(&dec);
    dec_qpos = -1;
    pre_drop();
    net_idle = 0;
    nsegs = 0;
    radio_on = i;
    memset(&rsi, 0, sizeof rsi);
    int n = 0;
    while (n < STREAM_QUALS && x->url[n]) n++;
    int off = rq_mode == 2 ? n - 1 : rq_mode == 1 && n > 1 && !strncmp(x->qual[0], "FLAC", 4) ? 1 : 0;
    unsigned bps[STREAM_QUALS] = {0};
    for (int k = off; k < n; k++) bps[k - off] = qual_bps(x->qual[k]);
    radio_qoff = off;
    rs = stream_start(x->url + off, n - off, bps);
    if (!rs) { st = AS_PAUSED; publish_radio(); set_err(N_("memoire insuffisante")); return; }
    rsi.state = SS_CONNECT;
    st = AS_PLAYING;
    radio_meta_want(i);                      /* KEXP, NTS: title read from their API */
    L("radio : %s", x->id);
    publish_radio();
}
static void radio_leave(void)               /* back to the local music */
{
    if (radio_on < 0) return;
    radio_halt();
    radio_on = -1;
    st = AS_IDLE;
    publish_track(aud_qpos, 0);
}
static void radio_run(void)
{
    sinfo_t in;
    stream_info(rs, &in);
    if (in.state == SS_FAILED) { radio_pause(); set_err(N_("Hors ligne")); return; }
    if (!in.title[0]) {                              /* no metadata in the stream: API of the station, if it has one */
        char mtx[200], mar[160];
        unsigned mrev;
        if (radio_meta_get(radio_on, mtx, sizeof mtx, mar, sizeof mar, &mrev)) {
            snprintf(in.title, sizeof in.title, "%s", mtx);
            snprintf(in.art, sizeof in.art, "%s", mar);
            in.title_rev += mrev;
        }
    }
    unsigned rate = stream_rate(rs), n = 0, was_rate = pcm_rate;
    if (rate) {
        if (SNK_OK() && (pcm_rate != rate || pcm_dsd)) close_pcm();
        n = stream_read(rs, obuf, rate > 48000 ? 4096 : 2048);
    }
    if (n) {
        if (!SNK_OK()) {
            if (open_pcm(rate, 0)) { radio_pause(); set_err(N_("PCM indisponible")); return; }
            dsp_reset();
            dsp_track_open(NULL);            /* no ReplayGain on radios; the equalizer applies */
            ctl("Hardware Mute", 0);
        } else if (radio_idle) {
            if (pcm_prepare(pcm)) L("pcm_prepare : %s", pcm_get_error(pcm));
            ctl("Hardware Mute", 0);
        }
        radio_idle = 0;
        dsp_process(obuf, n, pcm_rate);
        if (wr(obuf, n)) { output_lost(); return; }
        nsegs = 0;
    } else {
        if (pcm && !radio_idle && snk_delay() < (long)pcm_period) {      /* almost dry: cut cleanly */
            ctl("Hardware Mute", 1);
            pcm_stop(pcm);
            radio_idle = 1;
        }
        usleep(10000);
    }
    if (in.state != rsi.state || in.title_rev != rsi.title_rev || in.quality != rsi.quality || in.fmt != rsi.fmt || pcm_rate != was_rate) {
        static const char *const nom[] = {"?", "connexion", "mise en memoire", "en direct", "reconnexion", "hors ligne", "echec"};
        if (in.state != rsi.state && in.state >= 0 && in.state <= SS_FAILED) L("radio : %s", nom[in.state]);
        rsi = in;
        publish_radio();
    }
}

/* the current track is finished: next one, gapless or not; 1 if the position still has to be updated */
static int next_track(void)
{
    int nq = repeat_mode == 2 ? dec_qpos : dec_qpos + 1, wrapped = 0;
    for (;;) {
        if (nq >= qn) {
            if (repeat_mode == 1 && !wrapped && qn > 0) { nq = 0; wrapped = 1; continue; }
            finish_queue();
            return 0;
        }
        dsd_refused = 0;
        if (open_dec(nq, 0) == 0) break;
        if (dsd_refused) { g_out_msg = 4; notify(); }
        nq++;
    }
    if (dec.nf) {
        nfinfo_t in;
        nf_info(dec.nf, &in);
        unsigned r = nf_rate(dec.nf);
        if (r && r == pcm_rate && !pcm_dsd && SNK_OK()) {            /* prepared in time and same rate: gapless */
            dec.rate = r; dec.bits = in.bits; dec.kind = in.fmt;
            net_ss = in.state;
            if (nsegs < 16) segs[nsegs++] = (seg_t){nq, written, 0, r};
            return 1;
        }
    } else if (dec.rate == pcm_rate && dec.dsd == pcm_dsd && SNK_OK()) {       /* gapless */
        if (nsegs < 16) segs[nsegs++] = (seg_t){nq, written, 0, dec.rate};
        return 1;
    }
    drain_with_pad();                                    /* format change, or online track not ready yet */
    close_pcm();
    written = 0; hist_n = 0; hist_pos = 0; nsegs = 0;
    aud_qpos = nq;
    if (dec.nf) { publish_track(nq, 0); return 0; }
    if (open_pcm(dec.rate, dec.dsd)) { set_err(N_("PCM indisponible")); stop_all(); return 0; }
    segs[0] = (seg_t){nq, 0, 0, dec.rate}; nsegs = 1;
    unmute();
    publish_track(nq, 0);
    return 0;
}
/* next track online: opened in advance once the current one is fully received */
static void prepare_next(void)
{
    int nq = repeat_mode == 2 ? dec_qpos : dec_qpos + 1;
    if (nq >= qn) nq = repeat_mode == 1 ? 0 : -1;
    const char *p = nq >= 0 && nq < qn ? LS(qlib, qlib->tr[qidx[nq]].path) : "";
    if (pre && !strcmp(p, pre_path)) return;
    if (!pre && !lib_is_online(p)) return;
    rt_off();
    pre_drop();
    if (lib_is_online(p) && (pre = net_new(p, 0, qlib->tr[qidx[nq]].dur_ms))) snprintf(pre_path, sizeof pre_path, "%s", p);
    rt_on();
}
/* early enough for a weak network: when the current one is fully received, or 20 s before its end */
#define PREPARE_MS 20000
static void prepare_near(int downloaded)
{
    if (!qlib || dec_qpos < 0 || dec_qpos >= qn) return;
    if (!downloaded) {
        uint32_t dur = qlib->tr[qidx[dec_qpos]].dur_ms;
        if (!dec.rate || !dur || dec.pos * 1000 / dec.rate + PREPARE_MS < dur) return;
    }
    prepare_next();
}
static void net_publish(int state)
{
    if (state == net_ss) return;
    net_ss = state;
    pthread_mutex_lock(&smx);
    S.rstate = st == AS_PLAYING ? state : 0;
    S.rev++;
    pthread_mutex_unlock(&smx);
    notify();
}
/* online track: each call writes a block or sleeps 10 ms (real time thread) */
/* next track that can be expected to play: file of the card, or server not known to be silent */
static int next_playable(int from)
{
    for (int k = 1; k < qn; k++) {
        int j = from + k;
        if (j >= qn) { if (repeat_mode != 1) break; j -= qn; }
        const char *p = LS(qlib, qlib->tr[qidx[j]].path);
        if (lib_is_online(p) && (p[0] == 'n' || p[0] == 'd') && !reach_state(p)) continue;
        return j;
    }
    return -1;
}
static void net_step(void)
{
    nfinfo_t in;
    nf_info(dec.nf, &in);
    if (!dec.rate && dec_qpos >= 0 && qlib) {            /* nothing received for this track: Navidrome or DLNA server missing? */
        const char *p = LS(qlib, qlib->tr[qidx[dec_qpos]].path);
        static double chk;                               /* once per second: this loop runs every 10 ms */
        int due = (p[0] == 'n' || p[0] == 'd') && mono() - chk >= 1.0;
        if (due) { chk = mono(); reach_ask(p); }         /* no effect while the answer is fresh */
        if (due && !reach_state(p)) {
            int j = next_playable(dec_qpos);
            if (j >= 0) {
                L("serveur injoignable : titre saute");
                start_track(j, 0, st == AS_PAUSED);
                set_err(N_("Hors ligne : titre sauté"));
                return;
            }
        }
    }
    if (in.slow && dec_qpos >= 0 && qlib && LS(qlib, qlib->tr[qidx[dec_qpos]].path)[0] == 'd') {      /* DLNA: no fallback MP3 */
        L("dlna : fichier illisible");
        set_err(N_("Format non lu"));
        if (dec_qpos + 1 < qn) start_track(dec_qpos + 1, 0, 0);
        else stop_all();
        return;
    }
    if (in.slow) {                                       /* unreadable FLAC or network too weak */
        uint32_t pos = 0;
        if (dec_qpos == aud_qpos) { pthread_mutex_lock(&smx); pos = S.pos_ms; pthread_mutex_unlock(&smx); }
        L("jamendo : reprise en MP3");
        mp3_until = mono() + 600;
        pre_drop();
        start_track(dec_qpos, pos, 0);
        return;
    }
    if (in.failed) {
        if (in.gone && ++net_gone <= 3 && dec_qpos + 1 < qn) { set_err(N_("Titre indisponible")); start_track(dec_qpos + 1, 0, 0); return; }
        uint32_t pos;
        pthread_mutex_lock(&smx); pos = S.pos_ms; pthread_mutex_unlock(&smx);
        close_pcm();
        if (mxr) hw_vol(255);
        dec_close(&dec);
        dec_qpos = -1;
        pre_drop();
        nsegs = 0;
        rest_ms = pos;
        st = AS_PAUSED;
        paused_since = mono();
        publish_state();
        set_err(in.gone ? N_("Titre indisponible") : N_("Hors ligne"));
        return;
    }
    if (dec.rate && !SNK_OK()) {                         /* output closed in the meantime: start again at the same place */
        uint32_t pos;
        pthread_mutex_lock(&smx); pos = S.pos_ms; pthread_mutex_unlock(&smx);
        start_track(aud_qpos, pos, 0);
        return;
    }
    if (!dec.rate) {                                     /* first frames: opening of the output */
        unsigned r = nf_rate(dec.nf);
        if (!r) {
            if (in.ended) { next_track(); return; }
            net_publish(in.state);
            usleep(10000);
            return;
        }
        if (SNK_OK() && (pcm_rate != r || pcm_dsd)) close_pcm();
        if (!SNK_OK() && open_pcm(r, 0)) { set_err(N_("PCM indisponible")); stop_all(); return; }
        nf_info(dec.nf, &in);
        dec.rate = r; dec.bits = in.bits; dec.kind = in.fmt;
        dec.pos = (uint64_t)in.start_ms * r / 1000;
        written = 0; hist_n = 0; hist_pos = 0;
        segs[0] = (seg_t){dec_qpos, 0, in.start_ms, r}; nsegs = 1;
        aud_qpos = dec_qpos;
        net_idle = 0; net_gone = 0;
        net_ss = in.state;
        ctl("Hardware Mute", 0);
        publish_track(dec_qpos, in.start_ms);
    }
    unsigned blk = pcm_rate > 48000 ? 4096 : 2048;
    unsigned got = dec_read(&dec, obuf, blk);
    if (got) {
        if (net_idle) {                                  /* the output had run dry */
            if (!bt_open && pcm_prepare(pcm)) L("pcm_prepare : %s", pcm_get_error(pcm));
            written = 0; hist_n = 0;
            segs[0] = (seg_t){dec_qpos, 0, (uint32_t)((dec.pos - got) * 1000 / dec.rate), dec.rate}; nsegs = 1;
            net_idle = 0;
            ctl("Hardware Mute", 0);
        }
        dsp_process(obuf, got, pcm_rate);
        if (wr(obuf, got)) { output_lost(); return; }
    }
    nf_info(dec.nf, &in);
    if (in.ended && got < blk) {
        if (net_idle) { if (!bt_open) pcm_prepare(pcm); written = 0; hist_n = 0; nsegs = 0; net_idle = 0; }
        if (next_track()) update_pos();
        return;
    }
    if (!got) {
        if (pcm && !net_idle && snk_delay() < (long)pcm_period) {        /* almost dry: cut cleanly */
            ctl("Hardware Mute", 1);
            pcm_stop(pcm);
            net_idle = 1;
        }
        usleep(10000);
    }
    net_publish(in.state);
    prepare_near(in.downloaded);
    if (!net_idle) update_pos();
}

static void play_step(void)
{
    if (radio_on >= 0) { radio_run(); return; }
    if (dec.nf) { net_step(); return; }
    unsigned blk = pcm_rate > 48000 ? 4096 : 2048;
    unsigned got = dec_read(&dec, obuf, blk);
    if (got) {
        if (!pcm_dsd) dsp_process(obuf, got, pcm_rate);  /* raw DSD: no equalizer and no ReplayGain */
        float g = pcm_dsd ? 0.0f : dsp_current_gain_db();                 /* RG setting changed during the track: refreshes the display */
        if (g - S.rg_db > 0.05f || S.rg_db - g > 0.05f) {
            pthread_mutex_lock(&smx); S.rg_db = g; S.rev++; pthread_mutex_unlock(&smx);
        }
    }
    if (got && wr(obuf, got)) { output_lost(); return; }
    if (got < blk && !next_track()) return;          /* end of track (or decoding error) */
    if (!dec.nf) prepare_near(0);                    /* an online track that follows a local file */
    update_pos();
}

static void resume_any(void)
{
    if (st != AS_PAUSED) return;
    if (SNK_OK()) do_resume();
    else if (dec.nf && !dec.rate && dec_qpos == aud_qpos) { st = AS_PLAYING; publish_state(); }    /* still in memory */
    else start_track(aud_qpos >= 0 && aud_qpos < qn ? aud_qpos : 0, rest_ms, 0);      /* pause without PCM (restore / long pause) */
}

/* ---- queue editing: only the positions > max(current track, track already open for gapless) are changed,
   so aud_qpos / dec_qpos / segs[] stay valid */
static int q_base(void)
{
    int b = aud_qpos;
    if (dec_qpos > b) b = dec_qpos;
    return b;
}
static void q_renumber(void) { if (!shuffle_on) for (int i = 0; i < qn; i++) qrank[i] = i; }
static void q_changed(void)
{
    queue_rev++;
    pthread_mutex_unlock(&qmx);
    publish_state();
}
static void q_add(cmd_t *c)
{
    int *m = malloc(sizeof(int) * c->n);
    int k = 0;
    if (!m) { lib_unref(c->lib); free(c->idx); return; }
    if (!qlib || qn == 0) {                           /* empty queue: install this one */
        for (int i = 0; i < c->n; i++) m[k++] = c->idx[i];
        int *rk = malloc(sizeof(int) * k);
        for (int i = 0; i < k; i++) rk[i] = i;
        aud_qpos = -1;
        set_queue(c->lib, m, rk, k);                  /* takes the ref on c->lib */
        free(c->idx);
        publish_state();
        return;
    }
    lib_t *mixed = NULL;
    for (int i = 0; i < c->n; i++) {
        int j = c->lib == qlib ? c->idx[i] : lib_find_path(qlib, LS(c->lib, c->lib->tr[c->idx[i]].path));
        if (j >= 0) m[k++] = j;
    }
    if (k < c->n && c->lib != qlib) {                 /* tracks missing from the queue (Jamendo): the two are joined */
        rt_off();
        mixed = lib_compose(qlib, qidx, qn, c->lib, c->idx, c->n);
        rt_on();
        int *own = mixed ? malloc(sizeof(int) * qn) : NULL;
        if (!own) { if (mixed) lib_unref(mixed); mixed = NULL; }
        else {
            for (int i = 0; i < qn; i++) own[i] = i;
            for (k = 0; k < c->n; k++) m[k] = qn + k;
            pthread_mutex_lock(&qmx);
            lib_unref(qlib); free(qidx);
            qlib = mixed; qidx = own;
            pthread_mutex_unlock(&qmx);
        }
    }
    lib_unref(c->lib);
    free(c->idx);
    if (!k) { free(m); return; }
    pthread_mutex_lock(&qmx);                         /* realloc under lock: audio_get_queue reads qidx/qrank from the UI thread */
    int *ni = realloc(qidx, sizeof(int) * (qn + k));
    if (ni) qidx = ni;
    int *nr = realloc(qrank, sizeof(int) * (qn + k));
    if (nr) qrank = nr;
    if (!ni || !nr) { pthread_mutex_unlock(&qmx); free(m); return; }
    int at = c->a ? q_base() + 1 : qn;
    if (at < 0) at = 0;
    if (at > qn) at = qn;
    int mx = -1;
    for (int i = 0; i < qn; i++) if (qrank[i] > mx) mx = qrank[i];
    memmove(qidx + at + k, qidx + at, sizeof(int) * (qn - at));
    memmove(qrank + at + k, qrank + at, sizeof(int) * (qn - at));
    for (int i = 0; i < k; i++) { qidx[at + i] = m[i]; qrank[at + i] = mx + 1 + i; }
    qn += k;
    q_renumber();
    free(m);
    q_changed();
}
static void q_del(int pos)
{
    if (pos <= q_base() || pos >= qn) return;
    pthread_mutex_lock(&qmx);
    memmove(qidx + pos, qidx + pos + 1, sizeof(int) * (qn - pos - 1));
    memmove(qrank + pos, qrank + pos + 1, sizeof(int) * (qn - pos - 1));
    qn--;
    q_renumber();
    q_changed();
}
static void q_move(int from, int to)
{
    int b = q_base();
    if (from <= b || to <= b || from >= qn || to >= qn || from == to) return;
    pthread_mutex_lock(&qmx);
    int v = qidx[from], r = qrank[from];
    if (from < to) { memmove(qidx + from, qidx + from + 1, sizeof(int) * (to - from)); memmove(qrank + from, qrank + from + 1, sizeof(int) * (to - from)); }
    else { memmove(qidx + to + 1, qidx + to, sizeof(int) * (from - to)); memmove(qrank + to + 1, qrank + to, sizeof(int) * (from - to)); }
    qidx[to] = v; qrank[to] = r;
    q_renumber();
    q_changed();
}
static void q_clear_next(void)
{
    int b = q_base();
    if (b + 1 >= qn) return;
    pthread_mutex_lock(&qmx);
    qn = b + 1 > 0 ? b + 1 : 0;
    q_changed();
}

static void timer_publish(void)
{
    pthread_mutex_lock(&smx); S.sleep_at = sleep_at; S.rev++; pthread_mutex_unlock(&smx);
    notify();
}
static void timer_tick(void)
{
    if (!sleep_at) return;
    double left = sleep_at - mono();
    if (left <= 0) {
        if (st == AS_PLAYING) {
            L("minuterie : lecture arretee");
            if (radio_on >= 0) radio_pause(); else do_pause();      /* the sound is cut before the volume comes back */
        }
        sleep_at = 0;
        sleep_fade = 0;
        timer_publish();
    } else if (st == AS_PLAYING && left < SLEEP_FADE_S) {
        int f = (int)((SLEEP_FADE_S - left) * SLEEP_FADE_STEPS / SLEEP_FADE_S);
        if (f != sleep_fade) {
            if (f / 30 != sleep_fade / 30 || !sleep_fade) L("minuterie : fondu, attenuation %d + %d", att, f);
            sleep_fade = f;
            if (SNK_OK()) hw_vol(att);
        }
    }
}

/* headphones <-> line <-> coaxial: output closed, DAC muted before the path changes, then resumed at the same place */
static void out_apply(int m, int pause)
{
    if (m == outm) return;
    pthread_mutex_lock(&smx); uint32_t pos = S.pos_ms; pthread_mutex_unlock(&smx);
    int was = st, was_open = SNK_OK();
    if (was_open) close_pcm();
    if (mxr) dac_silent();
    if (m == AOUT_LINE) jack_line();
    outm = m;
    jack_ref = jack_in("headset") || jack_in("balance");
    L("mode de sortie : %s", m == AOUT_LINE ? "ligne" : m == AOUT_COAX ? "coaxial" : "casque");
    pthread_mutex_lock(&smx); S.outm = outm; S.rev++; pthread_mutex_unlock(&smx);
    notify();
    if (radio_on >= 0) { radio_idle = 0; if (pause) radio_pause(); publish_state(); }
    else if (was != AS_IDLE && was_open) start_track(aud_qpos, pos, pause || was == AS_PAUSED);
    else if (was == AS_PAUSED) { rest_ms = pos; publish_state(); }
}

static void handle(cmd_t *c)
{
    if (locked && c->type != C_LOCK && c->type != C_QUIT && c->type != C_VOL && c->type != C_VOLSET && c->type != C_CAP) {
        if (c->lib) lib_unref(c->lib);
        free(c->idx); free(c->rank);
        return;
    }
    if (radio_on >= 0) {
        switch (c->type) {
        case C_PLAY: case C_RESTORE: case C_JUMP: radio_leave(); break;          /* then normal handling */
        case C_TOGGLE: if (st == AS_PLAYING) radio_pause(); else radio_start(radio_on); return;
        case C_PAUSE: if (st == AS_PLAYING) radio_pause(); return;
        case C_RESUME: if (st == AS_PAUSED) radio_start(radio_on); return;
        case C_STOP: radio_leave(); return;
        case C_NEXT: case C_PREV: radio_start(radio_step(radio_on, c->type == C_NEXT ? 1 : -1)); return;
        case C_SEEK: return;
        }
    }
    switch (c->type) {
    case C_RADIO:
        if (c->a >= 0) radio_start(c->a);
        else if (radio_on >= 0) {            /* "My music": the local queue comes back, paused at the same place */
            radio_leave();
            if (qlib && aud_qpos >= 0 && aud_qpos < qn) { st = AS_PAUSED; paused_since = mono(); publish_track(aud_qpos, rest_ms); }
        }
        break;
    case C_PLAY: {
        int start = c->a < 0 || c->a >= c->n ? 0 : c->a;
        int *rank = malloc(sizeof(int) * c->n);
        for (int i = 0; i < c->n; i++) rank[i] = i;
        set_queue(c->lib, c->idx, rank, c->n);
        if (shuffle_on && qn > 1) {                  /* the chosen track first, the rest shuffled */
            int t = qidx[0]; qidx[0] = qidx[start]; qidx[start] = t;
            t = qrank[0]; qrank[0] = qrank[start]; qrank[start] = t;
            start = 0;
            shuffle_tail(1);
        }
        rest_ms = 0;
        start_track(start, 0, 0);
        break;
    }
    case C_RESTORE:
        set_queue(c->lib, c->idx, c->rank, c->n);
        if (st != AS_IDLE) stop_all();
        aud_qpos = c->a >= 0 && c->a < qn ? c->a : 0;
        rest_ms = c->u;
        st = AS_PAUSED;
        paused_since = mono();
        publish_track(aud_qpos, rest_ms);
        break;
    case C_SHUF: {
        shuffle_on = c->a;
        int from = (dec_qpos >= 0 ? dec_qpos : aud_qpos) + 1;
        if (from < 0) from = 0;
        pthread_mutex_lock(&qmx);
        if (qn > 1 && from < qn) { if (shuffle_on) shuffle_tail(from); else unshuffle_tail(from); }
        queue_rev++;
        pthread_mutex_unlock(&qmx);
        publish_state();
        break;
    }
    case C_REP: repeat_mode = c->a < 0 || c->a > 2 ? 0 : c->a; publish_state(); break;
    case C_TIMER:
        sleep_at = c->a > 0 ? mono() + c->a : 0;
        if (sleep_fade) { sleep_fade = 0; if (SNK_OK() && st == AS_PLAYING) hw_vol(att); }
        timer_publish();
        break;
    case C_CAP:
        cap = c->a < 0 ? 0 : c->a > 255 ? 255 : c->a;
        if (att < cap) att = cap;
        if (SNK_OK()) hw_vol(att);
        publish_state();
        break;
    case C_LOCK:
        if (c->a) { radio_leave(); if (st != AS_IDLE) stop_all(); if (outm != AOUT_PHONES) out_apply(AOUT_PHONES, 1); locked = 1; }
        else locked = 0;
        publish_state();
        break;
    case C_FILTER:
        dfilter = c->a < 0 || c->a > 2 ? 1 : c->a;
        if (mxr) ctl("Digital Filter", dfilter);
        L("filtre numerique : %d", dfilter);
        break;
    case C_OUT:
        if (!bt_on && !locked && c->a >= AOUT_PHONES && c->a <= AOUT_COAX && !(c->a == AOUT_LINE && !jack_in("headset"))) out_apply(c->a, 0);
        break;
    case C_ROUTE: {
        char m[18];
        pthread_mutex_lock(&smx); snprintf(m, sizeof m, "%s", route_mac); pthread_mutex_unlock(&smx);
        int want = m[0] != 0;
        if (want == bt_on && (!want || !strcmp(m, bt_mac))) break;
        pthread_mutex_lock(&smx); uint32_t pos = S.pos_ms; pthread_mutex_unlock(&smx);
        int was = st, was_open = SNK_OK();
        if (was_open) close_pcm();                                   /* closes on the old output (cuts the DAC) */
        if (outm != AOUT_PHONES) { dac_silent(); outm = AOUT_PHONES; pthread_mutex_lock(&smx); S.outm = outm; pthread_mutex_unlock(&smx); }
        if (want) dac_off();                                         /* now: once on Bluetooth the card is not touched any more */
        if (want != bt_on) { int o = att; att = att_alt < cap ? cap : att_alt; att_alt = o; }
        bt_on = want;
        snprintf(bt_mac, sizeof bt_mac, "%s", m);
        snprintf(bt_dev, sizeof bt_dev, "%s", !strcmp(m, "TEST") ? "plughw:0,0" : "hibybt");
        bt_att = 255;
        L("sortie audio : %s", want ? "Bluetooth" : "locale (DAC)");
        pthread_mutex_lock(&smx); S.bt = bt_on; S.att = att; S.att_alt = att_alt; S.rev++; pthread_mutex_unlock(&smx);
        notify();
        if (radio_on >= 0) { radio_idle = 0; publish_state(); }       /* the stream goes on, the output reopens by itself */
        else if (was != AS_IDLE && was_open) start_track(aud_qpos, pos, was == AS_PAUSED);
        else if (was == AS_PAUSED) { rest_ms = pos; publish_state(); }
        break;
    }
    case C_BTLOW:
        if (bt_low == c->a) break;
        bt_low = c->a;
        L("bt : debit %s", bt_low ? "reduit" : "normal");
        if (radio_on >= 0) { if (bt_open) bt_kill(); break; }        /* aplay relaunched at the next write */
        if (bt_open && st == AS_PLAYING) {                           /* aplay relaunched at the same place */
            pthread_mutex_lock(&smx); uint32_t pos = S.pos_ms; pthread_mutex_unlock(&smx);
            start_track(aud_qpos, pos, 0);
        }
        break;
    case C_BTCODEC:
        if (bt_codec == c->a) break;
        bt_codec = c->a;
        L("bt : codec %s", audio_bt_codec_name(bt_codec) ? audio_bt_codec_name(bt_codec) : "automatique");
        if (radio_on >= 0) { if (bt_open) bt_kill(); break; }
        if (bt_open && st == AS_PLAYING) {
            pthread_mutex_lock(&smx); uint32_t pos = S.pos_ms; pthread_mutex_unlock(&smx);
            start_track(aud_qpos, pos, 0);
        }
        break;
    case C_PAUSE: do_pause(); break;
    case C_RESUME: resume_any(); break;
    case C_TOGGLE:
        if (st == AS_PLAYING) do_pause();
        else if (st == AS_PAUSED) resume_any();
        else if (qn > 0) start_track(aud_qpos >= 0 && aud_qpos < qn ? aud_qpos : 0, 0, 0);
        break;
    case C_STOP: if (st != AS_IDLE) stop_all(); break;
    case C_NEXT:
        if (st != AS_IDLE) {
            if (aud_qpos + 1 < qn) start_track(aud_qpos + 1, 0, 0);
            else if (repeat_mode == 1 && qn > 0) start_track(0, 0, 0);
        }
        break;
    case C_QADD: q_add(c); return;
    case C_QDEL: q_del(c->a); break;
    case C_QMOVE: q_move(c->a, (int)c->u); break;
    case C_QCLEAR: q_clear_next(); break;
    case C_JUMP:
        if (c->a >= 0 && c->a < qn) start_track(c->a, 0, 0);
        break;
    case C_PREV:
        if (st == AS_IDLE) break;
        {
            pthread_mutex_lock(&smx); uint32_t p = S.pos_ms; pthread_mutex_unlock(&smx);
            start_track(p > 3000 || aud_qpos <= 0 ? aud_qpos : aud_qpos - 1, 0, 0);
        }
        break;
    case C_SEEK:
        if (st != AS_IDLE) {
            uint32_t ms = c->u;
            pthread_mutex_lock(&smx); uint32_t dur = S.dur_ms; pthread_mutex_unlock(&smx);
            if (dur && ms > dur - 200) ms = dur > 200 ? dur - 200 : 0;
            if (st == AS_PAUSED && !SNK_OK()) { rest_ms = ms; pthread_mutex_lock(&smx); S.pos_ms = ms; S.rev++; pthread_mutex_unlock(&smx); notify(); }
            else if (!seek_here(ms, st == AS_PAUSED)) start_track(aud_qpos, ms, st == AS_PAUSED);
        }
        break;
    case C_VOL:
    case C_VOLSET: {
        if (!bt_on && outm != AOUT_PHONES) {         /* fixed volume; Vol- leaves the line output */
            if (outm == AOUT_LINE && c->type == C_VOL && c->a < 0) { out_apply(AOUT_PHONES, 1); g_out_msg = 3; notify(); }
            break;
        }
        int lo = bt_on ? cap : vs_floor(g_gain, cap);
        int n = c->type == C_VOLSET ? c->a : bt_on ? vs_bt_step(g_gain, att, cap, c->a) : c->a ? vs_step(g_gain, att, cap, c->a) : att;   /* jacks: 1 % of the HiBy scale per step */
        if (n < lo) n = lo;
        if (n > 255) n = 255;
        att = n;
        if (SNK_OK()) hw_vol(att);
        pthread_mutex_lock(&smx); S.att = att; S.rev++; pthread_mutex_unlock(&smx);
        notify();
        break;
    }
    }
}

/* seek already replaced by another one that came after it (insisting finger): only the last one counts */
static int seek_stale(const cmd_t *c, int i, int n)
{
    if (c[i].type != C_SEEK) return 0;
    for (int j = i + 1; j < n; j++) {
        if (c[j].type == C_SEEK) return 1;
        if (c[j].type != C_VOL && c[j].type != C_VOLSET) return 0;
    }
    return 0;
}

static void *engine(void *arg)
{
    (void)arg;
    if (g_rt) {
        struct rlimit rl = {3000000, 3000000};       /* 3 s of CPU without a blocking call: protection against endless loops */
        setrlimit(RLIMIT_RTTIME, &rl);
        rt_on();
    }
    for (;;) {
        cmd_t local[32];
        int nl = 0, quit = 0;
        pthread_mutex_lock(&cmx);
        while (cq_h == cq_t && st != AS_PLAYING) {
            hang_audio(0);
            if (outm != AOUT_PHONES || (st == AS_PAUSED && SNK_OK()) || dac_idle()) {
                struct timespec ts;
                clock_gettime(CLOCK_REALTIME, &ts);
                if (outm != AOUT_PHONES) {                          /* line / coaxial: the jack is watched even at rest */
                    ts.tv_nsec += 200000000;
                    if (ts.tv_nsec >= 1000000000) { ts.tv_nsec -= 1000000000; ts.tv_sec++; }
                } else ts.tv_sec += 1;
                int to = pthread_cond_timedwait(&ccv, &cmx, &ts);
                if (to && outm != AOUT_PHONES) { pthread_mutex_unlock(&cmx); port_check(); pthread_mutex_lock(&cmx); }
                if (to && dac_idle() && mono() - dac_t >= DAC_OFF_S) { pthread_mutex_unlock(&cmx); dac_off(); pthread_mutex_lock(&cmx); }
                /* long pause: closes the PCM (DAC at rest), resume by reopening */
                if (to && st == AS_PAUSED && SNK_OK() && mono() - paused_since > PAUSE_CLOSE_S) {
                    pthread_mutex_unlock(&cmx);
                    pthread_mutex_lock(&smx); rest_ms = S.pos_ms; pthread_mutex_unlock(&smx);
                    L("pause longue : PCM ferme (reprise a %u ms)", rest_ms);
                    close_pcm();
                    if (mxr) hw_vol(255);
                    if (dec.nf) { dec_close(&dec); dec_qpos = -1; net_idle = 0; }
                    pre_drop();
                    nsegs = 0;
                    publish_state();
                    pthread_mutex_lock(&cmx);
                }
            } else pthread_cond_wait(&ccv, &cmx);
        }
        while (cq_h != cq_t) { local[nl++] = cq[cq_h]; cq_h = (cq_h + 1) & 31; }
        pthread_mutex_unlock(&cmx);
        hang_audio(1);
        timer_tick();                       /* before the commands: a past deadline must not stop a resume */
        for (int i = 0; i < nl; i++) {
            if (local[i].type == C_QUIT) { quit = 1; break; }
            if (local[i].type == C_SEEK) seek_taken();
            if (!seek_stale(local, i, nl)) handle(&local[i]);
        }
        if (quit) break;
        /* on radio the output only opens once the buffer is filled: play_step must run before (it then sleeps 10 ms),
         * otherwise this real time thread spins and RLIMIT_RTTIME kills the program */
        port_check();
        if (st == AS_PLAYING && (SNK_OK() || radio_on >= 0 || dec.nf)) play_step();
    }
    radio_leave();
    if (st != AS_IDLE) stop_all();
    else if (mxr) hw_vol(255);
    return NULL;
}

void audio_set_filter(int f) { g_dfilter = f < 0 || f > 2 ? 1 : f; simple(C_FILTER, g_dfilter, 0); }
int audio_get_filter(void) { return g_dfilter; }
void audio_set_out(int m) { simple(C_OUT, m, 0); }
void audio_woken(void)
{
    pthread_mutex_lock(&smx); int line = S.outm == AOUT_LINE; pthread_mutex_unlock(&smx);
    if (!line) return;
    pthread_mutex_lock(&jmx); J.hs = 0; pthread_mutex_unlock(&jmx);        /* seen as a new cable */
    audio_set_out(AOUT_PHONES);                                            /* before any command that would resume */
}
/* changing the gain only changes the scale: the sound level stays the same (or drops to the 100 % of the new one) */
void audio_set_gain(int g) { g_gain = g < 0 || g >= VG_N ? VG_LOW : g; simple(C_VOL, 0, 0); }
int audio_get_gain(void) { return g_gain; }
int audio_out_msg(void) { int m = g_out_msg; g_out_msg = 0; return m; }
void audio_set_bt_low(int on) { g_btlow = on ? 1 : 0; simple(C_BTLOW, g_btlow, 0); }
int audio_get_bt_low(void) { return g_btlow; }
void audio_set_bt_codec(int c) { g_btcodec = c < 0 || c >= BTC_N ? 0 : c; simple(C_BTCODEC, g_btcodec, 0); }
int audio_get_bt_codec(void) { return g_btcodec; }
int audio_bt_codec_fell(void) { int f = g_btcodec_fell; g_btcodec_fell = 0; return f; }
void audio_set_bt(const char *mac)
{
    if (mac && *mac && !bt_mac_valid(mac)) return;
    pthread_mutex_lock(&smx);
    snprintf(route_mac, sizeof route_mac, "%s", mac ? mac : "");
    pthread_mutex_unlock(&smx);
    simple(C_ROUTE, 0, 0);
}
int audio_init(int start_att, int att_cap, int use_rt)
{
    for (int i = 0; i < MAXBLK * 2; i++) dsd_sil[i] = 0x3CC33CC3;
    att = start_att; cap = att_cap; g_rt = use_rt;
    srand((unsigned)time(NULL) ^ (unsigned)getpid());
    if (att < cap) att = cap;
    if (pipe(g_evfd)) return -1;
    for (int i = 0; i < 2; i++) { int f = fcntl(g_evfd[i], F_GETFL); fcntl(g_evfd[i], F_SETFL, f | O_NONBLOCK); }
    hist = malloc(sizeof(int) * 2 * HIST_FR);
    tailbuf = malloc(sizeof(int) * 2 * HIST_FR);
    mxr = mixer_open(0);
    if (!mxr) { L("mixer_open(0) a echoue"); return -1; }
    if (att_alt < 0) att_alt = vs_bt_att(VG_LOW, 50, cap);      /* Bluetooth never used: half of its scale, whatever the cap */
    S.att = att; S.att_alt = att_alt; S.att_cap = cap;
    g_started = 1;
    pthread_create(&th, NULL, engine, NULL);
    return 0;
}

void audio_shutdown(void)
{
    if (!g_started) return;
    simple(C_QUIT, 0, 0);
    pthread_join(th, NULL);
    if (qlib) lib_unref(qlib);
    if (mxr) mixer_close(mxr);
    g_started = 0;
}
