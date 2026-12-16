/* test_btsleep.c: deep sleep and Bluetooth (make test-host). The real bt.c with a simulated adapter, and the clock of the deep sleep. */
#include <stdarg.h>
#include <stdio.h>
#include <string.h>
#include <sys/types.h>
#include <unistd.h>
#include <sys/wait.h>
#include "slpgate.h"

static double clk = 1000;
static int radio = 1, linked = 1, pref = 1, done, n_off, n_on, n_call;
static double t_on, t_call;
static pid_t t_fork(void) { done = 0; return 4242; }
static pid_t t_waitpid(pid_t p, int *s, int f);
static int t_access(const char *p, int m) { (void)m; return strstr(p, "bt_on") ? (pref ? 0 : -1) : 0; }
#define fork t_fork
#define waitpid t_waitpid
#define access t_access
#define kill(p, s) ((void)0)
#include "../bt.c"
#undef fork
#undef waitpid
#undef access

#define HP "02:00:00:00:00:01"
double mono(void) { return clk; }
void L(const char *f, ...) { (void)f; }
int btbus_sink(const char *m) { (void)m; return linked ? SINK_UP : SINK_NONE; }
void btbus_watch_start(void) { }
int btbus_watch_fd(void) { return -1; }
int btbus_watch_poll(void) { return 0; }
int btfreq_fix(void) { return 0; }
void btfreq_watch(int on) { (void)on; }
void btfreq_poll(void) { }
int btfreq_volume_new(void) { return 0; }
void btfreq_volume_forget(void) { }
int btbus_player(void) { return 1; }
void btcaps_want(const char *m) { (void)m; }

static int checks, bad;
#define CHECK(c, ...) do { checks++; if (!(c)) { bad++; printf("FAILED line %d: ", __LINE__); printf(__VA_ARGS__); puts(""); } } while (0)

/* the task ends when the test says so; its effect on the adapter is written where the HiBy tools write it */
static pid_t t_waitpid(pid_t p, int *s, int f)
{
    if (!(f & WNOHANG)) return p;
    if (!done) return 0;
    *s = 0;
    if (jkind == BTJ_POWER) { radio = jwant_on; if (!radio) linked = 0; }
    if (jkind == BTJ_RECALL) linked = 1;
    FILE *o = fopen(F_INFO, "w");
    if (o) { fprintf(o, "Powered: %d\n", radio); fclose(o); }
    o = fopen(F_LIST, "w");
    if (o) { fprintf(o, "[{\"MAC\":\"" HP "\",\"Name\":\"Casque\",\"Paired\":1,\"Connected\":%d,\"UUIDs\":[\"AudioSink\"]}]", linked); fclose(o); }
    return p;
}
/* main loop during s seconds: each task lasts 1.5 s; notes when the power and the call back start */
static void spin(double s)
{
    static int last;
    static double t0;
    for (double e = clk + s; clk < e; clk += 0.05) {
        bt_tick();
        int k = st.job;
        if (k != last) {
            t0 = clk;
            if (k == BTJ_POWER && jwant_on) { n_on++; t_on = clk; }
            if (k == BTJ_POWER && !jwant_on) n_off++;
            if (k == BTJ_RECALL) { n_call++; t_call = clk; }
            last = k;
        }
        if (k && clk - t0 >= 1.5) done = 1;
    }
}
static void up(int with)                              /* Bluetooth on, headphones connected or not */
{
    radio = 1; linked = with; pref = 1;
    g_recall = 0; jpid = 0; st.job = 0; st.state = BTS_ON;
    snprintf(g_last, sizeof g_last, "%s", HP);
    bt_refresh(); spin(3);
    CHECK(st.state == BTS_ON && !!st.cur_mac[0] == with, "depart : etat %d casque '%s'", st.state, st.cur_mac);
    n_on = n_off = n_call = 0;
}
static void to_sleep(void)
{
    for (int i = 0; i < 200 && !bt_sleep_ready(); i++) spin(0.05);
    CHECK(bt_sleep_ready() && st.state == BTS_OFF && !radio, "adaptateur pas eteint avant la veille");
}

static void t_gate(void)
{
    /* music for 20 min with the screen off, then pause: the delay starts at the pause, not when the screen went off */
    double since = 0;
    since = slp_since(since, 1200, 1, 0);
    CHECK(since == 1200, "lecture : %.0f", since);
    since = slp_since(since, 1200.1, 0, 0);
    CHECK(!slp_due(since, 1200.1, 2), "veille des la pause");
    CHECK(!slp_due(since, 1319, 2), "veille avant 2 min");
    CHECK(slp_due(since, 1320, 2), "pas de veille apres 2 min");
    /* a button of the headphones starts the delay again, even if nothing plays */
    since = slp_since(since, 1310, 0, 1309);
    CHECK(!slp_due(since, 1428, 2) && slp_due(since, 1429, 2), "touche : %.0f", since);
    /* an older button does not move it back */
    CHECK(slp_since(2000, 2001, 0, 1309) == 2000, "touche ancienne");
    CHECK(!slp_due(0, 1e6, 0), "jamais = jamais");
}
int main(void)
{
    t_gate();

    /* normal sleep with headphones: turned on again and called back without waiting */
    up(1); to_sleep(); bt_wake(); double t = clk; spin(12);
    CHECK(n_on == 1 && n_call == 1, "reveil : %d allumages, %d rappels", n_on, n_call);
    CHECK(t_call - t < 3, "rappel %.1f s apres le reveil", t_call - t);
    CHECK(st.cur_mac[0], "casque non reconnecte");

    /* no headphones before: they are still given the time to come by themselves */
    up(0); to_sleep(); bt_wake(); t = clk; spin(12);
    CHECK(n_on == 1 && n_call >= 1 && t_call - t > 5, "sans casque : rappel %.1f s apres le reveil", t_call - t);

    /* the sleep is given up while the adapter is still turning off (screen back on, music): it must come back */
    up(1); CHECK(!bt_sleep_ready(), "pret trop tot"); spin(0.3); bt_sleep_cancel(); spin(12);
    CHECK(st.state == BTS_ON && st.cur_mac[0], "veille abandonnee : adaptateur %d, casque '%s'", st.state, st.cur_mac);

    /* called at every turn of the loop, nothing to undo: no effect */
    up(1); for (int i = 0; i < 50; i++) { bt_sleep_cancel(); spin(0.05); }
    CHECK(!n_on && !n_off, "annulation sans objet : %d / %d", n_on, n_off);

    /* waking while a status read is running: the power on is not lost */
    up(1); to_sleep(); bt_refresh(); bt_wake(); spin(12);
    CHECK(st.state == BTS_ON, "allumage perdu pendant une lecture d'etat");

    /* turned off by the user: stays off */
    up(1); pref = 0; bt_power(0); spin(3); bt_sleep_cancel(); spin(5); to_sleep(); bt_wake(); spin(12);
    CHECK(st.state == BTS_OFF && !n_on, "rallume contre le choix de l'utilisateur");

    printf("test_btsleep : %d checks, %d failures\n", checks, bad);
    return bad != 0;
}
