/* test_seek.c: the real audio engine (audio.c) on a sound card simulated in real time (make test-host).
 * After a seek, the published position must never go back to the old one, even for an instant: it is the one the bar follows. */
#include "../audio.c"

static int fails, checks;
#define CHECK(c, ...) do { checks++; if (!(c)) { fails++; printf("ECHEC %s:%d : ", __FILE__, __LINE__); printf(__VA_ARGS__); printf("\n"); } } while (0)

double mono(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return t.tv_sec + t.tv_nsec * 1e-9; }
void L(const char *f, ...) { (void)f; }

/* ------------------------------------------------------------ sound card */
static struct { int open, run, muted; unsigned rate, per, n, start; uint64_t q; double t0; } C;
static int xruns, n_open;
static int64_t first_fr = -1;              /* first frame written since the last reset of the card */
static double t_quiet, gap_max;            /* sound cut since; longest silence heard after a seek */
static int in_gap;
static void quiet(void) { if (!in_gap) { in_gap = 1; t_quiet = mono(); } }
static void sound(void) { if (in_gap && C.run && !C.muted) { double g = mono() - t_quiet; if (g > gap_max) gap_max = g; in_gap = 0; } }
static uint64_t played(void) { return C.run ? (uint64_t)((mono() - C.t0) * C.rate) : 0; }
struct pcm { int x; };
static struct pcm the_pcm;
struct pcm *pcm_open(unsigned c, unsigned d, unsigned f, const struct pcm_config *k)
{
    (void)c; (void)d; (void)f;
    memset(&C, 0, sizeof C); C.open = 1; C.muted = 1; C.rate = k->rate; C.per = k->period_size; C.n = k->period_size * k->period_count; C.start = k->start_threshold;
    return &the_pcm;
}
int pcm_close(struct pcm *p) { (void)p; C.open = 0; return 0; }
int pcm_is_ready(const struct pcm *p) { (void)p; return 1; }
int pcm_get_file_descriptor(const struct pcm *p) { (void)p; return -1; }
const char *pcm_get_error(const struct pcm *p) { (void)p; return ""; }
int pcm_prepare(struct pcm *p) { (void)p; C.run = 0; C.q = 0; first_fr = -1; return 0; }
int pcm_stop(struct pcm *p) { (void)p; C.run = 0; C.q = 0; quiet(); return 0; }
long pcm_get_delay(struct pcm *p) { (void)p; uint64_t a = played(); return a > C.q ? 0 : (long)(C.q - a); }
int pcm_writei(struct pcm *p, const void *b, unsigned n)
{
    (void)p;
    if (first_fr < 0) { const int *v = b; first_fr = (v[0] >> 8 & 0x7fff) | (int64_t)(v[1] >> 8 & 0x7fff) << 15; }
    for (;;) {
        uint64_t a = played();
        if (C.run && a > C.q) { xruns++; C.run = 0; quiet(); errno = EPIPE; return -1; }
        if (C.q - a + n <= C.n) break;
        usleep(1000);
    }
    C.q += n;
    if (!C.run && C.q >= C.start) { C.run = 1; C.t0 = mono(); sound(); }
    return (int)n;
}
struct mixer { int x; };
struct mixer_ctl { int mute; };
static struct mixer the_mixer;
static struct mixer_ctl ctl_mute = {1}, ctl_port = {2}, ctl_left = {3}, ctl_other;
static int c_port, c_vol, n_off;           /* last port and left level written to the card; times the DAC was powered off (port 5) */
struct mixer *mixer_open(unsigned c) { (void)c; return &the_mixer; }
void mixer_close(struct mixer *m) { (void)m; }
struct mixer_ctl *mixer_get_ctl_by_name(struct mixer *m, const char *n) { (void)m; return !strcmp(n, "Hardware Mute") ? &ctl_mute : !strcmp(n, "Output Port Switch") ? &ctl_port : !strcmp(n, "Left Playback Volume") ? &ctl_left : &ctl_other; }
int mixer_ctl_set_value(struct mixer_ctl *c, unsigned id, int v) { (void)id; if (c->mute == 2) { c_port = v; if (v == 5) { n_off++; CHECK(!C.open, "DAC eteint avec la sortie ouverte"); } } if (c->mute == 3) c_vol = v; if (c->mute == 1) { C.muted = v; if (v) quiet(); else sound(); } return 0; }

