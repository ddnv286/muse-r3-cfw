/* dsp.c : ReplayGain (lecture des etiquettes FLAC / MP3, gain par piste ou album, protection d'ecretage par la crete)
 * + egaliseur 5 bandes (biquads « peaking » en virgule fixe : coefficients Q30, signal Q4, accumulateur 64 bits du MIPS,
 * erreur de troncature reinjectee ; environ 3 fois moins couteux que la double precision) + preamplificateur, dither TPDF.
 * Tant que le gain ReplayGain vaut 1 et que l'egaliseur est coupe ou plat, dsp_process() ne fait rien (bit-perfect). */
#define _GNU_SOURCE
#include "app.h"
#include "dsp.h"
#include "i18n.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ctype.h>
#include <strings.h>
#include <math.h>
#include <fcntl.h>
#include <unistd.h>
#include <pthread.h>

const char *const EQ_PRESET_NAME[EQ_NPRESETS] = {N_("Plat"), "Pop", "Rock", "Jazz", N_("Classique"), "Dance", "Blues", N_("Voix"), N_("Perso")};
const int EQ_BAND_HZ[EQ_NB] = {60, 230, 910, 3600, 14000};
/* valeurs de depart (a ajuster a l'oreille) : preamplificateur puis 5 bandes ; le preamplificateur compense le plus fort gain */
static const int PRESET[EQ_NPRESETS][EQ_N] = {
    {0, 0, 0, 0, 0, 0},         /* Plat */
    {-3, -1, 2, 4, 2, -1},      /* Pop */
    {-3, 4, 2, -1, 2, 4},       /* Rock (maquette) */
    {-3, 3, 2, -2, 2, 4},       /* Jazz */
    {-3, 3, 2, 0, 2, 3},        /* Classique */
    {-6, 6, 4, 0, 3, 1},        /* Dance */
    {-3, 3, 1, -1, 2, 3},       /* Blues */
    {-4, -3, -1, 3, 4, 1},      /* Voix */
    {0, 0, 0, 0, 0, 0},         /* Perso : remplace par les valeurs memorisees */
};

/* ----------------------------------------------------------------- reglages (thread UI) */
static pthread_mutex_t mx = PTHREAD_MUTEX_INITIALIZER;
static int c_rg_mode, c_eq_on, c_eq_preset, c_custom[EQ_N];
static volatile unsigned c_ver = 1;
static volatile float g_cur_db;

void dsp_eq_preset_gains(int preset, int g[EQ_N])
{
    if (preset < 0 || preset >= EQ_NPRESETS) preset = EQ_FLAT;
    if (preset == EQ_CUSTOM) { pthread_mutex_lock(&mx); memcpy(g, c_custom, sizeof c_custom); pthread_mutex_unlock(&mx); }
    else memcpy(g, PRESET[preset], sizeof PRESET[preset]);
}
void dsp_set_rg_mode(int mode)
{
    pthread_mutex_lock(&mx);
    c_rg_mode = mode < 0 || mode > RG_ALBUM ? 0 : mode;
    c_ver++;
    pthread_mutex_unlock(&mx);
}
int dsp_get_rg_mode(void) { return c_rg_mode; }
void dsp_set_eq(int on, int preset, const int custom[EQ_N])
{
    pthread_mutex_lock(&mx);
    c_eq_on = on ? 1 : 0;
    c_eq_preset = preset < 0 || preset >= EQ_NPRESETS ? EQ_FLAT : preset;
    if (custom) for (int i = 0; i < EQ_N; i++) c_custom[i] = custom[i] < -EQ_MAX_DB ? -EQ_MAX_DB : custom[i] > EQ_MAX_DB ? EQ_MAX_DB : custom[i];
    c_ver++;
    pthread_mutex_unlock(&mx);
}
void dsp_get_eq(int *on, int *preset, int custom[EQ_N])
{
    pthread_mutex_lock(&mx);
    if (on) *on = c_eq_on;
    if (preset) *preset = c_eq_preset;
    if (custom) memcpy(custom, c_custom, sizeof c_custom);
    pthread_mutex_unlock(&mx);
}

