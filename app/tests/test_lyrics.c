/* test_lyrics.c : tests hote (gcc) de lyrics.c ; main renvoie le nombre d'echecs. */
#include "../lyrics.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int fails;
#define CHECK(c) do { if (!(c)) { fails++; printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); } } while (0)

static int P(const char *s, lyr_t *l) { return lyr_parse(s, strlen(s), l); }
static int T(const lyr_t *l, int i, uint32_t ms, const char *txt)
{
    return i >= 0 && i < l->n && l->lines[i].t_ms == ms && !strcmp(l->lines[i].text, txt);
}

static void test_synced_basic(void)
{
    lyr_t l;
    CHECK(P("[00:12.34]Hello\n[00:05.00]First\n", &l) == 0);
    CHECK(l.synced == 1 && l.n == 2);
    CHECK(T(&l, 0, 5000, "First") && T(&l, 1, 12340, "Hello"));
    lyr_free(&l);
}

static void test_multi_tags(void)
{
    lyr_t l;
    CHECK(P("[00:01.00][00:03.50]Chorus\n[00:02.00]Verse", &l) == 0);
    CHECK(l.synced == 1 && l.n == 3);
    CHECK(T(&l, 0, 1000, "Chorus") && T(&l, 1, 2000, "Verse") && T(&l, 2, 3500, "Chorus"));
    lyr_free(&l);
}

static void test_time_formats(void)
{
    lyr_t l;
    CHECK(P("[1:02.5]a\n[01:02]b\n[01:02.123]c\n[01:02:50]d\n[123:00.00]e", &l) == 0);
    CHECK(l.n == 5);
    /* tri stable : 62000(b) 62123(c) 62500(a) 62500(d) 7380000(e) */
    CHECK(T(&l, 0, 62000, "b") && T(&l, 1, 62123, "c") && T(&l, 2, 62500, "a"));
    CHECK(T(&l, 3, 62500, "d") && T(&l, 4, 7380000, "e"));
    lyr_free(&l);
}

static void test_offset(void)
{
    lyr_t l;
    CHECK(P("[offset:+500]\n[00:01.00]A\n[00:02.00]B", &l) == 0);
    CHECK(l.n == 2 && T(&l, 0, 500, "A") && T(&l, 1, 1500, "B"));
    lyr_free(&l);
    CHECK(P("[offset:-250]\n[00:00.10]A\n[00:01.00]B", &l) == 0);
    CHECK(l.n == 2 && T(&l, 0, 350, "A") && T(&l, 1, 1250, "B"));
    lyr_free(&l);
    CHECK(P("[offset:+5000]\n[00:01.00]A\n[00:02.00]B", &l) == 0);
    CHECK(l.n == 2 && T(&l, 0, 0, "A") && T(&l, 1, 0, "B"));
    lyr_free(&l);
}

static void test_headers_ignored(void)
{
    lyr_t l;
    CHECK(P("[ar:X]\n[ti:Y]\n[00:01.00]A\n[00:02.00]B", &l) == 0);
    CHECK(l.synced == 1 && l.n == 2 && T(&l, 0, 1000, "A") && T(&l, 1, 2000, "B"));
    lyr_free(&l);
}

static void test_word_tags_stripped(void)
{
    lyr_t l;
    CHECK(P("[00:01.00]<00:01.00>Hel<00:01.50>lo\n[00:02.00]x", &l) == 0);
    CHECK(l.n == 2 && T(&l, 0, 1000, "Hello") && T(&l, 1, 2000, "x"));
    lyr_free(&l);
}

static void check_basic_shape(const char *s)
{
    lyr_t l;
    CHECK(P(s, &l) == 0);
    CHECK(l.synced == 1 && l.n == 2);
    CHECK(T(&l, 0, 1000, "A") && T(&l, 1, 2000, "B"));
    lyr_free(&l);
}

static void test_line_endings(void)
{
    check_basic_shape("[00:01.00]A\n[00:02.00]B\n");
    check_basic_shape("[00:01.00]A\r\n[00:02.00]B\r\n");
    check_basic_shape("[00:01.00]A\r[00:02.00]B\r");
    check_basic_shape("\xEF\xBB\xBF[00:01.00]A\n[00:02.00]B\n");
}