/* ------------------------------------------------------------ rest of the program */
void lib_ref(lib_t *l) { __sync_fetch_and_add(&l->refs, 1); }
void lib_unref(lib_t *l) { __sync_fetch_and_sub(&l->refs, 1); }
int lib_find_path(const lib_t *l, const char *p) { (void)l; (void)p; return -1; }
lib_t *lib_compose(const lib_t *a, const int *ai, int an, const lib_t *b, const int *bi, int bn) { (void)a; (void)ai; (void)an; (void)b; (void)bi; (void)bn; return NULL; }
int fmt_by_ext(const char *n) { (void)n; return FMT_WAV; }
int fmt_is_ff(int f) { (void)f; return 0; }
ffd_t *ffd_open(const char *p, ffinfo_t *i, rg_t *r) { (void)p; (void)i; (void)r; return NULL; }
unsigned ffd_raw(ffd_t *d) { (void)d; return 0; }
unsigned ffd_read(ffd_t *d, int *o, unsigned n) { (void)d; (void)o; (void)n; return 0; }
void ffd_seek(ffd_t *d, uint64_t f) { (void)d; (void)f; }
void ffd_close(ffd_t *d) { (void)d; }
/* slow SD card: reading the tags of the file again costs 40 ms */
void rg_probe(const char *p, int f, rg_t *r) { (void)p; (void)f; memset(r, 0, sizeof *r); n_open++; usleep(40000); }
float dsp_current_gain_db(void) { return 0; }
void dsp_track_open(const rg_t *r) { (void)r; }
void dsp_process(int *b, unsigned n, unsigned r) { (void)b; (void)n; (void)r; }
void dsp_reset(void) {}
int mp3idx_find(const char *p, uint64_t s, uint64_t c, uint64_t *b, uint64_t *f, uint64_t *r, unsigned *n) { (void)p; (void)s; (void)c; (void)b; (void)f; (void)r; (void)n; return -1; }
void hang_audio(int b) { (void)b; }
void hang_note(const char *w, const char *p, unsigned ms) { (void)w; (void)p; (void)ms; }
nf_t *nf_open(const char *a, const char *b, uint32_t s, uint32_t d, int m) { (void)a; (void)b; (void)s; (void)d; (void)m; return NULL; }
nf_t *nf_open_cbr(const char *a, const char *b, uint32_t s, uint32_t d, int m, int k) { (void)a; (void)b; (void)s; (void)d; (void)m; (void)k; return NULL; }
nf_t *nf_open_ff(const char *u, uint32_t s, uint32_t d) { (void)u; (void)s; (void)d; return NULL; }
unsigned nf_rate(nf_t *s) { (void)s; return 0; }
unsigned nf_read(nf_t *s, int *o, unsigned n) { (void)s; (void)o; (void)n; return 0; }
void nf_info(nf_t *s, nfinfo_t *o) { (void)s; memset(o, 0, sizeof *o); }
void nf_close(nf_t *s) { (void)s; }
/* the rest is only used by the radio, the network and Bluetooth: never called here */
int jm_file_url(const char *i, int m, int d, char *o, size_t n) { (void)i; (void)m; (void)d; (void)o; (void)n; return -1; }
int au_stream_url(const char *i, char *o, size_t n) { (void)i; (void)o; (void)n; return -1; }
void btmod_path(int l, int c, char *o, size_t n) { (void)l; (void)c; if (n) *o = 0; }
int btmod_make(const char *s, const char *d, int l, int c) { (void)s; (void)d; (void)l; (void)c; return -1; }
int dn_track_url(const char *p, char *u, size_t n, int *k) { (void)p; (void)u; (void)n; (void)k; return -1; }
int nv_stream_url(const char *i, int m, char *o, size_t n) { (void)i; (void)m; (void)o; (void)n; return -1; }
const station_t *radio_station(int i) { (void)i; return NULL; }
const char *radio_group_name(int g) { (void)g; return ""; }
int radio_step(int c, int d) { (void)d; return c; }
void radio_meta_want(int i) { (void)i; }
int radio_meta_get(int i, char *t, size_t n, char *a, size_t an, unsigned *r) { (void)i; (void)t; (void)n; (void)a; (void)an; (void)r; return 0; }
void reach_ask(const char *p) { (void)p; }
int reach_state(const char *p) { (void)p; return -1; }
stream_t *stream_start(const char *const *u, int n, const unsigned *b) { (void)u; (void)n; (void)b; return NULL; }
unsigned stream_rate(stream_t *s) { (void)s; return 0; }
unsigned stream_read(stream_t *s, int *o, unsigned n) { (void)s; (void)o; (void)n; return 0; }
void stream_info(stream_t *s, sinfo_t *o) { (void)s; memset(o, 0, sizeof *o); }
void stream_stop(stream_t *s) { (void)s; }

