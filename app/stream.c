/* stream.c : radio en direct (FLAC, Ogg et AAC par FFmpeg, MP3 par dr_mp3).
 * Tampon reseau (compresse) -> fil de decodage -> tampon PCM -> moteur audio.
 * Une connexion = un decodeur : apres une coupure, ce qui reste du tampon est joue, puis le decodeur repart sur la
 * nouvelle connexion. Si le tampon se vide deux fois en 90 s, on passe a l'adresse plus legere ; apres 5 minutes sans
 * incident on retente la meilleure (delai double a chaque rechute). */
#define _GNU_SOURCE
#include "app.h"
#include "stream.h"
#include "web.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <pthread.h>
#include <time.h>
#include <libavformat/avformat.h>
#include <libavcodec/avcodec.h>
#include "../third_party/dr_libs/dr_mp3.h"          /* mise en oeuvre dans audio.c */

#define NET_MIN    (768 * 1024)           /* tampon compresse : de 768 Ko a 2 Mo selon le reglage (secondes de reserve) */
#define NET_MAX    (2048 * 1024)
#define PREBUF     (64 * 1024)            /* detection du format : au moins ceci (ou le reglage s'il est plus petit) */
#define BPS_FLAC   (110 * 1024)           /* octets par seconde d'un FLAC 16/44,1 */
#define BPS_LOSSY  (16 * 1024)            /* 128 kbit/s : debit suppose quand la station n'en annonce pas */
#define PCM_FRAMES 32768                  /* 0,74 s a 44,1 kHz */
#define PCM_PRIME  (PCM_FRAMES / 2)
#define GIVE_UP_S  180.0

struct stream {
    pthread_mutex_t m;
    pthread_cond_t cv;
    int refs;
    volatile int stop;
    webcancel_t cancel;
    char url[STREAM_QUALS][300];
    char ctype[48];                      /* type annonce par le serveur de la connexion en cours */
    int nurl, quality;
    /* tampon compresse */
    unsigned char *net;
    size_t rd, fill;
    unsigned long long pushed, consumed;
    int conn_end;                        /* la connexion est finie : le decodeur vide le tampon puis repart */
    int net_state;                       /* SS_CONNECT, SS_BUFFER (recoit), SS_RECONNECT, SS_OFFLINE, SS_FAILED */
    /* titres ICY : appliques quand le decodeur atteint leur position */
    struct { unsigned long long at; char t[200], art[160]; } pend[4];
    int npend;
    char title[200], art[160];
    unsigned title_rev;
    /* tampon PCM */
    int *pcm;
    unsigned prd, pfill, rate;
    int primed, fmt, bits;
    /* incidents */
    double last_starve, good_since, upgrade_wait;
    int rebuffer;                        /* panne seche : attendre prebuf avant de reprendre le decodage */
    size_t prebuf, rsz;                  /* reserve avant de decoder ; taille du tampon compresse */
    unsigned bps[STREAM_QUALS];          /* octets par seconde de chaque adresse */
    unsigned long long played;           /* trames remises au moteur audio */
    unsigned long long frames;           /* trames decodees depuis le debut */
    int bad;                             /* connexions de suite sans un seul echantillon decode */
};

static void release(stream_t *s)
{
    pthread_mutex_lock(&s->m);
    int left = --s->refs;
    pthread_mutex_unlock(&s->m);
    if (left) return;
    pthread_mutex_destroy(&s->m);
    pthread_cond_destroy(&s->cv);
    free(s->net);
    free(s->pcm);
    free(s);
}

/* attente bornee sur la condition (verrou tenu) */
static void wait_ms(stream_t *s, int ms)
{
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    t.tv_nsec += (long)ms * 1000000L;
    while (t.tv_nsec >= 1000000000L) { t.tv_nsec -= 1000000000L; t.tv_sec++; }
    pthread_cond_timedwait(&s->cv, &s->m, &t);
}
static void pause_ms(stream_t *s, int ms)
{
    double end = mono() + ms / 1000.0;
    pthread_mutex_lock(&s->m);
    while (!s->stop && mono() < end) wait_ms(s, 200);
    pthread_mutex_unlock(&s->m);
}
static void net_state(stream_t *s, int st)
{
    pthread_mutex_lock(&s->m);
    s->net_state = st;
    pthread_cond_broadcast(&s->cv);
    pthread_mutex_unlock(&s->m);
}