static void test_gap_line_kept(void)
{
    lyr_t l;
    CHECK(P("[00:01.00]A\n[00:02.00]\n[00:03.00]B", &l) == 0);
    CHECK(l.synced == 1 && l.n == 3);
    CHECK(T(&l, 0, 1000, "A") && T(&l, 1, 2000, "") && T(&l, 2, 3000, "B"));
    lyr_free(&l);
}

static void test_stable_order(void)
{
    lyr_t l;
    CHECK(P("[00:01.00]X\n[00:01.00]Y", &l) == 0);
    CHECK(l.n == 2 && T(&l, 0, 1000, "X") && T(&l, 1, 1000, "Y"));
    lyr_free(&l);
}

static void test_single_tag_is_static(void)
{
    lyr_t l;
    CHECK(P("[00:01.00]A\nB\nC", &l) == 0);
    CHECK(l.synced == 0 && l.n == 3);
    CHECK(T(&l, 0, 0, "[00:01.00]A") && T(&l, 1, 0, "B") && T(&l, 2, 0, "C"));
    lyr_free(&l);
}

static void test_static_blank_lines(void)
{
    lyr_t l;
    CHECK(P("A\n\nB", &l) == 0);
    CHECK(l.synced == 0 && l.n == 3);
    CHECK(T(&l, 0, 0, "A") && T(&l, 1, 0, "") && T(&l, 2, 0, "B"));
    lyr_free(&l);
}

static void test_static_long_line(void)
{
    lyr_t l;
    char *s = malloc(60000 + 1);
    memset(s, 'a', 60000);
    s[60000] = 0;
    CHECK(lyr_parse(s, 60000, &l) == 0);
    CHECK(l.synced == 0 && l.n == 1 && strlen(l.lines[0].text) == 60000);
    lyr_free(&l);
    /* au-dela de LYR_MAX : tronque, jamais de debordement */
    char *big = malloc(100000);
    memset(big, 'b', 100000);
    CHECK(lyr_parse(big, 100000, &l) == 0);
    CHECK(l.n == 1 && strlen(l.lines[0].text) == LYR_MAX - 1);
    lyr_free(&l);
    free(big);
    free(s);
}

static void test_none(void)
{
    static const char *const in[] = { "", "  \n\n", "[ar:X]\n[ti:Y]", "[00:01.00]\n[00:02.00]  " };
    for (unsigned i = 0; i < sizeof in / sizeof *in; i++) {
        lyr_t l;
        memset(&l, 0xAB, sizeof l);
        CHECK(P(in[i], &l) == -1);
        CHECK(l.n == 0 && l.lines == NULL && l.buf == NULL && l.synced == 0);
        lyr_free(&l);
    }
}

static void test_line_at(void)
{
    lyr_t l;
    CHECK(P("[00:01.00]a\n[00:02.00]b\n[00:03.50]c", &l) == 0);
    CHECK(lyr_line_at(&l, 0) == -1);
    CHECK(lyr_line_at(&l, 999) == -1);
    CHECK(lyr_line_at(&l, 1000) == 0);
    CHECK(lyr_line_at(&l, 1999) == 0);
    CHECK(lyr_line_at(&l, 2000) == 1);
    CHECK(lyr_line_at(&l, 99999) == 2);
    lyr_free(&l);
    CHECK(P("A\nB", &l) == 0);
    CHECK(l.synced == 0 && lyr_line_at(&l, 5000) == -1);
    lyr_free(&l);
}

static void test_free_twice(void)
{
    lyr_t l;
    CHECK(P("[00:01.00]A\n[00:02.00]B", &l) == 0);
    lyr_free(&l);
    CHECK(l.n == 0 && l.lines == NULL && l.buf == NULL);
    lyr_free(&l);
}

