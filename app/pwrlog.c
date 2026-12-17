/* pwrlog.c: see pwrlog.h. A single thread (interface). */
#define _GNU_SOURCE
#include "pwrlog.h"
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#define SAMPLE_S 60.0                 /* one line of battery.csv per minute */
#define FLUSH_N 5                     /* grouped writes: the last sign of life is known within 5 min */
#define MAX_B (4 * 1024 * 1024)       /* per file; beyond this it becomes .1 (about a month of continuous use) */
#define SHORT_PLUG_S 600              /* short plug without gain: the current discharge goes on */

/* totals of a discharge: from its start, and from the previous milestone */
typedef struct {
    long t0;                          /* start time */
    int pct, mv;
    double on, play, screen, sleep, off;      /* seconds: on (sleep excluded), playback, screen, sleep, off */
    int raw;                          /* kernel percentage at the start */
    int offs, lost, sleeps, hiby, plugs;      /* shutdowns or restarts, including unclean ones; sleeps; HiBy sessions; short plugs */
} leg_t;
static struct {
    char boot_id[48], reason[24], from[24];
    long alive;                       /* last sign of life */
    int pct, mv, next, cyc, plugged;  /* next: next milestone (0: none); cyc: discharge being followed */
    long plug_t; int plug_pct;
    long blog;                        /* boot.log already read up to here */
    leg_t tot, leg;
} P;
static char f_state[200], f_ev[200], f_csv[200], d_diag[200], f_blog[200];
static char csv[4096], ev[8192];      /* waiting: card missing or lent to the PC */
static int ncsv, opened;
static double last_m, last_row, tick_m;
static pl_sample_t cur;

