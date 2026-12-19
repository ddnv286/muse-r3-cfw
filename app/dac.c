/* dac.c: USB DAC mode. Protocol of /dev/uac_sa deduced from hiby_player and checked with Windows 10 (RAPPORT §39):
 *   ioctl(fd,0,x): state change; ioctl(fd,1,p): p = {format (1 = PCM), rate, bits (container 32)};
 *   read(fd): stereo 32-bit left-aligned PCM (EPERM until the host opens the stream).
 * Output: ES9028 through ALSA (card 0, S24_LE), same hardware volume as the player (attenuation of the audio state, cap respected).
 * The thread does not call the audio engine: it is locked (audio_lock) during the mode. */
#define _GNU_SOURCE
#include <errno.h>
#include <fcntl.h>
#include <pthread.h>
#include <sched.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/resource.h>
#include <unistd.h>
#include <tinyalsa/asoundlib.h>
#include "app.h"
#include "dac.h"

#define DEV "/dev/uac_sa"
static pthread_t th;
static volatile int run, started;
static pthread_mutex_t mx = PTHREAD_MUTEX_INITIALIZER;
static dacst_t S;
static struct mixer *mxr;

static void ctl(const char *n, int v)
{
    struct mixer_ctl *c = mxr ? mixer_get_ctl_by_name(mxr, n) : NULL;
    if (!c || mixer_ctl_set_value(c, 0, v)) L("dac : mixer %s=%d refuse", n, v);
}
static void vol(int a) { ctl("Left Playback Volume", a); ctl("Right Playback Volume", a); }
static void set_st(int streaming, int rate, int bits, int fmt, int xr)
{
    pthread_mutex_lock(&mx);
    S.streaming = streaming; S.rate = rate; S.bits = bits; S.fmt = fmt; S.xruns = xr;
    pthread_mutex_unlock(&mx);
}