/* trim() ecrit des NUL en fin de ligne : la ligne suivante ne doit pas en etre deduite */
static void test_trailing_space_static(void)
{
    lyr_t l;
    CHECK(P("A \nB", &l) == 0);
    CHECK(l.synced == 0 && l.n == 2);
    CHECK(T(&l, 0, 0, "A") && T(&l, 1, 0, "B"));
    lyr_free(&l);
}

static void test_trailing_ws_blank(void)
{
    lyr_t l;
    CHECK(P("A \t\n\nB", &l) == 0);
    CHECK(l.synced == 0 && l.n == 3);
    CHECK(T(&l, 0, 0, "A") && T(&l, 1, 0, "") && T(&l, 2, 0, "B"));
    lyr_free(&l);
}

/* strip_words() decale le texte et laisse une queue « [0:00.00] » apres le NUL.
   Analyse correcte : 2 lignes, une balise chacune -> n == 2 ; la balise apres le texte
   n'est pas en tete de ligne, elle reste du texte : (1000 "x[0:00.00]") puis (2000 "y"). */
static void test_word_tag_shift_synced(void)
{
    lyr_t l;
    CHECK(P("[00:01.00]<00:00.00>x[0:00.00]\n[00:02.00]y", &l) == 0);
    CHECK(l.synced == 1 && l.n == 2);
    CHECK(T(&l, 0, 1000, "x[0:00.00]") && T(&l, 1, 2000, "y"));
    lyr_free(&l);
}

static void test_line_cap(void)
{
    lyr_t l;
    char *s = malloc(3000 * 16 + 1);
    size_t k = 0;
    /* 3000 lignes synchronisees, temps croissants de 100 ms en 100 ms */
    for (int i = 0; i < 3000; i++) {
        int t = i * 100;
        k += (size_t)sprintf(s + k, "[%02d:%02d.%02d]x\n", t / 60000, t / 1000 % 60, t / 10 % 100);
    }
    CHECK(lyr_parse(s, k, &l) == 0);
    CHECK(l.synced == 1 && l.n == LYR_MAX_LINES);
    CHECK(T(&l, 0, 0, "x") && T(&l, LYR_MAX_LINES - 1, (LYR_MAX_LINES - 1) * 100, "x"));
    lyr_free(&l);
    /* memes temps en ordre decroissant : tri d'abord, puis les 1000 premiers par le temps */
    k = 0;
    for (int i = 2999; i >= 0; i--) {
        int t = i * 100;
        k += (size_t)sprintf(s + k, "[%02d:%02d.%02d]x\n", t / 60000, t / 1000 % 60, t / 10 % 100);
    }
    CHECK(lyr_parse(s, k, &l) == 0);
    CHECK(l.synced == 1 && l.n == LYR_MAX_LINES);
    CHECK(T(&l, 0, 0, "x") && T(&l, LYR_MAX_LINES - 1, (LYR_MAX_LINES - 1) * 100, "x"));
    lyr_free(&l);
    /* 3000 lignes de texte brut : les 1000 premieres, dans l'ordre */
    k = 0;
    for (int i = 0; i < 3000; i++) k += (size_t)sprintf(s + k, "x%d\n", i);
    CHECK(lyr_parse(s, k, &l) == 0);
    CHECK(l.synced == 0 && l.n == LYR_MAX_LINES);
    CHECK(T(&l, 0, 0, "x0") && T(&l, LYR_MAX_LINES - 1, 0, "x999"));
    lyr_free(&l);
    free(s);
}

static void test_section_label_kept(void)
{
    lyr_t l;
    CHECK(P("[Chorus: Drake]\nLa la", &l) == 0);
    CHECK(l.synced == 0 && l.n == 2);
    CHECK(T(&l, 0, 0, "[Chorus: Drake]") && T(&l, 1, 0, "La la"));
    lyr_free(&l);
    /* les vraies cles d'en-tete restent ignorees, sans egard a la casse */
    CHECK(P("[AR:X]\n[Length:3:20]\n[offset:+5]\nLa", &l) == 0);
    CHECK(l.synced == 0 && l.n == 1 && T(&l, 0, 0, "La"));
    lyr_free(&l);
}

