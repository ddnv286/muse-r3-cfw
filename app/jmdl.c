/* jmdl.c : voir jmdl.h. Jamendo : le fichier vient de « tracks/file?action=download » (le service refuse les titres non
 * autorises). Les etiquettes et la pochette sont ecrites a la volee : l'en-tete FLAC est refait avant de recopier le son
 * tel quel (repli MP3 : etiquette ID3v2.3). Serveur DLNA (« dl: ») : le fichier est recopie octet pour octet, avec ses
 * etiquettes ; l'extension vient de son contenu. Apres une coupure, la reception reprend a l'octet suivant. */
#define _GNU_SOURCE
#include "jmdl.h"
#include "subsonic.h"
#include "jamendo.h"
#include "web.h"
#include "i18n.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <unistd.h>
#include <fcntl.h>
#include <errno.h>
#include <pthread.h>
#include <sys/stat.h>
#include <sys/statvfs.h>
#include <sys/resource.h>
#include <dirent.h>

#define QMAX 200
#define SPARE (50ULL * 1024 * 1024)               /* laisse libre sur la carte */
#define PIC_MAX (700 * 1024)

typedef struct { uint32_t id; int trackno, year; char title[128], artist[96], album[96], cover[128], page[64], url[300]; } item_t;   /* url : DLNA, ou « nv:<genre>:<id> » ; vide : Jamendo */
static int is_nv(const item_t *it) { return !strncmp(it->url, "nv:", 3); }

static pthread_mutex_t mx = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t cv = PTHREAD_COND_INITIALIZER;
static item_t *q;
static int nq, busy, started, stop_req;
static int total, done, failed, added, pct, finished;
static char cur_title[96], errmsg[160];
static int err_new;
static webcancel_t cancel = {0, -1};