static void *loop(void *arg)
{
    (void)arg;
    struct rlimit rl = {3000000, 3000000};              /* same safeguard as the audio engine */
    setrlimit(RLIMIT_RTTIME, &rl);
    struct sched_param sp = {.sched_priority = 20};
    if (sched_setscheduler(0, SCHED_FIFO, &sp)) L("dac : temps reel refuse (%s)", strerror(errno));
    mxr = mixer_open(0);
    if (!mxr) { L("dac : mixer_open a echoue"); return NULL; }
    ctl("Hardware Mute", 1); ctl("Output Port Switch", audio_out_port()); ctl("Digital Filter", audio_get_filter()); vol(255);

    int fd = -1;
    for (int i = 0; i < 500 && run; i++) { if (access(DEV, F_OK) == 0) break; usleep(10000); }
    if (access(DEV, F_OK)) { L("dac : " DEV " n'apparait pas"); goto fin; }
    fd = open(DEV, O_RDWR | O_NONBLOCK);
    if (fd < 0) { L("dac : open " DEV " : %s", strerror(errno)); goto fin; }
    L("dac : " DEV " ouvert");
    pthread_mutex_lock(&mx); S.running = 1; pthread_mutex_unlock(&mx);

    static unsigned char buf[65536];
    static int out[16384 * 2];                         /* 8192 frames at most per read (384 kHz: 3840 frames/10 ms) */
    int p[4] = {1, 44100, 32, 0}, x[4] = {0}, lastx[4] = {-99, -99, -99, -99};
    struct pcm *pcm = NULL;
    int pcm_rate = 0, att_set = -1, idle = 0, xr = 0;
    double tpoll = 0, tidle = 0;
    struct timespec ts;
    while (run) {
        clock_gettime(CLOCK_MONOTONIC, &ts);
        double now = ts.tv_sec + ts.tv_nsec / 1e9;
        if (now - tpoll >= 0.1) {
            tpoll = now;
            memset(x, 0, sizeof x);
            if (ioctl(fd, 0, x) == 0 && memcmp(x, lastx, sizeof x)) {
                memcpy(lastx, x, sizeof x);
                int q[4] = {0};
                if (ioctl(fd, 1, q) == 0) { memcpy(p, q, sizeof p); L("dac : format %d, %d Hz, %d bits", p[0], p[1], p[2]); }
            }
            if (pcm) {                                  /* volume: the one of the interface (keys, bar) */
                astatus_t s;
                audio_get_status(&s);
                int a = s.att < s.att_cap ? s.att_cap : s.att;
                if (a != att_set) { vol(a); att_set = a; }
            }
        }
        int want = p[1] > 0 ? p[1] * 8 / 100 : 3528;
        want = (want + 7) & ~7;
        if (want > (int)sizeof buf) want = sizeof buf;
        int n = read(fd, buf, want);
        if (n > 0) {
            idle = 0;
            int rate = p[1], bits = p[2];
            if (p[0] != 1 || rate < 8000 || rate > 384000 || bits != 32) { set_st(0, rate, bits, p[0], xr); usleep(20000); continue; }   /* native DSD etc.: not supported */
            if (!pcm || pcm_rate != rate) {
                if (pcm) { ctl("Hardware Mute", 1); pcm_close(pcm); pcm = NULL; }
                unsigned per = rate > 48000 ? 8192 : 4096;
                struct pcm_config c;
                memset(&c, 0, sizeof c);
                c.channels = 2; c.rate = rate; c.period_size = per; c.period_count = 4; c.format = PCM_FORMAT_S24_LE;
                c.start_threshold = 2 * per; c.stop_threshold = 4 * per; c.avail_min = 1;
                astatus_t s;
                audio_get_status(&s);
                att_set = s.att < s.att_cap ? s.att_cap : s.att;
                vol(att_set);
                ctl("Output Port Switch", audio_out_port());     /* the jack may have changed since the mode was entered */
                pcm = pcm_open(0, 0, PCM_OUT | PCM_NORESTART, &c);
                if (!pcm || !pcm_is_ready(pcm)) { L("dac : pcm_open %d Hz : %s", rate, pcm ? pcm_get_error(pcm) : "?"); if (pcm) pcm_close(pcm); pcm = NULL; usleep(100000); continue; }
                pcm_prepare(pcm);
                memset(out, 0, per * 8);                 /* one period of silence: the start of playback does not run out of data */
                if (pcm_writei(pcm, out, per) < 0) pcm_prepare(pcm);
                ctl("Hardware Mute", 0);
                pcm_rate = rate;
                L("dac : lecture %d Hz", rate);
            }
            int nfr = n / 8;
            for (int i = 0; i < nfr * 2; i++) {
                const unsigned char *q = buf + i * 4;
                out[i] = (int)(q[0] | q[1] << 8 | q[2] << 16 | (unsigned)q[3] << 24) >> 8;
            }
            if (nfr > 0 && pcm_writei(pcm, out, nfr) < 0) { xr++; pcm_prepare(pcm); }
            set_st(1, rate, bits, p[0], xr);
        } else if (n < 0 && errno != EAGAIN && errno != EPERM) {
            usleep(100000);
        } else {
            if (!idle) { idle = 1; tidle = now; }
            if (pcm && now - tidle > 0.4) {              /* the host closed the stream: cut cleanly */
                ctl("Hardware Mute", 1); usleep(30000); pcm_stop(pcm); pcm_close(pcm); pcm = NULL; pcm_rate = 0; vol(255);
                set_st(0, p[1], p[2], p[0], xr);
                L("dac : flux arrete (erreurs d'ecriture : %d)", xr);
            }
            usleep(1000);
        }
    }
    if (pcm) { ctl("Hardware Mute", 1); usleep(30000); pcm_stop(pcm); pcm_close(pcm); }
fin:
    if (fd >= 0) close(fd);
    vol(255);
    ctl("Output Port Switch", DAC_PORT_OFF);              /* otherwise the DAC and the amplifier stay powered */
    mixer_close(mxr);
    mxr = NULL;
    set_st(0, 0, 0, 0, 0);
    pthread_mutex_lock(&mx); S.running = 0; pthread_mutex_unlock(&mx);
    return NULL;
}

int dac_start(void)
{
    if (started) return 0;
    memset(&S, 0, sizeof S);
    if (usb_dac_on()) { L("dac : bascule du port impossible (%s)", strerror(errno)); return -1; }
    run = 1;
    if (pthread_create(&th, NULL, loop, NULL)) { run = 0; usb_dac_off(); return -1; }
    started = 1;
    L("dac : demarre");
    return 0;
}
void dac_stop(void)
{
    if (!started) return;
    run = 0;
    pthread_join(th, NULL);
    started = 0;
    usb_dac_off();
    L("dac : arrete, port remis en stockage");
}
void dac_status(dacst_t *s)
{
    pthread_mutex_lock(&mx);
    *s = S;
    pthread_mutex_unlock(&mx);
}
