/* net.h: clock (time zone, NTP, manual setting) and Wi-Fi (control socket of wpa_supplicant) */
#ifndef NET_H
#define NET_H
#include <time.h>

/* ----------------------------------------------------------------- clock */
typedef struct { const char *name; const char *tz; } tz_t;      /* tz: POSIX string (no zoneinfo on the device) */
extern const tz_t TZ_LIST[];
extern const int TZ_N;
#define TZ_MAX 20                            /* room reserved in the action identifiers (ui.c) */
void   clk_init(int tz_idx, time_t known);   /* sets TZ; if the clock is behind `known` (last known time), puts it back to `known` */
void   clk_set_tz(int idx);
int    clk_get_tz(void);
int    clk_valid(void);                       /* the time looks plausible (year >= 2025) */
int    clk_set_manual(int y, int mo, int d, int h, int mi);   /* LOCAL time; 0 ok */
time_t clk_synced(void);                      /* time of the last sync/setting since launch, 0 otherwise */
enum { NTP_IDLE, NTP_RUN, NTP_OK, NTP_FAIL };
int    ntp_start(void);                       /* runs `ntpd -q -n -p pool.ntp.org` in the background; 0 ok */
int    ntp_state(void);

/* ----------------------------------------------------------------- Wi-Fi */
enum { WF_OFF, WF_DISC, WF_CONN, WF_ON, WF_BUSY };           /* interface off / not connected / connecting / connected / turning on or off */
typedef struct { int state; char ssid[40]; char ip[20]; int rssi; } wstat_t;
typedef struct { char ssid[40]; int rssi; int secure; int netid; int cur; int unsup; } wnet_t;   /* unsup: 1 = WPA3 only, 2 = enterprise (EAP): not supported */   /* netid -1 = not saved; rssi 0 = out of range */
void wifi_status(wstat_t *s);
int  wifi_set(int on);                        /* runs /sbin/wifi_on.sh or wifi_off.sh in the background; 0 ok */
void wifi_dhcp_forget(void);                  /* trial: asks for the address again at the next status read */
int  wifi_scan(void);                         /* requests a scan; 0 ok */
int  wifi_list(wnet_t *v, int max);           /* scan results + saved networks, sorted; returns the count */
int  wifi_connect_known(int netid);           /* highest priority + enable + reconnect; 0 ok */
int  wifi_add(const char *ssid, const char *psk);   /* psk NULL = open network; saves (SAVE_CONFIG) and gives priority; 0 ok */
int  wifi_forget(int netid);                  /* REMOVE_NETWORK + SAVE_CONFIG; 0 ok */

/* called at each turn of the main loop: collects the child processes, refreshes the Wi-Fi state (2 s screen on, 10 s
 * off) and starts the NTP sync on connection; returns 1 if the state of the Wi-Fi or of the clock changed */
int  net_tick(int screen_on);
const wstat_t *net_wifi(void);                /* last state read */
void net_refresh(void);                       /* forces a read at the next net_tick */
/* "turn Wi-Fi off in deep sleep" setting (off by default) */
void net_set_sleep_off(int on);
int  net_get_sleep_off(void);
int  net_sleep_ready(void);                   /* before `echo mem`: turns Wi-Fi off if requested; 1 when it is possible to sleep */
void net_wake_restore(void);                  /* on waking (or screen back on): turns Wi-Fi on again if the sleep turned it off */
void net_sleep_dry_run(void);                 /* test bench: goes through the sequence without touching Wi-Fi (log only) */
void net_set_auto_ntp(int on);
int  net_get_auto_ntp(void);
#endif
