/* ffdec.c : formats « longue traine » via FFmpeg minimal (m4a ALAC/AAC, ogg Vorbis/Opus, wma, ape, aiff, dsf/dff, aac ADTS).
 * FLAC / MP3 / WAV restent sur dr_libs (chemin chaud). Sortie : S24_LE stereo dans un conteneur 32 bits, comme audio.c. */
#define _GNU_SOURCE
#include "app.h"
#include "ffdec.h"
#include "dsp.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <math.h>
#include <libavformat/avformat.h>
#include <libavcodec/avcodec.h>
#include <libavutil/avutil.h>
#include <libavutil/dict.h>
#include <libavutil/opt.h>

typedef struct { void *u; int (*rd)(void *, uint8_t *, int); int64_t (*sk)(void *, int64_t, int); } io_t;
struct ffd {
    AVFormatContext *fc;
    io_t *io;                    /* acces par fonctions : a liberer avec le contexte d'E/S */
    AVCodecContext *cc;
    AVPacket *pk;
    AVFrame *fr;
    int si;                      /* indice du flux audio */
    int *buf;                    /* trames restantes du dernier AVFrame (stereo S24) */
    unsigned bn, bpos, bcap;
    int eof, skip_to;            /* skip_to : trames a jeter apres un seek (precision) */
    uint64_t skip;
    /* DSD sans conversion : octets lus tels quels (raw), canaux planaires ou alternes, poids faible d'abord ou non */
    int raw, planar, lsb;
    int64_t pos0;                /* debut des donnees et taille d'un paquet : un seek est un calcul, sans relire le fichier */
    int blk;
    uint8_t carry[2][4];
    int ncarry;
};

void rg_from_tag(rg_t *rg, const char *k, const char *v);

static int fmt_of_codec(enum AVCodecID id)
{
    switch (id) {
    case AV_CODEC_ID_ALAC: return FMT_ALAC;
    case AV_CODEC_ID_AAC: case AV_CODEC_ID_AAC_LATM: return FMT_AAC;
    case AV_CODEC_ID_VORBIS: return FMT_VORBIS;
    case AV_CODEC_ID_OPUS: return FMT_OPUS;
    case AV_CODEC_ID_WMAV1: case AV_CODEC_ID_WMAV2: case AV_CODEC_ID_WMAPRO: return FMT_WMA;
    case AV_CODEC_ID_APE: return FMT_APE;
    case AV_CODEC_ID_DSD_LSBF: case AV_CODEC_ID_DSD_MSBF: case AV_CODEC_ID_DSD_LSBF_PLANAR: case AV_CODEC_ID_DSD_MSBF_PLANAR: return FMT_DSD;
    default:
        if (id >= AV_CODEC_ID_FIRST_AUDIO && id < AV_CODEC_ID_ADPCM_IMA_QT) return FMT_AIFF;   /* PCM (aiff, ...) */
        return FMT_NONE;
    }
}

