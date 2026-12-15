/* cover.c : pochettes (image embarquee FLAC/ID3v2 ou cover.jpg/png du dossier), reduites en 200x200 RGB565,
 * mises en cache sur /data/hibyui/cov/<hash>.rgb (fichier vide = pas de pochette). Decodage en arriere-plan. */
#define _GNU_SOURCE
#include "app.h"
#include "ffdec.h"
#include "jpg.h"
#include "picfit.h"
#include "pngrow.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <errno.h>
#include <fcntl.h>
#include <unistd.h>
#include <dirent.h>
#include <pthread.h>
#include <sys/stat.h>
#include <utime.h>
#include <sys/syscall.h>
#include <sys/resource.h>

#define STB_IMAGE_IMPLEMENTATION
#define STBI_ONLY_JPEG
#define STBI_ONLY_PNG
#define STBI_NO_STDIO
#define STBI_NO_LINEAR
#define STBI_NO_HDR
#define STBI_NO_FAILURE_STRINGS
#include "../third_party/stb/stb_image.h"

#define MAX_IMG (8u << 20)

static pthread_mutex_t mx = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t cv = PTHREAD_COND_INITIALIZER;
static char rq_path[400], rq_album[160], rq_artist[160];
static int rq_pending, g_evfd[2] = {-1, -1};
static volatile int g_block, g_busy;     /* quiesce : plus de demande acceptee ; decodage en cours */

int cover_event_fd(void) { return g_evfd[0]; }
int cover_drain_events(void)
{
    char b[16];
    int fl = 0;
    ssize_t n;
    while (g_evfd[0] >= 0 && (n = read(g_evfd[0], b, sizeof b)) > 0)
        for (ssize_t i = 0; i < n; i++) fl |= b[i] == 't' ? 2 : b[i] == 'b' ? 4 : 1;
    return fl;
}

void cover_cache_name(const char *track_path, const char *album, const char *artist, char *out, size_t n)
{
    uint64_t h = 1469598103934665603ull ^ 0x21ull;   /* sel : version du cache (248 px) */
    const char *sl = strrchr(track_path, '/');
    size_t dl = sl ? (size_t)(sl - track_path) : 0;
    for (size_t i = 0; i < dl; i++) h = (h ^ (unsigned char)track_path[i]) * 1099511628211ull;
    if (album && *album) {
        for (const char *p = album; *p; p++) h = (h ^ (unsigned char)*p) * 1099511628211ull;
        (void)artist;
    } else {
        for (const char *p = track_path + dl; *p; p++) h = (h ^ (unsigned char)*p) * 1099511628211ull;
    }
    snprintf(out, n, COVER_DIR "/%016llx.rgb", (unsigned long long)h);
}

/* ---------------------------------------------------------------- sources */
static uint8_t *read_file(const char *path, size_t *len)
{
    int fd = open(path, O_RDONLY);
    if (fd < 0) return NULL;
    off_t sz = lseek(fd, 0, SEEK_END);
    uint8_t *b = NULL;
    if (sz > 16 && sz <= (off_t)MAX_IMG && (b = malloc(sz))) {
        if (pread(fd, b, sz, 0) != sz) { free(b); b = NULL; } else *len = sz;
    }
    close(fd);
    return b;
}
static uint32_t be32(const uint8_t *p) { return ((uint32_t)p[0] << 24) | (p[1] << 16) | (p[2] << 8) | p[3]; }
static uint32_t synchsafe(const uint8_t *p) { return ((uint32_t)(p[0] & 0x7f) << 21) | ((p[1] & 0x7f) << 14) | ((p[2] & 0x7f) << 7) | (p[3] & 0x7f); }
static int rd(int fd, void *b, size_t n, off_t o) { return pread(fd, b, n, o) == (ssize_t)n ? 0 : -1; }

