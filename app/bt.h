/* bt.h: Bluetooth (milestone 6): control of the original BlueZ 4.101 stack through its tools (bluez-tools modified by HiBy).
 * The stack (dbus, bluetoothd, bt-agent, brcm_patchram_plus) is started at boot by the HiBy scripts; here we only
 * turn it on / off (bt-adapter --set Powered), search, pair, connect. No access to the flash. */
#ifndef BT_H
#define BT_H

typedef struct {
    char mac[18];
    char name[40];
    int paired, connected;
    int rssi;               /* 0 = not seen in the last search */
} bdev_t;

enum { BTS_NA, BTS_OFF, BTS_ON };                      /* stack missing / adapter off / on */
enum { BTJ_NONE, BTJ_REFRESH, BTJ_POWER, BTJ_SCAN, BTJ_CONNECT, BTJ_DISCONNECT, BTJ_FORGET, BTJ_RECALL };
typedef struct {
    int state;
    int job;                /* task in progress (BTJ_*) */
    int last_job;           /* last finished task and its result (ok = 1) for the message to the user */
    int last_ok;
    unsigned seq;           /* incremented at each finished task */
    char cur_mac[18];       /* connected audio device, "" if none */
    char cur_name[40];
} bstat_t;

void bt_init(void);                                     /* starts a first status read */
const bstat_t *bt_status(void);
int  bt_power(int on);                                  /* 0 ok, -1 busy / stack missing */
void bt_remember(int on);                       /* choice of the user, applied again at startup */
int  bt_scan(void);                                     /* search ~9 s; 0 ok */
int  bt_connect(const char *mac, int need_pair);        /* pairs if needed, trusts, connects; 0 = started */
int  bt_disconnect(const char *mac);
int  bt_forget(const char *mac);
void bt_boot_hold(void);                                /* charge-only mode: Bluetooth is not turned on at startup */
void bt_wake(void);                                     /* wake up: turns on again if the user had left it on */
void bt_refresh(void);                                  /* reads the state (known devices, power) */
int  bt_list(bdev_t *v, int max);                       /* known ones (audio) then those seen in the search, sorted; returns the count */
int  bt_scanning(void);
int  bt_event_fd(void);                                 /* state changes of the audio streams (poll); -1 if unavailable */
int  bt_tick(void);                                     /* collects the running task; 1 if the state changed */
void bt_sleep_cancel(void);                             /* the sleep will not happen: undoes bt_sleep_ready; no effect otherwise */
int  bt_sleep_ready(void);                              /* deep sleep: turns the adapter off (takes over by hand); 1 when done */
void bt_debug_fake(const char *mac, const char *name);   /* test bench: simulates a connected device (empty mac: removed) */
int  bt_mac_ok(const char *m);                          /* strict AA:BB:CC:DD:EE:FF */
#endif
