/* net.c : horloge (fuseau POSIX, NTP via busybox ntpd, reglage manuel, RTC) et Wi-Fi (wpa_supplicant par sa socket de controle).
 * Rien n'est ecrit hors de /data/wpa_supplicant.conf (via SAVE_CONFIG de wpa_supplicant lui-meme) ; aucun acces aux partitions flash. */
#include <ctype.h>
#include <errno.h>
#include <fcntl.h>
#include <net/if.h>
#include <arpa/inet.h>
#include <netinet/in.h>
#include <poll.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/time.h>
#include <sys/types.h>
#include <sys/un.h>
#include <sys/wait.h>
#include <unistd.h>
#include "net.h"
#include "app.h"
#include "i18n.h"

#define WPA_SOCK "/var/run/wpa_supplicant/wlan0"
#define IFACE "wlan0"
#define NTP_SERVER "pool.ntp.org"

/* ====================================================================== processus fils */
static pid_t spawn(char *const argv[])
{
    pid_t p = fork();
    if (p < 0) return -1;
    if (p == 0) {
        setsid();
        int nul = open("/dev/null", O_RDWR);
        if (nul >= 0) { dup2(nul, 0); dup2(nul, 1); dup2(nul, 2); if (nul > 2) close(nul); }
        for (int fd = 3; fd < 64; fd++) close(fd);
        setenv("PATH", "/sbin:/usr/sbin:/bin:/usr/bin", 1);
        execv(argv[0], argv);
        _exit(127);
    }
    return p;
}
static int reap(pid_t *p, int *status)
{
    if (*p <= 0) return 0;
    int st;
    pid_t r = waitpid(*p, &st, WNOHANG);
    if (r == *p) { *p = 0; *status = st; return 1; }
    if (r < 0 && errno == ECHILD) { *p = 0; *status = -1; return 1; }
    return 0;
}

/* ====================================================================== horloge */
const tz_t TZ_LIST[] = {
    {N_("Paris, Berlin, Rome"), "CET-1CEST,M3.5.0,M10.5.0/3"},
    {N_("Londres, Dublin"), "GMT0BST,M3.5.0/1,M10.5.0"},
    {N_("Lisbonne"), "WET0WEST,M3.5.0/1,M10.5.0"},
    {N_("Athènes, Helsinki"), "EET-2EEST,M3.5.0/3,M10.5.0/4"},
    {N_("Moscou, Istanbul"), "<+03>-3"},
    {N_("Dubaï"), "<+04>-4"},
    {N_("Inde"), "<+0530>-5:30"},
    {N_("Chine, Singapour"), "CST-8"},
    {N_("Tokyo, Séoul"), "JST-9"},
    {"Sydney", "AEST-10AEDT,M10.1.0,M4.1.0/3"},
    {"Auckland", "NZST-12NZDT,M9.5.0,M4.1.0/3"},
    {"Brasilia", "<-03>3"},
    {N_("New York, Montréal"), "EST5EDT,M3.2.0,M11.1.0"},
    {"Chicago", "CST6CDT,M3.2.0,M11.1.0"},
    {"Denver", "MST7MDT,M3.2.0,M11.1.0"},
    {"Los Angeles", "PST8PDT,M3.2.0,M11.1.0"},
    {"UTC", "UTC0"},
    /* l'indice est enregistre dans l'etat : toujours ajouter a la fin ; l'ordre d'affichage est fixe dans ui.c (tz_pos) */
    {N_("Hanoï, Bangkok, Jakarta"), "<+07>-7"},
};
_Static_assert(sizeof TZ_LIST / sizeof TZ_LIST[0] <= TZ_MAX, "fuseaux : augmenter TZ_MAX et la plage A_TZ0 de ui.c");
const int TZ_N = (int)(sizeof TZ_LIST / sizeof TZ_LIST[0]);
static int g_tz;
static time_t g_synced;
static pid_t ntp_pid, rtc_pid;
static double ntp_t0;
static int ntp_st = NTP_IDLE;

