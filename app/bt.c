/* bt.c: Bluetooth through the original tools (bt-adapter, bt-device, bt-connect), one task at a time, in a child process.
 * The results go through JSON files in /tmp (option -p of the HiBy tools). See RAPPORT §27. */
#include <ctype.h>
#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>
#include "bt.h"
#include "btbus.h"
#include "app.h"
#include "btcaps.h"
#include "btfreq.h"

#define F_LIST "/tmp/hibyui_bt_list.json"
#define F_SCAN "/tmp/hibyui_bt_scan.json"
#define F_INFO "/tmp/hibyui_bt_info.txt"
#define BT_MAXD 24
#define REFRESH "bt-adapter -i >" F_INFO " 2>&1; bt-device -l -p " F_LIST " >/dev/null 2>&1"

typedef struct { char mac[18], name[40]; int paired, connected, rssi, sink, major; } rec_t;
static rec_t known[BT_MAXD], seen[BT_MAXD];
static int nknown, nseen;
static bstat_t st = {BTS_NA};
static pid_t jpid;
static double jt0;
static int jkind, jwant_on;
static int g_scanning, g_dirty, g_stale;
static int g_boot;                      /* startup: waiting for the end of /usr/bin/bt_init */
static int g_hold;                      /* charge-only mode: the startup leaves Bluetooth off */
static double g_boot_t;
#define BT_PREF DATA_DIR "/bt_on"       /* present: the user left Bluetooth on */
static int g_pending;                    /* the requested device is opening its audio stream */
static char jmac[18];
/* call back: after turning on, if the last headphones do not come back by themselves (they give up after a long cut) */
#define BT_LAST DATA_DIR "/bt_last"
static char g_last[18];
static int g_recall;                     /* tries left */
static double g_recall_t;
static int g_slp_cut, g_slp_hp;          /* turned off by us for deep sleep; headphones were connected at that moment */
static int g_back;                       /* to be turned on again, as soon as the task in progress is over */
static void last_load(void)
{
    FILE *f = fopen(BT_LAST, "r");
    if (!f) return;
    if (fscanf(f, "%17s", g_last) != 1 || !bt_mac_ok(g_last)) g_last[0] = 0;
    fclose(f);
}
static void last_set(const char *mac)
{
    if (!strcmp(mac, g_last)) return;
    snprintf(g_last, sizeof g_last, "%s", mac);
    if (!mac[0]) { unlink(BT_LAST); return; }
    FILE *f = fopen(BT_LAST, "w");
    if (f) { fprintf(f, "%s\n", mac); fclose(f); }
}
/* the user acts: a call back in progress gives way */
static void recall_yield(void)
{
    if (jpid > 0 && jkind == BTJ_RECALL) {
        kill(-jpid, SIGKILL);
        waitpid(jpid, NULL, 0);
        jpid = 0;
        st.job = BTJ_NONE;
        g_dirty = 1;
    }
}


int bt_mac_ok(const char *m)
{
    if (!m || strlen(m) != 17) return 0;
    for (int i = 0; i < 17; i++) {
        if (i % 3 == 2) { if (m[i] != ':') return 0; }
        else if (!isxdigit((unsigned char)m[i])) return 0;
    }
    return 1;
}