/* ---------------------------------------------------------------- files */
static const char *stamp(time_t t)
{
    static char b[2][40];
    static int k;
    struct tm tm;
    k ^= 1;
    if (!localtime_r(&t, &tm) || !strftime(b[k], sizeof b[k], "%Y-%m-%d %H:%M:%S %z", &tm)) b[k][0] = 0;
    return b[k];
}
static const char *dur(double s)
{
    static char b[8][24];
    static int k;
    long v = s > 0 ? (long)(s + 0.5) : 0;
    k = (k + 1) & 7;
    snprintf(b[k], sizeof b[k], "%ld:%02ld:%02ld", v / 3600, v / 60 % 60, v % 60);
    return b[k];
}
static int diag_ok(void) { struct stat st; return !stat(d_diag, &st) && S_ISDIR(st.st_mode); }
static void put(const char *path, char *buf, const char *head)
{
    struct stat st;
    if (!buf[0] || !diag_ok()) return;
    int old = 0;                      /* columns of an earlier version: start a new file */
    if (head) {
        char l[300];
        FILE *h = fopen(path, "re");
        if (h) { old = fgets(l, sizeof l, h) && strcmp(l, head); fclose(h); }
    }
    if (!stat(path, &st) && (st.st_size > MAX_B || old)) { char o[210]; snprintf(o, sizeof o, "%s.1", path); rename(path, o); }
    int fresh = stat(path, &st) != 0 || st.st_size == 0;
    FILE *f = fopen(path, "ae");
    if (!f) return;
    if (fresh && head) fputs(head, f);
    int bad = fputs(buf, f) < 0;
    bad |= fflush(f) != 0;
    fsync(fileno(f));
    if (!fclose(f) && !bad) buf[0] = 0;
}
#define CSV_HEAD "time,epoch,pct,kernel_pct,mv,ma,axp,status,plugged,screen,brightness,audio,format,output,wifi,bt,cpu_pct\n"
static void save(void)
{
    char tmp[210];
    snprintf(tmp, sizeof tmp, "%s.tmp", f_state);
    FILE *f = fopen(tmp, "we");
    if (!f) return;
    fprintf(f, "PWR2\nboot=%s\nreason=%s\nfrom=%s\nnow=%ld %d %d %d %d %d\nplug=%ld %d\nblog=%ld\n", P.boot_id, P.reason, P.from, P.alive, P.pct, P.mv, P.next, P.cyc, P.plugged, P.plug_t, P.plug_pct, P.blog);
    const leg_t *l[2] = {&P.tot, &P.leg};
    for (int i = 0; i < 2; i++)
        fprintf(f, "leg%d=%ld %d %d %.0f %.0f %.0f %.0f %.0f %d %d %d %d %d %d\n", i, l[i]->t0, l[i]->pct, l[i]->mv, l[i]->on, l[i]->play, l[i]->screen, l[i]->sleep, l[i]->off, l[i]->raw, l[i]->offs, l[i]->lost, l[i]->sleeps, l[i]->hiby, l[i]->plugs);
    int bad = fflush(f) != 0;
    fsync(fileno(f));
    if (fclose(f) || bad || rename(tmp, f_state)) unlink(tmp);
}
static int load(void)
{
    memset(&P, 0, sizeof P);
    FILE *f = fopen(f_state, "re");
    char l[400];
    if (!f) return -1;
    if (!fgets(l, sizeof l, f) || strcmp(l, "PWR2\n")) { fclose(f); return -1; }
    while (fgets(l, sizeof l, f)) {
        l[strcspn(l, "\n")] = 0;
        char *v = strchr(l, '=');
        if (!v) continue;
        *v++ = 0;
        if (!strcmp(l, "boot")) snprintf(P.boot_id, sizeof P.boot_id, "%s", v);
        else if (!strcmp(l, "reason")) snprintf(P.reason, sizeof P.reason, "%s", v);
        else if (!strcmp(l, "from")) snprintf(P.from, sizeof P.from, "%s", v);
        else if (!strcmp(l, "now")) sscanf(v, "%ld %d %d %d %d %d", &P.alive, &P.pct, &P.mv, &P.next, &P.cyc, &P.plugged);
        else if (!strcmp(l, "plug")) sscanf(v, "%ld %d", &P.plug_t, &P.plug_pct);
        else if (!strcmp(l, "blog")) P.blog = atol(v);
        else if (!strcmp(l, "leg0") || !strcmp(l, "leg1")) {
            leg_t *g = l[3] == '0' ? &P.tot : &P.leg;
            if (sscanf(v, "%ld %d %d %lf %lf %lf %lf %lf %d %d %d %d %d %d", &g->t0, &g->pct, &g->mv, &g->on, &g->play, &g->screen, &g->sleep, &g->off, &g->raw, &g->offs, &g->lost, &g->sleeps, &g->hiby, &g->plugs) != 14) P.cyc = 0;
        }
    }
    fclose(f);
    return 0;
}
__attribute__((format(printf, 3, 4)))
static void event(time_t now, const char *name, const char *fmt, ...)
{
    char b[900];
    va_list a;
    va_start(a, fmt);
    vsnprintf(b, sizeof b, fmt, a);
    va_end(a);
    size_t n = strlen(ev);
    if (n + strlen(b) + 80 < sizeof ev) snprintf(ev + n, sizeof ev - n, "%s | %s | %s\n", stamp(now), name, b);
    put(f_ev, ev, NULL);
}
static void flush_all(void) { put(f_csv, csv, CSV_HEAD); put(f_ev, ev, NULL); ncsv = 0; save(); }

