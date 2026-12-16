/* test_btout.c: what the real audio engine sends to aplay on the Bluetooth output (make test-host).
 * aplay is replaced by this program: it records its input at the pace of playback. A connected headset must never receive silence. */
#include <unistd.h>
static int fake_aplay(const char *dev);
#define execl(path, name, quiet, opt_d, dev, ...) fake_aplay(dev)
#define main seek_main
#include "test_seek.c"
#undef main
#undef execl
#define REC "build/host/btout.raw"
static int fake_aplay(const char *dev)
{
    static char b[8820];                                     /* 50 ms at 44.1 kHz */
    (void)dev;
    int out = open(REC, O_WRONLY | O_CREAT | O_APPEND, 0644);
    for (;;) {
        size_t n = 0;
        ssize_t r = 0;
        while (n < sizeof b && (r = read(0, b + n, sizeof b - n)) > 0) n += (size_t)r;
        if (write(out, b, n) < 0 || r <= 0) _exit(0);
        usleep(48000);
    }
}
/* records for `ms`: peak of what aplay received */
static int rec(int ms, long *bytes)
{
    static int16_t v[4096];
    struct stat st;
    long from = stat(REC, &st) ? 0 : (long)st.st_size;
    usleep(ms * 1000);
    int pk = 0;
    FILE *f = fopen(REC, "rb");
    *bytes = 0;
    if (!f) return 0;
    fseek(f, from, SEEK_SET);
    size_t n;
    while ((n = fread(v, 2, 4096, f)) > 0) { *bytes += (long)n * 2; for (size_t i = 0; i < n; i++) if (abs(v[i]) > pk) pk = abs(v[i]); }
    fclose(f);
    return pk;
}
static void heard(const char *what, int lo)
{
    long n;
    int p = rec(900, &n);
    astatus_t s;
    audio_get_status(&s);
    printf("test_btout : %-34s %7ld octets, crete %5d, att %d\n", what, n, p, s.att);
    CHECK(n > 60000, "%s : %ld octets seulement", what, n);
    CHECK(p >= lo, "%s : crete %d", what, p);
    CHECK(s.bt && s.state == AS_PLAYING && !s.err[0], "%s : bt %d etat %d %s", what, s.bt, s.state, s.err);
}
int main(void)
{
    static char pool[200];
    static track_t tr[2];
    lib_t lib = {.refs = 1, .pool = pool, .tr = tr, .ntr = 2};
    const char *A = "build/host/bt_a.wav", *B = "build/host/bt_b.wav", *MAC = "02:00:00:00:00:01";
    int idx[2] = {0, 1};
    mk(A); mk(B); unlink(REC);
    tr[0].path = 1; strcpy(pool + 1, A);
    tr[1].path = 60; strcpy(pool + 60, B);
    for (int i = 0; i < 2; i++) { tr[i].dur_ms = SECS * 1000; tr[i].fmt = FMT_WAV; tr[i].rate = RATE; }
    CHECK(!audio_init(150, 90, 0), "audio_init");
    { astatus_t s; audio_get_status(&s); CHECK(vs_bt_pct(VG_LOW, s.att_alt, 90) == 50, "premiere connexion : %d %%", vs_bt_pct(VG_LOW, s.att_alt, 90)); }
    audio_set_bt_att(128);
    /* headset connected first, then a track started */
    audio_set_bt(MAC); usleep(100000);
    audio_play_queue(&lib, idx, 2, 0); usleep(300000);
    heard("connecte puis lecture", 800);
    audio_next(); usleep(300000); heard("piste suivante", 800);
    audio_pause(); usleep(200000); audio_resume(); usleep(300000); heard("pause puis reprise", 800);
    audio_seek_ms(60000); usleep(300000); heard("saut", 800);
    audio_vol_set(90); usleep(300000); heard("volume au maximum", 20000);
    audio_set_bt_codec(BTC_SBC); usleep(300000); heard("codec impose", 20000);
    audio_set_bt_codec(0); usleep(300000); heard("retour en automatique", 20000);
    /* connected while a track is playing on the jack */
    audio_set_bt(NULL); usleep(300000);
    { astatus_t s; audio_get_status(&s); CHECK(!s.bt && s.state == AS_PLAYING && s.att == 150 && s.att_alt == 90, "retour a la prise : volume %d / %d", s.att, s.att_alt); }
    audio_set_bt(MAC); usleep(300000); heard("connecte pendant la lecture", 20000);
    int alive, att, c, pk; unsigned fr;
    audio_bt_diag(&alive, &att, &c, &fr, &pk);
    CHECK(alive && att == 90 && c == 90 && fr > 0 && pk > 20000, "journal : %d %d %d %u %d", alive, att, c, fr, pk);
    char cf[400] = "";
    FILE *f = fopen("/tmp/hibyui_home/.asoundrc", "r");
    if (f) { size_t n = fread(cf, 1, sizeof cf - 1, f); cf[n] = 0; fclose(f); }
    CHECK(strstr(cf, "device \"02:00:00:00:00:01\" profile \"a2dp\""), "asoundrc : %s", cf);
    audio_shutdown();
    remove(A); remove(B); remove(REC);
    printf("test_btout : %d controles, %d echec(s)\n", checks, fails);
    return fails != 0;
}