/* ------------------------------------------------------------------ reception */
static int wifi_up(void)
{
    char b[16] = "";
    FILE *f = fopen("/sys/class/net/wlan0/operstate", "r");
    if (!f) return 1;                                  /* pas d'information : on essaie */
    if (!fgets(b, sizeof b, f)) b[0] = 0;
    fclose(f);
    return strncmp(b, "down", 4) != 0;
}

static void push(stream_t *s, const unsigned char *p, size_t n)
{
    pthread_mutex_lock(&s->m);
    while (n && !s->stop) {
        while (s->fill == s->rsz && !s->stop) wait_ms(s, 500);
        if (s->stop) break;
        size_t w = (s->rd + s->fill) % s->rsz, c = s->rsz - s->fill;
        if (c > s->rsz - w) c = s->rsz - w;
        if (c > n) c = n;
        memcpy(s->net + w, p, c);
        s->fill += c; s->pushed += c; p += c; n -= c;
        pthread_cond_broadcast(&s->cv);
    }
    pthread_mutex_unlock(&s->m);
}

/* metadonnees ICY en UTF-8 ou en latin-1 selon la station */
static void to_utf8(const char *in, char *out, size_t n)
{
    const unsigned char *p = (const unsigned char *)in;
    int valid = 1;
    while (*p && valid) {
        int k = *p < 0x80 ? 0 : (*p & 0xe0) == 0xc0 ? 1 : (*p & 0xf0) == 0xe0 ? 2 : (*p & 0xf8) == 0xf0 ? 3 : -1;
        if (k < 0) { valid = 0; break; }
        p++;
        while (k-- > 0) { if ((*p & 0xc0) != 0x80) { valid = 0; break; } p++; }
    }
    if (valid) { snprintf(out, n, "%s", in); return; }
    size_t j = 0;
    for (p = (const unsigned char *)in; *p && j + 3 < n; p++) {
        if (*p < 0x80) out[j++] = (char)*p;
        else { out[j++] = (char)(0xc0 | (*p >> 6)); out[j++] = (char)(0x80 | (*p & 0x3f)); }
    }
    out[j] = 0;
}
static void got_title(stream_t *s, char *meta)
{
    char art[160] = "";
    char *u = strstr(meta, "StreamUrl='"), *ue;      /* cherche avant que le titre ne soit decoupe */
    if (u && (ue = strstr(u + 11, "';")) && ue - (u + 11) < (long)sizeof art && !strncmp(u + 11, "http", 4))
        snprintf(art, sizeof art, "%.*s", (int)(ue - (u + 11)), u + 11);
    char *a = strstr(meta, "StreamTitle='"), *e;
    if (!a || !(e = strstr(a + 13, "';"))) return;
    *e = 0;
    char t[200];
    to_utf8(a + 13, t, sizeof t);
    pthread_mutex_lock(&s->m);
    const char *last = s->npend ? s->pend[s->npend - 1].t : s->title;
    if (strcmp(last, t)) {
        if (s->npend == 4) { memmove(s->pend, s->pend + 1, sizeof s->pend[0] * 3); s->npend = 3; }
        s->pend[s->npend].at = s->pushed;
        snprintf(s->pend[s->npend].t, sizeof s->pend[0].t, "%s", t);
        snprintf(s->pend[s->npend].art, sizeof s->pend[0].art, "%s", art);
        s->npend++;
    }
    pthread_mutex_unlock(&s->m);
}