/* ------------------------------------------------------------------ noms de fichiers (carte en vfat) */
static void component(const char *in, char *out, size_t n)
{
    size_t k = 0;
    if (n > 90) n = 90;
    for (const unsigned char *p = (const unsigned char *)in; *p; p++) {
        if (k + 5 >= n && (*p & 0xc0) != 0x80) break;          /* ne coupe pas un caractere UTF-8 */
        if (k + 2 >= n) break;
        if (*p < 0x20 || strchr("/\\:*?\"<>|", *p)) { if (k && out[k - 1] != ' ') out[k++] = ' '; continue; }
        if (!k && (*p == ' ' || *p == '.')) continue;
        out[k++] = (char)*p;
    }
    while (k && (out[k - 1] == ' ' || out[k - 1] == '.')) k--;
    out[k] = 0;
    if (!k) snprintf(out, n, "Inconnu");
}
/* dossier de telechargement : « Jamendo » par defaut, un nom (ou un chemin) relatif a la carte au choix de l'utilisateur */
static pthread_mutex_t rmx = PTHREAD_MUTEX_INITIALIZER;
static char dl_root[160] = DL_ROOT;
#define SD_ROOT "/mnt/sd_0"
void dl_set_dir(const char *rel)
{
    char out[160] = SD_ROOT;
    size_t l = strlen(out);
    char tmp[96];
    snprintf(tmp, sizeof tmp, "%s", rel ? rel : "");
    char *sv, *c;
    int parts = 0;
    for (c = strtok_r(tmp, "/", &sv); c && parts < 3; c = strtok_r(NULL, "/", &sv)) {     /* trois niveaux au plus */
        char comp[64];
        if (!strcmp(c, ".") || !strcmp(c, "..")) continue;
        component(c, comp, sizeof comp);
        if (!strcmp(comp, "Inconnu") && strcmp(c, "Inconnu")) continue;
        l += (size_t)snprintf(out + l, sizeof out - l, "/%s", comp);
        parts++;
    }
    if (!parts) snprintf(out, sizeof out, "%s", DL_ROOT);
    pthread_mutex_lock(&rmx);
    snprintf(dl_root, sizeof dl_root, "%s", out);
    pthread_mutex_unlock(&rmx);
}
void dl_get_dir(char *out, size_t n)                       /* relatif a la carte */
{
    pthread_mutex_lock(&rmx);
    snprintf(out, n, "%s", dl_root + strlen(SD_ROOT) + 1);
    pthread_mutex_unlock(&rmx);
}
static void root_copy(char *out, size_t n)
{
    pthread_mutex_lock(&rmx);
    snprintf(out, n, "%s", dl_root);
    pthread_mutex_unlock(&rmx);
}
static void mkdir_p(const char *path)
{
    char t[200];
    snprintf(t, sizeof t, "%s", path);
    for (char *p = t + strlen(SD_ROOT) + 1; *p; p++)
        if (*p == '/') { *p = 0; mkdir(t, 0755); *p = '/'; }
    mkdir(t, 0755);
}
static void dest(const item_t *it, char *dir_a, char *dir_b, char *file, size_t n, const char *ext)
{
    char a[96], b[96], t[96];
    component(it->artist, a, sizeof a);
    component(it->album[0] ? it->album : "Titres", b, sizeof b);
    component(it->title, t, sizeof t);
    char root[160];
    if (it->url[0]) snprintf(root, sizeof root, "%s", is_nv(it) ? NV_ROOT : NET_ROOT);
    else root_copy(root, sizeof root);
    snprintf(dir_a, n, "%s/%s", root, a);
    snprintf(dir_b, n, "%s/%s", dir_a, b);
    if (it->trackno > 0) snprintf(file, n, "%s/%02d - %s.%s", dir_b, it->trackno, t, ext);
    else snprintf(file, n, "%s/%s.%s", dir_b, t, ext);
}
static const char *const NET_EXT[] = {"flac", "mp3", "wav", "m4a", "aac", "ogg", "opus", "wma", "aiff", "ape", "dsf", "dff"};
/* fichier de reseau : l'extension n'est connue qu'apres reception, on cherche le meme nom sous toutes */
static int net_find(const item_t *it, char *out, size_t n)
{
    char a[400], b[400], f[400];
    dest(it, a, b, f, sizeof f, "");
    const char *base = strrchr(f, '/') + 1;                 /* « NN - Titre. » */
    size_t l = strlen(base);
    DIR *d = opendir(b);
    struct dirent *e;
    int found = 0;
    while (d && !found && (e = readdir(d))) {
        if (strncasecmp(e->d_name, base, l)) continue;
        for (unsigned k = 0; k < sizeof NET_EXT / sizeof *NET_EXT; k++) found |= !strcasecmp(e->d_name + l, NET_EXT[k]);
        if (found && out) snprintf(out, n, "%s/%s", b, e->d_name);
    }
    if (d) closedir(d);
    return found;
}
static int net_on_card(const item_t *it) { return net_find(it, NULL, 0); }
static int on_card(const item_t *it)
{
    char a[400], b[400], f[400];
    struct stat st;
    if (it->url[0]) return net_on_card(it);
    dest(it, a, b, f, sizeof f, "flac");
    if (!stat(f, &st)) return 1;
    dest(it, a, b, f, sizeof f, "mp3");
    return !stat(f, &st);
}
static void item_of(const lib_t *l, int i, item_t *it)
{
    const track_t *t = &l->tr[i];
    memset(it, 0, sizeof *it);
    const char *path = LS(l, t->path);
    if ((!strncmp(path, "dl:", 3) || !strncmp(path, "nv:", 3)) && strlen(path) > 5) {
        snprintf(it->url, sizeof it->url, "%s", path[0] == 'n' ? path : path + 5);    /* « dl:f:http://... » */
        uint32_t h = 2166136261u;                             /* sert seulement a ne pas mettre deux fois en file */
        for (const char *p = it->url; *p; p++) h = (h ^ (unsigned char)*p) * 16777619u;
        it->id = h | 1;
    } else it->id = (uint32_t)strtoul(path + 3, NULL, 10);
    it->trackno = t->trackno;
    it->year = t->year;
    snprintf(it->title, sizeof it->title, "%s", LS(l, t->title));
    snprintf(it->artist, sizeof it->artist, "%s", LS(l, t->artist));
    snprintf(it->album, sizeof it->album, "%s", LS(l, t->album));
    snprintf(it->cover, sizeof it->cover, "%s", LS(l, t->genre));
    if (!it->url[0]) snprintf(it->page, sizeof it->page, "%s", LS(l, t->aartist));
}

