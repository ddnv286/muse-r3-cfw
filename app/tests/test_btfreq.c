/* test_btfreq.c: correction of the rates announced by bluetoothd, reading of the configuration agreed with the headphones (make test-host) */
#define _GNU_SOURCE
#include "btfreq.h"
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <sys/socket.h>
static int checks, fails;
#define CHECK(c) do { checks++; if (!(c)) { fails++; printf("ECHEC %s:%d : %s\n", __FILE__, __LINE__, #c); } } while (0)
void L(const char *f, ...) { (void)f; }
#define BASE 0x1000
#define NW 10
static const uint32_t W[NW][3] = {{0x288f4, 0xa3a20023, 0xa3a30023}, {0x288f8, 0x240204fc, 0x2402040c}, {0x2811c, 0x2402fcff, 0x2402fc2f},
    {0x1d710, 0x7c433904, 0x7c433104}, {0x1d79c, 0x7c433904, 0x7c433104}, {0x1d87c, 0x8f908028, 0x34b00008}, {0x1d88c, 0x9205e738, 0x02002821}, {0x1d8d4, 0x9203e738, 0x02001821},
    {0x1d904, 0x9202e738, 0}, {0x1d90c, 0xa202e738, 0}};
#define PTR 0xc8320                                                        /* an address: depends on where the program is loaded */
static void put(int fd, int i, uint32_t v) { if (pwrite(fd, &v, 4, BASE + W[i][0]) != 4) abort(); }
static uint32_t get(int fd, int i) { uint32_t v = 0; if (pread(fd, &v, 4, BASE + W[i][0]) != 4) abort(); return v; }
static void putp(int fd, uint32_t v) { if (pwrite(fd, &v, 4, BASE + PTR) != 4) abort(); }
static uint32_t getp(int fd) { uint32_t v = 0; if (pread(fd, &v, 4, BASE + PTR) != 4) abort(); return v; }
static int parse(const char *hex, char *t)
{
    uint8_t b[128];
    size_t n = 0;
    for (unsigned v; *hex && sscanf(hex, "%2x", &v) == 1; hex += 2) { b[n++] = v; while (hex[2] == ' ') hex++; }
    t[0] = 0;
    return btfreq_parse(b, n, t, 80);
}
static int level(const char *hex)
{
    uint8_t b[128];
    size_t n = 0;
    for (unsigned v; *hex && sscanf(hex, "%2x", &v) == 1; hex += 2) { b[n++] = v; while (hex[2] == ' ') hex++; }
    return btfreq_level(b, n);
}
static const char *avrcp(const char *hex, int in)
{
    static char t[80];
    uint8_t b[128];
    size_t n = 0;
    for (unsigned v; *hex && sscanf(hex, "%2x", &v) == 1; hex += 2) { b[n++] = v; while (hex[2] == ' ') hex++; }
    t[0] = 0;
    return btfreq_avrcp(b, n, in, t, sizeof t) ? t : "";
}
static int sv[2];
static int passes(const char *hex, int extra)                              /* through the real filter, run by the kernel */
{
    uint8_t b[256] = {0};
    size_t n = 0;
    for (unsigned v; *hex && sscanf(hex, "%2x", &v) == 1; hex += 2) { b[n++] = v; while (hex[2] == ' ') hex++; }
    if (send(sv[0], b, n + (size_t)extra, 0) < 0) { /* refused by the filter: nothing arrives */ }
    return recv(sv[1], b, sizeof b, MSG_DONTWAIT) > 0;
}
int main(void)
{
    char p[] = "/tmp/btfreqXXXXXX", t[80];
    int fd = mkstemp(p);
    CHECK(btfreq_apply(fd, BASE) == BTF_FAIL);                             /* nothing to read */
    for (int i = 0; i < NW; i++) put(fd, i, W[i][1]);
    putp(fd, BASE + 0xc9780);
    CHECK(btfreq_apply(fd, BASE) == 0);
    for (int i = 0; i < NW; i++) CHECK(get(fd, i) == W[i][2]);
    CHECK(getp(fd) == BASE + 0xc9790);
    CHECK(btfreq_apply(fd, BASE) == 0 && get(fd, 0) == W[0][2]);           /* again: nothing changes */
    for (int i = 0; i < NW; i++) put(fd, i, W[i][1]);
    put(fd, 2, 0x12345678);                                                /* another version: not one word written */
    CHECK(btfreq_apply(fd, BASE) == BTF_OTHER && get(fd, 0) == W[0][1] && get(fd, 1) == W[1][1] && get(fd, 2) == 0x12345678);
    put(fd, 2, W[2][1]); put(fd, 6, 0);
    CHECK(btfreq_apply(fd, BASE) == BTF_OTHER && get(fd, 0) == W[0][1] && get(fd, 3) == W[3][1]);
    for (int i = 0; i < NW; i++) put(fd, i, W[i][1]);
    putp(fd, 0xc9780);                                                     /* not moved to where the program is: left as it is, the rest is corrected all the same */
    CHECK(btfreq_apply(fd, BASE) == 0 && getp(fd) == 0xc9780);
    for (int i = 0; i < NW; i++) CHECK(get(fd, i) == W[i][2]);
    close(fd); unlink(p);

    uint64_t a = 0;
    CHECK(!btfreq_base("77000000-77010000 r-xp 00000000 b3:01 12   /lib/libc.so\n"
                       "55550000-55608000 r-xp 00000000 00:0c 345        /usr/sbin/bluetoothd\n55618000-5561f000 rw-p 000b8000 00:0c 345 /usr/sbin/bluetoothd\n", &a) && a == 0x55550000);
    CHECK(btfreq_base("55618000-5561f000 rw-p 000b8000 00:0c 345 /usr/sbin/bluetoothd\n", &a));
    CHECK(btfreq_base("55550000-55608000 r-xp 00000000 00:0c 345 /tmp/bluetoothd\n", &a) && btfreq_base("", &a));

    /* HCI ACL, L2CAP, AVDTP: set configuration with transport + codec */
    CHECK(parse("02 0b20 1400 1000 4100 10 03 04 04 0100 0708 0002 8000 8c 84e200", t) && !strcmp(t, "AAC 48000 Hz 320000 bit/s max"));
    CHECK(parse("02 0b20 1400 1000 4100 10 03 04 04 0100 0708 0002 8001 0c 81f400", t) && !strcmp(t, "AAC 44100 Hz 128000 bit/s max"));
    CHECK(parse("02 0b20 1200 0e00 4100 10 03 04 04 0100 0706 0000 1115 0227", t) && !strcmp(t, "SBC 48000 Hz bitpool 2-39"));
    CHECK(parse("02 0b20 1200 0e00 4100 10 03 04 04 0100 0706 0000 2115 0235", t) && !strcmp(t, "SBC 44100 Hz bitpool 2-53"));
    CHECK(parse("02 0b20 0f00 0b00 4100 10 05 04 0706 0000 2115 0235", t));                     /* reconfigure: one stream number only */
    CHECK(!parse("02 0b20 1400 1000 4100 12 03 04 04 0100 0708 0002 8000 8c 84e200", t));       /* an answer */
    CHECK(!parse("02 0b20 1400 1000 4100 10 02 04 04 0100 0708 0002 8000 8c 84e200", t));       /* another command */
    CHECK(!parse("02 0b20 1400 1000 4100 10 03 04 04 0100 0708 0002", t) && !parse("02 0b20", t) && !parse("", t));

    /* volume told by the headset: current one, then a change; not the question itself, nor another event */
    CHECK(level("02 0b20 1300 0f00 4200 02 110e 0f 48 00 001958 31 00 0002 0d 40") == 64);
    CHECK(level("02 0b20 1300 0f00 4200 12 110e 0d 48 00 001958 31 00 0002 0d 7f") == 127);
    CHECK(level("02 0b20 1300 0f00 4200 12 110e 0d 48 00 001958 31 00 0002 0d 00") == 0);
    CHECK(level("02 0b20 1600 1200 4200 00 110e 03 48 00 001958 31 00 0005 0d 00000000") == -1);
    CHECK(level("02 0b20 1300 0f00 4200 02 110e 0d 48 00 001958 31 00 0002 01 01") == -1);
    CHECK(level("02 0b20 1300 0f00 4200 02 110e 0d 48 00 001958 31 00 0002 0d") == -1 && level("") == -1);
    /* answer to "set the volume": the level really set; not our own command, nor a refusal */
    CHECK(level("02 0b20 1200 0e00 4200 82 110e 09 48 00 001958 50 00 0001 48") == 72);
    CHECK(level("02 0b20 1200 0e00 4200 80 110e 00 48 00 001958 50 00 0001 48") == -1);
    CHECK(level("02 0b20 1200 0e00 4200 82 110e 0a 48 00 001958 50 00 0001 01") == -1 && level("02 0b20 1200 0e00 4200 82 110e 09 48 00 001958 50 00 0001") == -1);
    CHECK(!strcmp(avrcp("02 0b20 1200 0e00 4200 82 110e 09 48 00 001958 50 00 0001 48", 1), "headset: volume set to 72"));
    CHECK(!strcmp(avrcp("02 0b20 1200 0e00 4200 82 110e 0a 48 00 001958 50 00 0001 01", 1), "headset: set volume refused"));
    CHECK(!avrcp("02 0b20 1200 0e00 4200 80 110e 00 48 00 001958 50 00 0001 48", 0)[0]);         /* logged where it is sent */
    /* remote control: buttons and their answers, what the headset wants to be told */
    CHECK(!strcmp(avrcp("02 0b20 0c00 0800 4200 00 110e 00 48 7c 4b 00", 1), "headset: next pressed"));
    CHECK(!strcmp(avrcp("02 0b20 0c00 0800 4200 00 110e 00 48 7c 4c 00", 1), "headset: previous pressed"));
    CHECK(!avrcp("02 0b20 0c00 0800 4200 00 110e 00 48 7c cc 00", 1)[0]);                        /* released: says nothing more, filled the log */
    CHECK(!avrcp("02 0b20 0c00 0800 4200 00 110e 00 48 7c 42 00", 0)[0]);                        /* our own keys: logged where they are sent */
    CHECK(!strcmp(avrcp("02 0b20 0c00 0800 4200 02 110e 09 48 7c 42 00", 1), "headset: volume - pressed, accepted"));
    CHECK(!strcmp(avrcp("02 0b20 0c00 0800 4200 02 110e 0a 48 7c 41 00", 1), "headset: volume + pressed, rejected"));
    CHECK(!strcmp(avrcp("02 0b20 0c00 0800 4200 02 110e 08 48 7c 41 00", 1), "headset: volume + pressed, not implemented"));
    CHECK(!strcmp(avrcp("02 0b20 0c00 0800 4200 00 110e 00 48 7c 33 00", 1), "headset: button 33 pressed"));
    CHECK(!strcmp(avrcp("02 0b20 1600 1200 4200 00 110e 03 48 00 001958 31 00 0005 01 00000000", 1), "headset: asks for event 01"));
    CHECK(!strcmp(avrcp("02 0b20 1300 0f00 4200 02 110e 0f 48 00 001958 31 00 0002 01 01", 0), "player: event 01 is 01"));
    CHECK(!strcmp(avrcp("02 0b20 1300 0f00 4200 02 110e 0d 48 00 001958 31 00 0002 01 02", 0), "player: event 01 becomes 02"));
    CHECK(!strcmp(avrcp("02 0b20 1200 0e00 4200 02 110e 0a 48 00 001958 31 00 0001 11", 0), "player: event refused"));
    CHECK(!avrcp("02 0b20 1300 0f00 4200 02 110e 0d 48 00 001958 31 00 0002 0d 40", 1)[0]);      /* volume: has its own line */
    CHECK(!avrcp("02 0b20 1100 0d00 4200 00 110e 01 48 00 001958 30 00 0000", 1)[0]);            /* asked every second by some headsets */
    CHECK(!avrcp("02 0b20 0c00 0800 4200 00 110e 00 48 7c", 1)[0] && !avrcp("", 1)[0]);
    CHECK(btfreq_volume_end(127, 1, 120, 1, 50) && btfreq_volume_end(0, 0, 8, 0, 50));
    CHECK(!btfreq_volume_end(127, 0, 127, 1, 900) && !btfreq_volume_end(0, 1, 0, 0, 900) && !btfreq_volume_end(-1, 1, -1, 1, 900));
    CHECK(btfreq_volume_end(120, 1, 120, 1, 900) && btfreq_volume_end(8, 0, 8, 0, 900));                 /* scale that stops before the end */
    CHECK(!btfreq_volume_end(120, 1, 120, 1, 100) && !btfreq_volume_end(120, 1, 112, 1, 900) && !btfreq_volume_end(120, 1, 120, 0, 900));
    CHECK(!btfreq_volume_end(64, 1, 64, 1, 900) && !btfreq_volume_end(64, 0, 64, 0, 900));               /* headset that stopped telling: no guess */
    CHECK(!socketpair(AF_UNIX, SOCK_DGRAM, 0, sv) && !btfreq_filter(sv[1]));
    CHECK(passes("02 0b20 1400 1000 4100 10 03 04 04 0100 0708 0002 8000 8c 84e200", 0));
    CHECK(passes("02 0b20 0f00 0b00 4100 10 05 04 0706 0000 2115 0235", 0));
    CHECK(passes("02 0b20 1300 0f00 4200 12 110e 0d 48 00 001958 31 00 0002 0d 7f", 0));
    CHECK(passes("02 0b20 1600 1200 4200 00 110e 03 48 00 001958 31 00 0005 01 00000000", 0));
    CHECK(passes("02 0b20 1200 0e00 4200 82 110e 09 48 00 001958 50 00 0001 48", 0));
    CHECK(passes("02 0b20 0c00 0800 4200 00 110e 00 48 7c 44 00", 0));                          /* a button */
    CHECK(!passes("02 0b20 1400 1000 4100 12 03 04 04", 0) && !passes("02 0b20 1400 1000 4100 10 02 04", 0));
    CHECK(!passes("02 0b20 1400 1000 4100 10 03 04 04", 100) && !passes("02 0b20 1300 0f00 4200 12 110e 0d 48 00 001958 31", 100));   /* long: the music */
    srand(1);
    for (int i = 0; i < 200000; i++) {                                     /* any data: no read out of bounds */
        size_t n = rand() % 129;
        uint8_t *b = malloc(n ? n : 1);
        for (size_t k = 0; k < n; k++) b[k] = rand() % 4 ? rand() % 9 : rand();
        if (n > 10) { b[0] = 2; b[9] &= 0xf0; b[10] = rand() % 2 ? 3 : 5; }
        btfreq_parse(b, n, t, sizeof t);
        if (n > 14) { b[10] = 0x11; b[11] = 0x0e; b[14] = rand() % 2 ? 0x7c : 0; }
        btfreq_avrcp(b, n, rand() % 2, t, sizeof t);
        free(b);
    }
    printf("test_btfreq : %d controles, %d echec(s)\n", checks, fails);
    return fails != 0;
}