/* ------------------------------------------------------------ trials */
#define SECS 120
#define RATE 44100
static void mk(const char *p)
{
    FILE *f = fopen(p, "wb");
    static int16_t b[RATE * 2];
    uint32_t n = SECS * RATE * 4, v;
    fwrite("RIFF", 1, 4, f); v = 36 + n; fwrite(&v, 4, 1, f); fwrite("WAVEfmt ", 1, 8, f);
    uint32_t h[] = {16, 1 | 2 << 16, RATE, RATE * 4, 4 | 16 << 16}; fwrite(h, 4, 5, f);
    fwrite("data", 1, 4, f); fwrite(&n, 4, 1, f);
    for (int i = 0, k = 0; i < SECS; i++) {                       /* each frame carries its number */
        for (int j = 0; j < RATE; j++, k++) { b[2 * j] = k & 0x7fff; b[2 * j + 1] = k >> 15; }
        fwrite(b, 4, RATE, f);
    }
    fclose(f);
}
static uint32_t pos(int *st) { astatus_t s; audio_get_status(&s); if (st) *st = s.state; return s.pos_ms; }
/* follows the position for `ms`: how many readings are outside [a, a + elapsed + margin] */
static int watch(uint32_t a, int ms, uint32_t *worst)
{
    int bad = 0;
    double t0 = mono();
    while ((mono() - t0) * 1000 < ms) {
        uint32_t p = pos(NULL), hi = a + (uint32_t)((mono() - t0) * 1000) + 60;
        if (p < a || p > hi) { bad++; *worst = p; }
        usleep(500);
    }
    return bad;
}
int main(void)
{
    static char pool[200];
    static track_t tr[2];
    lib_t lib = {.refs = 1, .pool = pool, .tr = tr, .ntr = 2};
    const char *A = "build/host/seek_a.wav", *B = "build/host/seek_b.wav";
    int idx[2] = {0, 1}, st;
    uint32_t w = 0;
    mk(A); mk(B);
    tr[0].path = 1; strcpy(pool + 1, A);
    tr[1].path = 60; strcpy(pool + 60, B);
    for (int i = 0; i < 2; i++) { tr[i].dur_ms = SECS * 1000; tr[i].fmt = FMT_WAV; tr[i].rate = RATE; }
    CHECK(!audio_init(160, 90, 0), "audio_init");
    audio_play_queue(&lib, idx, 2, 0);
    usleep(400000);
    CHECK(pos(&st) > 0 && st == AS_PLAYING, "lecture");

    /* the reported case: 1:24 playing, touch at 0:20; repeated at different moments of the write cycle */
    for (int i = 0; i < 12; i++) {
        audio_seek_ms(84000); usleep(500000 + i * 7000);
        gap_max = 0;
        audio_seek_ms(20000);
        int bad = watch(20000, 600, &w);
        CHECK(!bad, "saut %d : %d lectures a une autre position (ex. %u ms)", i, bad, w);
        CHECK(first_fr == 20 * RATE, "saut %d : le son repart de la trame %lld", i, (long long)first_fr);
    }
    printf("test_seek : silence le plus long pendant un saut : %.0f ms\n", gap_max * 1000);
    int n0 = n_open;
    audio_seek_ms(50000); usleep(400000);
    CHECK(n_open == n0, "un saut dans la piste en cours ne doit pas rouvrir le fichier");

    /* insisting finger: only the last position counts */
    audio_seek_ms(90000); usleep(30000); audio_seek_ms(10000); usleep(30000); audio_seek_ms(40000);
    int bad = watch(40000, 800, &w);
    CHECK(!bad, "sauts rapproches : %d lectures fausses (ex. %u ms)", bad, w);

    /* paused: the position changes, playback does not start, and it resumes at the right place */
    audio_pause(); usleep(200000);
    audio_seek_ms(70000); usleep(250000);
    CHECK(pos(&st) == 70000 && st == AS_PAUSED, "saut en pause : %u ms, etat %d", pos(NULL), st);
    audio_resume(); usleep(400000);
    CHECK(pos(&st) >= 70000 && pos(NULL) < 70600 && st == AS_PLAYING, "reprise : %u ms, etat %d", pos(NULL), st);

    /* seek then next track right away: the next one starts from zero */
    audio_seek_ms(30000); audio_next(); usleep(500000);
    { astatus_t s; audio_get_status(&s); CHECK(s.qpos == 1 && s.pos_ms < 600, "suivant apres un saut : piste %d a %u ms", s.qpos, s.pos_ms); }
    audio_seek_ms(60000); usleep(400000);
    CHECK(pos(NULL) >= 60000 && pos(NULL) < 60600, "saut dans la deuxieme piste : %u ms", pos(NULL));

    /* end of track close: gapless has already opened the next track, going back stays in the track being heard */
    audio_prev(); usleep(300000); audio_jump(0); usleep(300000);
    audio_seek_ms(SECS * 1000 - 600); usleep(450000);
    { astatus_t s; audio_get_status(&s); int q = s.qpos; audio_seek_ms(5000); usleep(400000); audio_get_status(&s);
      CHECK(s.qpos == q && s.pos_ms >= 5000 && s.pos_ms < 5700, "saut pres de la fin : piste %d (avant %d) a %u ms", s.qpos, q, s.pos_ms); }
    CHECK(!xruns, "%d coupures", xruns);

    /* DAC power: never cut between tracks or in a short pause, cut once the wired output is closed for good, back on at the next play */
    CHECK(!n_off && c_port == 2, "DAC eteint %d fois pendant la lecture (port %d)", n_off, c_port);
    audio_pause(); usleep(300000);
    CHECK(C.open && !n_off, "pause courte : sortie %d, DAC eteint %d fois", C.open, n_off);
    paused_since = mono() - PAUSE_CLOSE_S - 1; usleep(1500000);
    CHECK(!C.open && !n_off, "pause longue : sortie %d, DAC eteint %d fois", C.open, n_off);
    usleep((useconds_t)((DAC_OFF_S + 0.8) * 1e6));
    CHECK(n_off == 1 && c_port == 5, "pause longue : DAC eteint %d fois (port %d)", n_off, c_port);
    usleep(1500000);
    CHECK(n_off == 1, "DAC deja eteint : %d coupures", n_off);
    audio_resume(); usleep(400000);
    CHECK(pos(&st) > 0 && st == AS_PLAYING && c_port == 2 && C.open && !C.muted && c_vol < 255, "reprise : etat %d, port %d, muet %d, volume %d", st, c_port, C.muted, c_vol);
    audio_stop(); usleep((useconds_t)((DAC_OFF_S + 1.3) * 1e6));
    CHECK(n_off == 2 && c_port == 5, "arret : DAC eteint %d fois (port %d)", n_off, c_port);
    /* USB DAC mode owns the card while the engine is locked */
    audio_jump(0); usleep(400000);
    CHECK(c_port == 2, "nouvelle lecture : port %d", c_port);
    audio_lock(1); usleep((useconds_t)((DAC_OFF_S + 1.3) * 1e6));
    CHECK(n_off == 2 && c_port == 2, "moteur verrouille : DAC eteint %d fois", n_off);
    audio_lock(0); usleep(1500000);
    CHECK(n_off == 3 && c_port == 5, "moteur deverrouille : DAC eteint %d fois", n_off);
    /* to Bluetooth: at once, as nothing is written to the card afterwards */
    audio_jump(0); usleep(400000); audio_stop(); usleep(200000);
    audio_set_bt("TEST"); usleep(300000);
    CHECK(n_off == 4 && c_port == 5, "vers Bluetooth : DAC eteint %d fois (port %d)", n_off, c_port);
    audio_set_bt(""); usleep(300000); audio_jump(0); usleep(400000);
    CHECK(c_port == 2 && C.open && !C.muted, "retour du Bluetooth : port %d", c_port);
    audio_shutdown();
    remove(A); remove(B);
    printf("test_seek : %d controles, %d echec(s)\n", checks, fails);
    return fails != 0;
}
