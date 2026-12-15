/* test_pwrlog.c : test hote de pwrlog.c, horloge simulee (make test-host) */
#include "pwrlog.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#define D "build/host/pwr"
static int fails;
#define CHECK(c, m) do { if (!(c)) { fails++; printf("ECHEC l.%d : %s\n", __LINE__, m); } } while (0)
static time_t now = 1797300000;
static double up;                                  /* horloge monotone : repart a zero au demarrage */
static pl_sample_t s = {.pct = 100, .raw = 90, .mv = 4180, .ma = 100, .status = "Discharging", .out = "phones", .fmt = "flac-44100-16", .bl = 128};
static char text[200000];
static const char *rd(const char *f)
{
    FILE *h = fopen(f, "r");
    size_t n = h ? fread(text, 1, sizeof text - 1, h) : 0;
    text[n] = 0;
    if (h) fclose(h);
    return text;
}
static const char *evs(void) { return rd(D "/diag/power-events.log"); }
static int count(const char *h, const char *w) { int n = 0; for (const char *p = h; (p = strstr(p, w)); p++) n++; return n; }
static const char *last(const char *w) { const char *h = evs(), *r = ""; for (const char *p = h; (p = strstr(p, w)); p++) r = p; return r; }
static int line_has(const char *l, const char *w) { const char *e = strchr(l, '\n'), *p = strstr(l, w); return p && e && p < e; }
static void boot(const char *id, int src, int relaunch)
{
    if (!relaunch) up = 9;
    pl_open_t o = {.data_dir = D, .diag_dir = D "/diag", .boot_log = D "/diag/boot.log", .boot_id = id, .version = "test", .src = src, .relaunch = relaunch, .uptime = up};
    pwrlog_open(&o, now, up, &s);
}
/* n secondes d'utilisation, la charge descendant jusqu'a `to` */
static void use(int sec, int to)
{
    int from = s.pct, mv = s.mv;
    for (int t = 30; t <= sec; t += 30) {
        now += 30; up += 30;
        s.pct = from + (to - from) * t / sec; s.mv = mv - (from - s.pct) * 8;
        pwrlog_tick(now, up, &s);
    }
}
static void off(const char *why, const char *from, int gap) { pwrlog_exit(now, up, &s, why, from); now += gap; }
static void blog(const char *t) { FILE *f = fopen(D "/diag/boot.log", "a"); fputs(t, f); fclose(f); }