static void *net_thread(void *arg)
{
    stream_t *s = arg;
    static const int BACKOFF[] = {1, 2, 4, 8, 16};
    int tries = 0, connected_once = 0;
    double last_data = mono();
    unsigned char buf[4096];
    char meta[16 * 255 + 1];
    while (!s->stop) {
        /* le decodeur doit avoir fini la connexion precedente avant qu'on remplisse a nouveau le tampon */
        pthread_mutex_lock(&s->m);
        while (s->conn_end && !s->stop) wait_ms(s, 500);
        int q = s->quality;
        pthread_mutex_unlock(&s->m);
        if (s->stop) break;
        if (mono() - last_data > GIVE_UP_S || s->bad >= 4) break;
        pthread_mutex_lock(&s->m);
        s->cancel.stop = s->stop;                       /* une annulation ne vise que la connexion qui l'a demandee */
        pthread_mutex_unlock(&s->m);
        if (!wifi_up()) { net_state(s, SS_OFFLINE); pause_ms(s, 2000); continue; }
        net_state(s, connected_once ? SS_RECONNECT : SS_CONNECT);
        webresp_t r;
        webcancel_t *c = &s->cancel;
        web_t *w = web_open(s->url[q], 0, 1, &r, c);
        if (!w) {
            pause_ms(s, BACKOFF[tries < 4 ? tries : 4] * 1000);
            tries++;
            continue;
        }
        pthread_mutex_lock(&s->m);
        snprintf(s->ctype, sizeof s->ctype, "%s", r.type);
        pthread_mutex_unlock(&s->m);
        net_state(s, SS_BUFFER);
        int left = r.metaint, mlen = -1, mgot = 0, got = 0;
        for (;;) {
            int n = web_read(w, buf, sizeof buf);
            if (n <= 0 || s->stop) break;
            last_data = mono();
            got += n;
            pthread_mutex_lock(&s->m);
            int changed = s->quality != q;
            pthread_mutex_unlock(&s->m);
            if (changed) break;
            if (r.metaint <= 0) { push(s, buf, n); continue; }
            int i = 0;
            while (i < n) {
                if (left > 0) {
                    int k = n - i < left ? n - i : left;
                    push(s, buf + i, k);
                    i += k; left -= k;
                } else if (mlen < 0) {
                    mlen = buf[i++] * 16; mgot = 0;
                    if (!mlen) { mlen = -1; left = r.metaint; }
                } else {
                    int k = n - i < mlen - mgot ? n - i : mlen - mgot;
                    memcpy(meta + mgot, buf + i, k);
                    i += k; mgot += k;
                    if (mgot == mlen) { meta[mlen] = 0; got_title(s, meta); mlen = -1; left = r.metaint; }
                }
            }
        }
        web_close(w);
        if (s->stop) break;
        connected_once = 1;
        if (got > PREBUF) tries = 0;
        pthread_mutex_lock(&s->m);
        s->conn_end = 1;
        s->net_state = SS_RECONNECT;
        pthread_cond_broadcast(&s->cv);
        int switched = s->quality != q;
        pthread_mutex_unlock(&s->m);
        if (!switched) { pause_ms(s, BACKOFF[tries < 4 ? tries : 4] * 1000); tries++; }
    }
    if (!s->stop) { L("radio : abandon (%s)", s->bad >= 4 ? "flux illisible" : "pas de donnees"); net_state(s, SS_FAILED); }
    release(s);
    return NULL;
}