int dl_card_path(const otrack_t *o, char *out, size_t n)
{
    lib_t *l = lib_online(o, 1);
    if (!l) return 0;
    item_t it;
    item_of(l, 0, &it);
    lib_unref(l);
    return it.url[0] && net_find(&it, out, n);
}

/* ------------------------------------------------------------------ source : reprise automatique */
typedef struct { char url[320]; web_t *w; long long got, len; int status; } src_t;

static int src_open(src_t *s)
{
    webresp_t r;
    memset(&r, 0, sizeof r);
    s->w = web_open(s->url, s->got, 0, &r, &cancel);
    s->status = r.status;
    if (!s->w) return -1;
    if (s->got && r.status != 206) { web_close(s->w); s->w = NULL; return -1; }
    if (!s->got) s->len = r.length;
    return 0;
}
/* lit exactement n octets sauf en fin de fichier ; -1 si la source est perdue */
static long src_read(src_t *s, void *buf, long n)
{
    long have = 0;
    int tries = 0;
    while (have < n) {
        if (stop_req) return -1;
        if (!s->w) {
            if (tries >= 6) return -1;
            sleep(tries < 3 ? 2 : 5);
            tries++;
            if (src_open(s)) continue;
        }
        while (web_held() && !stop_req) usleep(100000);          /* l'ecoute en cours passe d'abord */
        if (web_is_live()) usleep(100000);                         /* radio : environ 160 Ko/s au plus */
        int k = web_read(s->w, (char *)buf + have, (int)(n - have > 16384 ? 16384 : n - have));
        if (k > 0) { have += k; s->got += k; tries = 0; continue; }
        web_close(s->w);
        s->w = NULL;
        if (s->len > 0 ? s->got >= s->len : k == 0) break;          /* fin du fichier */
    }
    return have;
}