/* synchronise = au moins 2 LIGNES avec une balise horaire, pas 2 balises */
static void test_one_line_two_tags_static(void)
{
    lyr_t l;
    CHECK(P("[00:10.00][01:20.00]Chorus\nverse one\nverse two", &l) == 0);
    CHECK(l.synced == 0 && l.n == 3);
    CHECK(T(&l, 0, 0, "[00:10.00][01:20.00]Chorus") && T(&l, 1, 0, "verse one") && T(&l, 2, 0, "verse two"));
    lyr_free(&l);
}

/* 99999 min = 5 999 940 000 ms > UINT32_MAX : sature a UINT32_MAX (choix : saturer, pas rejeter) */
static void test_huge_minutes(void)
{
    lyr_t l;
    CHECK(P("[99999:00.00]A\n[00:01.00]B", &l) == 0);
    CHECK(l.synced == 1 && l.n == 2);
    CHECK(T(&l, 0, 1000, "B") && T(&l, 1, UINT32_MAX, "A"));
    lyr_free(&l);
    /* decalage negatif : t - off depasse encore UINT32_MAX, toujours sature */
    CHECK(P("[offset:-3600000]\n[99999:00.00]A\n[00:01.00]B", &l) == 0);
    CHECK(l.n == 2 && T(&l, 0, 3601000, "B") && T(&l, 1, UINT32_MAX, "A"));
    lyr_free(&l);
}

/* ---------------------------------------------------------------- lecteurs d'etiquettes */
#include "../ffdec.h"
#include <unistd.h>

static char ffd_path[512];
static int ffd_calls;
int ffd_lyrics(const char *path, char *out, size_t n)   /* bouchon : remplace ffdec.c */
{
    const char *s = "[00:01.00]a\n[00:02.00]b";
    ffd_calls++;
    snprintf(ffd_path, sizeof ffd_path, "%s", path);
    if (strlen(s) + 1 > n) return 0;
    strcpy(out, s);
    return (int)strlen(s);
}

typedef struct { uint8_t *p; size_t n, cap; } B;
static void bput(B *b, const void *d, size_t n)
{
    if (b->n + n > b->cap) { b->cap = (b->n + n) * 2; b->p = realloc(b->p, b->cap); }
    if (n) memcpy(b->p + b->n, d, n);
    b->n += n;
}
static void bb(B *b, int c) { uint8_t x = (uint8_t)c; bput(b, &x, 1); }
static void bs(B *b, const char *s) { bput(b, s, strlen(s)); }
static void bbe32(B *b, uint32_t v) { bb(b, v >> 24); bb(b, v >> 16); bb(b, v >> 8); bb(b, v); }
static void ble32(B *b, uint32_t v) { bb(b, v); bb(b, v >> 8); bb(b, v >> 16); bb(b, v >> 24); }
static void bsync(B *b, uint32_t v) { bb(b, (v >> 21) & 0x7f); bb(b, (v >> 14) & 0x7f); bb(b, (v >> 7) & 0x7f); bb(b, v & 0x7f); }

/* trame ID3 v2.3 / v2.4 ; payload de plen octets */
static void frame(B *t, int ver, const char *id, const void *pl, size_t plen)
{
    bs(t, id);
    if (ver == 4) bsync(t, (uint32_t)plen); else bbe32(t, (uint32_t)plen);
    bb(t, 0); bb(t, 0);
    bput(t, pl, plen);
}
/* USLT : enc, lang, descripteur (desclen octets, terminateur compris), texte */
static B uslt(int enc, const void *desc, size_t dl, const void *txt, size_t tl)
{
    B p = {0};
    bb(&p, enc); bs(&p, "eng"); bput(&p, desc, dl); bput(&p, txt, tl);
    return p;
}
static B id3tag(int ver, const B *frames)
{
    B t = {0};
    bs(&t, "ID3"); bb(&t, ver); bb(&t, 0); bb(&t, 0); bsync(&t, (uint32_t)frames->n);
    bput(&t, frames->p, frames->n);
    return t;
}
/* fichier temporaire : $TMPDIR (ou /tmp) ; le chemin est dans path */
static void wfile(char *path, size_t pn, const char *name, const B *b)
{
    const char *d = getenv("TMPDIR");
    snprintf(path, pn, "%s/tlyr_%d_%s", d && *d ? d : "/tmp", (int)getpid(), name);
    FILE *f = fopen(path, "wb");
    if (f) { fwrite(b->p, 1, b->n, f); fclose(f); }
}
static int rd(const B *b, const char *name, char *out, size_t n)
{
    char path[600];
    wfile(path, sizeof path, name, b);
    int r = lyr_read_tag(path, out, n);
    unlink(path);
    return r;
}
static void bfree(B *b) { free(b->p); b->p = NULL; b->n = b->cap = 0; }