static uint8_t *flac_picture(int fd, size_t *len)
{
    uint8_t h[10];
    off_t pos = 0;
    uint8_t *best = NULL;
    size_t bestlen = 0;
    int besttype = -1;
    if (rd(fd, h, 10, 0) == 0 && !memcmp(h, "ID3", 3)) pos = 10 + synchsafe(h + 6);
    if (rd(fd, h, 4, pos) || memcmp(h, "fLaC", 4)) return NULL;
    pos += 4;
    for (int g = 0; g < 256; g++) {
        if (rd(fd, h, 4, pos)) break;
        int last = h[0] >> 7, type = h[0] & 0x7f;
        uint32_t l = ((uint32_t)h[1] << 16) | (h[2] << 8) | h[3];
        pos += 4;
        if (type == 6 && l > 40 && l <= MAX_IMG + 4096) {
            uint8_t hd[8];
            if (rd(fd, hd, 8, pos) == 0) {
                int ptype = (int)be32(hd);
                uint32_t ml = be32(hd + 4);
                uint8_t t4[4];
                off_t p = pos + 8 + ml;
                if (ml < 256 && rd(fd, t4, 4, p) == 0) {
                    uint32_t dl = be32(t4);
                    p += 4 + dl + 16;           /* description + largeur/hauteur/profondeur/couleurs */
                    uint8_t t5[4];
                    if (rd(fd, t5, 4, p) == 0) {
                        uint32_t il = be32(t5);
                        int better = best == NULL || (ptype == 3 && besttype != 3);
                        if (better && il > 16 && il <= MAX_IMG && p + 4 + il <= pos + l) {
                            uint8_t *b = malloc(il);
                            if (b && rd(fd, b, il, p + 4) == 0) { free(best); best = b; bestlen = il; besttype = ptype; }
                            else free(b);
                        }
                    }
                }
            }
        }
        pos += l;
        if (last) break;
    }
    *len = bestlen;
    return best;
}

static uint8_t *id3_picture(int fd, size_t *len)
{
    uint8_t h[10];
    if (rd(fd, h, 10, 0) || memcmp(h, "ID3", 3)) return NULL;
    int ver = h[3];
    off_t pos = 10, end = 10 + synchsafe(h + 6);
    if (ver >= 3 && (h[5] & 0x40)) { uint8_t e[4]; if (rd(fd, e, 4, pos) == 0) pos += ver == 4 ? synchsafe(e) : be32(e) + 4; }
    int hl = ver == 2 ? 6 : 10;
    while (pos + hl <= end) {
        uint8_t fh[10];
        if (rd(fd, fh, hl, pos) || !fh[0]) break;
        uint32_t sz = ver == 2 ? ((uint32_t)fh[3] << 16 | fh[4] << 8 | fh[5]) : ver == 4 ? synchsafe(fh + 4) : be32(fh + 4);
        if (!sz || pos + hl + sz > end) break;
        int is = ver == 2 ? !memcmp(fh, "PIC", 3) : !memcmp(fh, "APIC", 4);
        if (is && sz > 32 && sz <= MAX_IMG + 4096) {
            uint8_t *b = malloc(sz);
            if (b && rd(fd, b, sz, pos + hl) == 0) {
                size_t i = 1;                    /* encodage */
                if (ver == 2) i += 3;            /* format sur 3 octets */
                else while (i < sz && b[i]) i++;   /* type MIME termine par 0 */
                if (ver != 2) i++;
                i++;                              /* type d'image */
                int enc = b[0];                   /* description */
                if (enc == 1 || enc == 2) { while (i + 1 < sz && (b[i] || b[i + 1])) i += 2; i += 2; }
                else { while (i < sz && b[i]) i++; i++; }
                if (i + 16 < sz) {
                    size_t n = sz - i;
                    memmove(b, b + i, n);
                    *len = n;
                    return b;
                }
            }
            free(b);
        }
        pos += hl + sz;
    }
    return NULL;
}