/* ------------------------------------------------------------------ etiquettes */
typedef struct { unsigned char *p; size_t n, cap; int fail; } buf_t;
static void put(buf_t *b, const void *d, size_t n)
{
    if (b->n + n > b->cap) {
        size_t cap = (b->cap + n) * 2;
        unsigned char *p = realloc(b->p, cap);
        if (!p) { b->fail = 1; return; }
        b->p = p; b->cap = cap;
    }
    memcpy(b->p + b->n, d, n);
    b->n += n;
}
static void put32le(buf_t *b, uint32_t v) { unsigned char c[4] = {v, v >> 8, v >> 16, v >> 24}; put(b, c, 4); }
static void put32be(buf_t *b, uint32_t v) { unsigned char c[4] = {v >> 24, v >> 16, v >> 8, v}; put(b, c, 4); }
static void comment(buf_t *b, int *count, const char *key, const char *val)
{
    if (!val[0]) return;
    put32le(b, (uint32_t)(strlen(key) + 1 + strlen(val)));
    put(b, key, strlen(key));
    put(b, "=", 1);
    put(b, val, strlen(val));
    (*count)++;
}
static const char *mime_of(const unsigned char *pic, size_t n)
{
    if (n > PIC_MAX) return NULL;
    if (n > 4 && pic[0] == 0xff && pic[1] == 0xd8) return "image/jpeg";
    if (n > 8 && !memcmp(pic, "\x89PNG", 4)) return "image/png";
    return NULL;
}
static void tags_flac(const item_t *it, buf_t *vc)
{
    static const char vendor[] = "Tierce CF";
    buf_t c = {0};
    int count = 0;
    char num[16], year[16];
    snprintf(num, sizeof num, "%d", it->trackno);
    snprintf(year, sizeof year, "%d", it->year);
    comment(&c, &count, "TITLE", it->title);
    comment(&c, &count, "ARTIST", it->artist);
    comment(&c, &count, "ALBUMARTIST", it->artist);
    comment(&c, &count, "ALBUM", it->album);
    if (it->trackno > 0) comment(&c, &count, "TRACKNUMBER", num);
    if (it->year > 0) comment(&c, &count, "DATE", year);
    comment(&c, &count, "COMMENT", "Jamendo");
    comment(&c, &count, "CONTACT", it->page);              /* attribution : la page donne aussi la licence */
    put32le(vc, sizeof vendor - 1);
    put(vc, vendor, sizeof vendor - 1);
    put32le(vc, (uint32_t)count);
    put(vc, c.p, c.n);
    vc->fail |= c.fail;
    free(c.p);
}
static void block(FILE *f, int type, int last, const void *d, size_t n)
{
    unsigned char h[4] = {(unsigned char)(type | (last ? 0x80 : 0)), n >> 16, n >> 8, n};
    fwrite(h, 1, 4, f);
    fwrite(d, 1, n, f);
}
/* recopie l'en-tete FLAC en remplacant etiquettes et pochette ; 0 ok */
static int flac_header(src_t *s, FILE *f, const item_t *it, const unsigned char *pic, size_t npic)
{
    unsigned char h[4], *keep[2] = {NULL, NULL};
    size_t nkeep[2] = {0, 0};
    int rc = -1;
    if (src_read(s, h, 4) != 4 || memcmp(h, "fLaC", 4)) return -1;
    for (int last = 0, k = 0; !last && k < 64; k++) {
        if (src_read(s, h, 4) != 4) goto out;
        last = h[0] & 0x80;
        int type = h[0] & 0x7f;
        long n = (long)h[1] << 16 | h[2] << 8 | h[3];
        unsigned char *d = malloc((size_t)n + 1);
        if (!d || src_read(s, d, n) != n) { free(d); goto out; }
        int slot = type == 0 ? 0 : type == 3 ? 1 : -1;       /* STREAMINFO et table d'acces */
        if (slot >= 0 && !keep[slot]) { keep[slot] = d; nkeep[slot] = (size_t)n; }
        else free(d);
    }
    if (!keep[0] || nkeep[0] != 34) goto out;
    buf_t vc = {0}, pb = {0};
    tags_flac(it, &vc);
    const char *mime = pic ? mime_of(pic, npic) : NULL;
    if (mime) {
        put32be(&pb, 3);                                    /* pochette avant */
        put32be(&pb, (uint32_t)strlen(mime));
        put(&pb, mime, strlen(mime));
        for (int i = 0; i < 5; i++) put32be(&pb, 0);        /* description vide, dimensions non precisees */
        put32be(&pb, (uint32_t)npic);
        put(&pb, pic, npic);
    }
    int with_pic = mime && !pb.fail;
    if (!vc.fail) {
        fwrite("fLaC", 1, 4, f);
        block(f, 0, 0, keep[0], nkeep[0]);
        if (keep[1]) block(f, 3, 0, keep[1], nkeep[1]);
        block(f, 4, !with_pic, vc.p, vc.n);
        if (with_pic) block(f, 6, 1, pb.p, pb.n);
        rc = ferror(f) ? -1 : 0;
    }
    free(vc.p); free(pb.p);
out:
    free(keep[0]); free(keep[1]);
    return rc;
}
/* texte ID3v2.3 en UTF-16 avec indicateur d'ordre */
static void utf16(buf_t *b, const char *s)
{
    unsigned char bom[3] = {1, 0xff, 0xfe};
    put(b, bom, 3);
    for (const unsigned char *p = (const unsigned char *)s; *p;) {
        uint32_t c = *p++;
        int more = c >= 0xf0 ? 3 : c >= 0xe0 ? 2 : c >= 0xc0 ? 1 : 0;
        if (more) c &= 0x3f >> more;
        while (more-- > 0 && (*p & 0xc0) == 0x80) c = c << 6 | (*p++ & 0x3f);
        uint16_t u[2];
        int n = 1;
        if (c >= 0x10000) { c -= 0x10000; u[0] = (uint16_t)(0xd800 | c >> 10); u[1] = (uint16_t)(0xdc00 | (c & 0x3ff)); n = 2; }
        else u[0] = (uint16_t)c;
        for (int i = 0; i < n; i++) { unsigned char le[2] = {u[i] & 0xff, u[i] >> 8}; put(b, le, 2); }
    }
}
static void frame(buf_t *tag, const char *id, const buf_t *body)
{
    if (body->fail) return;
    put(tag, id, 4);
    put32be(tag, (uint32_t)body->n);
    put(tag, "\0\0", 2);
    put(tag, body->p, body->n);
}
static void text_frame(buf_t *tag, const char *id, const char *s)
{
    if (!s[0]) return;
    buf_t b = {0};
    utf16(&b, s);
    frame(tag, id, &b);
    free(b.p);
}
static int mp3_header(src_t *s, FILE *f, const item_t *it, const unsigned char *pic, size_t npic)
{
    unsigned char h[10], skip[4096];
    if (src_read(s, h, 10) != 10) return -1;
    long old = 0;
    int had = !memcmp(h, "ID3", 3);
    if (had) old = ((long)(h[6] & 0x7f) << 21 | (h[7] & 0x7f) << 14 | (h[8] & 0x7f) << 7 | (h[9] & 0x7f)) + (h[5] & 0x10 ? 10 : 0);
    buf_t tag = {0};
    char num[16], year[16];
    snprintf(num, sizeof num, "%d", it->trackno);
    snprintf(year, sizeof year, "%d", it->year);
    text_frame(&tag, "TIT2", it->title);
    text_frame(&tag, "TPE1", it->artist);
    text_frame(&tag, "TPE2", it->artist);
    text_frame(&tag, "TALB", it->album);
    if (it->trackno > 0) text_frame(&tag, "TRCK", num);
    if (it->year > 0) text_frame(&tag, "TYER", year);
    const char *mime = pic ? mime_of(pic, npic) : NULL;
    if (mime && npic <= PIC_MAX) {
        buf_t a = {0};
        put(&a, "\0", 1);
        put(&a, mime, strlen(mime) + 1);
        put(&a, "\3\0", 2);                                 /* pochette avant, description vide */
        put(&a, pic, npic);
        frame(&tag, "APIC", &a);
        free(a.p);
    }
    if (!tag.fail) {
        unsigned char id[10] = {'I', 'D', '3', 3, 0, 0, (tag.n >> 21) & 0x7f, (tag.n >> 14) & 0x7f, (tag.n >> 7) & 0x7f, tag.n & 0x7f};
        fwrite(id, 1, 10, f);
        fwrite(tag.p, 1, tag.n, f);
    }
    free(tag.p);
    while (old > 0) {
        long k = old > (long)sizeof skip ? (long)sizeof skip : old;
        if (src_read(s, skip, k) != k) return -1;
        old -= k;
    }
    if (!had) fwrite(h, 1, 10, f);
    return ferror(f) ? -1 : 0;
}