/* ------------------------------------------------------------- reading the JSON of the tools */
static char *slurp(const char *path)
{
    FILE *f = fopen(path, "r");
    if (!f) return NULL;
    char *b = malloc(16384);
    if (!b) { fclose(f); return NULL; }
    size_t n = fread(b, 1, 16383, f);
    b[n] = 0;
    fclose(f);
    return b;
}
/* text or numeric value of key k in [o, e); returns 0 if missing */
static int jget(const char *o, const char *e, const char *k, char *out, size_t cap)
{
    char pat[32];
    snprintf(pat, sizeof pat, "\"%s\"", k);
    const char *p = strstr(o, pat);
    if (!p || p >= e) return 0;
    p += strlen(pat);
    while (p < e && (*p == ':' || isspace((unsigned char)*p))) p++;
    size_t n = 0;
    if (*p == '"') {
        p++;
        while (p < e && *p != '"' && n + 1 < cap) {
            if (*p == '\\' && p + 1 < e) p++;
            out[n++] = *p++;
        }
    } else {
        while (p < e && *p != ',' && *p != '}' && *p != ']' && !isspace((unsigned char)*p) && n + 1 < cap) out[n++] = *p++;
    }
    out[n] = 0;
    return 1;
}
static int jbool(const char *v) { return v[0] == '1' || v[0] == 't'; }
static void utf8_cut(char *s, size_t cap)
{
    if (strlen(s) < cap) return;
    size_t n = cap - 1;
    while (n > 0 && ((unsigned char)s[n] & 0xC0) == 0x80) n--;
    s[n] = 0;
}
static int parse_devs(const char *path, rec_t *v, int max)
{
    char *b = slurp(path);
    if (!b) return 0;
    int n = 0;
    const char *p = b;
    for (;;) {
        const char *o = strstr(p, "\"MAC\"");
        if (!o) break;
        const char *e = strstr(o + 5, "\"MAC\"");
        if (!e) e = b + strlen(b);
        if (n < max) {
            rec_t *r = &v[n];
            char t[160];
            memset(r, 0, sizeof *r);
            if (jget(o, e, "MAC", t, sizeof t) && bt_mac_ok(t)) {
                snprintf(r->mac, sizeof r->mac, "%s", t);
                if (!jget(o, e, "Name", r->name, sizeof r->name) || !r->name[0]) snprintf(r->name, sizeof r->name, "%s", r->mac);
                utf8_cut(r->name, sizeof r->name);
                if (jget(o, e, "Paired", t, sizeof t)) r->paired = jbool(t);
                if (jget(o, e, "Connected", t, sizeof t)) r->connected = jbool(t);
                if (jget(o, e, "RSSI", t, sizeof t)) r->rssi = atoi(t);
                if (jget(o, e, "Class", t, sizeof t)) r->major = (atoi(t) >> 8) & 0x1f;
                const char *u = strstr(o, "\"UUIDs\"");
                if (u && u < e) {
                    const char *ue = strchr(u, ']');
                    if (!ue || ue > e) ue = e;
                    size_t ul = (size_t)(ue - u);
                    char *tmp = malloc(ul + 1);
                    if (tmp) { memcpy(tmp, u, ul); tmp[ul] = 0; r->sink = strstr(tmp, "AudioSink") != NULL; free(tmp); }
                    if (!r->sink && ul < 16) r->sink = r->major == 4;       /* empty UUID list (device not queried yet): audio class */
                } else r->sink = r->major == 4;
                if (r->mac[0]) n++;
            }
        }
        p = o + 5;
    }
    free(b);
    return n;
}

static void parse_info(void)
{
    char *b = slurp(F_INFO);
    if (!b) return;
    char *p = strstr(b, "Powered:");
    if (p) st.state = atoi(p + 8) ? BTS_ON : BTS_OFF;
    else if (st.state == BTS_NA) st.state = BTS_NA;
    free(b);
}

static char fake_mac[18], fake_name[40];          /* test bench (bt_debug_fake): survives the status reads */
static void refresh_lists(void)
{
    nknown = parse_devs(F_LIST, known, BT_MAXD);
    parse_info();
    char om[18], on[40];
    snprintf(om, sizeof om, "%s", st.cur_mac); snprintf(on, sizeof on, "%s", st.cur_name);
    st.cur_mac[0] = st.cur_name[0] = 0;
    /* "Connected" only tells about the radio link: a device is only kept if its audio stream is established */
    g_pending = 0;
    for (int i = 0; i < nknown; i++) {
        if (!known[i].connected || !known[i].sink) continue;
        int s = btbus_sink(known[i].mac);
        if (s == SINK_PENDING && !strcmp(known[i].mac, jmac)) g_pending = 1;
        if (s == SINK_NONE || s == SINK_PENDING) known[i].connected = 0;
    }
    for (int i = 0; i < nknown; i++)
        if (known[i].connected && known[i].sink) { snprintf(st.cur_mac, sizeof st.cur_mac, "%s", known[i].mac); snprintf(st.cur_name, sizeof st.cur_name, "%s", known[i].name); last_set(known[i].mac); break; }
    if (fake_mac[0] && !st.cur_mac[0]) { snprintf(st.cur_mac, sizeof st.cur_mac, "%s", fake_mac); snprintf(st.cur_name, sizeof st.cur_name, "%s", fake_name); }
    if (strcmp(om, st.cur_mac) || strcmp(on, st.cur_name)) g_dirty = 1;
    if (om[0] && strcmp(om, st.cur_mac)) btfreq_volume_forget();
}