void clk_set_tz(int idx)
{
    if (idx < 0 || idx >= TZ_N) idx = 0;
    g_tz = idx;
    setenv("TZ", TZ_LIST[idx].tz, 1);
    tzset();
}
int clk_get_tz(void) { return g_tz; }
int clk_valid(void) { return time(NULL) >= 1735689600; }       /* 2025-01-01 */
void clk_init(int tz_idx, time_t known)
{
    clk_set_tz(tz_idx);
    time_t now = time(NULL);
    if (known > 1735689600 && now < known) {
        struct timeval tv = {known, 0};
        if (settimeofday(&tv, NULL) == 0) L("horloge : en retard (%ld < %ld), remise a la derniere heure connue", (long)now, (long)known);
    }
}
time_t clk_synced(void) { return g_synced; }
static void rtc_write(void)
{
    if (rtc_pid > 0) return;
    char *a[] = {"/bin/busybox", "hwclock", "-w", "-u", NULL};
    rtc_pid = spawn(a);
}
int clk_set_manual(int y, int mo, int d, int h, int mi)
{
    struct tm t;
    memset(&t, 0, sizeof t);
    t.tm_year = y - 1900; t.tm_mon = mo - 1; t.tm_mday = d; t.tm_hour = h; t.tm_min = mi; t.tm_isdst = -1;
    time_t v = mktime(&t);
    if (v == (time_t)-1) return -1;
    struct timeval tv = {v, 0};
    if (settimeofday(&tv, NULL)) return -1;
    g_synced = v;
    rtc_write();
    L("horloge : reglage manuel %04d-%02d-%02d %02d:%02d", y, mo, d, h, mi);
    return 0;
}
int ntp_start(void)
{
    if (ntp_pid > 0) return 0;
    /* plusieurs pairs : un serveur du pool qui ne repond pas ne doit pas bloquer la synchro (constate : 30 s sans reponse) */
    char *a[] = {"/bin/busybox", "ntpd", "-q", "-n", "-p", (char *)NTP_SERVER, "-p", "0." NTP_SERVER, "-p", "1." NTP_SERVER, "-p", "2." NTP_SERVER, NULL};
    ntp_pid = spawn(a);
    if (ntp_pid < 0) { ntp_pid = 0; ntp_st = NTP_FAIL; return -1; }
    ntp_t0 = mono();
    ntp_st = NTP_RUN;
    L("ntp : demarre (%s)", NTP_SERVER);
    return 0;
}
int ntp_state(void) { return ntp_st; }

/* ====================================================================== wpa_supplicant : socket de controle */
static int wpa_cmd(const char *cmd, char *out, size_t n, int ms)
{
    int s = socket(AF_UNIX, SOCK_DGRAM, 0);
    if (s < 0) return -1;
    struct sockaddr_un l, r;
    memset(&l, 0, sizeof l); memset(&r, 0, sizeof r);
    l.sun_family = r.sun_family = AF_UNIX;
    snprintf(l.sun_path, sizeof l.sun_path, "/tmp/hibyui_wpa.%d", (int)getpid());
    snprintf(r.sun_path, sizeof r.sun_path, "%s", WPA_SOCK);
    unlink(l.sun_path);
    int ret = -1;
    if (bind(s, (struct sockaddr *)&l, sizeof l) == 0 && connect(s, (struct sockaddr *)&r, sizeof r) == 0 &&
        send(s, cmd, strlen(cmd), 0) >= 0) {
        struct pollfd p = {s, POLLIN, 0};
        if (poll(&p, 1, ms) > 0) {
            ssize_t k = recv(s, out, n - 1, 0);
            if (k >= 0) { out[k] = 0; ret = (int)k; }
        }
    }
    close(s);
    unlink(l.sun_path);
    if (ret < 0 && n) out[0] = 0;
    return ret;
}
static int wpa_ok(const char *cmd)
{
    char b[64];
    int r = wpa_cmd(cmd, b, sizeof b, 800);
    if (r < 0 || strncmp(b, "OK", 2)) { L("wpa : %s -> %s", strncmp(cmd, "SET_NETWORK", 11) ? cmd : "SET_NETWORK ...", r < 0 ? "pas de reponse" : b); return -1; }
    return 0;
}
/* decode les echappements de wpa_supplicant (\xNN, \\, \", \n...) */
static void unesc(char *d, size_t n, const char *s)
{
    size_t k = 0;
    while (*s && k + 1 < n) {
        if (*s == '\\' && s[1]) {
            s++;
            if (*s == 'x' && s[1] && s[2]) { char h[3] = {s[1], s[2], 0}; d[k++] = (char)strtol(h, NULL, 16); s += 3; continue; }
            d[k++] = *s == 'n' ? '\n' : *s == 'r' ? '\r' : *s == 't' ? '\t' : *s == 'e' ? 27 : *s;
            s++;
        } else d[k++] = *s++;
    }
    d[k] = 0;
}