/* ------------------------------------------------------------------ un titre */
static unsigned char *pic;
static size_t npic;
static char pic_url[128];

static void fetch_picture(const item_t *it)
{
    if (!strcmp(it->cover, pic_url) && pic) return;
    free(pic);
    pic = NULL; npic = 0;
    snprintf(pic_url, sizeof pic_url, "%s", it->cover);
    if (strncmp(it->cover, "https://", 8)) return;
    char url[160];
    const char *w = strstr(it->cover, "width=300");
    if (w) snprintf(url, sizeof url, "%.*swidth=500%s", (int)(w - it->cover), it->cover, w + 9);
    else snprintf(url, sizeof url, "%s", it->cover);
    pic = web_get(url, PIC_MAX, &npic, &cancel);
}
static void fail(const char *why, const item_t *it)
{
    pthread_mutex_lock(&mx);
    snprintf(errmsg, sizeof errmsg, "%s : %.60s", tr(why), it->title);
    err_new = 1;
    pthread_mutex_unlock(&mx);
    L("telechargement : %s (titre %u)", why, it->id);
}
/* recopie la suite de la source dans f */
static int copy_rest(src_t *s, FILE *f)
{
    unsigned char *buf = malloc(32768);
    off_t synced = 0;
    int ok = buf != NULL;
    while (ok) {
        long n = src_read(s, buf, 32768);
        if (n < 0) { ok = 0; break; }
        if (n && fwrite(buf, 1, (size_t)n, f) != (size_t)n) { ok = 0; break; }
        pthread_mutex_lock(&mx);
        if (s->len > 0) pct = (int)(s->got * 100 / s->len);
        pthread_mutex_unlock(&mx);
        off_t at = ftello(f);
        if (at - synced > 1024 * 1024) {                   /* ecrit au fil de l'eau : la memoire cache reste petite */
            fflush(f);
            fdatasync(fileno(f));
            posix_fadvise(fileno(f), 0, at, POSIX_FADV_DONTNEED);
            synced = at;
        }
        if (n < 32768) break;
    }
    free(buf);
    return ok;
}
/* ferme source et fichier ; complet : le .part prend son nom, sinon tout est efface. 1 si le fichier est la */
static int finish(src_t *s, FILE *f, int ok, const char *part, const char *file, const char *dir_a, const char *dir_b)
{
    if (s->w) web_close(s->w);
    s->w = NULL;
    if (ok && s->len > 0 && s->got < s->len) ok = 0;
    if (f) {
        if (ok) ok = !fflush(f) && !fsync(fileno(f));
        ok = !fclose(f) && ok;
    }
    if (ok) ok = !rename(part, file);
    if (!ok) {
        unlink(part);
        rmdir(dir_b);                                      /* ne reussit que s'ils sont vides */
        rmdir(dir_a);
    }
    return ok;
}
static int card_full(const char *dir, long long len)
{
    struct statvfs v;
    return !statvfs(dir, &v) && (unsigned long long)v.f_bavail * v.f_frsize < SPARE + (len > 0 ? (unsigned long long)len : 0);
}