/* ------------------------------------------------------------- tasks */
static pid_t spawn_sh(const char *cmd)
{
    pid_t p = fork();
    if (p < 0) return -1;
    if (p == 0) {
        setsid();
        int nul = open("/dev/null", O_RDWR);
        if (nul >= 0) { dup2(nul, 0); dup2(nul, 1); dup2(nul, 2); if (nul > 2) close(nul); }
        for (int fd = 3; fd < 64; fd++) close(fd);
        setenv("PATH", "/sbin:/usr/sbin:/bin:/usr/bin", 1);
        execl("/bin/sh", "sh", "-c", cmd, (char *)NULL);
        _exit(127);
    }
    return p;
}
static int run(int kind, const char *cmd)
{
    if (jpid > 0) return -1;
    jpid = spawn_sh(cmd);
    if (jpid < 0) { jpid = 0; return -1; }
    jkind = kind; jt0 = mono();
    st.job = kind;
    g_dirty = 1;
    return 0;
}

/* before headphones can connect: the player must announce only the rate its driver can encode */
static void freq_fix(void)
{
    static int said = 1;
    btfreq_watch(1);
    int r = btfreq_fix();
    if (r == said) return;
    said = r;
    L("bt : %s", r == 0 ? "44.1 kHz only announced to the headphones (SBC, AAC)" : r == BTF_NONE ? "bluetoothd not running, rates not corrected" :
                 r == BTF_OTHER ? "bluetoothd is not the expected version, rates not corrected" : "memory of bluetoothd not writable, rates not corrected");
}
static void probe(void)
{
    if (access("/sys/class/bluetooth/hci0", F_OK) == 0 && access("/usr/bin/bt-adapter", X_OK) == 0) { st.state = BTS_OFF; freq_fix(); btbus_watch_start(); bt_refresh(); }
    else st.state = BTS_NA;
}
void bt_init(void) { last_load(); probe(); g_boot = 1; g_boot_t = mono(); }
void bt_boot_hold(void) { g_hold = 1; }
void bt_remember(int on)
{
    if (!on) { unlink(BT_PREF); return; }
    int fd = open(BT_PREF, O_WRONLY | O_CREAT, 0644);
    if (fd >= 0) close(fd);
}
/* /usr/bin/bt_init (started by init) ends by turning the adapter off: wait for its marker before turning it on again */
static void boot_step(void)
{
    if (!g_boot || g_hold || jpid || (access("/tmp/bt_init_ok", F_OK) && mono() - g_boot_t < 30)) return;
    if (st.state == BTS_NA) { probe(); g_boot = st.state != BTS_NA; return; }    /* hci0 arrives after us */
    g_boot = 0;
    if (st.state == BTS_OFF && !access(BT_PREF, F_OK)) { L("bt : rallume comme avant l'arret"); bt_power(1); }
}
void bt_wake(void) { g_slp_cut = 0; g_back = 1; }
void bt_sleep_cancel(void) { if (g_slp_cut) { L("bt : veille abandonnee"); bt_wake(); } }
static void back_step(void)
{
    if (!g_back || jpid > 0) return;
    g_back = 0;
    if (st.state == BTS_OFF && !access(BT_PREF, F_OK)) { L("bt : rallume au reveil"); bt_power(1); }
}
const bstat_t *bt_status(void) { return &st; }
int bt_event_fd(void) { return btbus_watch_fd(); }
void bt_refresh(void) { if (st.state != BTS_NA && !jpid) run(BTJ_REFRESH, REFRESH); }
int bt_sleep_ready(void)
{
    if (jpid > 0) return 0;
    if (st.state == BTS_ON) {
        int hp = st.cur_mac[0] != 0;
        if (bt_power(0) == 0) { g_slp_cut = 1; g_slp_hp = hp; }
        return 0;
    }
    return 1;
}
void bt_debug_fake(const char *mac, const char *name)
{
    nknown = 0;
    fake_mac[0] = 0;
    if (mac && bt_mac_ok(mac)) {
        snprintf(fake_mac, sizeof fake_mac, "%s", mac); snprintf(fake_name, sizeof fake_name, "%s", name && *name ? name : "Casque test");
        rec_t *r = &known[nknown++];
        memset(r, 0, sizeof *r);
        snprintf(r->mac, sizeof r->mac, "%s", mac); snprintf(r->name, sizeof r->name, "%s", name && *name ? name : "Casque test");
        r->paired = r->connected = r->sink = 1;
        snprintf(st.cur_mac, sizeof st.cur_mac, "%s", r->mac); snprintf(st.cur_name, sizeof st.cur_name, "%s", r->name);
    } else st.cur_mac[0] = st.cur_name[0] = 0;
    st.state = BTS_ON;
    g_dirty = 1;
}
int bt_scanning(void) { return g_scanning; }