/* ------------------------------------------------------------------ measurements */
static void row(time_t now)
{
    char b[300];
    snprintf(b, sizeof b, "%s,%ld,%d,%d,%d,%d,%04x,%s,%d,%d,%d,%s,%s,%s,%d,%d,%d\n", stamp(now), (long)now, cur.pct, cur.raw, cur.mv, cur.ma, (unsigned)cur.axp,
             cur.status ? cur.status : "", cur.plugged, cur.screen, cur.screen ? cur.bl : 0, cur.play == 2 ? "play" : cur.play ? "pause" : "stop",
             cur.play == 2 && cur.fmt ? cur.fmt : "", cur.out ? cur.out : "", cur.wifi, cur.bt, cur.cpu);
    if (strlen(csv) + strlen(b) < sizeof csv) strcat(csv, b);
    ncsv++;
}
static void add(leg_t *g, double dt)
{
    g->on += dt;
    if (cur.play == 2) g->play += dt;
    if (cur.screen) g->screen += dt;
}
/* the time elapsed since the last call is counted with the old state */
static void account(double mono)
{
    double dt = mono - last_m;
    last_m = mono;
    if (dt <= 0 || dt > 300) return;
    if (P.cyc && !P.plugged) { add(&P.tot, dt); add(&P.leg, dt); }
}
static void gauge_check(time_t now, int pct0, int mv0)
{
    int d = cur.pct - pct0;
    if (d >= 5 || d <= -5) event(now, "GAUGE_JUMP", "pct=%d>%d mv=%d>%d plugged=%d%s", pct0, cur.pct, mv0, cur.mv, cur.plugged, cur.pct <= 3 && cur.mv > 3600 ? " suspect=yes (voltage is normal)" : "");
}
static void take(const pl_sample_t *s)
{
    int pct = cur.pct, mv = cur.mv;
    cur = *s;
    if (cur.pct < 0 || cur.mv < 2000) { cur.pct = pct; cur.mv = mv; }     /* failed reading: the previous one is kept */
}
static void leg_start(leg_t *g, time_t now) { memset(g, 0, sizeof *g); g->t0 = (long)now; g->pct = cur.pct; g->raw = cur.raw; g->mv = cur.mv; }
static void cycle_start(time_t now, const char *why)
{
    leg_start(&P.tot, now); leg_start(&P.leg, now);
    P.cyc = 1;
    P.next = cur.pct > 75 ? 75 : cur.pct > 50 ? 50 : cur.pct > 25 ? 25 : cur.pct > 10 ? 10 : 0;
    event(now, "CYCLE_START", "pct=%d mv=%d why=%s%s", cur.pct, cur.mv, why, cur.pct < 98 ? " note=not_full" : "");
}
static void leg_text(char *b, size_t n, const leg_t *g, time_t now)
{
    int d = g->pct - cur.pct;
    double h = g->on / 3600;
    snprintf(b, n, "from=%d%% to=%d%% kernel=%d%%>%d%% mv=%d>%d elapsed=%s on=%s playing=%s screen=%s sleep=%s off=%s continuous=%s power_cycles=%d unclean=%d sleeps=%d hiby_sessions=%d short_plugs=%d drain_per_on_hour=%.1f%%",
             g->pct, cur.pct, g->raw, cur.raw, g->mv, cur.mv, dur((double)((long)now - g->t0)), dur(g->on), dur(g->play), dur(g->screen), dur(g->sleep), dur(g->off),
             g->offs ? "no" : "yes", g->offs, g->lost, g->sleeps, g->hiby, g->plugs, h > 0.01 ? d / h : 0.0);
}
/* gauge obviously wrong (seen on an R3 with a replaced battery: 0 % at startup): no milestone on this reading */
static int gauge_bad(void) { return cur.pct <= 3 && cur.mv > 3600; }
static void milestones(time_t now)
{
    if (!P.cyc || P.plugged || !P.next || cur.pct > P.next || gauge_bad()) return;
    char b[640];
    int at = P.next;
    while (P.next && cur.pct <= P.next) { at = P.next; P.next = P.next > 25 ? P.next - 25 : P.next == 25 ? 10 : 0; }
    leg_text(b, sizeof b, &P.leg, now);
    event(now, "MILESTONE", "level=%d%% leg: %s", at, b);
    leg_text(b, sizeof b, &P.tot, now);
    event(now, "MILESTONE", "level=%d%% total: %s", at, b);
    leg_start(&P.leg, now);
    save();
}
static void plug(time_t now, int on)
{
    if (on == P.plugged) return;
    P.plugged = on;
    if (on) {
        P.plug_t = (long)now; P.plug_pct = cur.pct;
        event(now, "PLUGGED", "pct=%d mv=%d status=%s", cur.pct, cur.mv, cur.status ? cur.status : "");
    } else {
        long t = (long)now - P.plug_t;
        int gain = cur.pct - P.plug_pct;
        event(now, "UNPLUGGED", "pct=%d mv=%d gained=%d%% after=%s", cur.pct, cur.mv, gain, dur((double)t));
        if (P.cyc && t >= 0 && t < SHORT_PLUG_S && gain <= 1) { P.tot.plugs++; P.leg.plugs++; }
        else cycle_start(now, "unplugged");
    }
    save();
}
/* HiBy interface sessions since the last time: the startup script notes them in boot.log */
static int hiby_sessions(void)
{
    struct stat st;
    int n = 0;
    if (!f_blog[0] || stat(f_blog, &st)) return 0;
    if (st.st_size < P.blog) P.blog = 0;
    FILE *f = fopen(f_blog, "re");
    char l[300];
    if (!f) return 0;
    if (!fseek(f, P.blog, SEEK_SET)) while (fgets(l, sizeof l, f)) if (strstr(l, "player: UI HiBy d'origine")) n++;
    fclose(f);
    P.blog = (long)st.st_size;
    return n;
}

