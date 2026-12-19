/* test_hsvol.c: volume of the headset itself: keys or levels, and the D-Bus message that carries a level (make test-host) */
#define _GNU_SOURCE
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "hsvol.h"
#define BUS_PATH bus_path
static char bus_path[64];
#include "../btbus.c"

static int checks, fails;
#define CHECK(c) do { checks++; if (!(c)) { fails++; printf("ECHEC %s:%d : %s\n", __FILE__, __LINE__, #c); } } while (0)
void L(const char *f, ...) { (void)f; }

/* a model of the headset; what is sent has its effect lat ms later */
typedef struct { int vol, top, keys, sets, lat, back; } hs_t;         /* back: takes a level, then returns to its own after that many ms */
static hs_t hs;
static hsvol_t h;
static int told, n_key, n_set, lost, ends, maxjump;
static uint32_t now;
static struct { uint32_t at; int key, v; } fly[64];
static int nf, own, own_t;
static void sent(int r, int up)
{
    if (r == HSV_LOST) { lost++; return; }
    if (r == HSV_END) { ends++; return; }
    if (r == HSV_NONE) return;
    fly[nf].at = now + (uint32_t)hs.lat; fly[nf].key = r == HSV_KEY ? (up ? 1 : -1) : 0; fly[nf++].v = r;
    if (r == HSV_KEY) n_key++; else { n_set++; if (abs(r - told) > maxjump) maxjump = abs(r - told); }
}
static void run(int ms)
{
    for (int k = 0; k < ms; k += 50) {
        now += 50;
        for (int i = 0; i < nf;) {
            if ((int32_t)(now - fly[i].at) < 0) { i++; continue; }
            if (fly[i].key && hs.keys) { int p = hs.vol == 127 ? 16 : hs.vol / 8; p += fly[i].key; hs.vol = p <= 0 ? 0 : p >= 16 ? 127 : p * 8; if (hs.vol > hs.top) hs.vol = hs.top; }
            if (!fly[i].key && hs.sets) { if (hs.back && !own_t) { own = hs.vol; own_t = hs.back; } hs.vol = fly[i].v; }
            memmove(fly + i, fly + i + 1, sizeof *fly * (size_t)(--nf - i));
        }
        if (own_t && (own_t -= 50) <= 0) { own_t = 0; hs.vol = own; }
        if (told >= 0) told = hs.vol;
        if (h.waiting) sent(hsvol_tick(&h, told, now), 0);
    }
}
static void press(int up, int ms) { sent(hsvol_press(&h, told, up, now), up); run(ms); }
static void start(int vol, int keys, int sets, int lat)
{
    hs = (hs_t){vol, 127, keys, sets, lat, 0};
    own_t = 0;
    memset(&h, 0, sizeof h);
    told = vol; n_key = n_set = lost = ends = maxjump = nf = 0;
    now = 0xffffff00u;                                                     /* the clock wraps during the test */
}

/* a very small system bus: answers every call, keeps the last one */
static uint8_t last[1024];
static int last_n, srv;
static int rd(int fd, void *p, size_t n) { return recv(fd, p, n, MSG_WAITALL) == (ssize_t)n; }
static void *bus(void *a)
{
    (void)a;
    int c = accept(srv, NULL, NULL);
    char ch;
    while (rd(c, &ch, 1) && ch != '\n') { }
    send(c, "OK 0\r\n", 6, 0);
    while (rd(c, &ch, 1) && ch != '\n') { }
    for (uint8_t m[1024]; rd(c, m, 16);) {
        uint32_t bl, fl;
        memcpy(&bl, m + 4, 4); memcpy(&fl, m + 12, 4);
        uint32_t n = ((fl + 7) & ~7u) + bl;
        if (!rd(c, m + 16, n)) break;
        memcpy(last, m, last_n = (int)(16 + n));
        uint8_t b[64] = {0};
        int l = memmem(m, 16 + n, "DefaultAdapter", 14) ? put_str(b, 0, "/org/bluez/1/hci0") : 0;
        uint8_t r[96] = {'l', 2, 0, 1};
        memcpy(r + 4, &l, 4); r[8] = 1;
        memcpy(r + 16, b, (size_t)l);
        send(c, r, (size_t)(16 + l), 0);
    }
    close(c);
    return NULL;
}
static int has(const char *s) { return memmem(last, (size_t)last_n, s, strlen(s) + 1) != NULL; }