static AVFormatContext *open_fc(const char *path, int info)
{
    AVFormatContext *fc = NULL;
    if (avformat_open_input(&fc, path, NULL, NULL) < 0) return NULL;
    fc->probesize = 262144;
    fc->max_analyze_duration = 500000;
    if (info && avformat_find_stream_info(fc, NULL) < 0) { avformat_close_input(&fc); return NULL; }
    return fc;
}
/* acces par fonctions (fichier distant) : lecture et positionnement fournis par l'appelant */
static int io_read(void *o, uint8_t *b, int n)
{
    io_t *io = o;
    int r = io->rd(io->u, b, n);
    return r > 0 ? r : r == 0 ? AVERROR_EOF : AVERROR(EIO);
}
static int64_t io_seek(void *o, int64_t off, int whence)
{
    io_t *io = o;
    if (whence == AVSEEK_SIZE) return io->sk(io->u, 0, 0x10000);
    return io->sk(io->u, off, whence & ~AVSEEK_FORCE);
}
static AVFormatContext *open_io(io_t *io)
{
    AVFormatContext *fc = avformat_alloc_context();
    unsigned char *b = av_malloc(32768);
    if (!fc || !b) { av_free(b); avformat_free_context(fc); return NULL; }
    fc->pb = avio_alloc_context(b, 32768, 0, io, io_read, NULL, io_seek);
    if (!fc->pb) { av_free(b); avformat_free_context(fc); return NULL; }
    fc->flags |= AVFMT_FLAG_CUSTOM_IO;
    AVIOContext *pb = fc->pb;
    if (avformat_open_input(&fc, "", NULL, NULL) < 0) { av_freep(&pb->buffer); avio_context_free(&pb); return NULL; }     /* fc est libere ; le contexte d'E/S reste a nous */
    fc->probesize = 262144;
    fc->max_analyze_duration = 500000;
    if (avformat_find_stream_info(fc, NULL) < 0) {
        av_freep(&pb->buffer); avio_context_free(&pb); fc->pb = NULL;
        avformat_close_input(&fc);
        return NULL;
    }
    return fc;
}
static void collect_rg(AVFormatContext *fc, int si, rg_t *rg)
{
    memset(rg, 0, sizeof *rg);
    const AVDictionary *dd[2] = {fc->metadata, si >= 0 ? fc->streams[si]->metadata : NULL};
    for (int i = 0; i < 2; i++) {
        const AVDictionaryEntry *e = NULL;
        while (dd[i] && (e = av_dict_iterate(dd[i], e))) rg_from_tag(rg, e->key, e->value);
    }
}
static const char *tag(AVFormatContext *fc, int si, const char *k1, const char *k2)
{
    const AVDictionary *dd[2] = {fc->metadata, si >= 0 ? fc->streams[si]->metadata : NULL};
    for (int i = 0; i < 2; i++) {
        AVDictionaryEntry *e = av_dict_get(dd[i], k1, NULL, AV_DICT_IGNORE_SUFFIX);
        if (!e && k2) e = av_dict_get(dd[i], k2, NULL, AV_DICT_IGNORE_SUFFIX);
        if (e && e->value[0]) return e->value;
    }
    return NULL;
}
static void cpy(char *d, size_t n, const char *s) { if (s) snprintf(d, n, "%s", s); else d[0] = 0; }

int ffd_probe(const char *path, ffinfo_t *o)
{
    memset(o, 0, sizeof *o);
    AVFormatContext *fc = open_fc(path, 1);
    if (!fc) return -1;
    int si = av_find_best_stream(fc, AVMEDIA_TYPE_AUDIO, -1, -1, NULL, 0);
    if (si < 0) { avformat_close_input(&fc); return -1; }
    AVCodecParameters *cp = fc->streams[si]->codecpar;
    o->fmt = fmt_of_codec(cp->codec_id);
    o->rate = cp->sample_rate;
    o->ch = cp->ch_layout.nb_channels;
    o->bits = cp->bits_per_raw_sample ? cp->bits_per_raw_sample : cp->bits_per_coded_sample;
    o->kbps = (int)((cp->bit_rate ? cp->bit_rate : fc->bit_rate) / 1000);
    if (fc->duration > 0) o->dur_ms = (uint32_t)(fc->duration / 1000);
    else if (fc->streams[si]->duration > 0) o->dur_ms = (uint32_t)(fc->streams[si]->duration * 1000 * av_q2d(fc->streams[si]->time_base));
    if (o->fmt == FMT_DSD) { o->bits = 1; o->rate = cp->sample_rate * 8; }
    cpy(o->title, sizeof o->title, tag(fc, si, "title", NULL));
    cpy(o->artist, sizeof o->artist, tag(fc, si, "artist", NULL));
    cpy(o->album, sizeof o->album, tag(fc, si, "album", NULL));
    cpy(o->aartist, sizeof o->aartist, tag(fc, si, "album_artist", "albumartist"));
    cpy(o->genre, sizeof o->genre, tag(fc, si, "genre", NULL));
    const char *t = tag(fc, si, "track", NULL);
    if (t) o->trackno = atoi(t);
    t = tag(fc, si, "disc", NULL);
    if (t) o->disc = atoi(t);
    t = tag(fc, si, "date", "year");
    if (t) o->year = atoi(t);
    avformat_close_input(&fc);
    return 0;
}