int bt_power(int on)
{
    if (st.state == BTS_NA) return -1;
    recall_yield();
    if (!on) g_recall = 0;
    if (on) {
        static int said;
        freq_fix();
        btbus_watch_start();                         /* the player must be declared before the headphones connect */
        if (said != btbus_player() + 1) { said = btbus_player() + 1; L("bt : player %s to bluetoothd", btbus_player() ? "declared" : "not declared"); }
    } else btfreq_watch(0);
    jwant_on = on;
    if (on) return run(BTJ_POWER, "bt-adapter --set Powered On; N=$(cat /usr/resource/bt_name 2>/dev/null); [ -n \"$N\" ] && bt-adapter --set Name \"$N\"; bt-adapter --set Pairable On; bt-adapter --set DiscoverType BR_EDR; bt-adapter --set DiscoverableTimeout 0; bt-adapter --set Discoverable On; " REFRESH);   /* visible as long as Bluetooth is on, like the original /usr/bin/bt_enable: a car or a phone can pair with the R3 */
    return run(BTJ_POWER, "bt-adapter --set Powered Off; " REFRESH);
}
int bt_scan(void)
{
    if (st.state != BTS_ON) return -1;
    recall_yield();
    int r = run(BTJ_SCAN, "rm -f " F_SCAN "; bt-adapter --set DiscoverType BR_EDR; bt-adapter -d -p " F_SCAN " & P=$!; sleep 9; bt-adapter -s; wait $P; " REFRESH);
    if (r == 0) g_scanning = 1;
    return r;
}
int bt_connect(const char *mac, int need_pair)
{
    if (st.state != BTS_ON || !bt_mac_ok(mac)) return -1;
    recall_yield();
    g_recall = 0;
    char c[400];
    snprintf(jmac, sizeof jmac, "%s", mac);
    if (need_pair) snprintf(c, sizeof c, "bt-device -c %s; bt-device --set %s Trusted 1; bt-connect -c %s; " REFRESH, mac, mac, mac);
    else snprintf(c, sizeof c, "bt-connect -c %s; " REFRESH, mac);
    return run(BTJ_CONNECT, c);
}
int bt_disconnect(const char *mac)
{
    if (st.state != BTS_ON || !bt_mac_ok(mac)) return -1;
    recall_yield();
    g_recall = 0;
    char c[300];
    snprintf(jmac, sizeof jmac, "%s", mac);
    snprintf(c, sizeof c, "bt-connect -d %s; " REFRESH, mac);
    return run(BTJ_DISCONNECT, c);
}
int bt_forget(const char *mac)
{
    if (st.state != BTS_ON || !bt_mac_ok(mac)) return -1;
    recall_yield();
    g_recall = 0;
    if (!strcmp(mac, g_last)) last_set("");
    char c[300];
    snprintf(jmac, sizeof jmac, "%s", mac);
    snprintf(c, sizeof c, "bt-connect -d %s; bt-device -r %s; " REFRESH, mac, mac);
    return run(BTJ_FORGET, c);
}