/* un fichier mp3 : une trame TIT2 puis les trames donnees */
static int mp3_read(int ver, const B *f1, const B *f2, const char *id, char *out, size_t n, int trunc)
{
    B fr = {0}, t;
    B tit = {0}; bb(&tit, 0); bs(&tit, "Song");
    frame(&fr, ver, "TIT2", tit.p, tit.n);
    if (f1) frame(&fr, ver, id, f1->p, f1->n);
    if (f2) frame(&fr, ver, id, f2->p, f2->n);
    t = id3tag(ver, &fr);
    if (trunc) t.n -= (size_t)trunc;
    int r = rd(&t, "a.mp3", out, n);
    bfree(&fr); bfree(&t); bfree(&tit);
    return r;
}

static void test_uslt_latin1(void)
{
    char out[256];
    B p = uslt(0, "\0", 1, "Caf\xE9\nline2", 10);
    int r = mp3_read(3, &p, NULL, "USLT", out, sizeof out, 0);
    CHECK(r == (int)strlen("Caf\xC3\xA9\nline2") && !strcmp(out, "Caf\xC3\xA9\nline2"));
    bfree(&p);
}

static void test_uslt_utf16_bom(void)
{
    char out[256];
    /* BOM FF FE, descripteur « d » + 00 00 ; texte BOM + ド(30C9) ア(30A2) */
    B p = uslt(1, "\xFF\xFE" "d\0\0\0", 6, "\xFF\xFE\xC9\x30\xA2\x30", 6);
    int r = mp3_read(3, &p, NULL, "USLT", out, sizeof out, 0);
    CHECK(r == 6 && !strcmp(out, "\xE3\x83\x89\xE3\x82\xA2"));
    bfree(&p);
}

static void test_uslt_utf16be(void)
{
    char out[256];
    /* enc 2 : sans BOM, grand-boutiste ; T o U+00F4 i */
    B p = uslt(2, "\0\0", 2, "\0T\0o\0\xF4\0i", 8);
    int r = mp3_read(3, &p, NULL, "USLT", out, sizeof out, 0);
    CHECK(r == 5 && !strcmp(out, "To\xC3\xB4i"));
    bfree(&p);
}

static void test_uslt_utf8_v24(void)
{
    char out[256];
    B p = uslt(3, "x\0", 2, "T\xC3\xB4i\nok", 7);
    int r = mp3_read(4, &p, NULL, "USLT", out, sizeof out, 0);
    CHECK(r == 7 && !strcmp(out, "T\xC3\xB4i\nok"));
    bfree(&p);
}

static void test_uslt_first_wins(void)
{
    char out[256];
    B a = uslt(3, "\0", 1, "first", 5), b = uslt(3, "\0", 1, "second", 6);
    int r = mp3_read(3, &a, &b, "USLT", out, sizeof out, 0);
    CHECK(r == 5 && !strcmp(out, "first"));
    bfree(&a); bfree(&b);
}

static void test_uslt_truncated(void)
{
    char out[256];
    B p = uslt(3, "\0", 1, "some lyrics text", 16);
    /* fichier coupe au milieu de la trame : la taille de trame depasse le fichier */
    CHECK(mp3_read(3, &p, NULL, "USLT", out, sizeof out, 8) == 0);
    /* trame plus grande que l'etiquette : on forge la taille */
    B fr = {0}, t;
    bs(&fr, "USLT"); bbe32(&fr, 0x7fffff); bb(&fr, 0); bb(&fr, 0); bput(&fr, p.p, p.n);
    t = id3tag(3, &fr);
    CHECK(rd(&t, "b.mp3", out, sizeof out) == 0);
    bfree(&fr); bfree(&t);
    /* descripteur sans terminateur */
    B q = uslt(0, "abc", 3, "", 0);
    CHECK(mp3_read(3, &q, NULL, "USLT", out, sizeof out, 0) == 0);
    bfree(&p); bfree(&q);
}

