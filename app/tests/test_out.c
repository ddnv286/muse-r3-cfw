/* test_out.c: wired output chosen from the jacks, with the real audio engine (make test-host).
 * The two jacks are files. What matters most: the full level of the line output must never reach headphones. */
#include <unistd.h>
#define JACK_DIR "build/host/jack"
static int fake_aplay(void);
#define execl(...) fake_aplay()
#define main seek_main
#include "test_seek.c"
#undef main
#undef execl
static int fake_aplay(void) { char b[4096]; while (read(0, b, sizeof b) > 0) usleep(5000); _exit(0); }

enum { P_LINE = 1, P_35 = 2, P_25 = 3 };
static void plug(const char *jack, int in)
{
    char p[80];
    snprintf(p, sizeof p, JACK_DIR "/%s/state", jack);
    FILE *f = fopen(p, "w");
    if (f) { fprintf(f, "%d\n", in); fclose(f); }
}
#define HS(v) plug("headset", v)
#define BAL(v) plug("balance", v)
/* waits until the engine has settled, then checks mode, port, play state and level */
static void is(const char *what, int mode, int port, int state)
{
    astatus_t s;
    usleep(900000);
    audio_get_status(&s);
    CHECK(s.outm == mode, "%s : mode %d au lieu de %d", what, s.outm, mode);
    CHECK(s.state == state, "%s : etat %d au lieu de %d", what, s.state, state);
    if (port) CHECK(c_port == port, "%s : prise %d au lieu de %d", what, c_port, port);
    if (state == AS_PLAYING) CHECK(mode == AOUT_LINE ? c_vol == 0 : c_vol == s.att && c_vol >= 90, "%s : niveau %d (volume %d)", what, c_vol, s.att);
}
/* as the main loop does: asks, and notes that the question is on screen */
static int ask(void)
{
    audio_jack_ask(); usleep(500000);
    int a = audio_jack_ask();
    if (a == 2) audio_jack_asked();
    return a;
}
int main(void)
{
    static char pool[200];
    static track_t tr[2];
    lib_t lib = {.refs = 1, .pool = pool, .tr = tr, .ntr = 2};
    const char *A = "build/host/out_a.wav", *B = "build/host/out_b.wav";
    int idx[2] = {0, 1};
    mk(A); mk(B);
    tr[0].path = 1; strcpy(pool + 1, A);
    tr[1].path = 60; strcpy(pool + 60, B);
    for (int i = 0; i < 2; i++) { tr[i].dur_ms = SECS * 1000; tr[i].fmt = FMT_WAV; tr[i].rate = RATE; }
    mkdir(JACK_DIR, 0755); mkdir(JACK_DIR "/headset", 0755); mkdir(JACK_DIR "/balance", 0755);

    /* started with both cables in: the 3.5 mm jack (lower voltage), one question */
    HS(1); BAL(1);
    CHECK(!audio_init(150, 90, 0), "audio_init");
    CHECK(ask() == 2, "demarrage avec un cable 3,5 : question");
    CHECK(ask() == 1, "... une seule fois");
    audio_play_queue(&lib, idx, 2, 0);
    is("les deux prises au demarrage", AOUT_PHONES, P_35, AS_PLAYING);

    /* the last one plugged wins */
    HS(0); is("3,5 retire, 2,5 en place", AOUT_PHONES, P_25, AS_PLAYING);
    CHECK(ask() == 0, "2,5 seule : pas de question");
    HS(1); is("3,5 branche apres", AOUT_PHONES, P_35, AS_PLAYING);
    CHECK(ask() == 2, "3,5 branche : question");
    BAL(0); usleep(700000); BAL(1); is("2,5 branche apres", AOUT_PHONES, P_25, AS_PLAYING);
    CHECK(ask() == 0, "2,5 en usage : pas de question");

    /* question without an answer: headphones, at their volume */
    HS(0); BAL(0); usleep(700000); HS(1);
    is("sans reponse", AOUT_PHONES, P_35, AS_PLAYING);
    CHECK(ask() == 2, "question");
    is("question affichee", AOUT_PHONES, P_35, AS_PLAYING);

    /* line chosen, then the cable removed, then another one */
    audio_set_out(AOUT_LINE); is("ligne choisie", AOUT_LINE, P_LINE, AS_PLAYING);
    CHECK(ask() != 2, "ligne : pas de question");
    HS(0); is("cable de ligne retire", AOUT_PHONES, 0, AS_PAUSED);
    CHECK(audio_out_msg() == 1, "message : cable retire");
    HS(1); is("casque a la place", AOUT_PHONES, 0, AS_PAUSED);
    CHECK(ask() == 2, "nouveau cable : nouvelle question");
    audio_resume(); is("reprise", AOUT_PHONES, P_35, AS_PLAYING);

    /* balanced headphones plugged while on line: they take over, at their volume, without stopping */
    audio_set_out(AOUT_LINE); is("ligne", AOUT_LINE, P_LINE, AS_PLAYING);
    BAL(1); is("2,5 branche pendant la ligne", AOUT_PHONES, P_25, AS_PLAYING);
    CHECK(audio_out_msg() == 2, "message : casque branche");
    audio_set_out(AOUT_LINE); is("ligne choisie, 2,5 toujours en place", AOUT_LINE, P_LINE, AS_PLAYING);
    HS(0); is("ligne retiree, 2,5 en place", AOUT_PHONES, 0, AS_PAUSED);
    audio_resume(); is("reprise en 2,5", AOUT_PHONES, P_25, AS_PLAYING);

    /* same thing while paused */
    HS(1); usleep(700000); audio_set_out(AOUT_LINE); usleep(400000); audio_pause(); is("ligne en pause", AOUT_LINE, 0, AS_PAUSED);
    BAL(0); usleep(400000); BAL(1); is("2,5 branche, ligne en pause", AOUT_PHONES, 0, AS_PAUSED);
    audio_resume(); is("reprise", AOUT_PHONES, P_25, AS_PLAYING);
    BAL(0); usleep(700000);

    /* deep sleep: nobody watches the jack, the cable may have been swapped */
    audio_set_out(AOUT_LINE); usleep(400000); audio_pause(); is("ligne avant la veille", AOUT_LINE, 0, AS_PAUSED);
    audio_woken(); audio_resume();
    is("reveil puis lecture", AOUT_PHONES, P_35, AS_PLAYING);
    CHECK(ask() == 2, "reveil apres la ligne : question");
    audio_woken(); CHECK(ask() == 1, "reveil apres le casque : pas de question");

    /* Bluetooth: the question waits for the return to the jack */
    HS(0); usleep(700000);
    audio_set_bt("02:00:00:00:00:01"); usleep(500000); HS(1);
    CHECK(ask() == 0 && ask() == 0, "Bluetooth : pas de question");
    audio_set_bt(NULL); usleep(300000);
    CHECK(ask() == 2, "retour a la prise : question");
    is("retour du Bluetooth", AOUT_PHONES, P_35, AS_PLAYING);

    /* coaxial: a new cable brings back the headphones, paused */
    HS(0); usleep(700000); audio_set_out(AOUT_COAX); usleep(600000);
    HS(1); is("casque branche en coaxial", AOUT_PHONES, 0, AS_PAUSED);
    CHECK(ask() == 2, "question apres le coaxial");

    audio_shutdown();
    remove(A); remove(B);
    printf("test_out : %d controles, %d echec(s)\n", checks, fails);
    return fails != 0;
}