/* pochette integree (flux « attached pic » : m4a covr, ...) : octets malloc, NULL sinon */
uint8_t *ffd_cover(const char *path, size_t *len)
{
    AVFormatContext *fc = open_fc(path, 0);
    if (!fc) return NULL;
    uint8_t *r = NULL;
    for (unsigned i = 0; i < fc->nb_streams && !r; i++) {
        AVStream *s = fc->streams[i];
        if ((s->disposition & AV_DISPOSITION_ATTACHED_PIC) && s->attached_pic.size > 16 && s->attached_pic.size < (8 << 20)) {
            r = malloc(s->attached_pic.size);
            if (r) { memcpy(r, s->attached_pic.data, s->attached_pic.size); *len = s->attached_pic.size; }
        }
    }
    avformat_close_input(&fc);
    return r;
}

void ffd_close(ffd_t *d)
{
    if (!d) return;
    av_frame_free(&d->fr);
    av_packet_free(&d->pk);
    avcodec_free_context(&d->cc);
    if (d->io && d->fc && d->fc->pb) { av_freep(&d->fc->pb->buffer); avio_context_free(&d->fc->pb); }
    avformat_close_input(&d->fc);
    free(d->io);
    free(d->buf);
    free(d);
}

static ffd_t *open_with(const char *path, io_t *io, ffinfo_t *o, rg_t *rg)
{
    ffd_t *d = calloc(1, sizeof *d);
    if (!d) { free(io); return NULL; }
    d->io = io;
    d->fc = io ? open_io(io) : open_fc(path, 1);
    if (!d->fc) { free(d->io); free(d); return NULL; }
    d->si = av_find_best_stream(d->fc, AVMEDIA_TYPE_AUDIO, -1, -1, NULL, 0);
    if (d->si < 0) { ffd_close(d); return NULL; }
    AVStream *st = d->fc->streams[d->si];
    const AVCodec *c = avcodec_find_decoder(st->codecpar->codec_id);
    d->cc = c ? avcodec_alloc_context3(c) : NULL;
    if (!d->cc || avcodec_parameters_to_context(d->cc, st->codecpar) < 0 || avcodec_open2(d->cc, c, NULL) < 0) { ffd_close(d); return NULL; }
    d->pk = av_packet_alloc();
    d->fr = av_frame_alloc();
    if (!d->pk || !d->fr) { ffd_close(d); return NULL; }
    for (unsigned i = 0; i < d->fc->nb_streams; i++) if ((int)i != d->si) d->fc->streams[i]->discard = AVDISCARD_ALL;
    memset(o, 0, sizeof *o);
    o->fmt = fmt_of_codec(st->codecpar->codec_id);
    o->rate = d->cc->sample_rate;
    o->ch = d->cc->ch_layout.nb_channels;
    o->bits = st->codecpar->bits_per_raw_sample ? st->codecpar->bits_per_raw_sample : st->codecpar->bits_per_coded_sample;
    if (o->fmt == FMT_DSD) o->bits = 24;               /* converti en PCM par le decodeur */
    if (d->fc->duration > 0) o->dur_ms = (uint32_t)(d->fc->duration / 1000);
    else if (st->duration > 0) o->dur_ms = (uint32_t)(st->duration * 1000 * av_q2d(st->time_base));
    collect_rg(d->fc, d->si, rg);
    return d;
}
ffd_t *ffd_open(const char *path, ffinfo_t *o, rg_t *rg) { return open_with(path, NULL, o, rg); }
ffd_t *ffd_open_io(void *u, int (*rd)(void *, uint8_t *, int), int64_t (*sk)(void *, int64_t, int), ffinfo_t *o, rg_t *rg)
{
    io_t *io = malloc(sizeof *io);
    if (!io) return NULL;
    *io = (io_t){u, rd, sk};
    return open_with(NULL, io, o, rg);
}