/* ----------------------------------------------------------------- egaliseur magique */
static int c_magic, c_man_on, c_man_pre;
static void fold(const char *s, char *o, size_t n)           /* minuscules, accents e/a/o/u/i retires (UTF-8) */
{
    size_t k = 0;
    for (; *s && k + 1 < n; s++) {
        unsigned char c = (unsigned char)*s;
        if (c == 0xC3 && s[1]) {
            unsigned char d = (unsigned char)*++s;
            if (d >= 0x80 && d <= 0x9F) d += 0x20;                 /* majuscules accentuees -> minuscules */
            o[k++] = d >= 0xA8 && d <= 0xAB ? 'e' : d >= 0xA0 && d <= 0xA5 ? 'a' : d >= 0xAC && d <= 0xAF ? 'i' : d >= 0xB2 && d <= 0xB6 ? 'o' : d >= 0xB9 && d <= 0xBC ? 'u' : '?';
        } else o[k++] = c >= 'A' && c <= 'Z' ? (char)(c + 32) : (char)c;
    }
    o[k] = 0;
}
/* mots-cles par presentation ; le premier qui correspond l'emporte, « pop » (le plus generique) vient en dernier.
 * Sert aux genres des fichiers, aux noms des stations de radio et aux genres de Jamendo. */
static const struct { int pre; const char *kw; } GENRE_KW[] = {
    {EQ_VOICE, "podcast|audiobook|livre audio|spoken|speech|parole|a cappella|acapella|voix|vocal|interview|comedie|humour|france inter|france culture|franceinfo|france info|talk|news|actualit"},
    {EQ_CLASSIC, "classique|classical|classic fm|orchest|opera|baroque|symphon|chamber|concerto|sonata|choral|romantic|bande originale|soundtrack|score|piano|sacre|contemporaine|concerts|france musique"},
    {EQ_JAZZ, "jazz|swing|bebop|bossa|lounge|fusion|big band"},
    {EQ_BLUES, "blues|country|folk|bluegrass|soul|gospel|americana|reggae|ska|kfat|parasoul"},
    {EQ_ROCK, "rock|metal|punk|grunge|hardcore|indie|alternative|emo|stoner|britpop"},
    {EQ_DANCE, "dance|electro|house|techno|trance|edm|club|disco|drum|dubstep|garage|hip hop|hip-hop|hiphop|rap|trap|reggaeton|rnb|r&b|r'n'b|funk|groove|mouv|trip hop|synthwave"},
    {EQ_POP, "pop|variet|chanson|french|latin|j-pop|k-pop|top 40"},
};
/* le mot-cle doit commencer un mot ; s'il a 3 lettres ou moins, il doit etre un mot entier (« rap » mais pas « therapy »/« rapide ») */
static int has_kw(const char *g, const char *kw)
{
    size_t kl = strlen(kw);
    for (const char *p = g; (p = strstr(p, kw)); p++) {
        int l = p == g || !isalnum((unsigned char)p[-1]);
        int r = kl > 3 || !isalnum((unsigned char)p[kl]);
        if (l && r) return 1;
    }
    return 0;
}
int dsp_genre_preset(const char *genre)
{
    char g[160];
    if (!genre || !*genre) return -1;
    fold(genre, g, sizeof g);
    for (unsigned i = 0; i < sizeof GENRE_KW / sizeof GENRE_KW[0]; i++) {
        char kw[512];
        snprintf(kw, sizeof kw, "%s", GENRE_KW[i].kw);
        for (char *sv, *t = strtok_r(kw, "|", &sv); t; t = strtok_r(NULL, "|", &sv)) if (has_kw(g, t)) return GENRE_KW[i].pre;
    }
    return -1;
}
int dsp_magic_get(void) { return c_magic; }
void dsp_magic_set(int on)
{
    pthread_mutex_lock(&mx);
    if (on && !c_magic) { c_man_on = c_eq_on; c_man_pre = c_eq_preset; }
    else if (!on && c_magic) { c_eq_on = c_man_on; c_eq_preset = c_man_pre; c_ver++; }
    c_magic = on ? 1 : 0;
    pthread_mutex_unlock(&mx);
}
void dsp_magic_drop(void) { pthread_mutex_lock(&mx); c_magic = 0; pthread_mutex_unlock(&mx); }
void dsp_magic_state(int *man_on, int *man_pre) { pthread_mutex_lock(&mx); *man_on = c_man_on; *man_pre = c_man_pre; pthread_mutex_unlock(&mx); }
void dsp_magic_load(int magic, int man_on, int man_pre)
{
    pthread_mutex_lock(&mx);
    c_magic = magic ? 1 : 0;
    c_man_on = man_on ? 1 : 0;
    c_man_pre = man_pre < 0 || man_pre >= EQ_NPRESETS ? EQ_FLAT : man_pre;
    pthread_mutex_unlock(&mx);
}
int dsp_magic_apply(const char *genre)
{
    int p = dsp_genre_preset(genre);
    pthread_mutex_lock(&mx);
    if (!c_magic) { pthread_mutex_unlock(&mx); return -2; }
    if (p >= 0) { c_eq_on = 1; c_eq_preset = p; } else c_eq_on = 0;
    c_ver++;
    pthread_mutex_unlock(&mx);
    return p;
}
float dsp_current_gain_db(void) { return g_cur_db; }