/* ====================================================================== Wi-Fi */
static pid_t wf_pid;
static int wf_want;                    /* 1 = allumage demande, 0 = extinction */

static int ifaddr(char *ip, size_t n)
{
    int s = socket(AF_INET, SOCK_DGRAM, 0);
    if (s < 0) return -1;
    struct ifreq r;
    memset(&r, 0, sizeof r);
    snprintf(r.ifr_name, sizeof r.ifr_name, "%s", IFACE);
    int ok = ioctl(s, SIOCGIFADDR, &r) == 0;
    if (ok) inet_ntop(AF_INET, &((struct sockaddr_in *)&r.ifr_addr)->sin_addr, ip, (socklen_t)n);
    close(s);
    return ok ? 0 : -1;
}
void wifi_status(wstat_t *s)
{
    memset(s, 0, sizeof *s);
    if (wf_pid > 0) { s->state = WF_BUSY; return; }
    char b[1536];
    if (wpa_cmd("STATUS", b, sizeof b, 500) <= 0) { s->state = WF_OFF; return; }
    char st[32] = "";
    for (char *l = strtok(b, "\n"); l; l = strtok(NULL, "\n")) {
        if (!strncmp(l, "wpa_state=", 10)) snprintf(st, sizeof st, "%s", l + 10);
        else if (!strncmp(l, "ssid=", 5)) unesc(s->ssid, sizeof s->ssid, l + 5);
    }
    if (!strcmp(st, "COMPLETED")) {
        s->state = WF_ON;
        if (ifaddr(s->ip, sizeof s->ip)) s->ip[0] = 0;
        char r[160];
        if (wpa_cmd("SIGNAL_POLL", r, sizeof r, 500) > 0) { char *p = strstr(r, "RSSI="); if (p) s->rssi = atoi(p + 5); }
    } else if (!strcmp(st, "ASSOCIATING") || !strcmp(st, "AUTHENTICATING") || !strcmp(st, "ASSOCIATED") || !strcmp(st, "4WAY_HANDSHAKE") || !strcmp(st, "GROUP_HANDSHAKE"))
        s->state = WF_CONN;
    else s->state = WF_DISC;
}
/* wifi_on.sh ne demande une adresse qu'une fois (udhcpc -q) : en changeant de reseau sans couper le Wi-Fi,
 * l'appareil gardait l'adresse, la passerelle et le DNS de l'ancien, donc plus aucune connexion (§92). */
static pid_t dhcp_pid;
static char lease_ssid[40];            /* reseau pour lequel l'adresse a ete demandee */
static double away_t;                  /* depuis quand on n'est plus associe */
static void dhcp_renew(void)
{
    static char *a[] = {"/bin/sh", "-c", "killall udhcpc 2>/dev/null; exec /sbin/udhcpc -i " IFACE " -q "
                        "-x hostname:$(cat /usr/resource/hostname 2>/dev/null || echo HiBy_Music)", NULL};
    if (dhcp_pid > 0) { kill(dhcp_pid, SIGKILL); waitpid(dhcp_pid, NULL, 0); }
    dhcp_pid = spawn(a);
    if (dhcp_pid < 0) dhcp_pid = 0;
}
static void dhcp_follow(const wstat_t *w, double now)
{
    if (w->state != WF_ON) { if (!away_t) away_t = now; return; }
    int renew = lease_ssid[0] ? strcmp(lease_ssid, w->ssid) || (away_t && now - away_t > 15.0) : !w->ip[0];
    away_t = 0;
    snprintf(lease_ssid, sizeof lease_ssid, "%s", w->ssid);
    if (renew) { L("wifi : nouvelle demande d'adresse"); dhcp_renew(); }
}
void wifi_dhcp_forget(void) { snprintf(lease_ssid, sizeof lease_ssid, "?"); }     /* essai : redemande l'adresse */