/* ---------------------------------------------------------------- interface */
int pwrlog_peek(const pl_open_t *o, char *reason, size_t n)
{
    snprintf(f_state, sizeof f_state, "%s/pwr.state", o->data_dir);
    snprintf(f_blog, sizeof f_blog, "%s", o->boot_log ? o->boot_log : "");
    if (n) reason[0] = 0;
    if (load()) return -1;
    if (P.boot_id[0] && !strcmp(P.boot_id, o->boot_id)) return 1;
    if (!hiby_sessions() && n) snprintf(reason, n, "%s", P.reason);
    return 0;
}
void pwrlog_note(time_t now, const char *name, const char *fmt, ...)
{
    if (!f_ev[0]) return;                                   /* before pwrlog_open: nowhere to write */
    char b[700];
    va_list a;
    va_start(a, fmt);
    vsnprintf(b, sizeof b, fmt, a);
    va_end(a);
    event(now, name, "%s", b);
}
void pwrlog_open(const pl_open_t *o, time_t now, double mono, const pl_sample_t *s)
{
    snprintf(f_state, sizeof f_state, "%s/pwr.state", o->data_dir);
    snprintf(d_diag, sizeof d_diag, "%s", o->diag_dir);
    snprintf(f_ev, sizeof f_ev, "%s/power-events.log", o->diag_dir);
    snprintf(f_csv, sizeof f_csv, "%s/battery.csv", o->diag_dir);
    snprintf(f_blog, sizeof f_blog, "%s", o->boot_log ? o->boot_log : "");
    csv[0] = ev[0] = 0; ncsv = 0;
    memset(&cur, 0, sizeof cur);
    int known = !load();
    cur.pct = P.pct; cur.mv = P.mv;
    take(s);
    last_m = last_row = tick_m = mono;
    int hiby = hiby_sessions();
    if (!known) hiby = 0;                                   /* first launch: the old boot.log does not count */
    int same = known && P.boot_id[0] && !strcmp(P.boot_id, o->boot_id);
    if (same) event(now, o->relaunch ? "UI_RESTART" : "APP_RESTART", "pct=%d mv=%d by=%s", cur.pct, cur.mv, o->relaunch ? o->relaunch_by ? o->relaunch_by : "language_change" : P.reason[0] ? P.reason : "crash");
    else {
        long up = (long)o->uptime, gap = known ? (long)now - up - P.alive : 0;
        if (gap < 0) gap = 0;
        int clean = P.reason[0] != 0, restart = !strcmp(P.reason, "reboot") || !strcmp(P.reason, "firmware_update");
        const char *by = !known ? "unknown" : hiby || !strcmp(P.reason, "switch_to_hiby") ? "after_hiby_session" : restart ? "restart"
                       : o->src == PB_USB ? "usb_power" : o->src == PB_OTHER ? clean ? "power_button" : "power_button_or_reset" : "unknown";
        if (known && !clean) {
            const char *guess = P.mv && P.mv < 3450 ? "battery_empty" : "forced_off_or_freeze_or_card_removed";
            event((time_t)P.alive, "LAST_SIGN_OF_LIFE", "pct=%d mv=%d reason=unclean guess=%s (no shutdown was recorded, time is accurate to ~5 min)", P.pct, P.mv, guess);
        }
        event(now, "POWER_ON", "by=%s axp=%s previous_off=%s from=%s off_for=%s pct=%d>%d mv=%d>%d hiby_sessions=%d plugged=%d version=%s", by,
              o->src == PB_USB ? "usb" : o->src == PB_OTHER ? "not_usb" : "?", !known ? "unknown" : clean ? P.reason : "unclean", clean ? P.from : "unknown", dur((double)gap),
              known ? P.pct : -1, cur.pct, P.mv, cur.mv, hiby, cur.plugged, o->version);
        if (P.cyc) {
            leg_t *g[2] = {&P.tot, &P.leg};
            for (int i = 0; i < 2; i++) { g[i]->offs++; g[i]->lost += !clean; g[i]->hiby += hiby; if (hiby) continue; g[i]->off += gap; }
        }
        if (known) gauge_check(now, P.pct, P.mv);
        /* level up while off: charged while off, or gauge settling again (the voltage decides) */
        if (P.cyc && !P.plugged && cur.pct >= P.pct + 3) {
            if (cur.plugged) P.cyc = 0; else cycle_start(now, "level_rose_while_off");
        }
    }
    snprintf(P.boot_id, sizeof P.boot_id, "%s", o->boot_id);
    P.reason[0] = P.from[0] = 0;
    P.alive = (long)now; P.pct = cur.pct; P.mv = cur.mv;
    opened = 1;
    if (!known) { P.plugged = !!cur.plugged; P.plug_t = (long)now; P.plug_pct = cur.pct; if (!cur.plugged) cycle_start(now, "first_run"); }
    else plug(now, !!cur.plugged);
    milestones(now);
    row(now);
    flush_all();
}
void pwrlog_state(double mono, const pl_sample_t *s)
{
    if (!opened) return;
    account(mono);
    take(s);
}
void pwrlog_tick(time_t now, double mono, const pl_sample_t *s)
{
    if (!opened) return;
    account(mono);
    take(s);
    gauge_check(now, P.pct, P.mv);
    long jump = (long)now - P.alive - (long)(mono - tick_m);        /* clock set (network, setting): shift the start times */
    tick_m = mono;
    if (jump > 60 || jump < -60) {
        P.tot.t0 += jump; P.leg.t0 += jump; P.plug_t += jump;
        event(now, "CLOCK_SET", "shift=%+lds", jump);
    }
    P.alive = (long)now; P.pct = cur.pct; P.mv = cur.mv;
    plug(now, !!cur.plugged);
    milestones(now);
    if (mono - last_row >= SAMPLE_S - 1) {
        last_row = mono;
        row(now);
        if (ncsv >= FLUSH_N) flush_all();
    }
}
static double sl_mono;
static int sl_pct, sl_mv;
void pwrlog_sleep(time_t now, double mono, const pl_sample_t *s, int alarm_s)
{
    pwrlog_tick(now, mono, s);
    sl_mono = mono; sl_pct = cur.pct; sl_mv = cur.mv;
    event(now, "SLEEP", "pct=%d mv=%d wake_alarm=%s", cur.pct, cur.mv, alarm_s > 0 ? dur(alarm_s) : "none");
    flush_all();
}
void pwrlog_wake(time_t now, double mono, const pl_sample_t *s, double slept, int ok, const char *by)
{
    if (!opened) return;
    last_m = tick_m = mono;                                 /* sleep is not time spent on */
    take(s);
    P.alive = (long)now; P.pct = cur.pct; P.mv = cur.mv;
    if (ok && P.cyc && !P.plugged) { P.tot.sleep += slept; P.leg.sleep += slept; P.tot.sleeps++; P.leg.sleeps++; }
    event(now, "WAKE", "by=%s slept=%s pct=%d>%d mv=%d>%d%s", by, dur(slept), sl_pct, cur.pct, sl_mv, cur.mv, ok ? "" : " error=suspend_failed");
    milestones(now);
    save();
}
void pwrlog_exit(time_t now, double mono, const pl_sample_t *s, const char *reason, const char *from)
{
    if (!opened) return;
    account(mono);
    take(s);
    P.alive = (long)now; P.pct = cur.pct; P.mv = cur.mv;
    snprintf(P.reason, sizeof P.reason, "%s", reason);
    snprintf(P.from, sizeof P.from, "%s", from);
    if (strcmp(reason, "ui_restart")) event(now, !strcmp(reason, "reboot") || !strcmp(reason, "firmware_update") || !strcmp(reason, "switch_to_hiby") ? "RESTART" : "POWER_OFF",
                                            "reason=%s from=%s pct=%d mv=%d session=%s", reason, from, cur.pct, cur.mv, dur(mono));
    row(now);
    flush_all();
    opened = 0;
}
