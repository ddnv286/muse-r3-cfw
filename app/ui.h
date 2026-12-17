/* ui.h: LVGL interface (navigation screens + now playing) */
#ifndef UI_H
#define UI_H
#include "lvgl.h"
#include "app.h"

#define SW 360
#define SH 480

void ui_init(const lv_font_t *f13, const lv_font_t *f16, const lv_font_t *f20, const lv_font_t *f24, lib_t *lib, int scan_running, int theme);
void ui_set_lib(lib_t *lib);
void ui_audio_event(void);
void ui_cover_event(void);
void ui_scan_tick(void);
void ui_vol_flash(void);
int  ui_vol_shown(void);                         /* volume panel on the screen: it takes the finger, even over the screensaver */
int  ui_swipe_guard(void);             /* 1: a swipe has just changed the screen, a new contact is a bounce */
lib_t *ui_lib(void);
void ui_open_np(void);
void ui_close_np(void);
void ui_battery(const bat_t *b);       /* status bar icon + Settings screen */
void ui_usb_prompt(int show);          /* "USB storage?" prompt */
void ui_usb_mode(int on);              /* full screen "storage mode" screen */
void ui_charge(const lv_font_t *big);  /* charge-only mode: charging screen, the base screen from now on (big: font of the %, may be NULL) */
void ui_toast(const char *msg);
const char *ui_version(void);                      /* "0.1.0 (006-abc1234, 2026-12-15)" */        /* short message (2 s) */
int  ui_get_tab(void);
void ui_set_tab(int t);
void ui_settings_open(void);
int  ui_get_theme(void);
void ui_set_theme(int idx);            /* live switch + saving (persist) */
void ui_set_gray(int on);              /* debug: shades of grey */
void ui_show_page(const char *name);   /* test: home | lib | np | set | thm */
void ui_search_set(const char *q);     /* test: search text */
void ui_search_filter(int f);          /* test: chip (0 All, 1 Artists, 2 Albums, 3 Tracks, 4 Radios, 5 Jamendo) */
void ui_sheet_close(void);
void ui_power_menu(void);              /* long press on Power: Power off / Restart / Cancel */
int  ui_jack_ask(void);                /* question after a 3.5 mm cable: headphones or line; 0 if another sheet is open (ask again later) */
void ui_jack_ask_close(void);          /* cable gone: closes this question only */
void ui_power_close(void);             /* closes this menu (screen off), without touching the other sheets */
/* screensaver (ui_saver.inc): instead of turning the screen off after the usual inactivity, shows it for `min` minutes */
enum { SV_OFF, SV_COVER, SV_IMAGES, SV_N };      /* off; current cover, title and artist; pictures of the card */
typedef struct { int mode, min; char file[160]; } saver_cfg_t;      /* file: a single picture; empty: all in turn */
saver_cfg_t *ui_saver_cfg(void);
int  ui_saver_start(void);     /* 1: running (or its first picture is coming); 0: nothing to show, turn the screen off */
void ui_saver_arm(void);       /* the screen has just gone off: prepares the lock screen */
int  ui_saver_lock(void);      /* Power turns the screen on: 1 if it is in place, 0: show the previous screen */
int  ui_saver_drag(int dx, int dy, int up);      /* finger down on it; 1: swiped up, it is closed */
int  ui_saver_stop(void);      /* 1: it was on the screen, which goes back to what it showed before */
int  ui_saver_on(void);
void ui_wake(void);            /* called when the screen wakes: redraws everything */

/* Calls from the UI to the application (main.c) */
void app_usb_choice(int mode);         /* 2 = DAC, 1 = Storage, 0 = Ignore */
void app_dac_quit(void);               /* leaves the DAC mode (button) */
void ui_dac_mode(int on);              /* full screen "DAC mode" screen */
void app_rescan(void);
void app_rescan_quiet(void);
enum { PW_OFF = 1, PW_REBOOT, PW_UPDATE, PW_HIBY };   /* PW_UPDATE: recovery; PW_HIBY: original player once */
void app_power(int mode);            /* 0 = power off, 1 = restart: clean exit then system command */
int  app_get_resume(void);             /* "Resume at startup" */
void app_set_resume(int on);
int  app_get_lang(void);               /* language (i18n.h) */
void app_set_lang(int l);              /* saves then relaunches the interface */
/* "Online" settings (main.c) */
int  app_get_rq(void);                       /* radio quality: 0 Max, 1 High, 2 Saver */
void app_set_rq(int m);
int  app_get_nbuf(void);                     /* network buffer, in seconds */
void app_set_nbuf(int s);
int  app_get_covmax(void);                   /* maximum size of the cover cache, in MB */
void app_set_covmax(int mb);
void app_get_dldir(char *out, size_t n);     /* Jamendo download folder, relative to the card */
void app_set_dldir(const char *rel);
long app_cache_bytes(void);                  /* cached covers, thumbnails and logos: what "Clear the cache" deletes */
long app_cover_bytes(void);                  /* the large covers only, limited by app_get_covmax() */
void app_cache_clear(void);
int  app_screen_on(void);
int  app_get_auto_off(void);            /* automatic power off, minutes (0 = never) */
void app_set_auto_off(int m);
int  app_get_sleep_min(void);
void app_set_sleep_min(int m);
void app_set_cap(int cap);
const char *app_playlist_dir(void);     /* folder of the M3U playlists (option -P) */
int  app_get_bl(void);                 /* backlight 1..255 */
void app_set_bl(int v);
void ui_net_event(void);               /* the state of the Wi-Fi or of the clock changed */
void ui_bt_event(void);                /* the state of Bluetooth changed */
void app_save_req(void);               /* asks for the state to be saved (theme, tab...) */
#endif