static int slp_opt, slp_cut, slp_dry;
int wifi_set(int on)
{
    if (slp_dry) { L("wifi (essai a blanc) : %s demande, rien n'est execute", on ? "allumage" : "extinction"); return 0; }
    if (wf_pid > 0) return -1;
    char *a_on[] = {"/bin/sh", "/sbin/wifi_on.sh", NULL}, *a_off[] = {"/bin/sh", "/sbin/wifi_off.sh", NULL};
    wf_pid = spawn(on ? a_on : a_off);
    if (wf_pid < 0) { wf_pid = 0; return -1; }
    wf_want = on;
    lease_ssid[0] = 0; away_t = 0;        /* le script s'occupe de l'adresse */
    L("wifi : %s", on ? "allumage (wifi_on.sh)" : "extinction (wifi_off.sh)");
    return 0;
}
void net_set_sleep_off(int on) { slp_opt = on ? 1 : 0; }
int net_get_sleep_off(void) { return slp_opt; }
int net_sleep_ready(void)
{
    if (!slp_cut) {
        if (!slp_opt) return 1;
        const wstat_t *w = net_wifi();
        if (w->state == WF_OFF) return 1;
        if (w->state != WF_BUSY && wifi_set(0) == 0) { slp_cut = 1; L("veille : Wi-Fi coupe (reglage), il sera rallume au reveil"); }
        return 0;
    }
    return wf_pid <= 0;                       /* attend la fin de wifi_off.sh */
}
void net_wake_restore(void)
{
    if (slp_cut && wifi_set(1) == 0) { slp_cut = 0; L("reveil : Wi-Fi rallume"); net_refresh(); }
}
void net_sleep_dry_run(void)
{
    int opt = slp_opt;
    slp_dry = 1; slp_opt = 1;
    int a = net_sleep_ready(), b = net_sleep_ready();
    L("essai veille : pret=%d puis %d, coupe=%d", a, b, slp_cut);
    net_wake_restore();
    L("essai veille : apres reveil coupe=%d", slp_cut);
    slp_dry = 0; slp_opt = opt;
}
int wifi_scan(void)
{
    char b[64];
    int r = wpa_cmd("SCAN", b, sizeof b, 800);
    return r > 0 && (!strncmp(b, "OK", 2) || strstr(b, "BUSY")) ? 0 : -1;
}
static int known_list(wnet_t *v, int max)           /* LIST_NETWORKS : netid, ssid */
{
    char b[2048];
    int n = 0;
    if (wpa_cmd("LIST_NETWORKS", b, sizeof b, 800) <= 0) return 0;
    char *sv;
    char *l = strtok_r(b, "\n", &sv);
    for (l = strtok_r(NULL, "\n", &sv); l && n < max; l = strtok_r(NULL, "\n", &sv)) {      /* 1re ligne : en-tete */
        char *t1 = strchr(l, '\t');
        if (!t1) continue;
        *t1++ = 0;
        char *t2 = strchr(t1, '\t');
        if (!t2) continue;
        *t2 = 0;
        memset(&v[n], 0, sizeof v[n]);
        v[n].netid = atoi(l);
        unesc(v[n].ssid, sizeof v[n].ssid, t1);
        v[n].secure = 1;
        n++;
    }
    return n;
}
int wifi_list(wnet_t *v, int max)
{
    int n = 0;
    wnet_t kn[16];
    int nk = known_list(kn, 16);
    wstat_t st;
    wifi_status(&st);
    char b[8192];
    if (wpa_cmd("SCAN_RESULTS", b, sizeof b, 1000) > 0) {
        char *sv;
        char *l = strtok_r(b, "\n", &sv);
        for (l = strtok_r(NULL, "\n", &sv); l; l = strtok_r(NULL, "\n", &sv)) {     /* bssid freq signal flags ssid */
            char *f[5] = {l};
            int k = 1;
            for (char *p = l; *p && k < 5; p++) if (*p == '\t') { *p = 0; f[k++] = p + 1; }
            if (k < 5 || !f[4][0]) continue;
            char ssid[40];
            unesc(ssid, sizeof ssid, f[4]);
            if (!ssid[0] || ssid[0] == '\n') continue;
            int rssi = atoi(f[2]), sec = strstr(f[3], "WPA") || strstr(f[3], "WEP") || strstr(f[3], "PSK") || strstr(f[3], "SAE");
            int unsup = strstr(f[3], "PSK") ? 0 : strstr(f[3], "SAE") ? 1 : strstr(f[3], "EAP") ? 2 : 0;     /* wpa_supplicant sans SAE ; pas d'entreprise */
            int i;
            for (i = 0; i < n; i++) if (!strcmp(v[i].ssid, ssid)) break;
            if (i == n) {
                if (n >= max) continue;
                memset(&v[n], 0, sizeof v[n]);
                snprintf(v[n].ssid, sizeof v[n].ssid, "%s", ssid);
                v[n].rssi = rssi; v[n].secure = sec; v[n].netid = -1; v[n].unsup = unsup;
                n++;
            } else if (rssi > v[i].rssi) v[i].rssi = rssi;
        }
    }
    for (int k = 0; k < nk; k++) {                      /* reseaux enregistres : marque, ou ajoute hors de portee */
        int i;
        for (i = 0; i < n; i++) if (!strcmp(v[i].ssid, kn[k].ssid)) break;
        if (i == n) { if (n >= max) continue; v[n] = kn[k]; v[n].rssi = 0; n++; }
        else v[i].netid = kn[k].netid;
    }
    for (int i = 0; i < n; i++) v[i].cur = st.state != WF_OFF && st.ssid[0] && !strcmp(v[i].ssid, st.ssid) && st.state != WF_DISC;
    for (int i = 1; i < n; i++) {                       /* tri : courant, enregistres, puis par signal */
        wnet_t t = v[i];
        int ki = (t.cur ? 4 : 0) + (t.netid >= 0 ? 2 : 0), j = i;
        while (j > 0) {
            int kj = (v[j - 1].cur ? 4 : 0) + (v[j - 1].netid >= 0 ? 2 : 0);
            if (kj > ki || (kj == ki && v[j - 1].rssi >= t.rssi)) break;
            v[j] = v[j - 1];
            j--;
        }
        v[j] = t;
    }
    return n;
}
static int max_priority(void)
{
    wnet_t kn[16];
    int nk = known_list(kn, 16), mx = 0;
    for (int i = 0; i < nk; i++) {
        char c[48], r[48];
        snprintf(c, sizeof c, "GET_NETWORK %d priority", kn[i].netid);
        if (wpa_cmd(c, r, sizeof r, 500) > 0 && atoi(r) > mx) mx = atoi(r);
    }
    return mx;
}
int wifi_connect_known(int netid)
{
    char c[96];
    snprintf(c, sizeof c, "SET_NETWORK %d priority %d", netid, max_priority() + 1);
    if (wpa_ok(c)) return -1;
    snprintf(c, sizeof c, "ENABLE_NETWORK %d", netid);
    if (wpa_ok(c)) return -1;
    wpa_ok("SAVE_CONFIG");
    wpa_ok("RECONNECT");
    L("wifi : connexion au reseau enregistre %d", netid);
    return 0;
}
int wifi_add(const char *ssid, const char *psk)
{
    char c[256], r[64];
    wnet_t kn[16];
    int nk = known_list(kn, 16), id = -1;
    for (int i = 0; i < nk; i++) if (!strcmp(kn[i].ssid, ssid)) id = kn[i].netid;
    if (id < 0) {
        if (wpa_cmd("ADD_NETWORK", r, sizeof r, 800) <= 0 || !isdigit((unsigned char)r[0])) return -1;
        id = atoi(r);
        char hex[100] = "";
        for (const char *p = ssid; *p && strlen(hex) < 90; p++) snprintf(hex + strlen(hex), 4, "%02x", (unsigned char)*p);
        snprintf(c, sizeof c, "SET_NETWORK %d ssid %s", id, hex);
        if (wpa_ok(c)) goto fail;
    }
    if (psk && *psk) snprintf(c, sizeof c, "SET_NETWORK %d psk \"%s\"", id, psk);
    else snprintf(c, sizeof c, "SET_NETWORK %d key_mgmt NONE", id);
    if (wpa_ok(c)) goto fail;
    snprintf(c, sizeof c, "SET_NETWORK %d priority %d", id, max_priority() + 1);
    if (wpa_ok(c)) goto fail;
    snprintf(c, sizeof c, "ENABLE_NETWORK %d", id);
    if (wpa_ok(c)) goto fail;
    wpa_ok("SAVE_CONFIG");
    wpa_ok("RECONNECT");
    L("wifi : reseau « %s » enregistre (id %d)", ssid, id);
    return 0;
fail:
    return -1;
}
int wifi_forget(int netid)
{
    char c[48];
    snprintf(c, sizeof c, "REMOVE_NETWORK %d", netid);
    if (wpa_ok(c)) return -1;
    wpa_ok("SAVE_CONFIG");
    L("wifi : reseau %d oublie", netid);
    return 0;
}