static uint8_t *folder_image(const char *track_path, size_t *len)
{
    static const char *names[] = {"cover.jpg", "cover.jpeg", "cover.png", "folder.jpg", "folder.png", "front.jpg", "front.png",
                                  "albumart.jpg", "album.jpg", "album.png", NULL};
    char dir[400];
    snprintf(dir, sizeof dir, "%s", track_path);
    char *sl = strrchr(dir, '/');
    if (!sl) return NULL;
    *sl = 0;
    DIR *d = opendir(dir);
    if (!d) return NULL;
    char found[16][64];
    int nf = 0;
    struct dirent *e;
    while ((e = readdir(d)) && nf < 16) {
        for (int i = 0; names[i]; i++)
            if (!strcasecmp(e->d_name, names[i]) && strlen(e->d_name) < 64) { snprintf(found[nf++], 64, "%s", e->d_name); break; }
    }
    closedir(d);
    for (int i = 0; names[i]; i++)
        for (int k = 0; k < nf; k++)
            if (!strcasecmp(found[k], names[i])) {
                char p[480];
                snprintf(p, sizeof p, "%s/%s", dir, found[k]);
                uint8_t *b = read_file(p, len);
                if (b) return b;
            }
    return NULL;
}

/* ------------------------------------------------------- decodage + reduction */
static void start_worker(void);
static int g_skip;   /* dernier decodage abandonne faute de memoire : ne pas memoriser l'echec */
/* image decodee en RGB (malloc) ou NULL ; un JPEG est reduit au passage, petit cote >= min_side */
static uint8_t *to_rgb(const uint8_t *img, size_t len, int min_side, int *pw, int *ph)
{
    int w, h, n;
    /* JPEG et PNG : reduits pendant le decodage (memoire ~ taille du resultat) ; le reste (PNG entrelace...) : stb, image entiere */
    int png = len > 8 && img[0] == 137 && img[1] == 'P';
    uint8_t *rgb;
    if (png) {
        mem_t mm;
        sys_mem(&mm);
        rgb = png_decode_scaled(img, len, min_side, mm.avail > 6144 ? (size_t)(mm.avail - 6144) * 1024 : 0, &w, &h);
    } else rgb = jpg_decode_scaled(img, len, min_side, &w, &h);
    if (!rgb) {
        if (!stbi_info_from_memory(img, (int)len, &w, &h, &n)) return NULL;
        int prog = 0;
        for (size_t i = 0; !png && i + 1 < len && i < 65536; i++)
            if (img[i] == 0xFF && img[i + 1] == 0xC2) { prog = 1; break; }
        /* memoire transitoire de stb : ~4 o/px (baseline) ou ~9 o/px (progressif : coefficients en plus), ~7 o/px (PNG : donnees brutes en plus) */
        long need_kb = (long)w * h * (prog ? 9 : png ? 7 : 4) / 1024;
        mem_t mm;
        sys_mem(&mm);
        if ((long)w * h > 12000000L || need_kb + 6144 > mm.avail) {
            L("pochette ignoree : %dx%d%s, besoin ~%ld Ko, disponible ~%ld Ko", w, h, prog ? " (progressive)" : "", need_kb, mm.avail);
            g_skip = 1;
            return NULL;
        }
        rgb = stbi_load_from_memory(img, (int)len, &w, &h, &n, 3);      /* stb alloue avec malloc : meme free() ensuite */
        if (!rgb) return NULL;
    }
    *pw = w; *ph = h;
    return rgb;
}
static uint16_t *make_thumb(const uint8_t *img, size_t len, int px)
{
    int w, h;
    uint8_t *rgb = to_rgb(img, len, px, &w, &h);
    if (!rgb) return NULL;
    uint16_t *out = malloc(px * px * 2);
    if (!out) { free(rgb); return NULL; }
    int side = w < h ? w : h, x0 = (w - side) / 2, y0 = (h - side) / 2;
    for (int y = 0; y < px; y++) {
        int sy0 = y0 + (int)((long long)y * side / px), sy1 = y0 + (int)((long long)(y + 1) * side / px);
        if (sy1 <= sy0) sy1 = sy0 + 1;
        int stepy = (sy1 - sy0 + 3) / 4;
        for (int x = 0; x < px; x++) {
            int sx0 = x0 + (int)((long long)x * side / px), sx1 = x0 + (int)((long long)(x + 1) * side / px);
            if (sx1 <= sx0) sx1 = sx0 + 1;
            int stepx = (sx1 - sx0 + 3) / 4;
            unsigned r = 0, g = 0, b = 0, c = 0;
            for (int yy = sy0; yy < sy1; yy += stepy)
                for (int xx = sx0; xx < sx1; xx += stepx) {
                    const uint8_t *p = rgb + ((size_t)yy * w + xx) * 3;
                    r += p[0]; g += p[1]; b += p[2]; c++;
                }
            r /= c; g /= c; b /= c;
            out[y * px + x] = (uint16_t)(((r >> 3) << 11) | ((g >> 2) << 5) | (b >> 3));
        }
    }
    free(rgb);
    return out;
}