static void vc_add(B *b, const char *kv) { ble32(b, (uint32_t)strlen(kv)); bs(b, kv); }
/* fLaC + STREAMINFO + VORBIS_COMMENT (dernier) avec les commentaires donnes */
static B flac(const char *const *kv, int nkv, int fake_len)
{
    B v = {0}, f = {0};
    ble32(&v, 3); bs(&v, "vnd"); ble32(&v, (uint32_t)nkv);
    for (int i = 0; i < nkv; i++) vc_add(&v, kv[i]);
    bs(&f, "fLaC");
    bb(&f, 0); bb(&f, 0); bb(&f, 0); bb(&f, 34);
    for (int i = 0; i < 34; i++) bb(&f, 0);
    size_t len = fake_len ? (size_t)fake_len : v.n;
    bb(&f, 0x80 | 4); bb(&f, len >> 16); bb(&f, len >> 8); bb(&f, len);
    bput(&f, v.p, v.n);
    bfree(&v);
    return f;
}

static void test_flac_lyrics(void)
{
    char out[256];
    const char *both[] = {"TITLE=t", "UNSYNCEDLYRICS=u", "lyrics=L"};
    B f = flac(both, 3, 0);
    CHECK(rd(&f, "a.flac", out, sizeof out) == 1 && !strcmp(out, "L"));
    bfree(&f);
    const char *only[] = {"UNSYNCEDLYRICS=u"};
    f = flac(only, 1, 0);
    CHECK(rd(&f, "b.flac", out, sizeof out) == 1 && !strcmp(out, "u"));
    bfree(&f);
    const char *none[] = {"TITLE=t"};
    f = flac(none, 1, 0);
    CHECK(rd(&f, "c.flac", out, sizeof out) == 0);
    bfree(&f);
}

static void test_flac_after_id3(void)
{
    char out[256];
    const char *kv[] = {"LYRICS=after"};
    B f = flac(kv, 1, 0), t = {0}, all = {0};
    bs(&t, "ID3"); bb(&t, 3); bb(&t, 0); bb(&t, 0); bsync(&t, 100);
    for (int i = 0; i < 100; i++) bb(&t, 0);
    bput(&all, t.p, t.n); bput(&all, f.p, f.n);
    CHECK(rd(&all, "d.flac", out, sizeof out) == 5 && !strcmp(out, "after"));
    bfree(&f); bfree(&t); bfree(&all);
}

static void test_flac_block_past_eof(void)
{
    char out[256];
    const char *kv[] = {"LYRICS=x"};
    B f = flac(kv, 1, 5000);
    CHECK(rd(&f, "e.flac", out, sizeof out) == 0);
    bfree(&f);
}

static void test_wav_id3_chunk(void)
{
    char out[256];
    B p = uslt(3, "\0", 1, "wav lyrics", 10), fr = {0}, t, w = {0};
    frame(&fr, 3, "USLT", p.p, p.n);
    t = id3tag(3, &fr);
    bs(&w, "RIFF"); ble32(&w, 0); bs(&w, "WAVE");
    bs(&w, "fmt "); ble32(&w, 16); for (int i = 0; i < 16; i++) bb(&w, 0);
    bs(&w, "id3 "); ble32(&w, (uint32_t)t.n); bput(&w, t.p, t.n);
    if (t.n & 1) bb(&w, 0);
    bs(&w, "data"); ble32(&w, 0);
    CHECK(rd(&w, "a.wav", out, sizeof out) == 10 && !strcmp(out, "wav lyrics"));
    bfree(&w);
    bs(&w, "RIFF"); ble32(&w, 0); bs(&w, "WAVE");
    bs(&w, "fmt "); ble32(&w, 16); for (int i = 0; i < 16; i++) bb(&w, 0);
    bs(&w, "data"); ble32(&w, 0);
    CHECK(rd(&w, "b.wav", out, sizeof out) == 0);
    bfree(&w); bfree(&p); bfree(&fr); bfree(&t);
}