/* ------------------------------------------------------------------ lecture du tampon compresse */
static void starved(stream_t *s)          /* verrou tenu : plus rien a jouer ni a decoder */
{
    double now = mono();
    int again = s->last_starve && now - s->last_starve < 90.0;
    s->last_starve = now;
    s->good_since = 0;
    s->rebuffer = 1;
    L("radio : tampon vide");
    if (again && s->quality + 1 < s->nurl) {
        s->quality++;
        s->last_starve = 0;
        s->upgrade_wait *= 2;
        L("radio : reseau trop faible, flux plus leger (niveau %d)", s->quality);
        web_abort(&s->cancel);
    }
}
/* au plus n octets d'une meme connexion ; 0 : fin de cette connexion (ou arret) */
static size_t net_read(stream_t *s, unsigned char *out, size_t n)
{
    pthread_mutex_lock(&s->m);
    while ((!s->fill || (s->rebuffer && s->fill < s->prebuf)) && !s->conn_end && !s->stop) wait_ms(s, 500);
    s->rebuffer = 0;
    size_t c = s->fill;
    if (s->stop) c = 0;
    if (c > n) c = n;
    if (c > s->rsz - s->rd) c = s->rsz - s->rd;
    memcpy(out, s->net + s->rd, c);
    s->rd = (s->rd + c) % s->rsz;
    s->fill -= c;
    s->consumed += c;
    while (s->npend && s->pend[0].at <= s->consumed) {
        snprintf(s->title, sizeof s->title, "%s", s->pend[0].t);
        snprintf(s->art, sizeof s->art, "%s", s->pend[0].art);
        s->title_rev++;
        memmove(s->pend, s->pend + 1, sizeof s->pend[0] * 3);
        s->npend--;
    }
    pthread_cond_broadcast(&s->cv);
    pthread_mutex_unlock(&s->m);
    return c;
}

/* ------------------------------------------------------------------ tampon PCM */
static void pcm_push(stream_t *s, const int *p, unsigned n, unsigned rate, int fmt, int bits)
{
    pthread_mutex_lock(&s->m);
    if (rate != s->rate) {                              /* changement de cadence : le tampon doit d'abord se vider */
        while (s->pfill && !s->stop) { s->primed = 1; wait_ms(s, 100); }
        s->rate = rate;
        s->primed = 0;
    }
    s->fmt = fmt; s->bits = bits;
    s->frames += n;
    while (n && !s->stop) {
        while (s->pfill == PCM_FRAMES && !s->stop) wait_ms(s, 100);
        if (s->stop) break;
        unsigned w = (s->prd + s->pfill) % PCM_FRAMES, c = PCM_FRAMES - s->pfill;
        if (c > PCM_FRAMES - w) c = PCM_FRAMES - w;
        if (c > n) c = n;
        memcpy(s->pcm + 2 * w, p, (size_t)c * 2 * sizeof(int));
        s->pfill += c; p += 2 * c; n -= c;
        if (s->pfill >= PCM_PRIME) s->primed = 1;
    }
    pthread_mutex_unlock(&s->m);
}
unsigned stream_read(stream_t *s, int *out, unsigned n)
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
    web_live(2000);
    if (!s->pfill) {
        /* les 3 premieres secondes ne comptent pas : la sortie remplit son propre tampon d'un coup */
        if (s->primed && s->played > 3ULL * s->rate && !s->fill && !s->conn_end && !s->rebuffer) starved(s);
        s->primed = 0;
    }
    pthread_cond_broadcast(&s->cv);
    pthread_mutex_unlock(&s->m);
    return got;
}
unsigned stream_rate(stream_t *s)
{
    pthread_mutex_lock(&s->m);
    unsigned r = s->primed ? s->rate : 0;
    pthread_mutex_unlock(&s->m);
    return r;
}

/* ------------------------------------------------------------------ decodage */
typedef struct { stream_t *s; unsigned char head[4]; int nhead, pos; } src_t;