uint16_t *cover_decode(const uint8_t *img, size_t len, int px) { return make_thumb(img, len, px); }

static volatile long g_max_bytes = 5L << 20;          /* reglage : taille maximale du cache de pochettes */
static void prune(void);
void cover_set_max(int mb) { g_max_bytes = (long)(mb < 1 ? 1 : mb > 64 ? 64 : mb) << 20; prune(); }     /* s'applique tout de suite */
/* La date d'une pochette en cache est celle de son dernier affichage (a 10 min pres, pour menager la flash). */
void cover_used(const char *cache, time_t mtime)
{
    time_t now = time(NULL);
    if (now >= mtime && now - mtime < 600) return;
    utime(cache, NULL);
}
/* au-dela du maximum, on efface les pochettes affichees il y a le plus longtemps, jusqu'a 60 % */
static void prune(void)
{
    DIR *d = opendir(COVER_DIR);
    if (!d) return;
    struct ent { char n[48]; time_t t; long sz; } *v = malloc(sizeof(*v) * 512);
    int n = 0;
    long total = 0;
    struct dirent *e;
    while (v && (e = readdir(d)) && n < 512) {
        if (e->d_name[0] == '.') continue;
        char p[128];
        struct stat st;
        snprintf(p, sizeof p, COVER_DIR "/%s", e->d_name);
        if (stat(p, &st)) continue;
        snprintf(v[n].n, sizeof v[n].n, "%s", e->d_name);
        v[n].t = st.st_mtime;
        v[n].sz = (long)st.st_size;
        total += v[n].sz;
        n++;
    }
    closedir(d);
    if (v && total > g_max_bytes) {
        long target = g_max_bytes / 10 * 6;
        while (total > target) {
            int mi = -1;
            for (int i = 0; i < n; i++) if (v[i].n[0] && (mi < 0 || v[i].t < v[mi].t)) mi = i;
            if (mi < 0) break;
            char p[128];
            snprintf(p, sizeof p, COVER_DIR "/%s", v[mi].n);
            unlink(p);
            total -= v[mi].sz;
            v[mi].n[0] = 0;
        }
    }
    free(v);
}
static void rm_files(const char *dir)
{
    DIR *d = opendir(dir);
    struct dirent *e;
    while (d && (e = readdir(d))) {
        char p[200];
        if (e->d_name[0] == '.') continue;
        snprintf(p, sizeof p, "%s/%s", dir, e->d_name);
        unlink(p);
    }
    if (d) closedir(d);
}
void cover_clear(void)                               /* « Vider le cache » : tout se refait a la demande */
{
    cover_quiesce(1);
    rm_files(COVER_DIR);
    rm_files(THUMB_DIR);
    cover_quiesce(0);
}