/* ----------------------------------------------------------------- etiquettes ReplayGain */
static float parse_db(const char *s) { return (float)strtod(s, NULL); }
static void rg_key(rg_t *rg, const char *k, const char *v)
{
    if (!strcasecmp(k, "replaygain_track_gain")) { rg->tgain = parse_db(v); rg->has_t = 1; }
    else if (!strcasecmp(k, "replaygain_album_gain")) { rg->again = parse_db(v); rg->has_a = 1; }
    else if (!strcasecmp(k, "replaygain_track_peak")) rg->tpeak = parse_db(v);
    else if (!strcasecmp(k, "replaygain_album_peak")) rg->apeak = parse_db(v);
    else if (!strcasecmp(k, "r128_track_gain")) { rg->tgain = atoi(v) / 256.0f + 5.0f; rg->has_t = 1; }     /* EBU R128 : reference -23 LUFS -> -18 */
    else if (!strcasecmp(k, "r128_album_gain")) { rg->again = atoi(v) / 256.0f + 5.0f; rg->has_a = 1; }
}
void rg_from_tag(rg_t *rg, const char *k, const char *v) { rg_key(rg, k, v); }

static uint32_t le32(const uint8_t *p) { return (uint32_t)p[0] | (p[1] << 8) | (p[2] << 16) | ((uint32_t)p[3] << 24); }
static uint32_t be32(const uint8_t *p) { return ((uint32_t)p[0] << 24) | (p[1] << 16) | (p[2] << 8) | p[3]; }
static uint32_t synchsafe(const uint8_t *p) { return ((uint32_t)(p[0] & 0x7f) << 21) | ((p[1] & 0x7f) << 14) | ((p[2] & 0x7f) << 7) | (p[3] & 0x7f); }
static int pread_all(int fd, void *b, size_t n, off_t off) { return pread(fd, b, n, off) == (ssize_t)n ? 0 : -1; }

static void flac_rg(int fd, off_t pos, rg_t *rg)
{
    uint8_t h[4];
    if (pread_all(fd, h, 4, pos) || memcmp(h, "fLaC", 4)) return;
    pos += 4;
    for (int guard = 0; guard < 64; guard++) {
        if (pread_all(fd, h, 4, pos)) return;
        int last = h[0] & 0x80, type = h[0] & 0x7f;
        uint32_t len = ((uint32_t)h[1] << 16) | (h[2] << 8) | h[3];
        if (type == 4 && len > 8 && len < (1u << 20)) {
            uint8_t *b = malloc(len);
            if (b && pread_all(fd, b, len, pos + 4) == 0) {
                uint32_t o = 4 + le32(b);
                if (o + 4 <= len) {
                    uint32_t n = le32(b + o);
                    o += 4;
                    for (uint32_t i = 0; i < n && o + 4 <= len; i++) {
                        uint32_t l = le32(b + o);
                        o += 4;
                        if (l > len - o) break;
                        char kv[160];
                        if (l < sizeof kv) {
                            memcpy(kv, b + o, l); kv[l] = 0;
                            char *e = strchr(kv, '=');
                            if (e) { *e = 0; rg_key(rg, kv, e + 1); }
                        }
                        o += l;
                    }
                }
            }
            free(b);
            return;
        }
        if (last) return;
        pos += 4 + len;
    }
}
static void id3_rg(int fd, rg_t *rg)
{
    uint8_t h[10];
    if (pread_all(fd, h, 10, 0) || memcmp(h, "ID3", 3) || h[3] < 3) return;
    uint32_t size = synchsafe(h + 6), o = 0;
    if (size > 262144) size = 262144;
    uint8_t *b = malloc(size);
    if (!b) return;
    if (pread_all(fd, b, size, 10) == 0) {
        while (o + 10 <= size && b[o]) {
            uint32_t fs = h[3] == 4 ? synchsafe(b + o + 4) : be32(b + o + 4);
            if (fs == 0 || fs > size - o - 10) break;
            if (!memcmp(b + o, "TXXX", 4) && fs > 2) {
                const uint8_t *p = b + o + 10;
                int enc = p[0];
                char txt[200];
                size_t n = 0;
                if (enc == 1 || enc == 2) {                          /* UTF-16 : on garde l'ASCII, le separateur devient '\n' */
                    for (uint32_t i = 1; i + 1 < fs && n < sizeof txt - 1; i += 2) {
                        unsigned u = enc == 2 ? (p[i] << 8) | p[i + 1] : p[i] | (p[i + 1] << 8);
                        if (u == 0xFEFF || u == 0xFFFE) continue;
                        txt[n++] = u == 0 ? '\n' : u < 128 ? (char)u : '?';
                    }
                } else {
                    for (uint32_t i = 1; i < fs && n < sizeof txt - 1; i++) txt[n++] = p[i] ? (char)p[i] : '\n';
                }
                txt[n] = 0;
                char *e = strchr(txt, '\n');
                if (e) { *e = 0; rg_key(rg, txt, e + 1); }
            }
            o += 10 + fs;
        }
    }
    free(b);
}
void rg_probe(const char *path, int fmt, rg_t *rg)
{
    memset(rg, 0, sizeof *rg);
    int fd = open(path, O_RDONLY);
    if (fd < 0) return;
    if (fmt == FMT_FLAC) {
        uint8_t h[10];
        off_t pos = 0;
        if (pread_all(fd, h, 10, 0) == 0 && !memcmp(h, "ID3", 3)) pos = 10 + synchsafe(h + 6);
        flac_rg(fd, pos, rg);
    } else if (fmt == FMT_MP3) id3_rg(fd, rg);
    close(fd);
}