/* ------------------------------------------------------------------ un fichier du reseau local */
/* extension d'apres les premiers octets (n >= 12) ; NULL : ce n'est pas un fichier audio connu */
static const char *net_ext(const unsigned char *h, long n, const char *url)
{
    if (n < 12) return NULL;
    if (!memcmp(h, "fLaC", 4)) return "flac";
    if (!memcmp(h, "RIFF", 4) && !memcmp(h + 8, "WAVE", 4)) return "wav";
    if (!memcmp(h, "OggS", 4)) return n >= 36 && !memcmp(h + 28, "OpusHead", 8) ? "opus" : "ogg";
    if (!memcmp(h, "FORM", 4) && !memcmp(h + 8, "AIF", 3)) return "aiff";
    if (!memcmp(h + 4, "ftyp", 4)) return "m4a";
    if (!memcmp(h, "\x30\x26\xB2\x75", 4)) return "wma";
    if (!memcmp(h, "MAC ", 4)) return "ape";
    if (!memcmp(h, "DSD ", 4)) return "dsf";
    if (!memcmp(h, "FRM8", 4)) return "dff";
    if (h[0] == 0xff && (h[1] & 0xf6) == 0xf0) return "aac";      /* ADTS */
    const char *q = url + strcspn(url, "?#");
    if (!memcmp(h, "ID3", 3)) {                             /* etiquette devant : l'adresse aide a trancher */
        if (q - url > 4 && !strncasecmp(q - 4, ".aac", 4)) return "aac";
        if (q - url > 5 && !strncasecmp(q - 5, ".flac", 5)) return "flac";
        return "mp3";
    }
    if (h[0] == 0xff && (h[1] & 0xe0) == 0xe0) return "mp3";
    return NULL;
}
/* pochette annoncee par le serveur : posee a cote (une image deja la, ou integree au fichier, passe avant) */
static void net_cover(const item_t *it, const char *dir)
{
    static const char *const names[] = {"cover.jpg", "cover.png", "folder.jpg", "folder.png"};
    char p[420];
    struct stat st;
    char url[600];
    if (!it->album[0]) return;                              /* sans album, le dossier mele des titres sans rapport */
    if (!strncmp(it->cover, "nv:", 3)) { if (nv_cover_url(it->cover + 3, 600, url, sizeof url)) return; }
    else if (!strncmp(it->cover, "http://", 7)) snprintf(url, sizeof url, "%s", it->cover);
    else return;
    for (unsigned k = 0; k < 4; k++) {
        snprintf(p, sizeof p, "%s/%s", dir, names[k]);
        if (!stat(p, &st)) return;
    }
    size_t n = 0;
    unsigned char *d = web_get(url, PIC_MAX, &n, &cancel);
    const char *mime = d ? mime_of(d, n) : NULL;
    if (mime) {
        snprintf(p, sizeof p, "%s/cover.%s", dir, strcmp(mime, "image/png") ? "jpg" : "png");
        FILE *f = fopen(p, "wb");
        if (f) {
            int ok = fwrite(d, 1, n, f) == n;
            if (fclose(f) || !ok) unlink(p);
        }
    }
    free(d);
}
static int fetch_net(const item_t *it)
{
    char dir_a[400], dir_b[400], file[400], part[420];
    unsigned char head[64];
    src_t s;
    memset(&s, 0, sizeof s);
    const char *hint = it->url;                              /* aide a reconnaitre un fichier a etiquette devant */
    if (is_nv(it)) {                                         /* le fichier d'origine, par « download » */
        if (nv_download_url(it->url + 5, s.url, sizeof s.url)) { fail(N_("Navidrome non configure"), it); return -1; }
        hint = it->url[3] == 'f' ? "x.flac" : "x";
    } else snprintf(s.url, sizeof s.url, "%s", it->url);
    for (int t = 0; t < 3 && !s.w && !stop_req; t++) {
        if (!src_open(&s)) break;
        if (s.status >= 400 && s.status < 500) break;
        sleep(2);
    }
    if (!s.w) { if (!stop_req) fail(s.status >= 400 && s.status < 500 ? N_("refuse par le serveur") : N_("serveur injoignable"), it); return -1; }
    long got = src_read(&s, head, sizeof head);
    const char *ext = net_ext(head, got, hint);
    if (!ext || s.len > 0xfffffffeLL) {
        if (s.w) web_close(s.w);
        if (!stop_req) fail(ext ? N_("fichier trop gros pour la carte") : got < 0 ? N_("serveur injoignable") : N_("format non reconnu"), it);
        return -1;
    }
    mkdir_p(is_nv(it) ? NV_ROOT : NET_ROOT);
    dest(it, dir_a, dir_b, file, sizeof file, ext);
    mkdir(dir_a, 0755);
    mkdir(dir_b, 0755);
    if (card_full(dir_b, s.len)) {
        web_close(s.w);
        fail(N_("carte pleine"), it);
        return -1;
    }
    snprintf(part, sizeof part, "%s.part", file);
    FILE *f = fopen(part, "wb");
    int ok = f && fwrite(head, 1, (size_t)got, f) == (size_t)got;
    if (ok && got == (long)sizeof head) ok = copy_rest(&s, f);
    long long size = s.got;
    if (!finish(&s, f, ok, part, file, dir_a, dir_b)) {
        if (!stop_req) fail(N_("echec du telechargement"), it);
        return -1;
    }
    net_cover(it, dir_b);
    L("telechargement : %s, %lld Ko (%s)", is_nv(it) ? "navidrome" : "reseau", size / 1024, ext);
    return 0;
}