static uint8_t *embedded(const char *path, size_t *len)       /* image dans le fichier audio */
{
    uint8_t *img = NULL;
    int fd = open(path, O_RDONLY);
    if (fd < 0) return NULL;
    const char *e = strrchr(path, '.');
    if (e && !strcasecmp(e, ".flac")) img = flac_picture(fd, len);
    else if (e && !strcasecmp(e, ".mp3")) img = id3_picture(fd, len);
    close(fd);
    if (!img && fmt_is_ff(fmt_by_ext(path))) img = ffd_cover(path, len);           /* m4a : atome covr */
    return img;
}
static void process(const char *path, const char *album, const char *artist)
{
    char cache[160], tmp[176];
    cover_cache_name(path, album, artist, cache, sizeof cache);
    struct stat st;
    if (stat(cache, &st) == 0) { if (write(g_evfd[1], "c", 1) < 0) {} return; }
    double t0 = mono();
    g_skip = 0;
    size_t len = 0;
    uint8_t *img = embedded(path, &len);
    int src = img ? 1 : 0;
    uint16_t *th = img ? make_thumb(img, len, COVER_PX) : NULL;
    free(img);
    if (!th) {
        img = folder_image(path, &len);
        if (img) { th = make_thumb(img, len, COVER_PX); src = 2; }
        free(img);
    }
    mkdir(DATA_DIR, 0755);
    mkdir(COVER_DIR, 0755);
    if (!th && g_skip) {            /* echec transitoire (memoire) : pas de cache negatif */
        g_skip = 0;
        L("pochette : %s -> ignoree (pas de cache)", lib_basename(path));
        if (write(g_evfd[1], "c", 1) < 0) {}
        return;
    }
    snprintf(tmp, sizeof tmp, "%s.tmp", cache);
    FILE *f = fopen(tmp, "wb");
    if (f) {
        if (th) fwrite(th, 2, COVER_PX * COVER_PX, f);
        fclose(f);
        rename(tmp, cache);
    }
    L("pochette : %s -> %s (%s) en %.0f ms", lib_basename(path), th ? "ok" : "aucune", src == 1 ? "embarquee" : src == 2 ? "dossier" : "-",
      (mono() - t0) * 1e3);
    free(th);
    prune();
    if (write(g_evfd[1], "c", 1) < 0) {}
}


/* ------------------------------------------------------- miniatures de liste (TH_PX x TH_PX, un fichier par pochette) */
#define THQ 32
static struct { char p[400], al[160], ar[160]; } thq[THQ];
static int nthq;
static char th_cur[400];