static inline int to24(double v)            /* v dans [-1, 1[ */
{
    long a = lrint(v * 8388608.0);
    return a > 8388607 ? 8388607 : a < -8388608 ? -8388608 : (int)a;
}
/* convertit l'AVFrame en S24 stereo dans d->buf */
static int convert(ffd_t *d, const AVFrame *f)
{
    unsigned n = f->nb_samples, ch = f->ch_layout.nb_channels;
    if (n > d->bcap) {
        int *nb = realloc(d->buf, (size_t)n * 2 * sizeof(int));
        if (!nb) return -1;
        d->buf = nb; d->bcap = n;
    }
    int r = ch > 1 ? 1 : 0;
    for (unsigned i = 0; i < n; i++) {
        int l = 0, rr = 0;
        switch (f->format) {
        case AV_SAMPLE_FMT_S16: l = ((const int16_t *)f->data[0])[i * ch] * 256; rr = ((const int16_t *)f->data[0])[i * ch + r] * 256; break;
        case AV_SAMPLE_FMT_S16P: l = ((const int16_t *)f->data[0])[i] * 256; rr = ((const int16_t *)f->data[r])[i] * 256; break;
        case AV_SAMPLE_FMT_S32: l = ((const int32_t *)f->data[0])[i * ch] >> 8; rr = ((const int32_t *)f->data[0])[i * ch + r] >> 8; break;
        case AV_SAMPLE_FMT_S32P: l = ((const int32_t *)f->data[0])[i] >> 8; rr = ((const int32_t *)f->data[r])[i] >> 8; break;
        case AV_SAMPLE_FMT_FLT: l = to24(((const float *)f->data[0])[i * ch]); rr = to24(((const float *)f->data[0])[i * ch + r]); break;
        case AV_SAMPLE_FMT_FLTP: l = to24(((const float *)f->data[0])[i]); rr = to24(((const float *)f->data[r])[i]); break;
        case AV_SAMPLE_FMT_DBL: l = to24(((const double *)f->data[0])[i * ch]); rr = to24(((const double *)f->data[0])[i * ch + r]); break;
        case AV_SAMPLE_FMT_DBLP: l = to24(((const double *)f->data[0])[i]); rr = to24(((const double *)f->data[r])[i]); break;
        case AV_SAMPLE_FMT_U8: l = (((const uint8_t *)f->data[0])[i * ch] - 128) * 65536; rr = (((const uint8_t *)f->data[0])[i * ch + r] - 128) * 65536; break;
        case AV_SAMPLE_FMT_U8P: l = (((const uint8_t *)f->data[0])[i] - 128) * 65536; rr = (((const uint8_t *)f->data[r])[i] - 128) * 65536; break;
        default: return -1;
        }
        d->buf[2 * i] = l; d->buf[2 * i + 1] = rr;
    }
    d->bn = n; d->bpos = 0;
    return 0;
}
/* decode le prochain AVFrame ; 0 ok, 1 fin, -1 erreur */
static int next_frame(ffd_t *d)
{
    for (;;) {
        int r = avcodec_receive_frame(d->cc, d->fr);
        if (r == 0) { int c = convert(d, d->fr); av_frame_unref(d->fr); return c; }
        if (r == AVERROR_EOF) return 1;
        if (r != AVERROR(EAGAIN)) return -1;
        if (d->eof) return 1;
        r = av_read_frame(d->fc, d->pk);
        if (r < 0) { d->eof = 1; avcodec_send_packet(d->cc, NULL); continue; }
        if (d->pk->stream_index == d->si) avcodec_send_packet(d->cc, d->pk);
        av_packet_unref(d->pk);
    }
}
static int next_raw(ffd_t *d);
unsigned ffd_read(ffd_t *d, int *out, unsigned n)
{
    unsigned got = 0;
    while (got < n) {
        if (d->bpos >= d->bn) {
            int r = d->raw ? next_raw(d) : next_frame(d);
            if (r) break;
            if (d->skip) {                              /* precision du seek : on jette jusqu'a la trame demandee */
                unsigned s = d->skip < d->bn ? (unsigned)d->skip : d->bn;
                d->bpos = s; d->skip -= s;
                continue;
            }
        }
        unsigned c = d->bn - d->bpos;
        if (c > n - got) c = n - got;
        memcpy(out + 2 * got, d->buf + 2 * d->bpos, (size_t)c * 2 * sizeof(int));
        d->bpos += c; got += c;
    }
    return got;
}
/* ---- DSD sans conversion ----
 * Une « trame » du moteur = 8 octets = 32 bits DSD par canal. Le lien du R3 attend les canaux alternes un bit sur deux
 * (gauche en premier), par mots de 16 bits petit-boutistes. */