int bt_tick(void)
{
    btfreq_poll();
    if (btfreq_volume_new()) g_dirty = 1;
    if (btbus_watch_poll()) g_stale = 1;            /* headphones connected or left, whatever screen is shown */
    if (g_stale && !jpid && st.state != BTS_NA) { g_stale = 0; btbus_watch_start(); bt_refresh(); }
    boot_step();
    if (jpid > 0) {
        int s;
        pid_t r = waitpid(jpid, &s, WNOHANG);
        if (r == jpid || (r < 0 && errno == ECHILD)) {
            int kind = jkind;
            jpid = 0;
            st.job = BTJ_NONE;
            refresh_lists();
            if (kind == BTJ_SCAN) { nseen = parse_devs(F_SCAN, seen, BT_MAXD); g_scanning = 0; }
            st.last_job = kind;
            st.seq++;
            st.last_ok = 1;
            if (kind == BTJ_POWER) st.last_ok = (st.state == BTS_ON) == (jwant_on != 0);
            if (kind == BTJ_POWER && st.state == BTS_ON && jwant_on) {
                /* 5 s for headphones to come back by themselves; not after a deep sleep: we cut the link, they are waiting for us */
                g_recall = 2; g_recall_t = mono() + (g_slp_hp ? 0.5 : 5);
                g_slp_hp = 0;
            }
            if (kind == BTJ_RECALL) g_recall_t = mono() + 20;
            if (kind == BTJ_CONNECT) {
                st.last_ok = 0;
                for (int i = 0; i < nknown; i++) if (!strcmp(known[i].mac, jmac) && known[i].connected) st.last_ok = 1;
                if (g_pending) st.last_ok = 1;              /* no failure announced: the rest will come through the bus */
            }
            L("bt : tache %d terminee en %.1f s (ok=%d, adaptateur %s, connecte %s)", kind, mono() - jt0, st.last_ok, st.state == BTS_ON ? "on" : "off", st.cur_mac[0] ? "oui" : "non");
            if (kind == BTJ_POWER && st.state == BTS_OFF) { nseen = 0; st.cur_mac[0] = st.cur_name[0] = 0; }
            g_dirty = 1;
        } else if (mono() - jt0 > (jkind == BTJ_CONNECT ? 45 : 30)) {
            kill(-jpid, SIGKILL);
            L("bt : tache %d trop longue, interrompue", jkind);
        }
    }
    back_step();
    if (g_recall && !jpid && st.state == BTS_ON && mono() >= g_recall_t) {
        int ok = 0;                                  /* still paired and an audio output? */
        for (int i = 0; i < nknown; i++) if (!strcmp(known[i].mac, g_last) && known[i].paired && known[i].sink) ok = 1;
        if (st.cur_mac[0] || !ok) g_recall = 0;
        else {
            char c[400];
            g_recall--;
            snprintf(jmac, sizeof jmac, "%s", g_last);
            snprintf(c, sizeof c, "bt-connect -c %s; " REFRESH, g_last);
            L("bt : rappel du dernier casque");
            run(BTJ_RECALL, c);
        }
    }
    btcaps_want(st.state == BTS_ON ? st.cur_mac : "");      /* codecs of the connected headphones, read once in a thread */
    int d = g_dirty;
    g_dirty = 0;
    return d;
}

/* ------------------------------------------------------------- list for the interface */
static int cmp_dev(const void *a, const void *b)
{
    const bdev_t *x = a, *y = b;
    if (x->connected != y->connected) return y->connected - x->connected;
    if (x->paired != y->paired) return y->paired - x->paired;
    if (!x->paired && x->rssi != y->rssi) return y->rssi - x->rssi;
    return strcasecmp(x->name, y->name);
}
int bt_list(bdev_t *v, int max)
{
    int n = 0;
    for (int i = 0; i < nknown && n < max; i++) {
        if (!known[i].sink) continue;                       /* phones / TVs: not an audio output */
        bdev_t *d = &v[n++];
        memset(d, 0, sizeof *d);
        snprintf(d->mac, sizeof d->mac, "%s", known[i].mac); snprintf(d->name, sizeof d->name, "%s", known[i].name);
        d->paired = 1; d->connected = known[i].connected;
        for (int j = 0; j < nseen; j++) if (!strcmp(seen[j].mac, known[i].mac)) d->rssi = seen[j].rssi;
    }
    for (int j = 0; j < nseen && n < max; j++) {
        if (!seen[j].sink) continue;
        int dup = 0;
        for (int i = 0; i < nknown; i++) if (!strcmp(known[i].mac, seen[j].mac)) dup = 1;
        if (dup) continue;
        bdev_t *d = &v[n++];
        memset(d, 0, sizeof *d);
        snprintf(d->mac, sizeof d->mac, "%s", seen[j].mac); snprintf(d->name, sizeof d->name, "%s", seen[j].name);
        d->paired = 0; d->rssi = seen[j].rssi ? seen[j].rssi : -90;
    }
    qsort(v, n, sizeof *v, cmp_dev);
    return n;
}