static void thumb_name(const char *track_path, const char *album, const char *artist, char *out, size_t n)
{
    char big[160];
    cover_cache_name(track_path, album, artist, big, sizeof big);
    const char *b = strrchr(big, '/');
    snprintf(out, n, THUMB_DIR "/%s", b ? b + 1 : big);
}
static void thumb_prune(void)
{
    DIR *d = opendir(THUMB_DIR);
    if (!d) return;
    struct { char n[48]; time_t t; } *v = malloc(sizeof(*v) * 1024);
    int n = 0;
    struct dirent *e;
    while (v && (e = readdir(d)) && n < 1024) {
        if (e->d_name[0] == '.') continue;
        char p[128];
        struct stat st;
        snprintf(p, sizeof p, THUMB_DIR "/%s", e->d_name);
        if (stat(p, &st)) continue;
        snprintf(v[n].n, sizeof v[n].n, "%s", e->d_name);
        v[n].t = st.st_mtime;
        n++;
    }
    closedir(d);
    if (v && n > MAX_THUMBS) {
        for (int k = 0; k < n - (MAX_THUMBS - 50); k++) {
            int mi = -1;
            for (int i = 0; i < n; i++) if (v[i].n[0] && (mi < 0 || v[i].t < v[mi].t)) mi = i;
            char p[128];
            snprintf(p, sizeof p, THUMB_DIR "/%s", v[mi].n);
            unlink(p);
            v[mi].n[0] = 0;
        }
    }
    free(v);
}
static void process_thumb(const char *path, const char *album, const char *artist)
{
    char name[160], tmp[176], big[160];
    thumb_name(path, album, artist, name, sizeof name);
    struct stat st;
    if (stat(name, &st) == 0) { if (write(g_evfd[1], "t", 1) < 0) {} return; }
    double t0 = mono();
    uint16_t *th = NULL;
    cover_cache_name(path, album, artist, big, sizeof big);
    if (stat(big, &st) == 0 && st.st_size == COVER_PX * COVER_PX * 2) {          /* pochette deja en cache : simple reduction */
        uint16_t *src = malloc(st.st_size);
        FILE *f = src ? fopen(big, "rb") : NULL;
        if (f && fread(src, 1, st.st_size, f) == (size_t)st.st_size && (th = malloc(TH_PX * TH_PX * 2))) {
            for (int y = 0; y < TH_PX; y++) {
                int y0 = y * COVER_PX / TH_PX, y1 = (y + 1) * COVER_PX / TH_PX;
                for (int x = 0; x < TH_PX; x++) {
                    int x0 = x * COVER_PX / TH_PX, x1 = (x + 1) * COVER_PX / TH_PX;
                    unsigned r = 0, g = 0, b = 0, c = 0;
                    for (int yy = y0; yy < y1; yy++)
                        for (int xx = x0; xx < x1; xx++) { uint16_t p = src[yy * COVER_PX + xx]; r += p >> 11; g += (p >> 5) & 63; b += p & 31; c++; }
                    th[y * TH_PX + x] = (uint16_t)(((r / c) << 11) | ((g / c) << 5) | (b / c));
                }
            }
        }
        if (f) fclose(f);
        free(src);
    }
    g_skip = 0;
    if (!th) {
        size_t len = 0;
        uint8_t *img = NULL;
        int fd = open(path, O_RDONLY);
        if (fd >= 0) {
            const char *e = strrchr(path, '.');
            if (e && !strcasecmp(e, ".flac")) img = flac_picture(fd, &len);
            else if (e && !strcasecmp(e, ".mp3")) img = id3_picture(fd, &len);
            close(fd);
        }
        if (!img && fmt_is_ff(fmt_by_ext(path))) img = ffd_cover(path, &len);
        if (img) th = make_thumb(img, len, TH_PX);
        free(img);
        if (!th) {
            img = folder_image(path, &len);
            if (img) th = make_thumb(img, len, TH_PX);
            free(img);
        }
    }
    mkdir(DATA_DIR, 0755);
    mkdir(THUMB_DIR, 0755);
    if (!th && g_skip) { g_skip = 0; if (write(g_evfd[1], "t", 1) < 0) {} return; }     /* echec memoire : pas de cache negatif */
    snprintf(tmp, sizeof tmp, "%s.tmp", name);
    FILE *f = fopen(tmp, "wb");
    if (f) {
        if (th) fwrite(th, 2, TH_PX * TH_PX, f);
        fclose(f);
        rename(tmp, name);
    }
    static int nw;
    if (++nw % 32 == 0) thumb_prune();
    if (mono() - t0 > 1.0) L("miniature : %s en %.0f ms", lib_basename(path), (mono() - t0) * 1e3);
    free(th);
    if (write(g_evfd[1], "t", 1) < 0) {}
}

/* ------------------------------------------------------- grande image de l'economiseur d'ecran : meme fil, donc jamais deux gros
 * decodages a la fois, et cover_quiesce() vaut pour elle aussi. Le resultat reste en memoire, sans cache. */