static uint16_t spread[256];
static uint8_t rev[256];
static void dsd_tables(void)
{
    for (int b = 0; b < 256; b++) {
        unsigned s = 0, r = 0;
        for (int j = 0; j < 8; j++) { s |= (unsigned)(b >> j & 1) << (2 * j); r |= (unsigned)(b >> j & 1) << (7 - j); }
        spread[b] = (uint16_t)s; rev[b] = (uint8_t)r;
    }
}
unsigned ffd_raw(ffd_t *d)
{
    enum AVCodecID id = d->cc->codec_id;
    if (id != AV_CODEC_ID_DSD_LSBF && id != AV_CODEC_ID_DSD_MSBF && id != AV_CODEC_ID_DSD_LSBF_PLANAR && id != AV_CODEC_ID_DSD_MSBF_PLANAR) return 0;
    dsd_tables();
    if (av_read_frame(d->fc, d->pk) < 0) return 0;
    d->pos0 = d->pk->pos; d->blk = d->pk->size;
    av_packet_unref(d->pk);
    if (d->pos0 < 0 || d->blk <= 0 || avio_seek(d->fc->pb, d->pos0, SEEK_SET) < 0) return 0;
    avformat_flush(d->fc);
    d->raw = 1;
    d->planar = id == AV_CODEC_ID_DSD_LSBF_PLANAR || id == AV_CODEC_ID_DSD_MSBF_PLANAR;
    d->lsb = id == AV_CODEC_ID_DSD_LSBF || id == AV_CODEC_ID_DSD_LSBF_PLANAR;
    return (unsigned)d->cc->sample_rate * 8;          /* FFmpeg compte en octets par seconde et par canal */
}
/* 4 octets par canal -> 2 mots du moteur */
static void dsd_pack(int *out, const uint8_t *l, const uint8_t *r)
{
    for (int k = 0; k < 2; k++) {
        uint32_t w0 = (uint32_t)spread[l[2 * k]] << 1 | spread[r[2 * k]], w1 = (uint32_t)spread[l[2 * k + 1]] << 1 | spread[r[2 * k + 1]];
        out[k] = (int)(w0 | w1 << 16);
    }
}
/* paquet suivant -> d->buf ; 0 ok, 1 fin, -1 erreur */
static int next_raw(ffd_t *d)
{
    for (;;) {
        if (d->eof || av_read_frame(d->fc, d->pk) < 0) { d->eof = 1; return 1; }
        if (d->pk->stream_index != d->si) { av_packet_unref(d->pk); continue; }
        unsigned ch = d->cc->ch_layout.nb_channels, n = d->pk->size / ch;      /* octets par canal */
        unsigned need = (n + d->ncarry) / 4;
        if (need > d->bcap) {
            int *nb = realloc(d->buf, (size_t)need * 2 * sizeof(int));
            if (!nb) { av_packet_unref(d->pk); return -1; }
            d->buf = nb; d->bcap = need;
        }
        const uint8_t *p = d->pk->data;
        unsigned rc = ch > 1 ? 1 : 0, o = 0;
        for (unsigned i = 0; i < n; i++) {
            uint8_t l = d->planar ? p[i] : p[i * ch], r = d->planar ? p[rc * n + i] : p[i * ch + rc];
            d->carry[0][d->ncarry] = d->lsb ? rev[l] : l;
            d->carry[1][d->ncarry] = d->lsb ? rev[r] : r;
            if (++d->ncarry == 4) { dsd_pack(d->buf + 2 * o, d->carry[0], d->carry[1]); o++; d->ncarry = 0; }
        }
        av_packet_unref(d->pk);
        d->bn = o; d->bpos = 0;
        return 0;
    }
}