static size_t src_read(src_t *x, unsigned char *out, size_t n)
{
    if (x->pos < x->nhead) {
        size_t c = (size_t)(x->nhead - x->pos);
        if (c > n) c = n;
        memcpy(out, x->head + x->pos, c);
        x->pos += (int)c;
        return c;
    }
    return net_read(x->s, out, n);
}
static int ff_read(void *u, uint8_t *buf, int n)
{
    size_t c = src_read(u, buf, (size_t)n);
    return c ? (int)c : AVERROR_EOF;
}
static size_t mp3_read(void *u, void *out, size_t n)
{
    size_t got = 0;
    while (got < n) {
        size_t c = src_read(u, (unsigned char *)out + got, n - got);
        if (!c) break;
        got += c;
    }
    return got;
}
static int clip24(float v)
{
    v *= 8388608.f;
    return v > 8388607.f ? 8388607 : v < -8388608.f ? -8388608 : (int)v;
}
static void decode_ff(src_t *x, const char *name, int *out, unsigned cap)
{
    stream_t *s = x->s;
    AVFormatContext *fc = avformat_alloc_context();
    unsigned char *iobuf = av_malloc(4096);
    AVIOContext *io = iobuf ? avio_alloc_context(iobuf, 4096, 0, x, ff_read, NULL, NULL) : NULL;
    AVCodecContext *cc = NULL;
    AVPacket *pk = av_packet_alloc();
    AVFrame *fr = av_frame_alloc();
    if (!fc || !io || !pk || !fr) goto out;
    fc->pb = io;
    fc->probesize = 32768;
    if (avformat_open_input(&fc, NULL, av_find_input_format(name), NULL) < 0 || !fc->nb_streams) goto out;
    const AVCodec *codec = avcodec_find_decoder(fc->streams[0]->codecpar->codec_id);
    cc = codec ? avcodec_alloc_context3(codec) : NULL;
    if (!cc || avcodec_parameters_to_context(cc, fc->streams[0]->codecpar) < 0 || avcodec_open2(cc, codec, NULL) < 0) goto out;
    int fmt = codec->id == AV_CODEC_ID_FLAC ? FMT_FLAC : codec->id == AV_CODEC_ID_AAC ? FMT_AAC :
              codec->id == AV_CODEC_ID_VORBIS ? FMT_VORBIS : codec->id == AV_CODEC_ID_OPUS ? FMT_OPUS : FMT_NONE;
    while (!s->stop && av_read_frame(fc, pk) >= 0) {
        if (pk->stream_index == 0) avcodec_send_packet(cc, pk);
        av_packet_unref(pk);
        while (!s->stop && avcodec_receive_frame(cc, fr) == 0) {
            unsigned n = fr->nb_samples, ch = fr->ch_layout.nb_channels, r = ch > 1;
            if (n > cap) n = cap;
            if (!ch || fr->sample_rate < 8000 || fr->sample_rate > 192000) { av_frame_unref(fr); continue; }
            for (unsigned i = 0; i < n; i++) {
                int a = 0, b = 0;
                switch (fr->format) {
                case AV_SAMPLE_FMT_S16: a = ((const int16_t *)fr->data[0])[i * ch] * 256; b = ((const int16_t *)fr->data[0])[i * ch + r] * 256; break;
                case AV_SAMPLE_FMT_S16P: a = ((const int16_t *)fr->data[0])[i] * 256; b = ((const int16_t *)fr->data[r])[i] * 256; break;
                case AV_SAMPLE_FMT_S32: a = ((const int32_t *)fr->data[0])[i * ch] >> 8; b = ((const int32_t *)fr->data[0])[i * ch + r] >> 8; break;
                case AV_SAMPLE_FMT_S32P: a = ((const int32_t *)fr->data[0])[i] >> 8; b = ((const int32_t *)fr->data[r])[i] >> 8; break;
                case AV_SAMPLE_FMT_FLTP: a = clip24(((const float *)fr->data[0])[i]); b = clip24(((const float *)fr->data[r])[i]); break;
                default: break;
                }
                out[2 * i] = a; out[2 * i + 1] = b;
            }
            int bits = fmt == FMT_FLAC ? (cc->bits_per_raw_sample ? cc->bits_per_raw_sample : 16) : 0;
            pcm_push(s, out, n, (unsigned)fr->sample_rate, fmt, bits);
            av_frame_unref(fr);
        }
    }
out:
    av_frame_free(&fr);
    av_packet_free(&pk);
    avcodec_free_context(&cc);
    avformat_close_input(&fc);
    if (io) { av_freep(&io->buffer); avio_context_free(&io); }
    else av_free(iobuf);
}
static void decode_mp3(src_t *x, int *out)
{
    stream_t *s = x->s;
    drmp3 *m = malloc(sizeof *m);
    static __thread drmp3_int16 in[2048 * 2];
    if (!m || !drmp3_init(m, mp3_read, NULL, NULL, NULL, x, NULL)) { free(m); return; }
    unsigned ch = m->channels;
    while (!s->stop) {
        drmp3_uint64 n = drmp3_read_pcm_frames_s16(m, 2048, in);
        if (!n) break;
        for (unsigned i = 0; i < n; i++) {
            out[2 * i] = in[i * ch] * 256;
            out[2 * i + 1] = in[i * ch + (ch > 1)] * 256;
        }
        pcm_push(s, out, (unsigned)n, m->sampleRate, FMT_MP3, 0);
    }
    drmp3_uninit(m);
    free(m);
}