static char bg_path[512];
static int bg_art, bg_pending, bg_state;             /* bg_state : 0 en cours, 1 prete, -1 echec */
static unsigned bg_id;
static uint16_t *bg_px;

static uint16_t *big_make(int art, const char *path)
{
    double t0 = mono();
    int w, h, H = art ? BIG_W : BIG_H, side = art ? BIG_W : BIG_H;
    size_t len = 0;
    uint8_t *rgb = NULL, *img = art ? embedded(path, &len) : read_file(path, &len);
    if (img) rgb = to_rgb(img, len, side, &w, &h);
    free(img);
    if (!rgb && art && (img = folder_image(path, &len))) { rgb = to_rgb(img, len, side, &w, &h); free(img); }
    g_skip = 0;
    uint16_t *px = rgb ? malloc(BIG_W * H * 2) : NULL;
    if (px) {
        if (art && w != h) {                         /* meme cadrage que la petite pochette : carre central */
            int s = w < h ? w : h, x0 = (w - s) / 2, y0 = (h - s) / 2;
            for (int y = 0; y < s; y++) memmove(rgb + (size_t)y * s * 3, rgb + ((size_t)(y + y0) * w + x0) * 3, (size_t)s * 3);
            w = h = s;
        }
        pic_fit(rgb, w, h, px, BIG_W, H);
    }
    free(rgb);
    L("economiseur : %s -> %s en %.0f ms", lib_basename(path), px ? "ok" : "illisible", (mono() - t0) * 1e3);
    return px;
}
unsigned big_request(int art, const char *path)
{
    start_worker();
    pthread_mutex_lock(&mx);
    free(bg_px);
    bg_px = NULL;
    snprintf(bg_path, sizeof bg_path, "%s", path);
    bg_art = art;
    bg_pending = !g_block;
    bg_state = g_block ? -1 : 0;
    unsigned id = ++bg_id;
    pthread_cond_signal(&cv);
    pthread_mutex_unlock(&mx);
    return id;
}
int big_take(unsigned id, uint16_t *dst, size_t bytes)
{
    pthread_mutex_lock(&mx);
    int r = id == bg_id ? bg_state : -1;
    if (r == 1) {
        if (bg_px) memcpy(dst, bg_px, bytes); else r = -1;
        free(bg_px);
        bg_px = NULL;
    }
    pthread_mutex_unlock(&mx);
    return r;
}
void big_cancel(void)
{
    pthread_mutex_lock(&mx);
    free(bg_px);
    bg_px = NULL;
    bg_pending = 0;
    bg_state = -1;
    bg_id++;
    pthread_mutex_unlock(&mx);
}

static void *worker(void *a)
{
    (void)a;
    setpriority(PRIO_PROCESS, (id_t)syscall(SYS_gettid), 10);
    for (;;) {
        char p[512], al[160], ar[160];
        int thumb = 0, big = 0, art = 0;
        unsigned id = 0;
        pthread_mutex_lock(&mx);
        while (!rq_pending && !bg_pending && !nthq) pthread_cond_wait(&cv, &mx);
        if (rq_pending) {
            memcpy(p, rq_path, sizeof rq_path); memcpy(al, rq_album, sizeof al); memcpy(ar, rq_artist, sizeof ar);
            rq_pending = 0;
        } else if (bg_pending) {
            memcpy(p, bg_path, sizeof bg_path);
            big = 1; art = bg_art; id = bg_id;
            bg_pending = 0;
        } else {                                      /* miniatures : la plus recemment demandee (= visible) d'abord */
            thumb = 1;
            nthq--;
            memcpy(p, thq[nthq].p, sizeof thq[nthq].p); memcpy(al, thq[nthq].al, sizeof al); memcpy(ar, thq[nthq].ar, sizeof ar);
            snprintf(th_cur, sizeof th_cur, "%s", p);
        }
        g_busy = 1;
        pthread_mutex_unlock(&mx);
        uint16_t *px = NULL;
        if (big) px = big_make(art, p); else if (thumb) process_thumb(p, al, ar); else process(p, al, ar);
        pthread_mutex_lock(&mx);
        if (big) {
            if (id == bg_id) { bg_px = px; bg_state = px ? 1 : -1; if (write(g_evfd[1], "b", 1) < 0) {} }
            else free(px);                            /* une autre image a ete demandee entre-temps */
        }
        th_cur[0] = 0;
        pthread_mutex_unlock(&mx);
        g_busy = 0;
    }
    return NULL;
}