static void test_truncate_cap(void)
{
    static char out[LYR_MAX];
    size_t big = 100000;
    char *txt = malloc(big);
    memset(txt, 'a', big);
    B p = uslt(3, "\0", 1, txt, big);
    int r = mp3_read(3, &p, NULL, "USLT", out, sizeof out, 0);
    CHECK(r == LYR_MAX - 1 && out[LYR_MAX - 1] == 0 && out[LYR_MAX - 2] == 'a');
    bfree(&p); free(txt);
}

static void test_ffmpeg_dispatch(void)
{
    char path[600];
    B f = {0};
    bput(&f, "\0\0\0\x18" "ftypM4A ", 12);
    bput(&f, "\0\0\0\0\0\0\0\0", 8);
    wfile(path, sizeof path, "x.m4a", &f);
    lyr_t l;
    ffd_calls = 0;
    CHECK(lyr_load(path, &l) == 0);
    CHECK(ffd_calls == 1 && !strcmp(ffd_path, path));
    CHECK(l.synced == 1 && l.n == 2);
    lyr_free(&l);
    unlink(path);
    bfree(&f);
}

/* MP3 sans ID3v2 (synchro de trame MPEG en tete) : pas d'USLT possible, FFmpeg n'est pas sollicite */
static void test_bare_mpeg_no_ffmpeg(void)
{
    char out[256];
    B f = {0};
    bput(&f, "\xFF\xFB\x90\x00", 4);
    for (int i = 0; i < 412; i++) bb(&f, 0);
    ffd_calls = 0;
    CHECK(rd(&f, "bare.mp3", out, sizeof out) == 0 && out[0] == 0);
    CHECK(ffd_calls == 0);
    bfree(&f);
    /* AAC ADTS (couche 00, reservee en MPEG audio) : reste confie a FFmpeg (etiquettes APE) */
    bput(&f, "\xFF\xF1\x50\x80", 4);
    for (int i = 0; i < 412; i++) bb(&f, 0);
    ffd_calls = 0;
    CHECK(rd(&f, "a.aac", out, sizeof out) > 0);
    CHECK(ffd_calls == 1);
    bfree(&f);
}

static void test_missing_file(void)
{
    char out[64] = "x";
    lyr_t l;
    ffd_calls = 0;
    CHECK(lyr_read_tag("/nonexistent/dir/none.mp3", out, sizeof out) == 0);
    CHECK(lyr_load("/nonexistent/dir/none.mp3", &l) == -1);
    CHECK(l.n == 0 && l.lines == NULL && l.buf == NULL);
    CHECK(ffd_calls == 0);
}

int main(void)
{
    test_uslt_latin1();
    test_uslt_utf16_bom();
    test_uslt_utf16be();
    test_uslt_utf8_v24();
    test_uslt_first_wins();
    test_uslt_truncated();
    test_flac_lyrics();
    test_flac_after_id3();
    test_flac_block_past_eof();
    test_wav_id3_chunk();
    test_truncate_cap();
    test_ffmpeg_dispatch();
    test_missing_file();
    test_bare_mpeg_no_ffmpeg();
    test_synced_basic();
    test_multi_tags();
    test_time_formats();
    test_offset();
    test_headers_ignored();
    test_word_tags_stripped();
    test_line_endings();
    test_gap_line_kept();
    test_stable_order();
    test_single_tag_is_static();
    test_static_blank_lines();
    test_static_long_line();
    test_none();
    test_line_at();
    test_free_twice();
    test_trailing_space_static();
    test_trailing_ws_blank();
    test_word_tag_shift_synced();
    test_line_cap();
    test_section_label_kept();
    test_one_line_two_tags_static();
    test_huge_minutes();
    printf("test_lyrics: %d failures\n", fails);
    return fails;
}