/* reserve avant de decoder : le reglage en secondes, au debit de l'adresse en service (verrou tenu) */
static size_t prebuf_for(const stream_t *s)
{
    size_t b = (size_t)net_buffer_get() * s->bps[s->quality < s->nurl ? s->quality : 0];
    if (b < 32 * 1024) b = 32 * 1024;
    return b > s->rsz * 3 / 4 ? s->rsz * 3 / 4 : b;
}
#define DEC_CAP 16384
/* un flux AAC pris en cours de route ne commence pas toujours sur une trame : le type annonce tranche */
static int says_aac(stream_t *s)
{
    pthread_mutex_lock(&s->m);
    int r = strcasestr(s->ctype, "aac") != NULL;
    pthread_mutex_unlock(&s->m);
    return r;
}
static void *dec_thread(void *arg)
{
    stream_t *s = arg;
    int *out = malloc(sizeof(int) * 2 * DEC_CAP);
    while (out && !s->stop) {
        pthread_mutex_lock(&s->m);
        s->prebuf = prebuf_for(s);                      /* reglage en secondes, converti avec le debit de l'adresse en service */
        while (s->fill < (s->prebuf < PREBUF ? s->prebuf : PREBUF) && !s->conn_end && !s->stop) wait_ms(s, 500);
        while (s->fill < s->prebuf && !s->conn_end && !s->stop) wait_ms(s, 500);
        pthread_mutex_unlock(&s->m);
        src_t x = {s, {0}, 0, 0};
        while (!s->stop && x.nhead < 4) {
            size_t c = net_read(s, x.head + x.nhead, (size_t)(4 - x.nhead));
            if (!c) break;
            x.nhead += (int)c;
        }
        if (s->stop) break;
        unsigned long long before = s->frames;
        if (x.nhead == 4) {
            if (!memcmp(x.head, "OggS", 4)) decode_ff(&x, "ogg", out, DEC_CAP);
            else if (!memcmp(x.head, "fLaC", 4)) decode_ff(&x, "flac", out, DEC_CAP);
            else if ((x.head[0] == 0xff && (x.head[1] & 0xf6) == 0xf0) || says_aac(s)) decode_ff(&x, "aac", out, DEC_CAP);
            else decode_mp3(&x, out);
        }
        /* decodeur termine : fin de connexion, ou flux illisible (on jette alors la connexion) */
        pthread_mutex_lock(&s->m);
        if (!s->conn_end && !s->stop) {
            pthread_mutex_unlock(&s->m);
            web_abort(&s->cancel);
            pthread_mutex_lock(&s->m);
            while (!s->conn_end && !s->stop) { s->rd = (s->rd + s->fill) % s->rsz; s->consumed += s->fill; s->fill = 0; pthread_cond_broadcast(&s->cv); wait_ms(s, 200); }
        }
        if (s->frames != before) s->bad = 0;
        else if (x.nhead == 4) s->bad++;
        s->rd = s->fill = 0;
        s->consumed = s->pushed;
        s->npend = 0;
        s->conn_end = 0;
        pthread_cond_broadcast(&s->cv);
        pthread_mutex_unlock(&s->m);
    }
    free(out);
    release(s);
    return NULL;
}