void cover_quiesce(int on)
{
    pthread_mutex_lock(&mx);
    g_block = on;
    if (on) { rq_pending = 0; nthq = 0; if (bg_pending) { bg_pending = 0; bg_state = -1; } }
    pthread_mutex_unlock(&mx);
    for (int i = 0; on && g_busy && i < 300; i++) usleep(10000);   /* <= 3 s */
}

static void start_worker(void)
{
    static int started;
    if (started) return;
    started = 1;
    if (pipe(g_evfd) == 0) for (int i = 0; i < 2; i++) { int f = fcntl(g_evfd[i], F_GETFL); fcntl(g_evfd[i], F_SETFL, f | O_NONBLOCK); }
    pthread_t th;
    pthread_create(&th, NULL, worker, NULL);
    pthread_detach(th);
}
int cover_thumb(const char *track_path, const char *album, const char *artist, uint16_t *dst)
{
    char name[160];
    thumb_name(track_path, album ? album : "", artist ? artist : "", name, sizeof name);
    struct stat st;
    if (stat(name, &st) == 0) {
        if (st.st_size == 0) return -1;
        if (st.st_size == TH_PX * TH_PX * 2) {
            FILE *f = fopen(name, "rb");
            int ok = f && fread(dst, 1, st.st_size, f) == (size_t)st.st_size;
            if (f) fclose(f);
            if (ok) return 1;
        }
    }
    if (g_block) return 0;
    start_worker();
    pthread_mutex_lock(&mx);
    int dup = th_cur[0] && !strcmp(th_cur, track_path);
    for (int i = 0; i < nthq && !dup; i++) if (!strcmp(thq[i].p, track_path)) {          /* deja en attente : la remonter en tete */
        char a[400], b[160], c[160];
        memcpy(a, thq[i].p, sizeof a); memcpy(b, thq[i].al, sizeof b); memcpy(c, thq[i].ar, sizeof c);
        memmove(&thq[i], &thq[i + 1], sizeof thq[0] * (nthq - i - 1));
        memcpy(thq[nthq - 1].p, a, sizeof a); memcpy(thq[nthq - 1].al, b, sizeof b); memcpy(thq[nthq - 1].ar, c, sizeof c);
        dup = 1;
    }
    if (!dup) {
        if (nthq == THQ) { memmove(&thq[0], &thq[1], sizeof thq[0] * (THQ - 1)); nthq--; }
        snprintf(thq[nthq].p, sizeof thq[0].p, "%s", track_path);
        snprintf(thq[nthq].al, sizeof thq[0].al, "%s", album ? album : "");
        snprintf(thq[nthq].ar, sizeof thq[0].ar, "%s", artist ? artist : "");
        nthq++;
        pthread_cond_signal(&cv);
    }
    pthread_mutex_unlock(&mx);
    return 0;
}
void cover_request(const char *track_path, const char *album, const char *artist)
{
    if (g_block) return;
    start_worker();
    pthread_mutex_lock(&mx);
    snprintf(rq_path, sizeof rq_path, "%s", track_path);
    snprintf(rq_album, sizeof rq_album, "%s", album ? album : "");
    snprintf(rq_artist, sizeof rq_artist, "%s", artist ? artist : "");
    rq_pending = 1;
    pthread_cond_signal(&cv);
    pthread_mutex_unlock(&mx);
}