int main(void)
{
    if (system("rm -rf " D " && mkdir -p " D "/diag")) return 1;
    blog("5.9 player: UI HiBy d'origine (ancien)\n");
    { FILE *f = fopen(D "/diag/battery.csv", "w"); fputs("time,epoch,pct,mv,ma,mw\nold\n", f); fclose(f); }     /* file of an earlier version */
    /* premier lancement, branche et plein, puis debranche */
    s.plugged = 1; s.status = "Full"; boot("a", PB_OTHER, 0);
    CHECK(line_has(last("POWER_ON"), "by=unknown") && line_has(last("POWER_ON"), "hiby_sessions=0"), "premier lancement");
    CHECK(!count(evs(), "CYCLE_START"), "pas de decharge tant que c'est branche");
    use(600, 100); s.plugged = 0; s.status = "Discharging"; use(30, 100);
    CHECK(line_has(last("CYCLE_START"), "pct=100") && !line_has(last("CYCLE_START"), "not_full"), "decharge depuis 100 %");
    /* 100 -> 75 sans interruption : 2 h de lecture, ecran allume la premiere heure */
    s.play = 2; s.screen = 1; pwrlog_state(up, &s); use(3600, 88); s.screen = 0; pwrlog_state(up, &s); use(3600, 75);
    const char *l = last("level=75% leg");
    CHECK(*l && line_has(l, "continuous=yes") && line_has(l, "power_cycles=0"), "palier 75 continu");
    CHECK(line_has(l, "from=100% to=75%") && line_has(l, "playing=2:00:00") && line_has(l, "screen=1:00:00") && line_has(l, "drain_per_on_hour=12."), "palier 75 : durees");
    CHECK(line_has(l, "kernel=90%>90%"), "kernel percentage");
    /* 75 -> 50 : arret par le menu, rallumage au bouton 1 h apres, redemarrage, puis veille */
    use(1800, 70); off("user_power_off", "power_menu", 3600);
    CHECK(line_has(last("POWER_OFF"), "reason=user_power_off from=power_menu"), "arret par le menu");
    boot("b", PB_OTHER, 0);
    CHECK(line_has(last("POWER_ON"), "by=power_button") && line_has(last("POWER_ON"), "previous_off=user_power_off from=power_menu off_for=0:59:5"), "rallume au bouton");
    use(600, 68); off("reboot", "power_menu", 40); boot("c", PB_OTHER, 0);
    CHECK(line_has(last("POWER_ON"), "by=restart") && line_has(last("RESTART"), "reason=reboot"), "redemarrage");
    s.play = 1; pwrlog_sleep(now, up, &s, 1500); now += 1500; s.pct = 67; pwrlog_wake(now, up, &s, 1500, 1, "rtc_alarm");
    CHECK(line_has(last("WAKE"), "by=rtc_alarm slept=0:25:00 pct=68>67"), "reveil");
    off("auto_off", "idle_timer", 7200);
    boot("d", PB_USB, 0);
    CHECK(line_has(last("POWER_ON"), "by=usb_power") && line_has(last("POWER_ON"), "previous_off=auto_off from=idle_timer"), "extinction automatique puis cable");
    /* arret sans adieu */
    use(900, 60); now += 5000; boot("e", PB_OTHER, 0);
    l = last("POWER_ON");
    CHECK(line_has(l, "by=power_button_or_reset") && line_has(l, "previous_off=unclean"), "arret brutal reconnu");
    CHECK(line_has(last("LAST_SIGN_OF_LIFE"), "guess=forced_off"), "cause probable");
    /* jauge a 0 % alors que la tension est bonne : ni palier ni arret de la decharge */
    int p = s.pct, mv = s.mv; s.pct = 0; now += 30; up += 30; pwrlog_tick(now, up, &s);
    CHECK(line_has(last("GAUGE_JUMP"), "suspect=yes") && !count(evs(), "level=50%"), "0 % suspect ignore");
    s.pct = p; s.mv = mv; use(1800, 50);
    l = last("level=50% leg");
    CHECK(line_has(l, "from=75% to=50%") && line_has(l, "continuous=no") && line_has(l, "power_cycles=4") && line_has(l, "unclean=1") && line_has(l, "sleeps=1") && line_has(l, "sleep=0:25:00"), "palier 50 interrompu");
    /* branchement bref (lecture du journal sur le PC), interface relancee, passage par HiBy */
    s.plugged = 1; use(120, 50); s.plugged = 0; use(30, 50);
    off("ui_restart", "language_setting", 2); boot("e", PB_OTHER, 1);
    CHECK(count(evs(), "UI_RESTART") == 1 && !strstr(last("UI_RESTART"), "POWER_ON"), "relance de l'interface");
    off("switch_to_hiby", "settings", 600); blog("6.1 player: UI HiBy d'origine (drapeau)\n"); boot("f", PB_OTHER, 0);
    CHECK(line_has(last("POWER_ON"), "by=after_hiby_session") && line_has(last("POWER_ON"), "hiby_sessions=1"), "passage par HiBy");
    use(3000, 25);
    l = last("level=25% total");
    CHECK(line_has(l, "from=100% to=25%") && line_has(l, "power_cycles=5") && line_has(l, "hiby_sessions=1") && line_has(l, "short_plugs=1"), "palier 25, total");
    CHECK(count(evs(), "MILESTONE") == 6 && count(evs(), "CYCLE_START") == 1, "trois paliers, une seule decharge");
    /* batterie vide, recharge eteint */
    s.pct = 8; s.mv = 3300; use(600, 2); now += 9000; s.pct = 90; s.mv = 4050; boot("g", PB_USB, 0);
    CHECK(line_has(last("LAST_SIGN_OF_LIFE"), "guess=battery_empty"), "batterie vide");
    CHECK(line_has(last("CYCLE_START"), "why=level_rose_while_off note=not_full"), "recharge eteint : nouvelle decharge");
    /* plantage : meme demarrage du noyau */
    boot("g", PB_USB, 1); CHECK(1, "");
    use(300, 89); { double u = up; pl_open_t o = {D, D "/diag", NULL, "g", "test", PB_USB, 0, u}; pwrlog_open(&o, now, u, &s); }
    CHECK(line_has(last("APP_RESTART"), "by=crash"), "plantage de l'application");
    /* mesures : une par minute */
    int rows = count(rd(D "/diag/battery.csv"), "\n"), head = count(text, "time,epoch");
    CHECK(strstr(rd(D "/diag/battery.csv.1"), "old") != NULL && !strstr(rd(D "/diag/battery.csv"), "old"), "older columns set aside");
    CHECK(head == 1 && rows >= 285 && rows <= 310, "battery.csv");
    /* horloge remise a l'heure en cours de decharge : les durees ne bougent pas */
    s.pct = 77; s.mv = 3990; s.plugged = 1; use(900, 80); s.plugged = 0; use(30, 80); use(600, 78);
    now += 3 * 86400; use(600, 75); l = last("level=75% total");
    CHECK(count(evs(), "CLOCK_SET") == 1 && line_has(l, "from=80% to=75%") && line_has(l, "elapsed=0:20:") && line_has(l, "on=0:20:00"), "horloge remise a l'heure");
    rows = count(rd(D "/diag/battery.csv"), "\n");
    /* carte retiree puis remise : rien de perdu */
    if (rename(D "/diag", D "/x")) return 1;
    s.plugged = 1; use(60, 89); s.plugged = 0; use(660, 88);
    CHECK(access(D "/diag", F_OK), "dossier jamais cree");
    if (rename(D "/x", D "/diag")) return 1;
    use(300, 88);
    CHECK(strstr(last("UNPLUGGED"), "UNPLUGGED") != NULL && count(rd(D "/diag/battery.csv"), "\n") >= rows + 15, "carte remise");
    printf("test_pwrlog : %d echec(s), %d mesures\n", fails, rows);
    if (getenv("SHOW")) fputs(evs(), stdout);
    return fails != 0;
}