/* ------------------------------------------------------------------ interface */
void stream_info(stream_t *s, sinfo_t *o)
{
    pthread_mutex_lock(&s->m);
    o->state = s->primed ? SS_PLAY : s->net_state;
    o->quality = s->quality;
    o->fmt = s->fmt; o->bits = s->bits;
    o->title_rev = s->title_rev;
    snprintf(o->title, sizeof o->title, "%s", s->title);
    snprintf(o->art, sizeof o->art, "%s", s->art);
    /* retour a la meilleure qualite apres une longue periode sans incident */
    if (o->state == SS_PLAY && s->quality > 0) {
        if (!s->good_since) s->good_since = mono();
        else if (mono() - s->good_since > s->upgrade_wait) {
            s->quality--;
            s->good_since = 0;
            L("radio : retour au flux de niveau %d", s->quality);
            web_abort(&s->cancel);
        }
    }
    pthread_mutex_unlock(&s->m);
}

stream_t *stream_start(const char *const *urls, int n, const unsigned *bps)
{
    stream_t *s = calloc(1, sizeof *s);
    if (!s || n < 1) { free(s); return NULL; }
    unsigned top = BPS_LOSSY;
    for (int i = 0; i < n && i < STREAM_QUALS; i++) {
        s->bps[i] = bps && bps[i] ? bps[i] : BPS_LOSSY;
        if (s->bps[i] > top) top = s->bps[i];
    }
    size_t want = (size_t)net_buffer_get() * top * 3 / 2;                 /* une marge de moitie au-dessus de la reserve */
    s->rsz = want < NET_MIN ? NET_MIN : want > NET_MAX ? NET_MAX : want;
    s->net = malloc(s->rsz);
    s->pcm = malloc(sizeof(int) * 2 * PCM_FRAMES);
    if (!s->net || !s->pcm) { free(s->net); free(s->pcm); free(s); return NULL; }
    for (int i = 0; i < n && i < STREAM_QUALS; i++) if (urls[i]) snprintf(s->url[s->nurl++], sizeof s->url[0], "%s", urls[i]);
    pthread_condattr_t ca;
    pthread_condattr_init(&ca);
    pthread_condattr_setclock(&ca, CLOCK_MONOTONIC);
    pthread_cond_init(&s->cv, &ca);
    pthread_condattr_destroy(&ca);
    pthread_mutex_init(&s->m, NULL);
    web_cancel_init(&s->cancel);
    s->net_state = SS_CONNECT;
    s->upgrade_wait = 300.0;
    s->prebuf = prebuf_for(s);
    s->refs = 3;
    /* fils detaches, a la priorite normale meme si l'appelant est le fil audio en temps reel */
    pthread_attr_t at;
    pthread_attr_init(&at);
    pthread_attr_setdetachstate(&at, PTHREAD_CREATE_DETACHED);
    pthread_attr_setstacksize(&at, 256 * 1024);
    pthread_attr_setinheritsched(&at, PTHREAD_EXPLICIT_SCHED);
    pthread_attr_setschedpolicy(&at, SCHED_OTHER);
    struct sched_param sp = {.sched_priority = 0};
    pthread_attr_setschedparam(&at, &sp);
    pthread_t t;
    if (pthread_create(&t, &at, net_thread, s)) { s->refs--; s->stop = 1; }
    if (pthread_create(&t, &at, dec_thread, s)) { s->refs--; s->stop = 1; }
    pthread_attr_destroy(&at);
    return s;
}

void stream_stop(stream_t *s)
{
    if (!s) return;
    pthread_mutex_lock(&s->m);
    s->stop = 1;
    pthread_cond_broadcast(&s->cv);
    pthread_mutex_unlock(&s->m);
    web_abort(&s->cancel);
    release(s);
}