void ffd_seek(ffd_t *d, uint64_t frame)
{
    if (d->raw) {                                /* 4 octets par canal et par trame */
        uint64_t want = frame * 4, ch = d->cc->ch_layout.nb_channels, off = want * ch, skip = 0;
        if (d->planar) {
            uint64_t per = d->blk / ch, k = want / per;
            off = k * d->blk; skip = (want - k * per) / 4;
        }
        d->bn = d->bpos = 0; d->ncarry = 0; d->skip = skip;
        d->eof = avio_seek(d->fc->pb, d->pos0 + (int64_t)off, SEEK_SET) < 0;
        avformat_flush(d->fc);
        /* premier bloc lu tout de suite : la carte peut tarder apres un saut, et la sortie DSD512 n'a que 23 ms d'avance */
        if (!d->eof && !next_raw(d)) {
            unsigned s = skip < d->bn ? (unsigned)skip : d->bn;
            d->bpos = s; d->skip -= s;
        }
        return;
    }
    AVStream *st = d->fc->streams[d->si];
    int64_t ts = av_rescale_q((int64_t)frame, (AVRational){1, d->cc->sample_rate}, st->time_base);
    if (av_seek_frame(d->fc, d->si, ts, AVSEEK_FLAG_BACKWARD) < 0) av_seek_frame(d->fc, d->si, 0, AVSEEK_FLAG_BACKWARD);
    avcodec_flush_buffers(d->cc);
    d->eof = 0; d->bn = d->bpos = 0; d->skip = 0;
    /* position reelle du premier paquet decode : on jette l'ecart */
    while (av_read_frame(d->fc, d->pk) >= 0) {
        if (d->pk->stream_index != d->si) { av_packet_unref(d->pk); continue; }
        int64_t pts = d->pk->pts != AV_NOPTS_VALUE ? d->pk->pts : d->pk->dts;
        if (pts != AV_NOPTS_VALUE) {
            int64_t fr0 = av_rescale_q(pts, st->time_base, (AVRational){1, d->cc->sample_rate});
            if ((int64_t)frame > fr0) d->skip = (uint64_t)((int64_t)frame - fr0);
        }
        avcodec_send_packet(d->cc, d->pk);
        av_packet_unref(d->pk);
        break;
    }
    /* ecart decode ici, hors temps reel : dans ffd_read il figeait l'interface (un seul coeur ; une trame APE dure plusieurs secondes) */
    while (d->skip && !next_frame(d)) {
        unsigned s = d->skip < d->bn ? (unsigned)d->skip : d->bn;
        d->bpos = s; d->skip -= s;
    }
}

/* premiere valeur non vide de la cle k (prefixe, ex. lyrics-eng) : conteneur d'abord, puis chaque flux */
static const char *lyr_find(AVFormatContext *fc, const char *k)
{
    for (unsigned i = 0; i <= fc->nb_streams; i++) {
        const AVDictionary *d = i == 0 ? fc->metadata : fc->streams[i - 1]->metadata;
        const AVDictionaryEntry *e = NULL;
        while (d && (e = av_dict_get(d, k, e, AV_DICT_IGNORE_SUFFIX)))
            if (e->value && e->value[0]) return e->value;
    }
    return NULL;
}

/* paroles des formats lus par FFmpeg (m4a, ogg, ape, wma, dsf...) : metadonnees seules, sans analyse des flux.
   Fil d'interface : la sonde de format est bornee AVANT l'ouverture (open_fc ne la regle qu'apres). */
int ffd_lyrics(const char *path, char *out, size_t n)
{
    if (!out || n == 0) return 0;
    out[0] = 0;
    AVFormatContext *fc = avformat_alloc_context();
    if (!fc) return 0;
    fc->format_probesize = 65536;
    fc->probesize = 65536;
    if (avformat_open_input(&fc, path, NULL, NULL) < 0) return 0;   /* fc libere par FFmpeg en cas d'echec */
    const char *v = lyr_find(fc, "lyrics");
    if (!v) v = lyr_find(fc, "unsyncedlyrics");
    size_t len = 0;
    if (v) {
        len = strlen(v);
        if (len > n - 1) {
            len = n - 1;
            while (len > 0 && ((unsigned char)v[len] & 0xC0) == 0x80) len--;   /* ne pas couper un caractere UTF-8 */
        }
        memcpy(out, v, len);
        out[len] = 0;
    }
    avformat_close_input(&fc);
    return (int)len;
}