int main(void)
{
    /* headset that obeys the keys: never anything else */
    start(40, 1, 1, 60);
    for (int i = 0; i < 12; i++) press(1, 300);
    CHECK(hs.vol == 127 && n_set == 0 && n_key == 12);
    for (int i = 0; i < 30; i++) press(0, 80);
    run(2000);
    CHECK(hs.vol == 0 && n_set == 0);
    start(40, 1, 1, 450);                                                  /* slow to tell, fast presses */
    for (int i = 0; i < 6; i++) press(1, 100);
    run(2000);
    CHECK(hs.vol == 88 && n_set == 0);
    start(96, 1, 1, 60); hs.top = 120;                                     /* its scale stops at 120 */
    for (int i = 0; i < 8; i++) press(1, 900);
    CHECK(hs.vol == 120 && n_set == 0 && h.mode == 0);

    /* speaker that ignores the keys */
    start(64, 0, 1, 60);
    press(1, 1500);
    CHECK(hs.vol == 72 && n_key == 1 && n_set == 1 && maxjump == 8);       /* the first press is not lost */
    press(1, 300); press(0, 300); press(0, 300);
    CHECK(hs.vol == 64 && n_key == 1 && n_set == 4);
    for (int i = 0; i < 5; i++) press(0, 40);                              /* faster than the answers: every press counts */
    run(500);
    CHECK(hs.vol == 24);
    for (int i = 0; i < 6; i++) press(0, 200);
    CHECK(hs.vol == 0 && ends == 3 && !lost);
    for (int i = 0; i < 18; i++) press(1, 200);
    CHECK(hs.vol == 127 && ends == 5);
    press(0, 200);
    CHECK(hs.vol == 120);
    hs.vol = 40; run(200); press(1, 200);                                  /* changed on the speaker itself in between */
    CHECK(hs.vol == 48 && !lost);
    start(64, 0, 1, 60);
    for (int i = 0; i < 3; i++) press(0, 100);                             /* fast from the start */
    run(1500);
    CHECK(hs.vol == 40 && n_key == 3 && n_set == 1);
    start(64, 0, 1, 60); press(1, 100); press(0, 1500);                    /* + then -: nothing to make up for */
    CHECK(hs.vol == 64 && n_set == 0 && h.mode == 0);
    start(120, 0, 1, 60); press(1, 1500);                                  /* near the end, never seen obeying */
    CHECK(hs.vol == 127 && n_set == 1);
    start(60, 0, 1, 60); press(1, 1500); CHECK(hs.vol == 64);              /* level between two steps */
    start(60, 0, 1, 60); press(0, 1500); CHECK(hs.vol == 56);

    /* neither works: says so once, then only keys */
    start(64, 0, 0, 60);
    for (int i = 0; i < 5; i++) press(1, 2500);
    CHECK(lost == 1 && n_set == 1 && h.mode == 2 && hs.vol == 64);
    /* says the level asked, then goes back to its own (seen on a speaker): the same verdict, however long the detour */
    for (int b = 50; b <= 800; b += 50) {
        start(48, 0, 1, 60); hs.back = b;
        press(1, 2500);
        CHECK(lost == 1 && n_set == 1 && h.mode == 2 && hs.vol == 48);
        start(48, 0, 1, 60); hs.back = b;
        for (int i = 0; i < 10; i++) press(1, 250);                        /* pressed again and again: the verdict does not wait, */
        if (b < 250) CHECK(lost == 1 && h.mode == 2);                      /* as soon as the return shows between two presses */
        run(2000);
        CHECK(lost == 1 && h.mode == 2);
        CHECK(hs.vol == 48);
    }
    /* + then - at once, on a speaker that obeys levels: back to the start is not a refusal */
    start(64, 0, 1, 60); press(1, 700); press(0, 2500);
    CHECK(!lost && h.mode == 1 && hs.vol == 64);
    /* it obeyed, then one level is lost (radio): not given up for that; twice in a row: given up */
    start(64, 0, 1, 60); press(1, 2500); CHECK(hs.vol == 72);
    hs.sets = 0; press(1, 1500); CHECK(!lost && h.mode == 1);
    hs.sets = 1; press(1, 1500); CHECK(!lost && hs.vol == 80);
    hs.sets = 0; press(1, 1500); press(1, 1500); CHECK(lost == 1 && h.mode == 2);

    /* remembered per device: given up for good after two connections, forgotten as soon as it obeys */
    char mf[64];
    snprintf(mf, sizeof mf, "/tmp/hsvolm%d", (int)getpid());
    unlink(mf);
    CHECK(hsvol_saved(mf, "02:00:00:00:00:01") == 0);
    hsvol_save(mf, "02:00:00:00:00:01", 1); hsvol_save(mf, "02:00:00:00:00:02", 2);
    CHECK(hsvol_saved(mf, "02:00:00:00:00:01") == 1 && hsvol_saved(mf, "02:00:00:00:00:02") == 2 && hsvol_saved(mf, "02:00:00:00:00:03") == 0);
    hsvol_save(mf, "02:00:00:00:00:01", 2); hsvol_save(mf, "02:00:00:00:00:02", 0);
    CHECK(hsvol_saved(mf, "02:00:00:00:00:01") == 2 && hsvol_saved(mf, "02:00:00:00:00:02") == 0);
    for (int i = 10; i < 60; i++) { char m[32]; snprintf(m, sizeof m, "02:00:00:00:00:%02d", i); hsvol_save(mf, m, 2); }
    CHECK(hsvol_saved(mf, "02:00:00:00:00:59") == 2 && hsvol_saved(mf, "02:00:00:00:00:01") == 0);    /* the file stays small: the oldest go */
    { FILE *f = fopen(mf, "w"); fputs("garbage\n\n02:00:00:00:00:07 2\nx y z\n", f); fclose(f); }
    CHECK(hsvol_saved(mf, "02:00:00:00:00:07") == 2 && hsvol_saved(mf, "garbage") == 0);
    unlink(mf);

    /* level unknown: never a level sent */
    start(64, 0, 1, 60); told = -1;
    for (int i = 0; i < 5; i++) press(1, 1500);
    CHECK(n_set == 0 && n_key == 5 && !lost);
    /* anything: a level sent is never more than the presses made since the last one told, and always in range */
    srand(3);
    for (int k = 0; k < 400; k++) {
        start(rand() % 128, rand() % 2, rand() % 2, 20 + rand() % 400);
        for (int i = 0; i < 40; i++) { press(rand() % 2, rand() % 900); CHECK(hs.vol >= 0 && hs.vol <= 127); }
    }

    /* the message itself: name, then a variant with an unsigned integer */
    snprintf(bus_path, sizeof bus_path, "/tmp/hsvol%d", (int)getpid());
    struct sockaddr_un a = {.sun_family = AF_UNIX};
    snprintf(a.sun_path, sizeof a.sun_path, "%s", bus_path);
    srv = socket(AF_UNIX, SOCK_STREAM, 0);
    CHECK(!bind(srv, (struct sockaddr *)&a, sizeof a) && !listen(srv, 4));
    pthread_t th;
    pthread_create(&th, NULL, bus, NULL);
    CHECK(btbus_volume_set("02:00:00:00:00:01", 72) == 0);
    pthread_join(th, NULL);
    static const uint8_t want[] = {9, 0, 0, 0, 'A', 'b', 's', 'V', 'o', 'l', 'u', 'm', 'e', 0, 1, 'u', 0, 0, 0, 0, 72, 0, 0, 0};
    CHECK(has("/org/bluez/1/hci0/dev_02_00_00_00_00_01") && has("org.bluez.Control") && has("SetProperties") && memmem(last, (size_t)last_n, "\x08\x01g\0\x02sv\0", 8));
    CHECK(last[4] == sizeof want && !memcmp(last + last_n - sizeof want, want, sizeof want));
    pthread_create(&th, NULL, bus, NULL);
    CHECK(btbus_volume("02:00:00:00:00:01", 1) == 0 && has("VolumeUp"));
    pthread_join(th, NULL);
    unlink(bus_path);
    CHECK(btbus_volume_set("02:00:00:00:00:01", 72) == -1);
    printf("test_hsvol : %d controles, %d echec(s)\n", checks, fails);
    return fails != 0;
}
