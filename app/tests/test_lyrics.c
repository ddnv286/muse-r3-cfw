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

int main(void)
{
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
    printf("test_lyrics: %d failures\n", fails);
    return fails;
}