/* ----------------------------------------------------------------- traitement (thread audio) */
/* forme directe I : les etats sont des echantillons, ils restent valables quand les coefficients changent */
typedef struct { int32_t b0, b1, b2, a1, a2, x1[2], x2[2], y1[2], y2[2]; uint32_t err[2]; int on; } bq_t;
#define Q_COEF 30                       /* coefficients : |c| < 2 pour une cloche de +-12 dB */
#define Q_SIG 4                         /* signal 24 bits decale de 4 bits : 24 dB de marge pour les bandes cumulees */
#define Q_GAIN 24                       /* gain final (ReplayGain x preampli) : jusqu'a +42 dB */
static unsigned a_ver;
static int a_rg_mode, a_eq_on, a_gain[EQ_N], a_rate;
static rg_t a_rg;
static double a_rg_lin = 1.0, a_pre_lin = 1.0;
static bq_t a_bq[EQ_NB];
static int a_nbq, a_dsp_on;
static int32_t a_gq = 1 << Q_GAIN;
static uint32_t rng = 0x12345678u;

static void rg_recalc(void)
{
    double db = 0, peak = 0;
    if (a_rg_mode == RG_ALBUM && a_rg.has_a) { db = a_rg.again; peak = a_rg.apeak; }
    else if (a_rg_mode != RG_OFF && a_rg.has_t) { db = a_rg.tgain; peak = a_rg.tpeak; }
    else if (a_rg_mode != RG_OFF && a_rg.has_a) { db = a_rg.again; peak = a_rg.apeak; }
    a_rg_lin = pow(10.0, db / 20.0);
    if (peak > 0.0 && a_rg_lin * peak > 1.0) {                    /* pas d'ecretage : on limite le gain a 1/crete */
        a_rg_lin = 1.0 / peak;
        db = 20.0 * log10(a_rg_lin);
    }
    g_cur_db = (float)db;
}
static void eq_recalc(void)
{
    a_nbq = 0;
    a_pre_lin = pow(10.0, a_gain[0] / 20.0);
    for (int i = 0; i < EQ_NB; i++) {
        double f = EQ_BAND_HZ[i];
        bq_t *q = &a_bq[i];
        if (a_gain[i + 1] == 0 || a_rate <= 0 || f >= 0.45 * a_rate) { q->on = 0; continue; }
        if (!q->on) memset(q, 0, sizeof *q);
        double A = pow(10.0, a_gain[i + 1] / 40.0), w0 = 2.0 * M_PI * f / a_rate, al = sin(w0) / (2.0 * 0.9), c = cos(w0);
        double a0 = 1.0 + al / A, k = (double)(1 << Q_COEF);
        q->b0 = (int32_t)lrint((1.0 + al * A) / a0 * k);
        q->a1 = (int32_t)lrint(-2.0 * c / a0 * k);
        q->a2 = (int32_t)lrint((1.0 - al / A) / a0 * k);
        q->b1 = q->a1;                                         /* identiques pour une cloche */
        q->b2 = (1 << Q_COEF) + q->a2 - q->b0;                 /* gain exactement 1 en continu, meme apres arrondi */
        q->on = 1;
        a_nbq++;
    }
}
static void sync_cfg(unsigned rate)
{
    unsigned v = c_ver;
    if (v == a_ver && (int)rate == a_rate) return;
    pthread_mutex_lock(&mx);
    a_ver = c_ver;
    a_rg_mode = c_rg_mode;
    a_eq_on = c_eq_on;
    if (c_eq_preset == EQ_CUSTOM) memcpy(a_gain, c_custom, sizeof a_gain); else memcpy(a_gain, PRESET[c_eq_preset], sizeof a_gain);
    pthread_mutex_unlock(&mx);
    if ((int)rate != a_rate) dsp_reset();
    a_rate = (int)rate;
    rg_recalc();
    eq_recalc();
    int flat = !a_eq_on;
    if (!flat) { flat = 1; for (int i = 0; i < EQ_N; i++) if (a_gain[i]) flat = 0; }
    if (flat) { a_nbq = 0; a_pre_lin = 1.0; for (int i = 0; i < EQ_NB; i++) a_bq[i].on = 0; }
    double g = a_rg_lin * a_pre_lin;
    a_dsp_on = a_nbq > 0 || fabs(g - 1.0) > 1e-9;
    if (g > 127.0) g = 127.0;
    a_gq = (int32_t)lrint(g * (double)(1 << Q_GAIN));
}
void dsp_track_open(const rg_t *rg)
{
    if (rg) a_rg = *rg; else memset(&a_rg, 0, sizeof a_rg);
    rg_recalc();
    a_ver = 0;                         /* force la resynchronisation (le gain a change) ; les filtres gardent leur etat (gapless) */
}
int dsp_active(void) { return a_dsp_on; }
void dsp_reset(void)
{
    for (int i = 0; i < EQ_NB; i++) {
        bq_t *q = &a_bq[i];
        memset(q->x1, 0, sizeof q->x1); memset(q->x2, 0, sizeof q->x2);
        memset(q->y1, 0, sizeof q->y1); memset(q->y2, 0, sizeof q->y2);
        memset(q->err, 0, sizeof q->err);
    }
}
void dsp_process(int *buf, unsigned frames, unsigned rate)
{
    sync_cfg(rate);
    if (!a_dsp_on) return;
    for (unsigned i = 0; i < 2 * frames; i++) buf[i] *= 1 << Q_SIG;
    for (int b = 0; b < EQ_NB; b++) {                       /* une bande a la fois : coefficients et etats restent en registres */
        bq_t *q = &a_bq[b];
        if (!q->on) continue;
        const int32_t b0 = q->b0, b1 = q->b1, b2 = q->b2, a1 = q->a1, a2 = q->a2;
        for (int c = 0; c < 2; c++) {
            int32_t x1 = q->x1[c], x2 = q->x2[c], y1 = q->y1[c], y2 = q->y2[c];
            uint32_t err = q->err[c];
            int *p = buf + c;
            for (unsigned i = 0; i < frames; i++, p += 2) {
                int32_t x = *p;
                uint64_t acc = (uint64_t)((int64_t)b0 * x) + err;     /* non signe : les depassements intermediaires s'annulent */
                acc += (uint64_t)((int64_t)b1 * x1);
                acc += (uint64_t)((int64_t)b2 * x2);
                acc -= (uint64_t)((int64_t)a1 * y1);
                acc -= (uint64_t)((int64_t)a2 * y2);
                int32_t y = (int32_t)((int64_t)acc >> Q_COEF);
                err = (uint32_t)acc & ((1u << Q_COEF) - 1);
                x2 = x1; x1 = x; y2 = y1; y1 = y;
                *p = y;
            }
            q->x1[c] = x1; q->x2[c] = x2; q->y1[c] = y1; q->y2[c] = y2; q->err[c] = err;
        }
    }
    const int sh = Q_SIG + Q_GAIN;                          /* retour en 24 bits : gain, dither TPDF +-1 LSB, arrondi, bornage */
    const int32_t g = a_gq;
    for (unsigned i = 0; i < frames; i++) {
        rng = rng * 1664525u + 1013904223u;
        int32_t d1 = (int32_t)(rng >> 16);
        rng = rng * 1664525u + 1013904223u;
        int32_t d2 = (int32_t)(rng >> 16);
        int64_t add = (int64_t)(d1 - d2) * (1 << (sh - 16)) + (1LL << (sh - 1));
        for (int c = 0; c < 2; c++) {
            int64_t v = ((int64_t)buf[2 * i + c] * g + add) >> sh;
            buf[2 * i + c] = v > 8388607 ? 8388607 : v < -8388608 ? -8388608 : (int)v;
        }
    }
}