/* 0 : sur la carte ; -1 : echec */
static int fetch_one(const item_t *it)
{
    char dir_a[400], dir_b[400], file[400], part[420], id[16];
    if (on_card(it)) return 0;
    if (it->url[0]) return fetch_net(it);
    snprintf(id, sizeof id, "%u", it->id);
    src_t s;
    memset(&s, 0, sizeof s);
    int mp3 = 0;
    if (jm_file_url(id, 0, 1, s.url, sizeof s.url)) { fail(N_("identifiant absent"), it); return -1; }
    for (int t = 0; t < 3 && !s.w && !stop_req; t++) {
        if (!src_open(&s)) break;
        if (s.status >= 400 && s.status < 500 && !mp3) { mp3 = 1; jm_file_url(id, 1, 1, s.url, sizeof s.url); t = -1; continue; }
        sleep(2);
    }
    if (!s.w) { if (!stop_req) fail(s.status >= 400 && s.status < 500 ? N_("refuse par Jamendo") : N_("service injoignable"), it); return -1; }
    fetch_picture(it);
    { char root[160]; root_copy(root, sizeof root); mkdir_p(root); }
    dest(it, dir_a, dir_b, file, sizeof file, mp3 ? "mp3" : "flac");
    mkdir(dir_a, 0755);
    mkdir(dir_b, 0755);
    if (card_full(dir_b, s.len)) {
        web_close(s.w);
        fail(N_("carte pleine"), it);
        return -1;
    }
    snprintf(part, sizeof part, "%s.part", file);
    FILE *f = fopen(part, "wb");
    int ok = f != NULL;
    if (ok) ok = !(mp3 ? mp3_header : flac_header)(&s, f, it, pic, npic);
    if (ok) ok = copy_rest(&s, f);
    if (!finish(&s, f, ok, part, file, dir_a, dir_b)) {
        if (!stop_req) fail(N_("echec du telechargement"), it);
        return -1;
    }
    L("telechargement : titre %u, %lld Ko%s", it->id, (long long)(s.got / 1024), mp3 ? " (MP3)" : "");
    return 0;
}