/* ====================================================================== suivi des processus et automatismes */
static wstat_t g_ws;
static double ws_t;
static int prev_ws = -1, auto_ntp = 1;
static double ntp_due;
static int had_ip, ntp_tries;
const wstat_t *net_wifi(void) { return &g_ws; }
void net_refresh(void) { ws_t = 0; }
void net_set_auto_ntp(int on) { auto_ntp = on; }
int  net_get_auto_ntp(void) { return auto_ntp; }

int net_tick(int screen_on)
{
    int ch = 0, st;
    double now = mono();
    if (reap(&wf_pid, &st)) { L("wifi : script termine (%s)", wf_want ? "allume" : "eteint"); ws_t = 0; }
    if (reap(&dhcp_pid, &st)) { L("wifi : adresse demandee, termine"); ws_t = 0; }
    if (reap(&rtc_pid, &st)) L("horloge : RTC ecrite (rc=%d)", WIFEXITED(st) ? WEXITSTATUS(st) : -1);
    if (ntp_pid > 0) {
        if (reap(&ntp_pid, &st)) {
            if (WIFEXITED(st) && WEXITSTATUS(st) == 0 && clk_valid()) {
                ntp_st = NTP_OK; g_synced = time(NULL); rtc_write();
                L("ntp : heure reglee en %.1f s", now - ntp_t0);
            } else {
                ntp_st = NTP_FAIL; L("ntp : echec (rc=%d)", WIFEXITED(st) ? WEXITSTATUS(st) : -1);
                if (auto_ntp && ++ntp_tries < 4) ntp_due = now + 20.0;
            }
            ch = 1;
        } else if (now - ntp_t0 > 30) {
            kill(ntp_pid, SIGKILL);
            L("ntp : delai depasse");
        }
    }
    if (now - ws_t >= (screen_on ? 2.0 : 10.0)) {
        ws_t = now;
        wstat_t w;
        wifi_status(&w);
        if (w.state != g_ws.state || strcmp(w.ssid, g_ws.ssid) || strcmp(w.ip, g_ws.ip) || abs(w.rssi - g_ws.rssi) >= 4) ch = 1;
        g_ws = w;
        dhcp_follow(&w, now);
        int ip = w.state == WF_ON && w.ip[0];           /* associe ne suffit pas : l'adresse arrive apres */
        if (ip && !had_ip && auto_ntp && (!g_synced || time(NULL) - g_synced > 6 * 3600)) { ntp_due = now + 3.0; ntp_tries = 0; }
        had_ip = ip;
        if (w.state != prev_ws) {
            L("wifi : etat %d rssi=%d", w.state, w.rssi);
            prev_ws = w.state;
        }
    }
    if (ntp_due && now >= ntp_due) { ntp_due = 0; if (g_ws.state == WF_ON) ntp_start(); }
    return ch;
}