static void *worker(void *arg)
{
    (void)arg;
    setpriority(PRIO_PROCESS, 0, 10);                      /* ce fil seulement (Linux) : ne gene ni l'ecran ni le son */
    pthread_mutex_lock(&mx);
    for (;;) {
        while (!nq) pthread_cond_wait(&cv, &mx);
        item_t it = q[0];
        busy = 1;
        pct = 0;
        cancel.stop = 0;
        snprintf(cur_title, sizeof cur_title, "%.90s", it.title);
        pthread_mutex_unlock(&mx);
        int rc = fetch_one(&it);
        pthread_mutex_lock(&mx);
        busy = 0;
        if (!stop_req && nq) {
            memmove(q, q + 1, sizeof *q * (size_t)(--nq));
            done++;
            if (rc) failed++; else added++;
        } else {
            nq = 0;
            stop_req = 0;
        }
        if (!nq) {
            finished = added;
            total = done = failed = added = 0;
            free(q); q = NULL;
            free(pic); pic = NULL; pic_url[0] = 0;
        }
        pthread_cond_broadcast(&cv);
    }
    return NULL;
}

/* ------------------------------------------------------------------ interface */
static int queued(uint32_t id)                             /* mx tenu */
{
    for (int i = 0; i < nq; i++) if (q[i].id == id) return 1;
    return 0;
}
int dl_add(const lib_t *l, const int *idx, int n)
{
    int taken = 0;
    for (int i = 0; i < n; i++) {
        const track_t *t = &l->tr[idx[i]];
        if (!trk_can_dl(LS(l, t->path), t->pad)) continue;
        item_t it;
        item_of(l, idx[i], &it);
        if (!it.id || on_card(&it)) continue;
        pthread_mutex_lock(&mx);
        if (!q) q = malloc(sizeof *q * QMAX);
        if (q && nq < QMAX && !queued(it.id) && !stop_req) {
            q[nq++] = it;
            total++;
            taken++;
        }
        if (!started) {
            pthread_t th;
            pthread_attr_t at;
            pthread_attr_init(&at);
            pthread_attr_setdetachstate(&at, PTHREAD_CREATE_DETACHED);
            pthread_attr_setstacksize(&at, 256 * 1024);
            started = pthread_create(&th, &at, worker, NULL) == 0;
            pthread_attr_destroy(&at);
        }
        pthread_cond_broadcast(&cv);
        pthread_mutex_unlock(&mx);
    }
    return taken;
}
void dl_status(dlstat_t *s)
{
    pthread_mutex_lock(&mx);
    s->active = nq > 0 && !stop_req;
    s->done = done;
    s->total = total;
    s->failed = failed;
    s->pct = pct;
    snprintf(s->title, sizeof s->title, "%s", cur_title);
    pthread_mutex_unlock(&mx);
}
void dl_cancel(void)
{
    pthread_mutex_lock(&mx);
    if (busy) {
        stop_req = 1;
        web_abort(&cancel);
    } else if (nq) {
        nq = 0;
        finished = added;
        total = done = failed = added = 0;
    }
    pthread_mutex_unlock(&mx);
}
void dl_stop_wait(void)
{
    dl_cancel();
    for (int i = 0; i < 500; i++) {
        pthread_mutex_lock(&mx);
        int b = busy;
        pthread_mutex_unlock(&mx);
        if (!b) return;
        usleep(10000);
    }
    L("telechargement : arret non confirme");
}
int dl_take_finished(void)
{
    pthread_mutex_lock(&mx);
    int r = finished;
    finished = 0;
    pthread_mutex_unlock(&mx);
    return r;
}
const char *dl_error(void)
{
    static char out[160];
    pthread_mutex_lock(&mx);
    int n = err_new;
    err_new = 0;
    if (n) memcpy(out, errmsg, sizeof out);
    pthread_mutex_unlock(&mx);
    return n ? out : NULL;
}
int dl_state(const lib_t *l, int i)
{
    if (!lib_is_online(LS(l, l->tr[i].path))) return 0;
    item_t it;
    item_of(l, i, &it);
    pthread_mutex_lock(&mx);
    int w = queued(it.id);
    pthread_mutex_unlock(&mx);
    return w ? 1 : on_card(&it) ? 2 : 0;
}
