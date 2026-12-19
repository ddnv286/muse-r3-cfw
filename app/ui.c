/* ui.c: interface of M.U.S.E., derived from Tierce CF (design B "The thread" + Now playing from concept A, themes by tokens).
 * Screens: home (head + "Up next"), lib (library), np (now playing), set (settings), thm (themes), usb.
 * No literal colour (except covers/theme swatches): everything goes through the role styles of theme.c. */
#define _GNU_SOURCE
#include "ui.h"
#include "dac.h"
#include "icons.h"
#include "version.h"
#include "dsp.h"
#include "net.h"
#include "btlow.h"
#include "btcaps.h"
#include "btbus.h"
#include "btfreq.h"
#include "hsvol.h"
#include "volscale.h"
#include "bt.h"
#include "fwupd.h"
#include "theme.h"
#include "radio.h"
#include "jamendo.h"
#include "dlna.h"
#include "jmdl.h"
#include "browse.h"
#include "subsonic.h"
#include "reach.h"
#include "i18n.h"
#include "wg.h"
#include "wgapp.h"
#include "lyrics.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include <time.h>
#include <sys/stat.h>
#include <unistd.h>

#define S14 (&lv_font_montserrat_14)
#define S20 (&lv_font_montserrat_20)
#define S28 (&lv_font_montserrat_28)
#define ROW_H 56                    /* default line height (vlist_t.rh) */
#define POOL 8
#define LIB_TOP0 88                  /* top of the list at the root (no title any more); 140 under the header (breadcrumb + large line) */
#define LIB_TOP1 156
#define SB_H 28
#define NAV_Y 432
#define MINI_PX 40
#define HEAD_PX 108
#define LEFT LV_TEXT_ALIGN_LEFT
#define RIGHT LV_TEXT_ALIGN_RIGHT
#define CENTER LV_TEXT_ALIGN_CENTER

enum { M_ROOT, M_ARTISTS, M_ALBUMS, M_GENRES, M_TRACKS_ALL, M_PLAYLISTS, M_RECENT_ADD, M_RECENT_PLAY, M_FOLDER,
       M_ALBUMS_OF, M_TRACKS_ALBUM, M_ALBUMS_GENRE, M_TRACKS_GALB, M_PLAYLIST, M_JM_HOME, M_JM_GENRES, M_JM_PAGE, M_NW_HOME, M_NW_PAGE };
enum { R_ART, R_ALB, R_GEN, R_TIT, R_PL, R_NEW, R_HIST, R_DIR, R_JAM, R_AU, R_NET, R_NAVI, R_N };
static const int ROOT_ORDER[R_N] = {R_NAVI, R_JAM, R_AU, R_NET, R_TIT, R_PL, R_ALB, R_ART, R_GEN, R_HIST, R_DIR, R_NEW};   /* lines of the menu */
/* online sources shown or not (Settings › Online sources, ui_src.inc) */
enum { SRC_NV, SRC_JAM, SRC_AU, SRC_NET, SRC_N };
static const char *const SRC_KEY[SRC_N] = {"src_navidrome", "src_jamendo", "src_audius", "src_dlna"};
static int src_on[SRC_N] = {1, 1, 1, 1};
static int root_vis[R_N], root_nvis;                     /* lines of the menu, hidden sources removed */
static void root_build(void)
{
    root_nvis = 0;
    for (int i = 0; i < R_N; i++) {
        int r = ROOT_ORDER[i];
        if ((r == R_NAVI && !src_on[SRC_NV]) || (r == R_JAM && !src_on[SRC_JAM]) || (r == R_AU && !src_on[SRC_AU]) || (r == R_NET && !src_on[SRC_NET])) continue;
        root_vis[root_nvis++] = r;
    }
}
typedef struct { int kind, arg, n, scroll; char title[96]; uint32_t jid; char jtag[48]; char oid[DL_OID]; } model_t;      /* jid: Jamendo; jtag: genre, or Navidrome item; arg + oid: DLNA server and folder */

/* action identifiers (user_data of the events) */
enum {
    A_PREV, A_PLAY, A_NEXT, A_SHUF, A_REP, A_TO_HOME, A_TO_NP, A_NAV_LIB, A_NAV_SEARCH, A_NAV_SET, A_BACK,
    A_AZ, A_THE, A_CAP_M, A_CAP_P, A_SL_M, A_SL_P, A_RESCAN, A_THEME_OPEN, A_SET_BACK, A_USB_STORAGE, A_USB_IGNORE, A_USB_DAC, A_DAC_QUIT, A_RG_OPEN, A_EQ_OPEN, A_EQ_TOG, A_EQ_RESET, A_FLT_OPEN, A_FLT0, A_FLT1, A_FLT2, A_OUT_OPEN, A_OUT0, A_OUT1, A_OUT2,
    A_SR_FIELD, A_SR_CLEAR, A_PLAYALL, A_ED_DONE, A_ED_MENU, A_PL_NEW, A_PL_MENU, A_NM_OK, A_NM_CANCEL,
    A_WF_OPEN, A_WF_TOG, A_WPW_OK, A_WPW_CANCEL, A_CLK_OPEN, A_CLK_BACK, A_TZ_OPEN, A_NTP_AUTO, A_NTP_NOW, A_MAN_OPEN, A_MAN_OK, A_BT, A_BT_TOG, A_BT_SCAN, A_WF_SLP, A_BT_LOW, A_WG_TOG, A_ABOUT, A_FW_UPD, A_FW_HIBY,
    A_NAV_RADIO, A_RAD_BACK, A_RAD_GRP0, A_RAD_GRP1, A_RAD_GRP2, A_RAD_GRP3, A_RAD_LEAVE,
    A_RAD_EXPLORE, A_RAD_LIKED, A_RB_FLAC, A_RB_KBPS, A_NP_LIST, A_LIKE, A_TIMER, A_EQ_MAGIC, A_NP_BACK, A_RESUME, A_JM_DL, A_JM_SORT, A_NP_DL,
    A_RQ_OPEN, A_RSHOW_OPEN, A_RSHOW0, A_RSHOW1, A_RSHOW2, A_RSHOW3, A_RSHOW4, A_LANG_OPEN, A_NB_M, A_NB_P, A_CC_M, A_CC_P, A_CC_CLEAR, A_DL_DIR, A_BT_CODEC,
    A_GAIN = 201, A_PO_M = 202, A_PO_P = 203,
    A_SV_OPEN = 204, A_SV_BACK, A_SV0, A_SV1, A_SV2, A_SV_M, A_SV_P, A_SV_FILE, A_SV_TEST,      /* screensaver */
    A_BT_VM = 213, A_BT_VP,                            /* volume of the Bluetooth headset itself */
    A_LYRICS = 200,                                    /* A_BT_CODEC is already 99: free room between A_BTN0 + BT_MAX (150) and A_RG0 */
    A_WFN0 = 100, A_BTN0 = 140, A_TZ0 = 120, A_RG0 = 220, A_PRE0 = 230, A_LANG0 = 240, A_LANG_LAST = A_LANG0 + LANG_N - 1, A_SRC0 = 260, A_AZ0 = 300, A_SH0 = 450, A_KEY0 = 500
};
enum { SA_URL = SRC_N, SA_USER, SA_PASS, SA_TEST, SA_JMKEY, SA_OPEN, SA_NPFAV, SA_N };     /* A_SRC0 + ... */

_Static_assert(A_BT_CODEC < A_WFN0, "identifiants d'action : A_WFN0 est reserve");
_Static_assert(A_TZ0 + TZ_MAX <= A_BTN0, "identifiants d'action : fuseaux horaires");
_Static_assert(A_SV_TEST < A_BT_VM && A_BT_VP < A_RG0, "identifiants d'action : economiseur d'ecran");
_Static_assert(A_GAIN < A_RG0 && A_GAIN != A_LYRICS, "identifiants d'action : A_GAIN");
_Static_assert(A_LYRICS >= A_BTN0 + 10 && A_LYRICS < A_RG0, "identifiants d'action : A_LYRICS hors des plages A_BTN0..A_RG0");
typedef struct vlist {
    lv_obj_t *obj, *spacer, *row[POOL];
    int idx[POOL], n;
    int rpad;                                          /* strip reserved on the right (alphabetical index) */
    void (*fill)(struct vlist *, int slot, int i);
    void (*click)(struct vlist *, int i);
    int (*rz)(struct vlist *, int i);                  /* right area of the line: RZ_* (NULL: none) */
    void (*act)(struct vlist *, int i, int which);     /* RA_PLAY / RA_PLUS / RA_DOTS / RA_HOLD (long press) */
    int held;                                          /* a long press has just been handled: ignore the CLICKED that follows */
    int center_solo;                                   /* line without a subtitle: title centred vertically */
    int rh;                                            /* line height (56; 64 with a 52 px thumbnail; 48 in search) */
    int (*thumb)(struct vlist *, int i, const char **path, const char **album, const char **artist);   /* thumbnail: 0 none, otherwise its side (40 or 52) */
    uint16_t *tbuf[POOL];                              /* pixels of the thumbnails (allocated on demand) */
    lv_image_dsc_t tdsc[POOL];
    int tpx[POOL];
} vlist_t;
/* right area of the lines (design B): "+" alone (tracks), "▶" and "+" in a ring (albums, artists...), "···" (queue) */
enum { RZ_NONE, RZ_PLUS, RZ_PLAYPLUS, RZ_DOTS };
enum { RA_PLAY, RA_PLUS, RA_DOTS, RA_HOLD };

static const lv_font_t *f13, *f16, *f20, *f24;
static lib_t *lib;
static model_t stk[8];
static int depth, tab, tab_scroll[4];
static lv_obj_t *n_mg, *n_mg_bg, *n_mg_on, *n_mg_off;                           /* magic equalizer (player screen) */
static lv_obj_t *n_ly, *n_ly_bg, *n_ly_ic, *ly_ov, *ly_list;                    /* lyrics (player screen): button, veil over the cover, lines */
static lv_obj_t *l_load, *l_dl_btn, *l_sort_chip, *l_sort_lb, *l_sort_ar, *l_dlp, *l_dlp_t, *n_dl, *n_dl_t;      /* Jamendo (ui_jm.inc) */
static astatus_t cur;
static unsigned seen_rev = (unsigned)-1;
static int seeking, scan_running;
static bat_t g_bat;

static lv_obj_t *scr_dac, *dac_l1, *dac_l2;
static void dac_refresh(void);
static lv_obj_t *scr_home, *scr_lib, *scr_np, *scr_set, *scr_thm, *scr_ted, *scr_cp, *scr_about, *scr_usb, *scr_search, *scr_name, *scr_radio, *scr_rlist, *scr_src, *scr_rshow, *scr_lang;
static lv_obj_t *set_rshow_val, *rad_fhead;
/* status bar (layer_top) */
static lv_obj_t *sb_bg, *sb_mid, *sb_pct, *sb_ico, *sb_clk, *sb_wf, *sb_bt;
/* home */
static lv_obj_t *h_shuf_b, *h_rep_b, *n_shuf_b, *n_rep_b;
static lv_obj_t *h_img, *h_ph, *h_title, *h_sub, *h_fmt, *h_play, *h_slider, *h_t0, *h_t1, *h_hdr, *h_shuf, *h_rep;
static vlist_t vq;
static int *q_idx, q_n;
static lib_t *q_lib;
static unsigned q_rev = (unsigned)-1, q_shown = (unsigned)-2;
/* lib */
static lv_obj_t *l_mini_img, *l_mini_ph, *l_mini_title, *l_mini_sub, *l_mini_play, *l_mini_bar;
static lv_obj_t *l_back, *l_title, *l_empty, *l_plus_btn, *l_menu_btn, *l_all_btn, *l_crumb, *l_sub, *l_crumb_t;
static vlist_t vl;
/* np */
static lv_obj_t *n_img, *n_ph, *n_title, *n_sub, *n_fmt, *n_slider, *n_t0, *n_t1, *n_play, *n_shuf, *n_rep;
/* settings / themes */
static lv_obj_t *set_the_trk, *set_the_knob, *set_res_trk, *set_res_knob, *set_rq_val, *set_nb_sub, *set_cc_all, *set_cc_sub, *set_dl_sub;
static long cache_b, cover_b;                        /* picture cache in total, large covers only (limited by the setting) */
static void cache_measure(void) { cache_b = app_cache_bytes(); cover_b = app_cover_bytes(); }
static lv_obj_t *set_ver, *set_bat, *set_bat2, *set_cap, *set_sleep, *set_aoff, *set_scan, *set_info, *set_theme_val;
/* usb / toast / volume */
static lv_obj_t *usb_prompt, *toast_lbl, *vol_ov;
static lv_obj_t *scr_chg, *chg_pct, *chg_st;          /* charge-only mode (started by the cable) */
static void chg_refresh(void);
static lv_timer_t *toast_tmr, *vol_tmr;

/* covers: 248x248 RGB565 source + reductions (head 108, mini 40) */
static char cover_for[400];
static uint8_t *cover_buf, *head_buf, *mini_buf;
static lv_image_dsc_t cover_dsc, head_dsc, mini_dsc;
static int cover_wait;                             /* the cover of the current track is being read */
static int cover_ev;                               /* cover_show is called by the answer of the decoder */
static unsigned cover_rev;                         /* changes at each new picture in cover_buf */

static void act_cb(lv_event_t *e);
static void settings_refresh(void);
static void quality_sheet(void);
static void codec_set(int c);
static void bt_status_refresh(void);
static void quality_set(int q);
static void cache_clear_act(void);
static int step_of(const int *v, int n, int cur, int d);
static const int NBUF_STEPS[6], CCMAX_STEPS[5];
static void thm_refresh(void);
static void thm_fill(void);
static void thm_back(void);
static void theme_applied(void);
static void rg_refresh(void);
static void eq_refresh(void);
static void eq_magic_act(void);
static void mg_modal(int on, const char *state_extra, const char *l1, const char *l2);
static void np_back(void);
static const char *thm_label(int i);
enum { TN_PLAY, TN_NEXT, TN_END };                        /* message after queueing */
static void jm_hint_set(const lib_t *l, const char *key, const char *name);
static void nw_enter(void);
static void src_load(void);
static void src_act(int id);
static void src_refresh(void);
static void src_tick(void);
static const char *src_commit(int mode, const char *text);
static void fav_open(void);
static void np_fav_refresh(void);
static void fav_close(void);
static void pl_last_set(const char *path);
static void pl_view_changed(const char *path);
static int fav_stale = 1;                                 /* playlists changed: the heart of the player reads them again */
static int net_title(const char *p) { return lib_is_online(p) && (p[0] == 'n' || p[0] == 'd'); }   /* Navidrome, DLNA */
static void nv_fav_set(const char *id, int on);
static int pl_fetch(const lib_t *l, const int *idx, int n);
static void plw_open(lib_t *l, const int *idx, int n, const char *name);      /* ui_fav.inc */
static void pl_add_to(const char *plpath, const char *plname, const lib_t *l, const int *idx, int n, int created);
static int pl_remove_from(const char *plpath, int k);
static void fav_leave(lv_obj_t *act);
static int plrm_k;                                        /* sheet of an open playlist: target entry */
static lv_obj_t *n_fav, *n_fav_bg, *n_fav_ic, *n_fav_on;
static void eq_magic_refresh(void);
static void eq_magic_track(void);
static void lyr_track(void);
static void lyr_toggle(void);
static void lyr_tick(uint32_t pos_ms);
static void lyr_ov_build(void);
static void eq_act(int id);
static lv_obj_t *scr_flt, *scr_out, *set_flt_val, *set_out_val, *set_gain_val;
static void flt_refresh(void);
static void out_refresh(void);
static void out_ask(int m);
static lv_obj_t *scr_rg, *scr_eq, *scr_wf, *scr_wpw, *scr_clk, *scr_tz, *scr_man, *scr_bt;
static lv_obj_t *set_low_trk, *set_low_knob, *set_wsl_trk, *set_wsl_knob, *set_bt_sub, *set_bt_trk, *set_bt_knob, *set_wf_sub, *set_wf_trk, *set_wf_knob, *set_bl_val, *set_bl_sl, *set_clk_val;
static int m5_act(int id);
static void bt_sheet_act(int id);
static void m5_enter(lv_obj_t *scr);
static void m5_tick(void);
static void sb_clock_refresh(void);
static void sv_bar_refresh(void);
static void wf_sheet_act(int id);
static void model_show(void);
static void go(lv_obj_t *scr);
static lv_obj_t *scr_svs, *scr_svl, *set_sv_val;         /* screensaver: ui_saver.inc */
static int sv_act(int id);
static void sv_tick(void);
static int sv_is_on(void);
static const char *sv_mode_label(void);
static int lib_rz(vlist_t *v, int i);
static void lib_act(vlist_t *v, int i, int which);
static int q_rz(vlist_t *v, int i) { (void)v; (void)i; return RZ_DOTS; }
static void q_act(vlist_t *v, int i, int which);
static void set_root(int unused);
static void sheet_close(void);
static void pop(void);
static lv_obj_t *magnifier(lv_obj_t *p, int cx, int cy, int role);
static void build_nav(lv_obj_t *s, int act);
static void gesture_cb(lv_event_t *e);
/* radio */
static lv_obj_t *n_phic, *n_phname, *n_live, *h_phic, *h_phname, *h_live, *h_local;
static int r_sel = -1;                              /* station targeted by the action sheet */
static unsigned logo_seen;
static int logo_read(int st, uint16_t *out, int px);
static int logo_thumb(int st, uint16_t *out);
static void station_sheet(int st);
static void station_play(int st);
static void favs_changed(void);
static void radio_refresh(void);
static void radio_cover_show(void);
static void radio_mode_ui(void);
static void rshow_refresh(void);
static void rshow_toggle(int k);
static void tg_set(lv_obj_t *trk, lv_obj_t *kn, int on);
static void rlist_open(int group);
static const int RAD_GROUPS[4] = {RGRP_PARADISE, RGRP_FRANCE, RGRP_KEXP, RGRP_NTS};      /* tiles of the Radio page, in order */
static void rl_back(void);
static void title_act(int id);
static void timer_act(int id);
static int playing_station(void) { return cur.radio ? cur.radio - 1 : -1; }
static int is_playing_uuid(const char *uuid);
static void q_refresh(int reset_scroll);
static void img_dsc(lv_image_dsc_t *d, uint8_t *buf, int px);
static lv_obj_t *station_name_on(lv_obj_t *ph, const lv_font_t *f, int w);
static void np_img_set(void) { lv_image_set_src(n_img, &cover_dsc); lv_obj_invalidate(n_img); cover_rev++; }

/* ====================================================================== helpers */
static void fmt_dur(char *b, size_t n, uint32_t ms)
{
    uint32_t s = ms / 1000;
    if (s >= 3600) snprintf(b, n, "%u:%02u:%02u", s / 3600, (s / 60) % 60, s % 60);
    else snprintf(b, n, "%u:%02u", s / 60, s % 60);
}
static void vis(lv_obj_t *o, int on) { if (on) lv_obj_clear_flag(o, LV_OBJ_FLAG_HIDDEN); else lv_obj_add_flag(o, LV_OBJ_FLAG_HIDDEN); }
/* no em dash (U+2014) on the screen: replaced by a hyphen, including in the tags of the files and radios */
static const char *no_emdash(const char *t, char *buf, size_t n)
{
    if (!strstr(t, "\xe2\x80\x94")) return t;
    size_t k = 0;
    for (; *t && k + 1 < n; t++) {
        if (!strncmp(t, "\xe2\x80\x94", 3)) { buf[k++] = '-'; t += 2; } else buf[k++] = *t;
    }
    buf[k] = 0;
    return buf;
}
static void set_txt(lv_obj_t *o, const char *t)
{
    char b[512];
    t = no_emdash(t, b, sizeof b);
    if (strcmp(lv_label_get_text(o), t)) lv_label_set_text(o, t);
}
static const char *nm(const char *s) { return *s ? s : tr("(inconnu)"); }
static void fmt_khz(char *b, size_t n, uint32_t hz)
{
    if (hz % 1000 == 0) snprintf(b, n, "%u", hz / 1000);
    else snprintf(b, n, "%u%c%u", hz / 1000, i18n_dec(), (hz % 1000) / 100);
}
static void codec_of(const char *path, char *out, size_t n)
{
    static const char *const nm_fmt[] = {"", "FLAC", "MP3", "WAV", "ALAC", "AAC", "OGG", "OPUS", "WMA", "APE", "AIFF", "DSD"};
    if (cur.fmt > 0 && cur.fmt < (int)(sizeof nm_fmt / sizeof *nm_fmt)) { snprintf(out, n, "%s", nm_fmt[cur.fmt]); return; }
    const char *e = strrchr(path, '.');
    size_t k = 0;
    if (e) for (e++; *e && k + 1 < n && k < 5; e++) out[k++] = (*e >= 'a' && *e <= 'z') ? *e - 32 : *e;
    out[k] = 0;
}
/* format line: "FLAC 16/44.1"; full record: "FLAC · 16 bits · 44.1 kHz · RG -3.2 dB"; lossy codecs without depth: "AAC · 44.1 kHz" */
static void fmt_line(char *b, size_t n, int full)
{
    char c[8], k[16], rg[24] = "";
    const station_t *x = cur.radio ? radio_station(cur.radio - 1) : NULL;
    if (x) {                                            /* "FLAC · Radio Paradise", "AAC 192 · FIP" */
        int q = cur.rqual >= 0 && cur.rqual < STREAM_QUALS && x->qual[cur.rqual] ? cur.rqual : 0;
        snprintf(b, n, "%s · %s", x->qual[q], x->group == RGRP_PARADISE ? radio_group_name(x->group) : x->name);
        return;
    }
    codec_of(cur.path, c, sizeof c);
    fmt_khz(k, sizeof k, cur.rate);
    if (lib_is_online(cur.path)) {
        const char *w = cur.rstate == SS_RECONNECT ? tr("Reconnexion…") : cur.rstate == SS_OFFLINE ? tr("Hors ligne")
                      : cur.rstate && cur.rstate != SS_PLAY ? tr("Mise en mémoire…") : NULL;
        const char *src = cur.path[0] == 'a' ? "Audius" : cur.path[0] == 'd' ? tr("Réseau") : cur.path[0] == 'n' ? "Navidrome" : "Jamendo";
        if (w) snprintf(b, n, "%s · %s", w, src);
        else if (!cur.rate) snprintf(b, n, "%s", src);
        else if (full && cur.fmt == FMT_FLAC) snprintf(b, n, tr("%s · %d bits · %s kHz · %s"), c, cur.bits, k, src);
        else snprintf(b, n, "%s · %s", c, src);
        return;
    }
    if (!cur.rate) { b[0] = 0; return; }
    if (cur.fmt == FMT_DSD && cur.bits == 1) {          /* raw DSD: the clock tells the family (64, 128, 256, 512) */
        snprintf(b, n, full ? tr("DSD%d · sans conversion") : "DSD%d", (int)(cur.rate / 44100));
        return;
    }
    if (full && (cur.rg_db > 0.05f || cur.rg_db < -0.05f)) snprintf(rg, sizeof rg, " · RG %+.1f dB", (double)cur.rg_db);
    if (cur.bits <= 0) snprintf(b, n, full ? "%s · %s kHz%s" : "%s %s kHz%s", c, k, rg);
    else if (full) snprintf(b, n, tr("%s · %d bits · %s kHz%s"), c, cur.bits, k, rg);
    else snprintf(b, n, "%s %d/%s", c, cur.bits, k);
}

/* ====================================================================== themed primitives */
static lv_obj_t *obj(lv_obj_t *p, int x, int y, int w, int h)
{
    lv_obj_t *o = lv_obj_create(p);
    lv_obj_remove_style_all(o);
    lv_obj_set_pos(o, x, y);
    lv_obj_set_size(o, w, h);
    lv_obj_clear_flag(o, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);
    return o;
}
static lv_obj_t *fbox(lv_obj_t *p, int x, int y, int w, int h, int role, int r)
{
    lv_obj_t *o = obj(p, x, y, w, h);
    theme_fill(o, role, 0);
    lv_obj_set_style_radius(o, r, 0);
    return o;
}
static lv_obj_t *lbl(lv_obj_t *p, const lv_font_t *f, int role, int x, int y, int w, lv_text_align_t al)
{
    lv_obj_t *l = lv_label_create(p);
    lv_obj_remove_style_all(l);
    lv_obj_set_style_text_font(l, f, 0);
    lv_obj_set_style_text_align(l, al, 0);
    theme_text(l, role);
    lv_label_set_long_mode(l, LV_LABEL_LONG_DOT);
    lv_obj_set_size(l, w, lv_font_get_line_height(f));
    lv_obj_set_pos(l, x, y);
    lv_label_set_text(l, "");
    return l;
}
static lv_obj_t *lbt(lv_obj_t *p, const lv_font_t *f, int role, int x, int y, int w, lv_text_align_t al, const char *t)
{
    lv_obj_t *l = lbl(p, f, role, x, y, w, al);
    lv_label_set_text(l, t);
    return l;
}
/* waiting: three breathing dots, in the colour of the theme. The animation only exists while they are visible. */
static lv_obj_t *loader_build(lv_obj_t *p, int y)
{
    lv_obj_t *o = obj(p, SW / 2 - 33, y, 66, 14);
    for (int k = 0; k < 3; k++) fbox(o, k * 26, 0, 14, 14, F_ACC, 7);
    lv_obj_add_flag(o, LV_OBJ_FLAG_HIDDEN);
    return o;
}
static void loader_opa(void *o, int32_t v) { lv_obj_set_style_bg_opa(o, (lv_opa_t)v, 0); }
static void loader_show(lv_obj_t *o, int on)
{
    if ((on != 0) == !lv_obj_has_flag(o, LV_OBJ_FLAG_HIDDEN)) return;
    for (int k = 0; k < 3; k++) {
        lv_obj_t *d = lv_obj_get_child(o, k);
        lv_anim_delete(d, loader_opa);
        if (!on) continue;
        lv_anim_t a;
        lv_anim_init(&a);
        lv_anim_set_var(&a, d);
        lv_anim_set_exec_cb(&a, loader_opa);
        lv_anim_set_values(&a, 40, 255);
        lv_anim_set_duration(&a, 420);
        lv_anim_set_playback_duration(&a, 420);
        lv_anim_set_delay(&a, k * 140);
        lv_anim_set_repeat_count(&a, LV_ANIM_REPEAT_INFINITE);
        lv_anim_start(&a);
    }
    if (on) lv_obj_clear_flag(o, LV_OBJ_FLAG_HIDDEN); else lv_obj_add_flag(o, LV_OBJ_FLAG_HIDDEN);
}
/* icon/text centred in (x,y,w,h) */
static lv_obj_t *ico(lv_obj_t *p, const char *s, const lv_font_t *f, int role, int x, int y, int w, int h)
{
    lv_obj_t *l = lbl(p, f, role, x, y + (h - lv_font_get_line_height(f)) / 2, w, CENTER);
    lv_label_set_text(l, s);
    return l;
}
/* ---- swipes. LVGL sends CLICKED on release even if the finger slid sideways, and takes a finger still down after a
 * screen change for a new press (so a new gesture, or a click on what is underneath). */
#define TAP_SLOP 32                 /* beyond this (4 mm), it is no longer a touch */
#define SWIPE_GUARD_MS 300
static lv_point_t sw_p0;
static int sw_moved;
static uint32_t sw_nav_t;
static void swipe_track_cb(lv_event_t *e)
{
    lv_event_code_t c = lv_event_get_code(e);
    lv_indev_t *d = lv_indev_active();
    if (!d || (c != LV_EVENT_PRESSED && c != LV_EVENT_LONG_PRESSED && c != LV_EVENT_RELEASED)) return;      /* PRESSING is not forwarded here */
    lv_point_t p;
    lv_indev_get_point(d, &p);
    if (c == LV_EVENT_PRESSED) { sw_p0 = p; sw_moved = 0; }
    else if (LV_ABS(p.x - sw_p0.x) > TAP_SLOP || LV_ABS(p.y - sw_p0.y) > TAP_SLOP) sw_moved = 1;
}
/* one gesture = a single action: nothing more until the release, and a bounce of the contact is ignored (touch_drain) */
static void swipe_lock(void)
{
    lv_indev_wait_release(lv_indev_active());
    sw_nav_t = lv_tick_get() | 1;
}
int ui_swipe_guard(void) { return sw_nav_t && lv_tick_elaps(sw_nav_t) < SWIPE_GUARD_MS; }
/* touch area (optional background) */
static lv_obj_t *tap(lv_obj_t *p, int x, int y, int w, int h, int fill, int r, int id)
{
    lv_obj_t *o = obj(p, x, y, w, h);
    if (fill >= 0) { theme_fill(o, fill, 0); theme_pressed(o, fill == F_ACC ? F_ACCPR : F_SFHI); }
    else theme_pressed(o, F_SFHI);
    lv_obj_set_style_radius(o, r, 0);
    lv_obj_add_flag(o, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(o, act_cb, LV_EVENT_CLICKED, (void *)(intptr_t)id);
    return o;
}
static lv_obj_t *mk_slider(lv_obj_t *p, int x, int y, int w, int h, int knob)
{
    lv_obj_t *s = lv_slider_create(p);
    lv_obj_remove_style_all(s);
    lv_obj_set_pos(s, x, y);
    lv_obj_set_size(s, w, h);
    lv_slider_set_range(s, 0, 1000);
    theme_fill(s, F_SEP, LV_PART_MAIN);
    lv_obj_set_style_radius(s, h / 2, LV_PART_MAIN);
    theme_fill(s, F_ACC, LV_PART_INDICATOR);
    lv_obj_set_style_radius(s, h / 2, LV_PART_INDICATOR);
    if (knob) {
        theme_fill(s, F_TX, LV_PART_KNOB);
        lv_obj_set_style_radius(s, LV_RADIUS_CIRCLE, LV_PART_KNOB);
        lv_obj_set_style_pad_all(s, 6, LV_PART_KNOB);
    } else lv_obj_set_style_bg_opa(s, LV_OPA_TRANSP, LV_PART_KNOB);
    lv_obj_set_ext_click_area(s, 22);
    lv_obj_clear_flag(s, LV_OBJ_FLAG_GESTURE_BUBBLE);            /* pulling the slider to the right is not a "back" */
    return s;
}
static lv_obj_t *new_screen(void)
{
    lv_obj_t *s = lv_obj_create(NULL);
    lv_obj_remove_style_all(s);
    theme_fill(s, F_BG, 0);
    lv_obj_set_size(s, SW, SH);
    lv_obj_clear_flag(s, LV_OBJ_FLAG_SCROLLABLE);
    return s;
}

/* rounded corners of the covers: 4 A8 masks (alpha = outside of the quarter circle) recoloured with the background colour */
typedef struct { lv_image_dsc_t d[4]; uint8_t *buf[4]; int r; } cmask_t;
static cmask_t cm_np, cm_head, cm_mini, cm_th, cm_tile;
#define CSET_MAX 92                                 /* 7 lists of 8 lines, 12 tiles, 3 large covers, 4 Radio logos */
static struct { lv_obj_t *o[4]; int bg; } cset[CSET_MAX];
static int ncset;
static void cmask_make(cmask_t *c, int r)
{
    c->r = r;
    for (int k = 0; k < 4; k++) {
        c->buf[k] = malloc((size_t)r * r);
        for (int y = 0; y < r; y++)
            for (int x = 0; x < r; x++) {
                int lx = (k & 1) ? r - 1 - x : x, ly = (k & 2) ? r - 1 - y : y;
                float dx = r - (lx + 0.5f), dy = r - (ly + 0.5f);
                float a = sqrtf(dx * dx + dy * dy) - (r - 0.5f);
                c->buf[k][y * r + x] = a <= 0 ? 0 : a >= 1 ? 255 : (uint8_t)(a * 255);
            }
        memset(&c->d[k], 0, sizeof c->d[k]);
        c->d[k].header.magic = LV_IMAGE_HEADER_MAGIC;
        c->d[k].header.cf = LV_COLOR_FORMAT_A8;
        c->d[k].header.w = r; c->d[k].header.h = r; c->d[k].header.stride = r;
        c->d[k].data_size = (uint32_t)r * r;
        c->d[k].data = c->buf[k];
    }
}
static const lv_image_dsc_t *icon_dsc(int k)
{
    static lv_image_dsc_t d[ICON_N];
    if (!d[k].data) {
        d[k].header.magic = LV_IMAGE_HEADER_MAGIC;
        d[k].header.cf = LV_COLOR_FORMAT_A8;
        d[k].header.w = ICON_PX; d[k].header.h = ICON_PX; d[k].header.stride = ICON_PX;
        d[k].data_size = ICON_PX * ICON_PX;
        d[k].data = ICON_DATA[k];
    }
    return &d[k];
}
static lv_obj_t *sec_ic[16];             /* icons of the Settings titles: to be tinted again with the theme */
static int nsec_ic;
/* titles of the Settings and of the Radio home: accent pill with an icon, then a thin line. */
#define SEC_H 48
#define PILL_H 30
enum { SI_GLOBE, SI_WIFI, SI_SUN, SI_HEAD, SI_BOOKS, SI_POWER, SI_GEAR, SI_BATT, SI_DEVICE, SI_FLASK, SI_CHIP,
       SI_OUT, SI_FILTER, SI_LEVELS, SI_EQ, SI_LINE, SI_COAX, SI_SHARP, SI_SOFT, SI_MINPH,
       SI_BT, SI_THEME, SI_CAP, SI_SORT, SI_USER, SI_RADIO, SI_WAIT, SI_PICTURE, SI_TRASH, SI_FOLDER, SI_RESUME, SI_MOON,
       SI_WIFIOFF, SI_CLOCK, SI_REFRESH, SI_INFO, SI_BOLT, SI_SHEET, SI_GAUGE, SI_UPLOAD, SI_UTURN, SI_EYE, SI_LANG };
_Static_assert(SI_LANG < SICON_N, "icons.h a regenerer");
static lv_obj_t *acc_ic[48];             /* icons in the accent colour (lines and choices of the Settings) */
static int nacc_ic;
static const lv_image_dsc_t *sicon_dsc(int k)
{
    static lv_image_dsc_t d[SICON_N];
    if (!d[k].data) {
        d[k].header.magic = LV_IMAGE_HEADER_MAGIC;
        d[k].header.cf = LV_COLOR_FORMAT_A8;
        d[k].header.w = SICON_PX; d[k].header.h = SICON_PX; d[k].header.stride = SICON_PX;
        d[k].data_size = SICON_PX * SICON_PX;
        d[k].data = SICON_DATA[k];
    }
    return &d[k];
}
static void acc_icon(lv_obj_t *p, int x, int y, int k)
{
    lv_obj_t *im = lv_image_create(p);
    lv_image_set_src(im, sicon_dsc(k));
    lv_obj_set_pos(im, x, y);
    lv_obj_set_style_image_recolor(im, lv_color_hex(theme_cur()->accent), 0);
    lv_obj_set_style_image_recolor_opa(im, LV_OPA_COVER, 0);
    if (nacc_ic < (int)(sizeof acc_ic / sizeof *acc_ic)) acc_ic[nacc_ic++] = im;
}
static void set_section(lv_obj_t *p, int y, int icon, const char *t)
{
    lv_point_t sz;
    lv_text_get_size(&sz, t, f16, 0, 0, LV_COORD_MAX, LV_TEXT_FLAG_NONE);
    int w = 34 + sz.x + 14;
    fbox(p, 12 + w + 10, y + 10 + PILL_H / 2 - 1, 336 - w - 10, 2, F_SEP, 1);
    lv_obj_t *c = fbox(p, 12, y + 10, w, PILL_H, F_ACC, PILL_H / 2);
    lv_obj_t *im = lv_image_create(c);
    lv_image_set_src(im, sicon_dsc(icon));
    lv_obj_set_pos(im, 4, (PILL_H - SICON_PX) / 2);
    lv_obj_set_style_image_recolor(im, lv_color_hex(theme_cur()->on_accent), 0);
    lv_obj_set_style_image_recolor_opa(im, LV_OPA_COVER, 0);
    if (nsec_ic < (int)(sizeof sec_ic / sizeof *sec_ic)) sec_ic[nsec_ic++] = im;
    lbt(c, f16, T_ON, 34, (PILL_H - lv_font_get_line_height(f16)) / 2, sz.x + 4, LEFT, t);
}
static lv_obj_t *rad_bar, *rad_globe;     /* "Explore" bar of the Radio home: follows the accent colour */
static void corners_recolor(void)
{
    const hb_theme_t *t = theme_cur();
    for (int i = 0; i < ncset; i++) {
        lv_color_t col = lv_color_hex(cset[i].bg == F_BG ? t->bg : t->surface);
        for (int k = 0; k < 4; k++) {
            lv_obj_set_style_image_recolor(cset[i].o[k], col, 0);
            lv_obj_set_style_image_recolor_opa(cset[i].o[k], LV_OPA_COVER, 0);
        }
    }
    for (int i = 0; i < nsec_ic; i++) lv_obj_set_style_image_recolor(sec_ic[i], lv_color_hex(t->on_accent), 0);
    for (int i = 0; i < nacc_ic; i++) lv_obj_set_style_image_recolor(acc_ic[i], lv_color_hex(t->accent), 0);
    if (rad_bar) {
        lv_obj_set_style_border_color(rad_bar, lv_color_hex(t->accent), 0);
        lv_obj_set_style_image_recolor(rad_globe, lv_color_hex(t->accent), 0);
    }
}
/* lays the 4 corners over the rectangle (x,y,w,h) of p; bg = role of the background behind the cover */
static void add_corners(lv_obj_t *p, int x, int y, int w, int h, cmask_t *c, int bg)
{
    int r = c->r;
    if (ncset >= CSET_MAX) return;
    for (int k = 0; k < 4; k++) {
        lv_obj_t *o = lv_image_create(p);
        lv_image_set_src(o, &c->d[k]);
        lv_obj_set_pos(o, x + ((k & 1) ? w - r : 0), y + ((k & 2) ? h - r : 0));
        cset[ncset].o[k] = o;
    }
    cset[ncset++].bg = bg;
}
/* the Play icon looks too far left in its circle: optical shift */
static void play_icon(lv_obj_t *l, int playing, int shift)
{
    set_txt(l, playing ? LV_SYMBOL_PAUSE : LV_SYMBOL_PLAY);
    lv_obj_set_style_translate_x(l, playing ? 0 : shift, 0);
}
/* toggle button (shuffle/repeat): active = background of the "pressed" state kept + accent icon */
static void set_toggle(lv_obj_t *b, lv_obj_t *l, int on)
{
    if (on) theme_fill(b, F_SFHI, 0); else theme_unfill(b, 0);
    theme_text(l, on ? T_ACC : T_TX2);
}

/* ====================================================================== virtualized lists */
static void box_scale(const uint16_t *s, int sw, uint16_t *d, int dw);
/* layout of a line: [0]=title [1]=subtitle [2]=duration [3]=thin line [4]=▶ [5]=+ [6]=··· [7]=thumbnail background [8]=thumbnail;
 * th = side of the thumbnail (0: none), mode = RZ_* (right area) */
static void row_layout(vlist_t *v, lv_obj_t *r, int th, int mode)
{
    lv_obj_t *c4 = lv_obj_get_child(r, 4), *c5 = lv_obj_get_child(r, 5), *c6 = lv_obj_get_child(r, 6);
    int rh = v->rh, tx = th >= 52 ? 76 : th ? 62 : 12, ry = (rh - 48) / 2, ty = (rh - 44) / 2;
    lv_obj_set_height(r, rh);
    if (mode == RZ_PLAYPLUS) lv_obj_clear_flag(c4, LV_OBJ_FLAG_HIDDEN); else lv_obj_add_flag(c4, LV_OBJ_FLAG_HIDDEN);
    if (mode == RZ_PLAYPLUS || mode == RZ_PLUS) lv_obj_clear_flag(c5, LV_OBJ_FLAG_HIDDEN); else lv_obj_add_flag(c5, LV_OBJ_FLAG_HIDDEN);
    if (mode == RZ_DOTS) lv_obj_clear_flag(c6, LV_OBJ_FLAG_HIDDEN); else lv_obj_add_flag(c6, LV_OBJ_FLAG_HIDDEN);
    int rp = v->rpad;
    lv_obj_set_pos(c4, 244 - rp, ry); lv_obj_set_pos(c5, 300 - rp, ry); lv_obj_set_pos(c6, 296 - rp, ry);
    int w = (mode == RZ_NONE ? SW - 70 : mode == RZ_PLAYPLUS ? 236 : 232) - tx - rp;
    for (int k = 0; k < 2; k++) {
        lv_obj_t *t = lv_obj_get_child(r, k);
        int solo = v->center_solo && !k && !lv_label_get_text(lv_obj_get_child(r, 1))[0];
        lv_obj_set_pos(t, tx, solo ? (rh - 22) / 2 : ty + (k ? 25 : 0));
        lv_obj_set_width(t, w);
    }
    lv_obj_t *d = lv_obj_get_child(r, 2);
    lv_obj_set_pos(d, (mode == RZ_NONE ? SW - 66 : 236) - rp, rh / 2 - 10);
    if (mode == RZ_PLAYPLUS) lv_obj_add_flag(d, LV_OBJ_FLAG_HIDDEN); else lv_obj_clear_flag(d, LV_OBJ_FLAG_HIDDEN);
    lv_obj_t *sep = lv_obj_get_child(r, 3);
    lv_obj_set_pos(sep, tx, rh - 1);
    lv_obj_set_width(sep, SW - 12 - tx - rp);
}
/* thumbnail of the line: plain background until the cover is read/decoded */
static void row_thumb(vlist_t *v, int slot, lv_obj_t *r, int th, const char *p, const char *al, const char *ar)
{
    lv_obj_t *ph = lv_obj_get_child(r, 7), *im = lv_obj_get_child(r, 8);
    if (!th || !p) { lv_obj_add_flag(ph, LV_OBJ_FLAG_HIDDEN); lv_obj_add_flag(im, LV_OBJ_FLAG_HIDDEN); for (int k = 9; k < 13; k++) lv_obj_add_flag(lv_obj_get_child(r, k), LV_OBJ_FLAG_HIDDEN); return; }
    int y = (v->rh - th) / 2;
    for (int k = 0; k < 4; k++) {
        lv_obj_t *c = lv_obj_get_child(r, 9 + k);
        lv_obj_set_pos(c, 12 + ((k & 1) ? th - 4 : 0), y + ((k & 2) ? th - 4 : 0));
        lv_obj_clear_flag(c, LV_OBJ_FLAG_HIDDEN);
    }
    lv_obj_set_pos(ph, 12, y); lv_obj_set_size(ph, th, th); lv_obj_clear_flag(ph, LV_OBJ_FLAG_HIDDEN);
    lv_obj_set_pos(im, 12, y);
    if (!strncmp(p, "icon:", 5)) {                                /* icon of the menu: A8 tinted with the accent colour of the theme */
        int k = atoi(p + 5);
        if (k < 0 || k >= ICON_N) { lv_obj_add_flag(im, LV_OBJ_FLAG_HIDDEN); return; }
        lv_image_set_src(im, icon_dsc(k));
        lv_obj_set_style_image_recolor(im, lv_color_hex(theme_cur()->accent), 0);
        lv_obj_set_style_image_recolor_opa(im, LV_OPA_COVER, 0);
        lv_obj_invalidate(im);
        lv_obj_clear_flag(im, LV_OBJ_FLAG_HIDDEN);
        return;
    }
    lv_obj_set_style_image_recolor_opa(im, LV_OPA_TRANSP, 0);     /* cover: no tint (the line may have been used for an icon) */
    uint16_t big[TH_PX * TH_PX];
    int rc = !strncmp(p, "radio:", 6) ? logo_thumb(atoi(p + 6), big) : !strncmp(p, "http", 4) || !strncmp(p, "nv:", 3) ? jm_thumb(p, big) : !p[0] ? -1 : cover_thumb(p, al, ar, big);
    if (rc != 1) { lv_obj_add_flag(im, LV_OBJ_FLAG_HIDDEN); return; }
    if (!v->tbuf[slot] || v->tpx[slot] != th) {
        free(v->tbuf[slot]);
        v->tbuf[slot] = malloc((size_t)th * th * 2);
        v->tpx[slot] = th;
    }
    if (!v->tbuf[slot]) { lv_obj_add_flag(im, LV_OBJ_FLAG_HIDDEN); return; }
    if (th == TH_PX) memcpy(v->tbuf[slot], big, sizeof big); else box_scale(big, TH_PX, v->tbuf[slot], th);
    lv_image_dsc_t *d = &v->tdsc[slot];
    memset(d, 0, sizeof *d);
    d->header.magic = LV_IMAGE_HEADER_MAGIC;
    d->header.cf = LV_COLOR_FORMAT_RGB565;
    d->header.w = th; d->header.h = th; d->header.stride = th * 2;
    d->data_size = (uint32_t)th * th * 2;
    d->data = (const uint8_t *)v->tbuf[slot];
    lv_image_set_src(im, d);
    lv_obj_invalidate(im);
    lv_obj_clear_flag(im, LV_OBJ_FLAG_HIDDEN);
}
static void vl_update(vlist_t *v, int force)
{
    int first = lv_obj_get_scroll_y(v->obj) / v->rh;
    if (first < 0) first = 0;
    for (int k = 0; k < POOL; k++) {
        int idx = first + k, slot = idx % POOL;
        lv_obj_t *r = v->row[slot];
        if (idx >= v->n) { if (v->idx[slot] != -2 || force) { lv_obj_add_flag(r, LV_OBJ_FLAG_HIDDEN); v->idx[slot] = -2; } continue; }
        lv_obj_clear_flag(r, LV_OBJ_FLAG_HIDDEN);
        if (force || v->idx[slot] != idx) {
            v->fill(v, slot, idx); v->idx[slot] = idx; lv_obj_set_y(r, idx * v->rh);
            const char *cp = NULL, *ca = NULL, *cr = NULL;
            int th = v->thumb ? v->thumb(v, idx, &cp, &ca, &cr) : 0;
            row_layout(v, r, th, v->rz ? v->rz(v, idx) : RZ_NONE);
            row_thumb(v, slot, r, th, cp, ca, cr);
        }
    }
}
static void vl_scroll_cb(lv_event_t *e) { vl_update(lv_event_get_user_data(e), 0); }
static void vl_reset(vlist_t *v, int n, int scroll)
{
    v->n = n;
    lv_obj_set_pos(v->spacer, 0, n > 0 ? n * v->rh - 1 : 0);
    lv_obj_scroll_to_y(v->obj, scroll, LV_ANIM_OFF);
    for (int k = 0; k < POOL; k++) v->idx[k] = -3;
    vl_update(v, 1);
}
static void row_click_cb(lv_event_t *e)
{
    vlist_t *v = lv_event_get_user_data(e);
    lv_obj_t *r = lv_event_get_current_target(e);
    if (v->held) { v->held = 0; return; }
    if (sw_moved) return;
    for (int k = 0; k < POOL; k++)
        if (v->row[k] == r) { if (v->idx[k] >= 0 && v->idx[k] < v->n) v->click(v, v->idx[k]); return; }
}
static int row_find(vlist_t *v, lv_obj_t *o)             /* index of the line that contains the object o (3 levels at most) */
{
    for (int up = 0; up < 4 && o; up++, o = lv_obj_get_parent(o))
        for (int k = 0; k < POOL; k++)
            if (v->row[k] == o) return (v->idx[k] >= 0 && v->idx[k] < v->n) ? v->idx[k] : -1;
    return -1;
}
static void rz_cb(lv_event_t *e)
{
    vlist_t *v = lv_event_get_user_data(e);
    lv_obj_t *t = lv_event_get_current_target(e);
    int i = row_find(v, t);
    if (sw_moved) return;
    if (i >= 0 && v->act) v->act(v, i, (int)(intptr_t)lv_obj_get_user_data(t));
}
static void row_hold_cb(lv_event_t *e)
{
    vlist_t *v = lv_event_get_user_data(e);
    int i = row_find(v, lv_event_get_current_target(e));
    if (sw_moved) return;
    if (i >= 0 && v->act) { v->held = 1; v->act(v, i, RA_HOLD); }
}
static void row_press_cb(lv_event_t *e) { ((vlist_t *)lv_event_get_user_data(e))->held = 0; }
/* round "ring" button 48x48 (design B: ▶ and + of the lists, + / ··· of the headers); returns the touch area */
/* ---- drawn icons (rounded strokes, role colour): same shapes as the design, independent of the font.
 * Each icon fits in a 24x24 box; "\001X" in a label designates icon X (see IC_*). */
#define IC_UP   "\001U"
#define IC_DN   "\001D"
#define IC_RM   "\001X"
#define IC_NEXT "\001N"
#define IC_ADD  "\001+"
#define IC_END  "\001D"
#define IC_PLAY "\001P"
#define IC_EDIT "\001E"
typedef lv_point_precise_t pt_t;
static void poly(lv_obj_t *p, const pt_t *pts, int n, int w, int role)
{
    lv_obj_t *l = lv_line_create(p);
    lv_obj_remove_style_all(l);
    lv_obj_set_pos(l, 0, 0);
    lv_obj_set_size(l, 24, 24);
    lv_obj_clear_flag(l, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_style_line_width(l, w, 0);
    lv_obj_set_style_line_rounded(l, 1, 0);
    lv_line_set_points(l, pts, n);
    theme_text(l, role);
}
static void heart(lv_obj_t *p, int x, int y, int role, lv_obj_t **out)
{
    static const pt_t h[] = {{12, 20}, {4, 12}, {3, 9}, {4, 6}, {7, 4}, {10, 5}, {12, 8}, {14, 5}, {17, 4}, {20, 6}, {21, 9}, {20, 12}, {12, 20}};
    lv_obj_t *b = obj(p, x, y, 24, 24);
    poly(b, h, (int)(sizeof h / sizeof h[0]), 2, role);
    *out = b;
}
static lv_obj_t *icon_at(lv_obj_t *p, char kind, int cx, int cy, int role)
{
    static const pt_t bar[] = {{17, 7}, {17, 17}};
    static const pt_t up[] = {{6, 15}, {12, 9}, {18, 15}};
    static const pt_t dn[] = {{6, 9}, {12, 15}, {18, 9}};
    static const pt_t pv[] = {{12, 6}, {12, 18}}, ph[] = {{6, 12}, {18, 12}};
    static const pt_t x1[] = {{7, 7}, {17, 17}}, x2[] = {{17, 7}, {7, 17}};
    static const pt_t e1[] = {{5, 7}, {19, 7}}, e2[] = {{5, 12}, {19, 12}}, e3[] = {{5, 17}, {19, 17}};
    lv_obj_t *b = obj(p, cx - 12, cy - 12, 24, 24);
    switch (kind) {
    case 'P': ico(b, LV_SYMBOL_PLAY, S14, role, 0, 0, 24, 24); break;           /* solid triangle: glyph of the symbol set */
    case 'N': ico(b, LV_SYMBOL_PLAY, S14, role, -3, 0, 24, 24); poly(b, bar, 2, 3, role); break;
    case 'U': poly(b, up, 3, 3, role); break;
    case 'D': poly(b, dn, 3, 3, role); break;
    case '+': poly(b, pv, 2, 3, role); poly(b, ph, 2, 3, role); break;
    case 'X': poly(b, x1, 2, 3, role); poly(b, x2, 2, 3, role); break;
    case 'E': poly(b, e1, 2, 3, role); poly(b, e2, 2, 3, role); poly(b, e3, 2, 3, role); break;
    }
    return b;
}
/* three dots (the "···" glyph of the font loses the middle dot) */
static void dots3(lv_obj_t *p, int w, int h, int role)
{
    for (int k = 0; k < 3; k++) fbox(p, w / 2 - 2 + (k - 1) * 9 - 0, h / 2 - 2, 5, 5, role, LV_RADIUS_CIRCLE);
}
static lv_obj_t *ring_btn(lv_obj_t *p, int x, int y, const char *sym, const lv_font_t *f, lv_event_cb_t cb, void *ud)
{
    lv_obj_t *c = obj(p, x, y, 48, 48);
    fbox(c, 1, 1, 46, 46, F_SEP, LV_RADIUS_CIRCLE);                 /* thin, discreet ring (design) */
    lv_obj_t *in = fbox(c, 3, 3, 42, 42, F_BG, LV_RADIUS_CIRCLE);
    lv_obj_add_flag(in, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLL_CHAIN_VER);
    theme_pressed(in, F_SFHI);
    lv_obj_set_ext_click_area(in, 4);
    if (!strcmp(sym, "···")) dots3(in, 42, 42, F_TX);
    else if (sym[0] == 1) icon_at(in, sym[1], 21, 21, T_TX);
    else ico(in, sym, f, T_TX, 0, 0, 42, 42);
    lv_obj_add_event_cb(in, cb, LV_EVENT_CLICKED, ud);
    return in;
}
/* line: [0]=title, [1]=subtitle, [2]=duration, [3]=thin line, [4]=▶, [5]=+, [6]=··· */
static void row_set(lv_obj_t *r, const char *a, const char *b, const char *c, int playing)
{
    lv_obj_t *t = lv_obj_get_child(r, 0);
    set_txt(t, a);
    theme_text(t, playing ? T_ACC : T_TX);
    set_txt(lv_obj_get_child(r, 1), b);
    int ty = b[0] ? 6 : 18;                                 /* without a subtitle: title in the middle of the line */
    if (lv_obj_get_style_y(t, 0) != ty) lv_obj_set_y(t, ty);
    set_txt(lv_obj_get_child(r, 2), c);
}
static lv_obj_t *row_create(vlist_t *v, lv_obj_t *parent)
{
    lv_obj_t *r = obj(parent, 0, 0, SW, v->rh);
    theme_pressed(r, F_SFHI);
    lv_obj_add_flag(r, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLL_CHAIN_VER | LV_OBJ_FLAG_EVENT_BUBBLE);
    lbl(r, f16, T_TX, 12, 6, 280, LEFT);
    lbl(r, f13, T_TX2, 12, 31, 280, LEFT);
    lbl(r, f13, T_TX2, SW - 66, 18, 56, RIGHT);
    fbox(r, 12, v->rh - 1, SW - 24, 1, F_SEP, 0);
    lv_obj_add_event_cb(r, row_click_cb, LV_EVENT_CLICKED, v);
    lv_obj_add_event_cb(r, row_hold_cb, LV_EVENT_LONG_PRESSED, v);
    lv_obj_add_event_cb(r, row_press_cb, LV_EVENT_PRESSED, v);
    lv_obj_t *b;
    b = ring_btn(r, 244, 4, IC_PLAY, f13, rz_cb, v); lv_obj_set_user_data(b, (void *)(intptr_t)RA_PLAY);
    b = ring_btn(r, 300, 4, IC_ADD, f24, rz_cb, v); lv_obj_set_user_data(b, (void *)(intptr_t)RA_PLUS);
    b = obj(r, 296, 4, 56, 48);                                  /* "···": opens the editing of the queue */
    lv_obj_add_flag(b, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLL_CHAIN_VER);
    theme_pressed(b, F_SFHI);
    lv_obj_set_style_radius(b, 24, 0);
    dots3(b, 56, 48, F_TX2);
    lv_obj_set_user_data(b, (void *)(intptr_t)RA_DOTS);
    lv_obj_add_event_cb(b, rz_cb, LV_EVENT_CLICKED, v);
    lv_obj_add_flag(lv_obj_get_child(r, 4), LV_OBJ_FLAG_HIDDEN);
    lv_obj_add_flag(lv_obj_get_child(r, 5), LV_OBJ_FLAG_HIDDEN);
    lv_obj_add_flag(lv_obj_get_child(r, 6), LV_OBJ_FLAG_HIDDEN);
    fbox(r, 12, 6, 40, 40, F_SFHI, 3);                          /* [7] thumbnail background */
    lv_obj_add_flag(lv_obj_get_child(r, 7), LV_OBJ_FLAG_HIDDEN);
    lv_obj_t *im = lv_image_create(r);                           /* [8] thumbnail */
    lv_obj_add_flag(im, LV_OBJ_FLAG_HIDDEN);
    lv_obj_clear_flag(im, LV_OBJ_FLAG_CLICKABLE);
    add_corners(r, 12, 6, 40, 40, &cm_th, F_BG);                 /* [9..12] rounded corners */
    for (int k = 9; k < 13; k++) lv_obj_add_flag(lv_obj_get_child(r, k), LV_OBJ_FLAG_HIDDEN);
    return r;
}
static void vl_build(vlist_t *v, lv_obj_t *parent, int y, int h, void (*fill)(vlist_t *, int, int), void (*click)(vlist_t *, int))
{
    v->fill = fill; v->click = click;
    if (!v->rh) v->rh = ROW_H;
    lv_obj_t *l = lv_obj_create(parent);
    lv_obj_remove_style_all(l);
    lv_obj_set_pos(l, 0, y);
    lv_obj_set_size(l, SW, h);
    lv_obj_add_flag(l, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_EVENT_BUBBLE);
    lv_obj_set_scroll_dir(l, LV_DIR_VER);
    lv_obj_set_scrollbar_mode(l, LV_SCROLLBAR_MODE_OFF);
    lv_obj_clear_flag(l, LV_OBJ_FLAG_SCROLL_ELASTIC);
    lv_obj_add_flag(l, LV_OBJ_FLAG_SCROLL_MOMENTUM);
    v->obj = l;
    v->spacer = obj(l, 0, 0, 1, 1);
    for (int k = 0; k < POOL; k++) { v->row[k] = row_create(v, l); v->idx[k] = -3; }
    lv_obj_add_event_cb(l, vl_scroll_cb, LV_EVENT_SCROLL, v);
}

/* ====================================================================== library model */
static int *hist_idx, hist_n;           /* "Recently played": resolved tracks (refreshed when opened) */
static pl_info_t *pls; static int npl;  /* M3U playlists of the Playlists folder */
static int *pl_idx, pl_n;               /* tracks of the open playlist */
static lib_t *pl_lib;                   /* their library (partial if the playlist has server tracks) */
static lib_t *col_lib;                  /* library of the indexes returned by lib_collect */
static const char *const ROOT_NAME[R_N] = {N_("Artistes"), N_("Albums"), N_("Genres"), N_("Titres"), N_("Playlists"), N_("Ajoutés récemment"), N_("Joués récemment"), N_("Dossiers"), "Jamendo", "Audius", N_("Réseau"), "Navidrome"};
static const char *const ROOT_DESC[R_N] = {N_("Par artiste de l'album"), N_("Par titre d'album"), N_("Par genre musical"), N_("Tous les titres, A–Z"),
                                            N_("Fichiers .m3u de la carte"), N_("Les 200 derniers fichiers"), N_("Les 50 derniers titres écoutés"), N_("Arborescence de la carte"), N_("Musique libre en ligne"), N_("Musique indépendante en ligne"), N_("Serveurs DLNA du Wi-Fi"), N_("Ton serveur de musique")};

static void data_free(void)
{
    free(hist_idx); hist_idx = NULL; hist_n = 0;
    free(pl_idx); pl_idx = NULL; pl_n = 0;
    if (pl_lib) { lib_unref(pl_lib); pl_lib = NULL; }
    fav_stale = 1;
}
/* content of a playlist: tracks of the card, and server tracks with their downloaded copy if it exists */
static void pl_open(const char *path)
{
    free(pl_idx); pl_idx = NULL; pl_n = 0;
    if (pl_lib) { lib_unref(pl_lib); pl_lib = NULL; }
    if (!lib || !path || !path[0]) return;
    pl_lib = pl_load_lib(lib, path, dl_card_path, &pl_idx, &pl_n);
    for (int i = 0; i < pl_n; i++) {
        const char *p = LS(pl_lib, pl_lib->tr[pl_idx[i]].path);
        if (net_title(p)) reach_ask(p);
    }
}
static void root_refresh(void)
{
    free(hist_idx); hist_idx = NULL; hist_n = 0;
    free(pls); pls = NULL; npl = 0;
    if (!lib) return;
    hist_n = rec_resolve(lib, &hist_idx);
    npl = pl_list(lib, app_playlist_dir(), &pls);
}
static int root_count(int r)
{
    if (!lib) return 0;
    switch (r) {
    case R_ART: return lib->narts;
    case R_ALB: return lib->nalbs;
    case R_GEN: return lib->ngens;
    case R_TIT: return lib->ntr;
    case R_PL: return npl;
    case R_NEW: return lib->nrecent;
    case R_HIST: return hist_n;
    }
    return -1;
}
static void jm_fill(vlist_t *v, int slot, int i);
static int jm_count(const model_t *m);
static int jm_view(int kind);
static int jm_rz(int i);
static int jm_thumb_of(int i, const char **p, const char **al, const char **ar);
static void jm_click(int i);
static void jm_act(int i, int which);
static void jm_sub(const model_t *m, char *o, size_t n);
static int jm_big_rows(const model_t *m);
static int jm_playall(const model_t *m);
static int jm_has_dlbtn(const model_t *m);
static int jm_has_sort(const model_t *m);
static void jm_sort_pick(int i);
static void jm_sort_page(void);
static void jm_message(void);
static void jm_sheet_act(int id);
static void jm_play_all(void);
static void jm_dl_page(void);
static void jm_cover_show(void);
static void jm_build(void);
static void jm_tick(void);
static void np_dl(void);
static void np_dl_refresh(void);
static void model_show(void);
static int model_count(const model_t *m)
{
    if (m->kind == M_ROOT) { root_build(); return root_nvis; }
    if (jm_view(m->kind)) return jm_count(m);
    if (!lib) return 0;
    switch (m->kind) {
    case M_ARTISTS: return lib->narts;
    case M_ALBUMS: return lib->nalbs;
    case M_GENRES: return lib->ngens;
    case M_TRACKS_ALL: return lib->ntr;
    case M_PLAYLISTS: return npl;
    case M_RECENT_ADD: return lib->nrecent;
    case M_RECENT_PLAY: return hist_n;
    case M_FOLDER: return lib->dv[m->arg].nd + lib->dv[m->arg].nt;
    case M_ALBUMS_OF: return lib->arts[m->arg].na;
    case M_TRACKS_ALBUM: return lib->albs[m->arg].nt;
    case M_ALBUMS_GENRE: return lib->gens[m->arg].nga;
    case M_TRACKS_GALB: return lib->galbs[m->arg].nt;
    case M_PLAYLIST: return pl_n;
    }
    return 0;
}
static lib_t *mlib(const model_t *m) { return m->kind == M_PLAYLIST && pl_lib ? pl_lib : lib; }
/* a server track put into a playlist is downloaded too: it stays playable away from home */
static int pl_fetch(const lib_t *l, const int *idx, int n)
{
    int *a = malloc(sizeof(int) * (size_t)(n + 1)), k = 0;
    if (!a) return 0;
    for (int i = 0; i < n; i++) if (net_title(LS(l, l->tr[idx[i]].path))) a[k++] = idx[i];
    int r = k ? dl_add(l, a, k) : 0;
    free(a);
    return r;
}
/* track models: array of indexes, *n tracks, *off non-track lines at the top (subfolders) */
static const int *track_list(const model_t *m, int *n, int *off)
{
    *off = 0; *n = 0;
    if (!lib) return NULL;
    switch (m->kind) {
    case M_TRACKS_ALL: *n = lib->ntr; return lib->by_title;
    case M_TRACKS_ALBUM: *n = lib->albs[m->arg].nt; return lib->alb_tracks + lib->albs[m->arg].t0;
    case M_TRACKS_GALB: *n = lib->galbs[m->arg].nt; return lib->gen_tracks + lib->galbs[m->arg].t0;
    case M_RECENT_ADD: *n = lib->nrecent; return lib->recent_add;
    case M_RECENT_PLAY: *n = hist_n; return hist_idx;
    case M_PLAYLIST: *n = pl_n; return pl_idx;
    case M_FOLDER: { const dv_t *d = &lib->dv[m->arg]; *off = d->nd; *n = d->nt; return lib->dv_trks + d->t0; }
    }
    return NULL;
}
static const track_t *track_of(const model_t *m, int i)
{
    int n, off;
    const int *l = track_list(m, &n, &off);
    if (!l || i < off || i - off >= n) return NULL;
    return &mlib(m)->tr[l[i - off]];
}
/* A–Z: models sorted by a name */
static int model_az(const model_t *m)
{
    return m->kind == M_ARTISTS || m->kind == M_ALBUMS || m->kind == M_GENRES || m->kind == M_TRACKS_ALL || m->kind == M_PLAYLISTS;
}
static const char *az_name(const model_t *m, int i)
{
    switch (m->kind) {
    case M_ARTISTS: return LS(lib, lib->arts[i].name);
    case M_ALBUMS: return LS(lib, lib->albs[lib->alb_sorted[i]].name);
    case M_GENRES: return LS(lib, lib->gens[i].name);
    case M_TRACKS_ALL: return LS(lib, lib->tr[lib->by_title[i]].title);
    case M_PLAYLISTS: return pls[i].name;
    }
    return "";
}
static void alb_row(char *a, size_t na, char *b, size_t nb, char *c, size_t nc, uint32_t name, uint32_t artist, int nt, int year, int own)
{
    snprintf(a, na, "%s", *LS(lib, name) ? LS(lib, name) : tr("(sans album)"));
    if (own) {                                       /* page of an artist (design B2): "1998 · 10 tracks" */
        if (year) snprintf(b, nb, "%d · %s", year, trc(nt, "%d piste", "%d pistes")); else snprintf(b, nb, "%s", trc(nt, "%d piste", "%d pistes"));
    } else if (year) snprintf(b, nb, "%s · %d", nm(LS(lib, artist)), year); else snprintf(b, nb, "%s", nm(LS(lib, artist)));
    snprintf(c, nc, "%d", nt);
}
static void lib_fill(vlist_t *v, int slot, int i)
{
    const model_t *m = &stk[depth];
    char a[200], b[200], c[24];
    int playing = 0, dim = 0;
    a[0] = b[0] = c[0] = 0;
    if (jm_view(m->kind)) { jm_fill(v, slot, i); return; }
    switch (m->kind) {
    case M_ROOT: {
        int r = root_vis[i], n = root_count(r);
        snprintf(a, sizeof a, "%s", tr(ROOT_NAME[r]));
        snprintf(b, sizeof b, "%s", tr(ROOT_DESC[r]));
        if (n >= 0) snprintf(c, sizeof c, "%d", n);
        break;
    }
    case M_ARTISTS: {
        const art_t *x = &lib->arts[i];
        snprintf(a, sizeof a, "%s", nm(LS(lib, x->name)));
        snprintf(b, sizeof b, "%s · %s", trc(x->na, "%d album", "%d albums"), trc(x->ntr, "%d titre", "%d titres"));
        break;
    }
    case M_ALBUMS:
    case M_ALBUMS_OF: {
        const alb_t *x = &lib->albs[m->kind == M_ALBUMS ? lib->alb_sorted[i] : lib->arts[m->arg].a0 + i];
        alb_row(a, sizeof a, b, sizeof b, c, sizeof c, x->name, x->artist, x->nt, lib->tr[lib->alb_tracks[x->t0]].year, m->kind == M_ALBUMS_OF);
        break;
    }
    case M_GENRES: {
        const gen_t *g = &lib->gens[i];
        snprintf(a, sizeof a, "%s", *LS(lib, g->name) ? LS(lib, g->name) : tr("(sans genre)"));
        snprintf(b, sizeof b, "%s · %s", trc(g->nga, "%d album", "%d albums"), trc(g->ntr, "%d titre", "%d titres"));
        break;
    }
    case M_ALBUMS_GENRE: {
        const galb_t *x = &lib->galbs[lib->gens[m->arg].ga0 + i];
        alb_row(a, sizeof a, b, sizeof b, c, sizeof c, x->name, x->artist, x->nt, lib->tr[lib->gen_tracks[x->t0]].year, 0);
        break;
    }
    case M_PLAYLISTS:
        snprintf(a, sizeof a, "%s", pls[i].name);
        snprintf(b, sizeof b, "%s", trc(pls[i].n, "%d titre", "%d titres"));
        break;
    default: {
        const track_t *t = track_of(m, i);
        if (!t) {
            const dv_t *d = &lib->dv[m->arg];
            int di = lib->dv_dirs[d->d0 + i];
            snprintf(a, sizeof a, LV_SYMBOL_DIRECTORY "  %s", LS(lib, lib->dirs[di].name));
            snprintf(b, sizeof b, "%s", trc(lib->dv[di].ntotal, "%d titre", "%d titres"));
            break;
        }
        int albview = m->kind == M_TRACKS_ALBUM || m->kind == M_TRACKS_GALB;
        int multi = m->kind == M_TRACKS_ALBUM ? lib->albs[m->arg].multi : m->kind == M_TRACKS_GALB ? lib->galbs[m->arg].multi : 0;
        if (albview && t->trackno) {
            if (multi) snprintf(a, sizeof a, "%d-%02d  %s", t->disc ? t->disc : 1, t->trackno, LS(lib, t->title));
            else snprintf(a, sizeof a, "%02d  %s", t->trackno, LS(lib, t->title));
        } else snprintf(a, sizeof a, "%s", LS(mlib(m), t->title));
        const lib_t *tl = mlib(m);
        if (!albview) snprintf(b, sizeof b, "%s - %s", nm(LS(tl, t->artist)), *LS(tl, t->album) ? LS(tl, t->album) : "-");
        else snprintf(b, sizeof b, "%s", nm(LS(tl, t->artist)));
        if (t->dur_ms) fmt_dur(c, sizeof c, t->dur_ms);
        playing = cur.path[0] && !strcmp(cur.path, LS(tl, t->path));
        if (net_title(LS(tl, t->path)) && !reach_state(LS(tl, t->path))) {          /* server missing: greyed out, skipped by playback */
            snprintf(b, sizeof b, tr("%s · hors ligne"), nm(LS(tl, t->artist)));
            dim = 1;
        }
    }
    }
    row_set(v->row[slot], a, b, c, playing);
    if (dim) theme_text(lv_obj_get_child(v->row[slot], 0), T_TX2);
}
static void push(int kind, int arg, const char *title);
static void play_from(const model_t *m, int i)
{
    int n, off;
    const int *l = track_list(m, &n, &off);
    int start = i - off;
    if (l && n > 0 && start >= 0 && start < n) audio_play_queue(mlib(m), l, n, start);
}
static void open_category(int r)
{
    tab = r;
    app_save_req();
    const char *t = tr(ROOT_NAME[r]);
    switch (r) {
    case R_ART: push(M_ARTISTS, 0, t); break;
    case R_ALB: push(M_ALBUMS, 0, t); break;
    case R_GEN: push(M_GENRES, 0, t); break;
    case R_TIT: push(M_TRACKS_ALL, 0, t); break;
    case R_PL: push(M_PLAYLISTS, 0, t); break;
    case R_NEW: push(M_RECENT_ADD, 0, t); break;
    case R_HIST: push(M_RECENT_PLAY, 0, t); break;
    case R_DIR: push(M_FOLDER, (lib && lib->nroots <= 1 && lib->ndirs > 1) ? 1 : 0, t); break;
    case R_JAM: push(M_JM_HOME, 0, t); break;
    case R_AU: push(M_JM_HOME, 1, t); break;
    case R_NET: nw_enter(); push(M_NW_HOME, 0, t); break;
    case R_NAVI: push(M_JM_HOME, 2, t); break;
    }
}
static void lib_click(vlist_t *v, int i)
{
    (void)v;
    model_t *m = &stk[depth];
    char t[96];
    if (jm_view(m->kind)) { jm_click(i); return; }
    if (m->kind == M_ROOT && (root_vis[i] == R_JAM || root_vis[i] == R_AU || root_vis[i] == R_NET || root_vis[i] == R_NAVI)) { open_category(root_vis[i]); return; }
    if (!lib) return;
    switch (m->kind) {
    case M_ROOT: open_category(root_vis[i]); break;
    case M_ARTISTS: snprintf(t, sizeof t, "%s", nm(LS(lib, lib->arts[i].name))); push(M_ALBUMS_OF, i, t); break;
    case M_ALBUMS:
    case M_ALBUMS_OF: {
        int ai = m->kind == M_ALBUMS ? lib->alb_sorted[i] : lib->arts[m->arg].a0 + i;
        snprintf(t, sizeof t, "%s", *LS(lib, lib->albs[ai].name) ? LS(lib, lib->albs[ai].name) : tr("(sans album)"));
        push(M_TRACKS_ALBUM, ai, t);
        break;
    }
    case M_GENRES: snprintf(t, sizeof t, "%s", *LS(lib, lib->gens[i].name) ? LS(lib, lib->gens[i].name) : tr("(sans genre)")); push(M_ALBUMS_GENRE, i, t); break;
    case M_ALBUMS_GENRE: {
        int gi = lib->gens[m->arg].ga0 + i;
        snprintf(t, sizeof t, "%s", *LS(lib, lib->galbs[gi].name) ? LS(lib, lib->galbs[gi].name) : tr("(sans album)"));
        push(M_TRACKS_GALB, gi, t);
        break;
    }
    case M_PLAYLISTS:
        pl_open(pls[i].path);
        snprintf(t, sizeof t, "%s", pls[i].name);
        push(M_PLAYLIST, i, t);
        break;
    case M_FOLDER: {
        const dv_t *d = &lib->dv[m->arg];
        if (i < d->nd) { int di = lib->dv_dirs[d->d0 + i]; push(M_FOLDER, di, LS(lib, lib->dirs[di].name)); }
        else play_from(m, i);
        break;
    }
    default: play_from(m, i); break;
    }
}

/* ====================================================================== "Up next" queue */
static void queue_sync(int force)
{
    unsigned r = audio_queue_rev();
    if (!force && r == q_rev && q_n == cur.qlen) return;
    int *rank = NULL;
    lib_t *l = NULL;
    free(q_idx);
    if (q_lib) lib_unref(q_lib);
    q_n = audio_get_queue(&q_idx, &rank, &q_rev, &l);
    free(rank);
    q_lib = l;
}
static int q_first(void) { return cur.qpos < -1 ? 0 : cur.qpos + 1; }
static int q_count(void)
{
    if (!q_lib || cur.qpos >= q_n) return 0;
    int c = q_n - q_first();
    return c > 0 ? c : 0;
}
static void q_fill(vlist_t *v, int slot, int i)
{
    int qi = q_first() + i;
    char a[200] = "", b[200] = "", c[24] = "";
    if (cur.radio) {
        int f[RADIO_FAV_MAX], n = radio_favs(f, RADIO_FAV_MAX);
        const station_t *x = i < n ? radio_station(f[i]) : NULL;
        if (x) row_set(v->row[slot], x->name, radio_group_name(x->group), "", f[i] == playing_station());
        return;
    }
    if (q_lib && qi < q_n) {
        const track_t *t = &q_lib->tr[q_idx[qi]];
        snprintf(a, sizeof a, "%s", LS(q_lib, t->title));
        snprintf(b, sizeof b, "%s", nm(LS(q_lib, t->artist)));
        if (t->dur_ms) fmt_dur(c, sizeof c, t->dur_ms);
    }
    row_set(v->row[slot], a, b, c, 0);
}
static int tr_thumb(lib_t *l, const track_t *t, const char **p, const char **al, const char **ar)
{
    *p = lib_is_online(LS(l, t->path)) ? LS(l, t->genre) : LS(l, t->path); *al = LS(l, t->album); *ar = LS(l, t->artist);
    return 40;
}
static int q_thumb(vlist_t *v, int i, const char **p, const char **al, const char **ar)
{
    (void)v;
    int qi = q_first() + i;
    if (cur.radio) {
        static char tp[24];
        int f[RADIO_FAV_MAX], n = radio_favs(f, RADIO_FAV_MAX);
        if (i >= n) return 0;
        snprintf(tp, sizeof tp, "radio:%d", f[i]);
        *p = tp; *al = *ar = "";
        return 40;
    }
    if (!q_lib || qi >= q_n) return 0;
    return tr_thumb(q_lib, &q_lib->tr[q_idx[qi]], p, al, ar);
}
static void q_click(vlist_t *v, int i)
{
    (void)v;
    if (!cur.radio) { audio_jump(q_first() + i); return; }
    int f[RADIO_FAV_MAX], n = radio_favs(f, RADIO_FAV_MAX);
    if (i < n && (f[i] != playing_station() || cur.state != AS_PLAYING)) audio_play_station(f[i]);
}
static void q_refresh(int reset_scroll)
{
    queue_sync(0);
    if (cur.radio) {
        int f[RADIO_FAV_MAX], nf = radio_favs(f, RADIO_FAV_MAX);
        set_txt(h_hdr, nf ? tr("FAVORIS") : tr("AUCUN FAVORI"));
        vl_reset(&vq, nf, reset_scroll ? 0 : lv_obj_get_scroll_y(vq.obj));
        return;
    }
    int n = q_count();
    uint64_t ms = 0;
    for (int i = 0; i < n; i++) ms += q_lib->tr[q_idx[q_first() + i]].dur_ms;
    char b[96];
    if (n) snprintf(b, sizeof b, trn(n, "À SUIVRE · %d PISTE · %d MIN", "À SUIVRE · %d PISTES · %d MIN"), n, (int)((ms + 30000) / 60000));
    else snprintf(b, sizeof b, cur.qlen ? tr("FIN DE LA FILE") : tr("FILE VIDE"));
    set_txt(h_hdr, b);
    vl_reset(&vq, n, reset_scroll ? 0 : lv_obj_get_scroll_y(vq.obj));
}

/* ====================================================================== milestone 3: actions, action sheet, playlists */
enum { S_PLAY = 1, S_NEXT, S_END, S_TOPL, S_UP, S_DN, S_RM, S_EDIT, S_REN, S_DEL, S_DELOK, S_SAVEQ, S_CLEARQ, S_WF_CONN, S_WF_FORGET, S_WF_FORGETOK, S_BT_CONN, S_BT_DISC, S_BT_FORGET, S_BT_FORGETOK, S_PWROFF, S_REBOOT, S_FW_GO, S_HIBY_GO, S_R_PLAY, S_R_UP, S_R_DN, S_R_PIN, S_R_UNPIN, S_L_PLAY, S_L_ADD, S_L_DEL, S_T15, S_T30, S_T45, S_T60, S_TOFF, S_JM_DL, S_JA_PLAY, S_JA_NEXT, S_JA_END, S_JA_DL, S_JM_DLSTOP, S_Q_MAX, S_Q_HIGH, S_Q_ECO, S_CC_CLEAR, S_BC_0, S_BC_1, S_BC_2, S_BC_3, S_BC_4, S_BC_5, S_SORT0, S_SORT1, S_SORT2, S_SORT3, S_SORT4, S_SORT5, S_TH_BLANK, S_TH_DUP, S_TH_DROP, S_TH_DELOK, S_JA_PL, S_PLRM, S_LINE_GO, S_COAX_GO, S_PHONES_GO };
enum { NM_NEW, NM_RENAME, NM_DLDIR, NM_THEME, NM_NVURL, NM_NVUSER, NM_NVPASS, NM_JMKEY };
static void thm_sheet_act(int id);
static void ted_set_name(const char *s);
static void ted_cancel(void);
typedef struct { const char *icon, *label; int id, danger, off; } gc_t;      /* cell of the sheet: icon, label, action */

/* target of the current action: set of tracks (indexes in cx.lib), target playlist */
static struct { lib_t *lib; int *idx, n; char name[96], plpath[320]; } cx;
static void cx_clear(void)
{
    free(cx.idx); cx.idx = NULL; cx.n = 0;
    if (cx.lib) { lib_unref(cx.lib); cx.lib = NULL; }
    cx.plpath[0] = 0; cx.name[0] = 0;
}
static void cx_set(lib_t *l, int *idx, int n, const char *name)      /* takes ownership of idx */
{
    cx_clear();
    cx.lib = l;
    if (l) lib_ref(l);
    cx.idx = idx; cx.n = n;
    snprintf(cx.name, sizeof cx.name, "%s", name);
}
static int *dup_range(const int *src, int n)
{
    int *a = malloc(sizeof(int) * (n ? n : 1));
    if (a && n) memcpy(a, src, sizeof(int) * n);
    return a;
}
static int *collect_album(int ai, int *n) { *n = lib->albs[ai].nt; return dup_range(lib->alb_tracks + lib->albs[ai].t0, *n); }
static int *collect_artist(int ri, int *n)
{
    const art_t *x = &lib->arts[ri];
    int *a = malloc(sizeof(int) * (x->ntr ? x->ntr : 1)), k = 0;
    for (int j = 0; j < x->na && a; j++) {
        const alb_t *b = &lib->albs[x->a0 + j];
        memcpy(a + k, lib->alb_tracks + b->t0, sizeof(int) * b->nt);
        k += b->nt;
    }
    *n = k;
    return a;
}
static int *collect_genre(int gi, int *n)
{
    const gen_t *g = &lib->gens[gi];
    *n = g->ntr;
    return dup_range(lib->gen_tracks + lib->galbs[g->ga0].t0, g->ntr);
}
static int *collect_track(int ti, int *n) { int *a = malloc(sizeof(int)); if (a) *a = ti; *n = 1; return a; }

static void toast_n(int how, int n)
{
    ui_toast(how == TN_PLAY ? trc(n, "%d titre à lire", "%d titres à lire")
             : how == TN_NEXT ? trc(n, "%d titre à lire ensuite", "%d titres à lire ensuite")
             : trc(n, "%d titre ajouté à la file", "%d titres ajoutés à la file"));
}

#if __has_include("codec_logos.h")                 /* official logos: trademarks, not in the public repository */
#include "codec_logos.h"
#define N_LOGO ((int)(sizeof CODEC_LOGO / sizeof CODEC_LOGO[0]))
static const lv_image_dsc_t *logo_dsc(int k)
{
    static lv_image_dsc_t d[N_LOGO];
    if (k < 0 || k >= N_LOGO || !CODEC_LOGO[k].d) return NULL;
    if (!d[k].data) {
        d[k].header.magic = LV_IMAGE_HEADER_MAGIC;
        d[k].header.cf = LV_COLOR_FORMAT_A8;
        d[k].header.w = CODEC_LOGO[k].w; d[k].header.h = CODEC_LOGO[k].h; d[k].header.stride = CODEC_LOGO[k].w;
        d[k].data_size = CODEC_LOGO[k].w * CODEC_LOGO[k].h;
        d[k].data = CODEC_LOGO[k].d;
    }
    return &d[k];
}
#else
static const lv_image_dsc_t *logo_dsc(int k) { (void)k; return NULL; }
#endif

/* ---- cells of the action sheet: 6 large buttons (3 x 2), icon above the label (design B4) */
typedef struct { lv_obj_t *b, *ic, *ib, *lb; int id; } cell_t;
static void cells_build(lv_obj_t *p, int y, cell_t *c, lv_event_cb_t cb)
{
    for (int k = 0; k < 6; k++) {
        int x = 12 + (k % 3) * 114, yy = y + (k / 3) * 64;
        lv_obj_t *b = tap(p, x, yy, 108, 56, F_SFHI, 10, A_SH0);
        lv_obj_remove_event_cb(b, act_cb);
        lv_obj_add_event_cb(b, cb, LV_EVENT_CLICKED, (void *)(intptr_t)k);
        theme_pressed(b, F_SEP);
        c[k].b = b;
        c[k].ic = ico(b, "", f20, T_TX, 0, 4, 108, 26);
        c[k].ib = obj(b, 0, 0, 108, 34);
        c[k].lb = lbl(b, f13, T_TX, 0, 34, 108, CENTER);
        lv_obj_add_flag(b, LV_OBJ_FLAG_HIDDEN);
    }
}
static void cells_set(cell_t *c, const gc_t *it, int n)
{
    for (int k = 0; k < 6; k++) {
        if (k >= n) { lv_obj_add_flag(c[k].b, LV_OBJ_FLAG_HIDDEN); continue; }
        lv_obj_clear_flag(c[k].b, LV_OBJ_FLAG_HIDDEN);
        c[k].id = it[k].id;
        set_txt(c[k].lb, it[k].label);
        int role = it[k].off ? T_TX2 : it[k].danger ? T_ERR : T_TX;
        lv_obj_clean(c[k].ib);
        theme_text(c[k].ic, role); theme_text(c[k].lb, role);
        /* icon {2, 'A' + codec, '*' if chosen}: codec cell, logo or name centred, accent outline on the choice */
        int cod = it[k].icon[0] == 2, sel = cod && it[k].icon[2] == '*';
        int ldachq = cod && it[k].icon[1] - 'A' == BTC_LDACHQ;
        const lv_image_dsc_t *logo = cod ? logo_dsc(ldachq ? BTC_LDAC : it[k].icon[1] - 'A') : NULL;
        lv_obj_set_height(c[k].ib, logo ? 56 : 34);
        lv_obj_set_y(c[k].lb, cod && !(ldachq && logo) ? 20 : 34);
        lv_obj_set_style_border_width(c[k].b, sel ? 2 : 0, 0);
        lv_obj_set_style_border_color(c[k].b, lv_color_hex(theme_cur()->accent), 0);
        if (cod) {
            set_txt(c[k].ic, "");
            if (logo) {
                set_txt(c[k].lb, ldachq ? "Max" : "");
                lv_obj_t *im = lv_image_create(c[k].ib);
                lv_image_set_src(im, logo);
                lv_obj_set_style_image_recolor(im, lv_obj_get_style_text_color(c[k].lb, LV_PART_MAIN), 0);
                lv_obj_set_style_image_recolor_opa(im, LV_OPA_COVER, 0);
                lv_obj_set_style_image_opa(im, it[k].off ? LV_OPA_40 : LV_OPA_COVER, 0);
                if (ldachq) lv_obj_align(im, LV_ALIGN_TOP_MID, 0, 6); else lv_obj_center(im);
            }
        }
        else if (it[k].icon[0] == 3) {             /* icon {3, SI_ + 1}: the ones of the settings */
            set_txt(c[k].ic, "");
            lv_obj_t *im = lv_image_create(c[k].ib);
            lv_image_set_src(im, sicon_dsc(it[k].icon[1] - 1));
            lv_obj_set_style_image_recolor(im, lv_obj_get_style_text_color(c[k].lb, LV_PART_MAIN), 0);
            lv_obj_set_style_image_recolor_opa(im, LV_OPA_COVER, 0);
            lv_obj_align(im, LV_ALIGN_TOP_MID, 0, 5);
        }
        else if (it[k].icon[0] == 1) { set_txt(c[k].ic, ""); icon_at(c[k].ib, it[k].icon[1], 54, 17, role); }
        else set_txt(c[k].ic, it[k].icon);
        if (it[k].off) lv_obj_clear_flag(c[k].b, LV_OBJ_FLAG_CLICKABLE); else lv_obj_add_flag(c[k].b, LV_OBJ_FLAG_CLICKABLE);
    }
}

/* ---- modal action sheet (top layer): handle, title + subtitle, ✕, cells */
static lv_obj_t *sh_ov, *sh_card, *sh_title, *sh_sub;
static cell_t sh_c[6];
static int sh_power;                                             /* the open sheet is the power menu */
static int sh_fw;                                                /* the sheet is waiting for the firmware check */
static int sh_out;                                               /* the sheet is the question after a 3.5 mm cable */
static uint32_t sh_out_t;
static void sheet_act(int id);
static void sheet_close(void) { if (sh_ov) lv_obj_add_flag(sh_ov, LV_OBJ_FLAG_HIDDEN); }
static int sheet_up(void) { return sh_ov && !lv_obj_has_flag(sh_ov, LV_OBJ_FLAG_HIDDEN); }
static void sheet_open(const char *title, const char *sub, const gc_t *it, int n)
{
    if (n > 6) n = 6;
    sh_power = 0;
    sh_fw = 0;
    sh_out = 0;
    set_txt(sh_title, title);
    set_txt(sh_sub, sub);
    cells_set(sh_c, it, n);
    int rows = (n + 2) / 3, h = 64 + rows * 64 + 4;
    lv_obj_set_size(sh_card, SW, h + 20);                        /* overflows at the bottom: only the top corners are rounded */
    lv_obj_set_y(sh_card, SH - SB_H - h);
    lv_obj_clear_flag(sh_ov, LV_OBJ_FLAG_HIDDEN);
    lv_obj_move_foreground(sh_ov);
}
static void sheet_cell_cb(lv_event_t *e)
{
    int id = sh_c[(int)(intptr_t)lv_event_get_user_data(e)].id;
    if (sh_out && lv_tick_elaps(sh_out_t) < 600) return;          /* it opens by itself: a finger already on its way must not choose the line output */
    sheet_close();
    sheet_act(id);
}
static void sheet_bg_cb(lv_event_t *e) { if (lv_event_get_target(e) == sh_ov) sheet_close(); }
static void sheet_x_cb(lv_event_t *e) { (void)e; sheet_close(); cx_clear(); }
static void build_sheet(void)
{
    sh_ov = obj(lv_layer_top(), 0, SB_H, SW, SH - SB_H);
    lv_obj_add_flag(sh_ov, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(sh_ov, sheet_bg_cb, LV_EVENT_CLICKED, NULL);
    sh_card = fbox(sh_ov, 0, 0, SW, 100, F_SF, 16);
    lv_obj_add_flag(sh_card, LV_OBJ_FLAG_CLICKABLE);
    fbox(sh_card, SW / 2 - 18, 6, 36, 4, F_SEP, 2);              /* handle */
    sh_title = lbl(sh_card, f16, T_TX, 16, 16, SW - 80, LEFT);
    sh_sub = lbl(sh_card, f13, T_TX2, 16, 38, SW - 80, LEFT);
    lv_obj_t *x = tap(sh_card, SW - 52, 10, 44, 44, -1, 22, A_SH0);
    lv_obj_remove_event_cb(x, act_cb);
    lv_obj_add_event_cb(x, sheet_x_cb, LV_EVENT_CLICKED, NULL);
    icon_at(x, 'X', 22, 22, T_TX2);
    cells_build(sh_card, 64, sh_c, sheet_cell_cb);
    lv_obj_add_flag(sh_ov, LV_OBJ_FLAG_HIDDEN);
}

/* ====================================================================== AZERTY keyboard (4 layers, design planche_clavier) */
#define KB_H 192
#define KB_NK 44
static lv_obj_t *kb_box, *kb_acc, *kb_k[KB_NK], *kb_l[KB_NK], *kb_bub, *kb_bub_l;
static int kb_layer, kb_shift;                    /* layer: 0 lower case, 1 upper case, 2 digits, 3 symbols; shift: 0 no, 1 once, 2 locked */
static char *kb_tgt;
static int kb_cap;
static void (*kb_cb)(void), (*kb_enter)(void);
/* layout by language: AZERTY (French), QWERTZ (German), QWERTY with ñ (Spanish), QWERTY otherwise;
 * Chinese and Japanese: QWERTY, without ideograph input. The accent row follows the language too. */
typedef struct { const char *r[2][3], *acc[2]; } kb_lang_t;
#define KB_QWERTY(acc_lo, acc_up) {{{"qwertyuiop", "asdfghjkl", "zxcvbnm"}, {"QWERTYUIOP", "ASDFGHJKL", "ZXCVBNM"}}, {acc_lo, acc_up}}
static const kb_lang_t KB_LANG[LANG_N] = {
    [LANG_EN] = KB_QWERTY("éèàçñäöüøå", "ÉÈÀÇÑÄÖÜØÅ"),
    [LANG_FR] = {{{"azertyuiop", "qsdfghjklm", "wxcvbn"}, {"AZERTYUIOP", "QSDFGHJKLM", "WXCVBN"}}, {"éèêàâùûôîç", "ÉÈÊÀÂÙÛÔÎÇ"}},
    [LANG_DE] = {{{"qwertzuiop", "asdfghjkl", "yxcvbnm"}, {"QWERTZUIOP", "ASDFGHJKL", "YXCVBNM"}}, {"äöüßéèàçñô", "ÄÖÜẞÉÈÀÇÑÔ"}},
    [LANG_ES] = {{{"qwertyuiop", "asdfghjklñ", "zxcvbnm"}, {"QWERTYUIOP", "ASDFGHJKLÑ", "ZXCVBNM"}}, {"áéíóúü¿¡çà", "ÁÉÍÓÚÜ¿¡ÇÀ"}},
    [LANG_IT] = KB_QWERTY("àèéìòùçñäö", "ÀÈÉÌÒÙÇÑÄÖ"),
    [LANG_NL] = KB_QWERTY("éëïóöüáèêç", "ÉËÏÓÖÜÁÈÊÇ"),
    [LANG_ZH] = KB_QWERTY("éèàçñäöüøå", "ÉÈÀÇÑÄÖÜØÅ"),
    [LANG_JA] = KB_QWERTY("éèàçñäöüøå", "ÉÈÀÇÑÄÖÜØÅ"),
};
static const char *const KB_SYM[2][3] = {
    {"1234567890", "-/:;()€&@\"", ".,?!'"},
    {"[]{}#%^*+=", "_\\|~<>$£¥·", ".,?!'"},
};
/* layer: 0 lower case, 1 upper case, 2 digits, 3 symbols */
static const char *kb_row(int layer, int r) { return layer < 2 ? KB_LANG[i18n_lang()].r[layer][r] : KB_SYM[layer - 2][r]; }
static const char *kb_accents(void) { return KB_LANG[i18n_lang()].acc[kb_layer == 1]; }
static int u8split(const char *s, char out[][5], int max)
{
    int n = 0;
    while (*s && n < max) {
        int l = 1;
        unsigned char c = (unsigned char)*s;
        if (c >= 0xF0) l = 4; else if (c >= 0xE0) l = 3; else if (c >= 0xC0) l = 2;
        memcpy(out[n], s, l); out[n][l] = 0;
        s += l; n++;
    }
    return n;
}
/* row 2: 9 or 10 keys, centred; row 3: ⌃ (or #+= / 123), 5 to 7 keys, ⌫: the two edge keys take the rest */
static void kb_refresh(void)
{
    char c[10][5];
    int sw = 72;
    for (int r = 0; r < 3; r++) {
        int n = u8split(kb_row(kb_layer, r), c, 10);
        int slots = r < 2 ? 10 : 7, x0 = (SW - n * 36) / 2;
        for (int i = 0; i < slots; i++) {
            int k = r == 0 ? i : r == 1 ? 10 + i : i < 6 ? 21 + i : 31;
            if (i < n) { set_txt(kb_l[k], c[i]); lv_obj_set_x(kb_k[k], x0 + i * 36 + 2); lv_obj_clear_flag(kb_k[k], LV_OBJ_FLAG_HIDDEN); }
            else lv_obj_add_flag(kb_k[k], LV_OBJ_FLAG_HIDDEN);
        }
        if (r == 2) sw = x0;
    }
    lv_obj_set_width(kb_k[20], sw - 4); lv_obj_set_width(kb_l[20], sw - 4);
    lv_obj_set_x(kb_k[27], SW - sw + 2); lv_obj_set_width(kb_k[27], sw - 4); lv_obj_set_width(kb_l[27], sw - 4);
    int na = u8split(kb_accents(), c, 10);
    for (int i = 0; i < na; i++) set_txt(kb_l[34 + i], c[i]);
    set_txt(kb_l[20], kb_layer < 2 ? "⌃" : kb_layer == 2 ? "#+=" : "123");
    lv_obj_set_style_text_font(kb_l[20], kb_layer < 2 ? f24 : f16, 0);
    set_txt(kb_l[28], kb_layer < 2 ? "123" : "abc");
    theme_fill(kb_k[20], kb_shift ? F_ACC : F_SF, 0);
    theme_text(kb_l[20], kb_shift ? T_ON : T_TX);
}
static void kb_changed(void) { if (kb_cb) kb_cb(); }
static void kb_append(const char *s)
{
    if (!kb_tgt) return;
    size_t l = strlen(kb_tgt), a = strlen(s);
    if (l + a + 1 > (size_t)kb_cap) return;
    memcpy(kb_tgt + l, s, a + 1);
    if (kb_layer == 1 && kb_shift == 1) { kb_layer = 0; kb_shift = 0; kb_refresh(); }
    kb_changed();
}
static void kb_back(void)
{
    if (!kb_tgt) return;
    size_t l = strlen(kb_tgt);
    if (!l) return;
    do l--; while (l && ((unsigned char)kb_tgt[l] & 0xC0) == 0x80);
    kb_tgt[l] = 0;
    kb_changed();
}
/* indexes: 0-9 row 1, 10-19 row 2, 20 left (⌃/#+=/123), 21-26 and 31 row 3, 27 ⌫, 28 mode (123/abc), 29 space, 30 ✓, 34-43 accents */
static void kb_press(int k)
{
    char c[10][5];
    if (k < 10) { u8split(kb_row(kb_layer, 0), c, 10); kb_append(c[k]); }
    else if (k < 20) { u8split(kb_row(kb_layer, 1), c, 10); kb_append(c[k - 10]); }
    else if (k == 20) {
        if (kb_layer < 2) { kb_shift = (kb_shift + 1) % 3; kb_layer = kb_shift ? 1 : 0; }
        else kb_layer = kb_layer == 2 ? 3 : 2;
        kb_refresh();
    }
    else if (k <= 26) { u8split(kb_row(kb_layer, 2), c, 10); kb_append(c[k - 21]); }
    else if (k == 31) { u8split(kb_row(kb_layer, 2), c, 10); kb_append(c[6]); }
    else if (k == 27) kb_back();
    else if (k == 28) { if (kb_layer < 2) kb_layer = 2; else { kb_layer = 0; kb_shift = 0; } kb_refresh(); }
    else if (k == 29) kb_append(" ");
    else if (k == 30) { if (kb_enter) kb_enter(); }
    else if (k >= 34 && k < KB_NK) { u8split(kb_accents(), c, 10); kb_append(c[k - 34]); }
}
static void kb_bs_repeat_cb(lv_event_t *e) { (void)e; kb_back(); }
/* preview bubble above the pressed key (top layer: goes beyond the keyboard) */
static void kb_bub_cb(lv_event_t *e)
{
    int k = (int)(intptr_t)lv_event_get_user_data(e);
    lv_event_code_t code = lv_event_get_code(e);
    if (code == LV_EVENT_PRESSED) {
        lv_area_t a;
        lv_obj_get_coords(kb_k[k], &a);
        set_txt(kb_bub_l, lv_label_get_text(kb_l[k]));
        int x = (a.x1 + a.x2) / 2 - 24;
        if (x < 0) x = 0;
        if (x > SW - 48) x = SW - 48;
        lv_obj_set_pos(kb_bub, x, a.y1 - 60);
        lv_obj_clear_flag(kb_bub, LV_OBJ_FLAG_HIDDEN);
        lv_obj_move_foreground(kb_bub);
    } else lv_obj_add_flag(kb_bub, LV_OBJ_FLAG_HIDDEN);
}
static lv_obj_t *kb_key(lv_obj_t *p, int idx, int x, int y, int w, int fill, const lv_font_t *f, int bubble)
{
    lv_obj_t *k = tap(p, x + 2, y + 3, w - 4, 42, fill, 6, A_KEY0 + idx);
    lv_obj_set_ext_click_area(k, 2);
    kb_k[idx] = k;
    kb_l[idx] = ico(k, "", f, T_TX, 0, 0, w - 4, 42);
    if (bubble) {
        lv_obj_add_event_cb(k, kb_bub_cb, LV_EVENT_PRESSED, (void *)(intptr_t)idx);
        lv_obj_add_event_cb(k, kb_bub_cb, LV_EVENT_RELEASED, (void *)(intptr_t)idx);
        lv_obj_add_event_cb(k, kb_bub_cb, LV_EVENT_PRESS_LOST, (void *)(intptr_t)idx);
    }
    return k;
}
static void build_kb(lv_obj_t *parent)
{
    kb_box = obj(parent, 0, SH - KB_H, SW, KB_H);
    for (int i = 0; i < 10; i++) { kb_key(kb_box, i, i * 36, 0, 36, F_SFHI, f20, 1); kb_key(kb_box, 10 + i, i * 36, 48, 36, F_SFHI, f20, 1); }
    kb_key(kb_box, 20, 0, 96, 72, F_SF, f24, 0);
    for (int i = 0; i < 6; i++) kb_key(kb_box, 21 + i, 72 + i * 36, 96, 36, F_SFHI, f20, 1);
    kb_key(kb_box, 31, 288, 96, 36, F_SFHI, f20, 1);
    kb_key(kb_box, 27, 288, 96, 72, F_SF, f20, 0);
    lv_obj_add_event_cb(kb_k[27], kb_bs_repeat_cb, LV_EVENT_LONG_PRESSED_REPEAT, NULL);
    kb_key(kb_box, 28, 0, 144, 72, F_SF, f16, 0);
    kb_key(kb_box, 29, 72, 144, 204, F_SF, f13, 0);
    kb_key(kb_box, 30, 276, 144, 84, F_ACC, f24, 0);
    set_txt(kb_l[27], "⌫"); set_txt(kb_l[29], tr("espace")); set_txt(kb_l[30], "✓");
    theme_text(kb_l[30], T_ON);
    theme_text(kb_l[29], T_TX2);
    theme_text(kb_l[28], T_TX2);
    kb_acc = obj(kb_box, 0, -48, SW, 48);                         /* accent row (typing names only) */
    for (int i = 0; i < 10; i++) kb_key(kb_acc, 34 + i, i * 36, 0, 36, F_SFHI, f20, 1);
    lv_obj_add_flag(kb_acc, LV_OBJ_FLAG_HIDDEN);
    kb_bub = fbox(lv_layer_top(), 0, 0, 48, 56, F_SFHI, 8);
    kb_bub_l = ico(kb_bub, "", f24, T_TX, 0, 0, 48, 56);
    lv_obj_add_flag(kb_bub, LV_OBJ_FLAG_HIDDEN);
    kb_layer = kb_shift = 0;
    kb_refresh();
}
/* attaches the keyboard to a screen (y = top of the keyboard, acc = accent row) */
static void kb_attach(lv_obj_t *scr, int y, int acc, char *tgt, int cap, void (*cb)(void), void (*enter)(void), int shift_once)
{
    lv_obj_set_parent(kb_box, scr);
    lv_obj_set_y(kb_box, y);
    if (acc) lv_obj_clear_flag(kb_acc, LV_OBJ_FLAG_HIDDEN); else lv_obj_add_flag(kb_acc, LV_OBJ_FLAG_HIDDEN);
    kb_tgt = tgt; kb_cap = cap; kb_cb = cb; kb_enter = enter;
    kb_layer = shift_once ? 1 : 0;
    kb_shift = shift_once ? 1 : 0;
    kb_refresh();
    lv_obj_clear_flag(kb_box, LV_OBJ_FLAG_HIDDEN);
    lv_obj_move_foreground(kb_box);
}
/* text field: end of the text + cursor, "…" if too long */
static void field_show(lv_obj_t *l, const char *buf, const char *hint, int caret)
{
    char b[80];
    if (!*buf && hint) { set_txt(l, hint); theme_text(l, T_TX2); return; }
    size_t n = strlen(buf);
    size_t start = 0;
    int cps = 0;
    for (size_t i = 0; i < n; i++) if (((unsigned char)buf[i] & 0xC0) != 0x80) cps++;
    if (cps > 26) {
        int skip = cps - 25;
        while (skip > 0 && start < n) { start++; while (start < n && ((unsigned char)buf[start] & 0xC0) == 0x80) start++; skip--; }
        snprintf(b, sizeof b, "…%s%s", buf + start, caret ? "|" : "");
    } else snprintf(b, sizeof b, "%s%s", buf, caret ? "|" : "");
    set_txt(l, b);
    theme_text(l, T_TX);
}

/* ====================================================================== playlists: name input screen */
static lv_obj_t *nm_title, *nm_field, *nm_err, *nm_ret;
static char nm_buf[112];
static int nm_mode;
static char nm_path[320];                         /* playlist to rename */
static const char *const SRC_HINT[] = {"192.168.1.10:4533", N_("Identifiant"), N_("Mot de passe"), "client_id"};      /* NM_NVURL... */
static void nm_changed(void) { field_show(nm_field, nm_buf, nm_mode >= NM_NVURL ? tr(SRC_HINT[nm_mode - NM_NVURL]) : nm_mode == NM_DLDIR ? tr("Dossier sur la carte") : nm_mode == NM_THEME ? tr("Nom du thème") : tr("Nom de la playlist"), 1); set_txt(nm_err, ""); }
static void pl_after_edit(void);
static void nm_commit(void)
{
    if (nm_mode >= NM_NVURL) {                           /* Navidrome account, Jamendo key */
        const char *err = src_commit(nm_mode, nm_buf);
        if (err) set_txt(nm_err, err);
        else go(nm_ret);
        return;
    }
    char t[64];
    snprintf(t, sizeof t, "%s", nm_buf);
    size_t l = strlen(t);
    while (l && t[l - 1] == ' ') t[--l] = 0;
    char *s = t;
    while (*s == ' ') s++;
    if (!*s) { set_txt(nm_err, tr("Saisis un nom.")); return; }
    if (nm_mode == NM_THEME) {
        if (strlen(s) >= TH_NAME) { set_txt(nm_err, tr("Nom trop long.")); return; }
        ted_set_name(s);
        go(nm_ret);
        return;
    }
    char path[340];
    if (nm_mode == NM_DLDIR) {                       /* download folder: goes back to the settings */
        app_set_dldir(s);
        char d[64], b[120];
        app_get_dldir(d, sizeof d);
        snprintf(b, sizeof b, tr("Dossier : carte SD › %s"), d);
        ui_toast(b);
        go(nm_ret);
        return;
    }
    if (nm_mode == NM_NEW) {
        if (pl_create(app_playlist_dir(), s, path, sizeof path)) { set_txt(nm_err, tr("Création impossible (carte absente ou en lecture seule ?)")); return; }
        if (cx.lib && cx.n > 0) pl_add_to(path, s, cx.lib, cx.idx, cx.n, 1);
        else {
            char b[140];
            snprintf(b, sizeof b, tr("Playlist « %s » créée"), s);
            ui_toast(b);
        }
    } else {
        int r = pl_rename(nm_path, s, path, sizeof path);
        if (r == -2) { set_txt(nm_err, tr("Ce nom existe déjà.")); return; }
        if (r) { set_txt(nm_err, tr("Renommage impossible.")); return; }
    }
    cx_clear();
    go(nm_ret);
    if (nm_mode == NM_RENAME && nm_ret == scr_lib && stk[depth].kind == M_PLAYLIST) pop();    /* the path changed: back to the list */
    pl_after_edit();
}
static void name_open(int mode, const char *init)
{
    nm_mode = mode;
    nm_ret = lv_screen_active();
    if (nm_ret == scr_name) nm_ret = scr_lib;
    snprintf(nm_buf, sizeof nm_buf, "%s", init);
    static const char *const src_title[] = {N_("Adresse du serveur"), N_("Identifiant Navidrome"), N_("Mot de passe Navidrome"), N_("Clé API Jamendo")};
    set_txt(nm_title, mode >= NM_NVURL ? tr(src_title[mode - NM_NVURL]) : mode == NM_NEW ? tr("Nouvelle playlist") : mode == NM_DLDIR ? tr("Dossier des téléchargements Jamendo") : mode == NM_THEME ? tr("Nom du thème") : tr("Renommer la playlist"));
    set_txt(nm_err, "");
    go(scr_name);
    kb_attach(scr_name, SH - KB_H, mode < NM_NVURL, nm_buf, mode < NM_NVURL ? 64 : (int)sizeof nm_buf, nm_changed, nm_commit, mode == NM_NEW);
    nm_changed();
}
static void build_name(void)
{
    scr_name = new_screen();
    lv_obj_t *b = tap(scr_name, 8, 34, 100, 44, -1, 22, A_NM_CANCEL);
    ico(b, tr("Annuler"), f16, T_TX2, 0, 0, 100, 44);
    b = tap(scr_name, SW - 12 - 104, 36, 104, 40, F_ACC, 20, A_NM_OK);        /* pill like "Done" / "Play all" */
    ico(b, "OK", f16, T_ON, 0, 0, 104, 40);
    nm_title = lbl(scr_name, f20, T_TX, 16, 96, SW - 32, LEFT);
    fbox(scr_name, 12, 134, 336, 48, F_SF, 24);
    nm_field = lbl(scr_name, f16, T_TX, 28, 134 + (48 - lv_font_get_line_height(f16)) / 2, 304, LEFT);
    nm_err = lbl(scr_name, f13, T_ERR, 16, 190, SW - 32, LEFT);
}

/* ====================================================================== "Edit the queue" / "Edit the playlist" (design B4) */
static lv_obj_t *scr_edit, *ed_hdr, *ed_ret, *ed_ct, *ed_cs, *ed_menu_c;
static vlist_t ve;
static cell_t ed_c[6];
static int ed_src, ed_sel;                         /* 0 = "Up next" queue, 1 = playlist */
static char ed_pl[320];
static int ed_count(void) { return ed_src == 0 ? q_count() : pl_n; }
static const track_t *ed_track(int i, lib_t **l, int *ti)
{
    if (ed_src == 0) {
        int qi = q_first() + i;
        if (!q_lib || qi >= q_n || i < 0) return NULL;
        *l = q_lib; *ti = q_idx[qi];
    } else {
        if (!pl_lib || i < 0 || i >= pl_n) return NULL;
        *l = pl_lib; *ti = pl_idx[i];
    }
    return &(*l)->tr[*ti];
}
static int ed_thumb(vlist_t *v, int i, const char **p, const char **al, const char **ar)
{
    (void)v;
    lib_t *l; int ti;
    const track_t *t = ed_track(i, &l, &ti);
    return t ? tr_thumb(l, t, p, al, ar) : 0;
}
static void ed_fill(vlist_t *v, int slot, int i)
{
    lib_t *l; int ti;
    const track_t *t = ed_track(i, &l, &ti);
    char a[200] = "", b[200] = "", c[24] = "";
    if (t) {
        snprintf(a, sizeof a, "%s", LS(l, t->title));
        snprintf(b, sizeof b, "%s", nm(LS(l, t->artist)));
        if (t->dur_ms) fmt_dur(c, sizeof c, t->dur_ms);
    }
    row_set(v->row[slot], a, b, c, 0);
    lv_obj_t *r = v->row[slot];
    if (i == ed_sel) { theme_fill(r, F_SFHI, 0); theme_text(lv_obj_get_child(r, 0), T_TX); }
    else { theme_unfill(r, 0); theme_text(lv_obj_get_child(r, 0), T_TX2); }
}
static void ed_refresh(int keep_scroll)
{
    if (ed_src == 0) queue_sync(0);
    int n = ed_count();
    if (ed_sel >= n) ed_sel = n - 1;
    if (ed_sel < 0 && n > 0) ed_sel = 0;
    int sc = keep_scroll ? lv_obj_get_scroll_y(ve.obj) : 0, vh = 204;       /* height of the list (no layout until the screen is shown) */
    if (ed_sel >= 0) {
        if (ed_sel * ve.rh < sc) sc = ed_sel * ve.rh;
        if ((ed_sel + 1) * ve.rh > sc + vh) sc = (ed_sel + 1) * ve.rh - vh;
    }
    vl_reset(&ve, n, sc);
    lib_t *l; int ti;
    const track_t *t = ed_sel >= 0 ? ed_track(ed_sel, &l, &ti) : NULL;
    char b[200] = "";
    if (t) {
        char d[24] = "";
        if (t->dur_ms) fmt_dur(d, sizeof d, t->dur_ms);
        snprintf(b, sizeof b, "%s%s%s", nm(LS(l, t->artist)), d[0] ? " · " : "", d);
    }
    set_txt(ed_ct, t ? LS(l, t->title) : tr("Rien à modifier"));
    set_txt(ed_cs, b);
    int ok = t != NULL;
    gc_t it[6] = {
        {IC_UP, tr("Monter"), S_UP, 0, !ok || ed_sel <= 0},
        {IC_DN, tr("Descendre"), S_DN, 0, !ok || ed_sel >= n - 1},
        {IC_RM, tr("Retirer"), S_RM, 1, !ok},
        {IC_NEXT, tr("Lire ensuite"), S_NEXT, 0, !ok || (ed_src == 0 && ed_sel == 0)},
        {IC_ADD, tr("Playlist…"), S_TOPL, 0, !ok || !pl_eligible(l, &ti, 1)},
        {IC_END, tr("En dernier"), S_END, 0, !ok || (ed_src == 0 && ed_sel >= n - 1)},
    };
    cells_set(ed_c, it, 6);
    if (ed_src == 0) lv_obj_clear_flag(ed_menu_c, LV_OBJ_FLAG_HIDDEN); else lv_obj_add_flag(ed_menu_c, LV_OBJ_FLAG_HIDDEN);
}
static void ed_open(int src, int sel)
{
    ed_src = src; ed_sel = sel;
    ed_ret = lv_screen_active();
    if (ed_ret == scr_edit) ed_ret = scr_home;
    set_txt(ed_hdr, src == 0 ? tr("Modifier la file") : tr("Modifier la playlist"));
    go(scr_edit);
    ed_refresh(0);
}
static void ed_click(vlist_t *v, int i) { (void)v; ed_sel = i; ed_refresh(1); }
static void pl_reload_idx(void) { pl_open(ed_pl); fav_stale = 1; }
static void edit_cell_cb(lv_event_t *e)
{
    int id = ed_c[(int)(intptr_t)lv_event_get_user_data(e)].id;
    int n = ed_count();
    lib_t *l; int ti;
    if (ed_sel < 0 || ed_sel >= n || !ed_track(ed_sel, &l, &ti)) return;
    if (ed_src == 0) {
        int qpos = q_first() + ed_sel;
        switch (id) {
        case S_UP: audio_queue_move(qpos, qpos - 1); ed_sel--; break;
        case S_DN: audio_queue_move(qpos, qpos + 1); ed_sel++; break;
        case S_RM: audio_queue_remove(qpos); if (ed_sel >= n - 1) ed_sel = n - 2; break;
        case S_NEXT: audio_queue_move(qpos, q_first()); ed_sel = 0; break;
        case S_END: audio_queue_move(qpos, q_n - 1); ed_sel = n - 1; break;
        case S_TOPL: plw_open(l, &ti, 1, LS(l, l->tr[ti].title)); return;
        }
    } else {
        switch (id) {
        case S_UP: if (pl_move(lib, ed_pl, ed_sel, ed_sel - 1) == 0) ed_sel--; else ui_toast(tr("Écriture impossible")); break;
        case S_DN: if (pl_move(lib, ed_pl, ed_sel, ed_sel + 1) == 0) ed_sel++; else ui_toast(tr("Écriture impossible")); break;
        case S_RM: pl_remove_from(ed_pl, ed_sel); break;
        case S_NEXT: case S_END: { audio_queue_add(l, &ti, 1, id == S_NEXT); ui_toast(id == S_NEXT ? tr("À lire ensuite") : tr("Ajouté à la file")); return; }
        case S_TOPL: plw_open(l, &ti, 1, LS(l, l->tr[ti].title)); return;
        }
        pl_reload_idx();
    }
    ed_refresh(1);
}
static void ed_done(void)
{
    if (ed_src == 1) { pl_after_edit(); }
    go(ed_ret);
}
static void ed_menu(void)                          /* header: save / clear (queue only) */
{
    queue_sync(0);
    if (ed_src != 0 || !q_lib || !q_n) return;
    cx_set(q_lib, dup_range(q_idx, q_n), q_n, tr("File de lecture"));
    gc_t it[2] = {{IC_ADD, tr("En playlist…"), S_SAVEQ, 0, 0}, {IC_RM, tr("Vider la file"), S_CLEARQ, 1, q_count() == 0}};
    sheet_open(tr("File de lecture"), tr("Enregistrer ou vider ce qui suit"), it, 2);
}
static void build_edit(void)
{
    scr_edit = new_screen();
    lv_obj_add_event_cb(scr_edit, gesture_cb, LV_EVENT_GESTURE, NULL);
    ed_hdr = lbl(scr_edit, f20, T_TX2, 16, 44, 168, LEFT);
    lv_obj_t *d = tap(scr_edit, SW - 12 - 104, 36, 104, 40, F_SFHI, 20, A_ED_DONE);
    ico(d, tr("Terminé"), f16, T_TX, 0, 0, 104, 40);
    ed_menu_c = lv_obj_get_parent(ring_btn(scr_edit, SW - 12 - 104 - 8 - 48, 32, "···", f20, act_cb, (void *)(intptr_t)A_ED_MENU));
    ve.thumb = ed_thumb;
    vl_build(&ve, scr_edit, 84, 204, ed_fill, ed_click);
    lv_obj_t *card = fbox(scr_edit, 0, SH - 192, SW, 192 + 20, F_SF, 14);
    fbox(card, SW / 2 - 18, 6, 36, 4, F_SEP, 2);
    ed_ct = lbl(card, f16, T_TX, 16, 16, SW - 80, LEFT);
    ed_cs = lbl(card, f13, T_TX2, 16, 38, SW - 80, LEFT);
    lv_obj_t *x = tap(card, SW - 52, 10, 44, 44, -1, 22, A_ED_DONE);
    icon_at(x, 'X', 22, 22, T_TX2);
    cells_build(card, 64, ed_c, edit_cell_cb);
}

/* ====================================================================== line actions (▶ + ···, long press) */
static void pl_cur_path(char *out, size_t n)
{
    out[0] = 0;
    const model_t *m = &stk[depth];
    if (m->kind == M_PLAYLIST && m->arg >= 0 && m->arg < npl) snprintf(out, n, "%s", pls[m->arg].path);
}
/* after a playlist change: open list or content refreshed, counters read again */
static void pl_after_edit(void)
{
    model_t *m = &stk[depth];
    fav_stale = 1;
    if (lv_screen_active() != scr_lib) return;
    if (m->kind == M_PLAYLIST) {
        m->scroll = lv_obj_get_scroll_y(vl.obj);
        pl_open(m->arg < npl ? pls[m->arg].path : NULL);
        model_show();
    } else if (m->kind == M_PLAYLISTS) {
        m->scroll = lv_obj_get_scroll_y(vl.obj);
        model_show();
    }
}
/* playlist changed by the window: the list open behind is read again */
static void pl_view_changed(const char *path)
{
    model_t *m = &stk[depth];
    if (lv_screen_active() == scr_edit) {                 /* "Edit the playlist" open on it */
        if (ed_src == 1 && !strcmp(ed_pl, path)) { pl_open(ed_pl); ed_refresh(1); }
        return;
    }
    if (m->kind == M_PLAYLIST && m->arg < npl && !strcmp(pls[m->arg].path, path)) {
        m->scroll = lv_obj_get_scroll_y(vl.obj);
        pl_open(path);
        model_show();
    } else if (m->kind == M_PLAYLISTS) {
        m->scroll = lv_obj_get_scroll_y(vl.obj);
        model_show();
    }
}
static int lib_rz(vlist_t *v, int i)
{
    (void)v;
    const model_t *m = &stk[depth];
    if (jm_view(m->kind)) return jm_rz(i);
    switch (m->kind) {
    case M_ROOT: return RZ_NONE;
    case M_ARTISTS: case M_ALBUMS: case M_ALBUMS_OF: case M_GENRES: case M_ALBUMS_GENRE: case M_PLAYLISTS: return RZ_PLAYPLUS;
    case M_FOLDER: return i >= lib->dv[m->arg].nd ? RZ_PLUS : RZ_NONE;
    default: return RZ_PLUS;
    }
}
/* cover of a library line: albums and artists (52 px), tracks outside an album page (40 px) */
static int lib_rows_big(int kind) { return kind == M_ARTISTS || kind == M_ALBUMS || kind == M_ALBUMS_OF || kind == M_ALBUMS_GENRE; }
static int lib_thumb(vlist_t *v, int i, const char **p, const char **al, const char **ar)
{
    (void)v;
    const model_t *m = &stk[depth];
    if (jm_view(m->kind)) return jm_thumb_of(i, p, al, ar);
    if (!lib) return 0;
    int ti = -1;
    switch (m->kind) {
    case M_ARTISTS: if (lib->arts[i].na > 0) ti = lib->alb_tracks[lib->albs[lib->arts[i].a0].t0]; break;
    case M_ALBUMS: ti = lib->alb_tracks[lib->albs[lib->alb_sorted[i]].t0]; break;
    case M_ALBUMS_OF: ti = lib->alb_tracks[lib->albs[lib->arts[m->arg].a0 + i].t0]; break;
    case M_ALBUMS_GENRE: ti = lib->gen_tracks[lib->galbs[lib->gens[m->arg].ga0 + i].t0]; break;
    case M_ROOT: {
        static const char *const key[ICON_N] = {"icon:0", "icon:1", "icon:2", "icon:3", "icon:4", "icon:5", "icon:6", "icon:7", "icon:8", "icon:9", "icon:10", "icon:11"};
        static const int of[R_N] = {[R_JAM] = 0, [R_AU] = 1, [R_NET] = 2, [R_ART] = 3, [R_ALB] = 4, [R_GEN] = 5, [R_TIT] = 6, [R_PL] = 7,
                                    [R_NEW] = 8, [R_HIST] = 9, [R_DIR] = 10, [R_NAVI] = 11};
        if (i < 0 || i >= root_nvis) return 0;
        *p = key[of[root_vis[i]]]; *al = ""; *ar = "";
        return 40;
    }
    case M_GENRES: case M_PLAYLISTS: case M_TRACKS_ALBUM: case M_TRACKS_GALB: return 0;
    default: {
        const track_t *t = track_of(m, i);
        if (!t) return 0;
        tr_thumb(mlib(m), t, p, al, ar);
        return 40;
    }
    }
    if (ti < 0) return 0;
    tr_thumb(lib, &lib->tr[ti], p, al, ar);
    return 52;
}
/* tracks of line i of the current model: malloc'ed array; name = label, sub = subtitle of the sheet */
static int *lib_collect(int i, int *n, char *name, size_t nn, char *sub, size_t ns)
{
    const model_t *m = &stk[depth];
    int *a = NULL;
    *n = 0; name[0] = sub[0] = 0;
    if (!lib) return NULL;
    lib_t *use = mlib(m);                                 /* playlist: its own library */
    lib_ref(use);
    if (col_lib) lib_unref(col_lib);
    col_lib = use;
    switch (m->kind) {
    case M_ARTISTS: a = collect_artist(i, n); snprintf(name, nn, "%s", nm(LS(lib, lib->arts[i].name))); snprintf(sub, ns, tr("Artiste")); break;
    case M_ALBUMS: case M_ALBUMS_OF: {
        int ai = m->kind == M_ALBUMS ? lib->alb_sorted[i] : lib->arts[m->arg].a0 + i;
        a = collect_album(ai, n);
        snprintf(name, nn, "%s", *LS(lib, lib->albs[ai].name) ? LS(lib, lib->albs[ai].name) : tr("(sans album)"));
        snprintf(sub, ns, tr("Album · %s"), nm(LS(lib, lib->albs[ai].artist)));
        break;
    }
    case M_GENRES: a = collect_genre(i, n); snprintf(name, nn, "%s", *LS(lib, lib->gens[i].name) ? LS(lib, lib->gens[i].name) : tr("(sans genre)")); snprintf(sub, ns, tr("Genre")); break;
    case M_ALBUMS_GENRE: {
        int gi = lib->gens[m->arg].ga0 + i;
        *n = lib->galbs[gi].nt;
        a = dup_range(lib->gen_tracks + lib->galbs[gi].t0, *n);
        snprintf(name, nn, "%s", *LS(lib, lib->galbs[gi].name) ? LS(lib, lib->galbs[gi].name) : tr("(sans album)"));
        snprintf(sub, ns, tr("Album · %s"), nm(LS(lib, lib->galbs[gi].artist)));
        break;
    }
    case M_PLAYLISTS: {
        lib_t *pl = pl_load_lib(lib, pls[i].path, dl_card_path, &a, n);
        if (pl) { lib_unref(col_lib); col_lib = pl; }
        snprintf(name, nn, "%s", pls[i].name); snprintf(sub, ns, tr("Playlist"));
        break;
    }
    case M_ROOT: return NULL;
    default: {
        const track_t *t = track_of(m, i);
        if (!t) return NULL;
        a = collect_track((int)(t - col_lib->tr), n);
        snprintf(name, nn, "%s", LS(col_lib, t->title));
        char d[24] = "";
        if (t->dur_ms) fmt_dur(d, sizeof d, t->dur_ms);
        snprintf(sub, ns, "%s%s%s", nm(LS(col_lib, t->artist)), d[0] ? " · " : "", d);
        break;
    }
    }
    return a;
}
/* sheet of a library line (long press) */
static void lib_sheet(int i)
{
    int n; char name[96], sub[96];
    int *a = lib_collect(i, &n, name, sizeof name, sub, sizeof sub);
    if (!a) return;
    cx_set(col_lib, a, n, name);
    const model_t *m = &stk[depth];
    if (m->kind == M_PLAYLISTS) {
        snprintf(cx.plpath, sizeof cx.plpath, "%s", pls[i].path);
        snprintf(sub, sizeof sub, "%s", trc(n, "%d titre", "%d titres"));
        gc_t it[5] = {{IC_PLAY, tr("Lire"), S_PLAY, 0, 0}, {IC_NEXT, tr("Lire ensuite"), S_NEXT, 0, 0}, {IC_END, tr("En dernier"), S_END, 0, 0},
                      {"Aa", tr("Renommer"), S_REN, 0, 0}, {IC_RM, tr("Supprimer"), S_DEL, 1, 0}};
        sheet_open(name, sub, it, 5);
        return;
    }
    gc_t it[5] = {{IC_PLAY, tr("Lire"), S_PLAY, 0, 0}, {IC_NEXT, tr("Lire ensuite"), S_NEXT, 0, 0}, {IC_END, tr("En dernier"), S_END, 0, 0}, {IC_ADD, tr("Playlist…"), S_TOPL, 0, 0},
                  {IC_RM, tr("Retirer"), S_PLRM, 1, 0}};
    int nit = 4;
    if (m->kind == M_PLAYLIST && m->arg < npl) {         /* in an open playlist: remove it from there */
        snprintf(cx.plpath, sizeof cx.plpath, "%s", pls[m->arg].path);
        plrm_k = i;
        nit = 5;
    }
    if (n > 1) snprintf(sub + strlen(sub), sizeof sub - strlen(sub), tr(" · %d titres"), n);
    sheet_open(name, sub, it, nit);
}
static void lib_act(vlist_t *v, int i, int which)
{
    (void)v;
    if (jm_view(stk[depth].kind)) { jm_act(i, which); return; }
    if (which == RA_HOLD || which == RA_DOTS) { lib_sheet(i); return; }
    int n; char name[96], sub[8];
    int *a = lib_collect(i, &n, name, sizeof name, sub, sizeof sub);
    if (!a) return;
    if (which == RA_PLAY) { audio_play_queue(col_lib, a, n, 0); toast_n(TN_PLAY, n); }
    else { audio_queue_add(col_lib, a, n, 0); toast_n(TN_END, n); }
    free(a);
}
/* "Play all": all the tracks of the page */
static int *page_tracks(int *n)
{
    const model_t *m = &stk[depth];
    int off;
    *n = 0;
    if (!lib) return NULL;
    if (m->kind == M_ALBUMS_OF) return collect_artist(m->arg, n);
    if (m->kind == M_ALBUMS_GENRE) return collect_genre(m->arg, n);
    const int *l = track_list(m, n, &off);
    return l ? dup_range(l, *n) : NULL;
}
static int page_has_playall(const model_t *m)
{
    if (jm_view(m->kind)) return jm_playall(m);
    switch (m->kind) {
    case M_ALBUMS_OF: case M_ALBUMS_GENRE: case M_TRACKS_ALBUM: case M_TRACKS_GALB: case M_PLAYLIST: case M_RECENT_ADD: case M_RECENT_PLAY: return 1;
    case M_FOLDER: return lib && lib->dv[m->arg].nt > 0;
    }
    return 0;
}
static void play_all_page(void)
{
    if (jm_view(stk[depth].kind)) { jm_play_all(); return; }
    int n;
    int *a = page_tracks(&n);
    if (a && n > 0) { audio_play_queue(mlib(&stk[depth]), a, n, 0); toast_n(TN_PLAY, n); }
    free(a);
}
static void q_act(vlist_t *v, int i, int which)
{
    if (cur.radio) {
        int f[RADIO_FAV_MAX], n = radio_favs(f, RADIO_FAV_MAX);
        if (i < n) station_sheet(f[i]);
        return;
    }
    (void)v; (void)which;
    ed_open(0, i);
}
static void pl_menu(void)                          /* "···" of an open playlist */
{
    const model_t *m = &stk[depth];
    if (m->kind != M_PLAYLIST || !lib || m->arg >= npl) return;
    cx_set(mlib(m), dup_range(pl_idx, pl_n), pl_n, pls[m->arg].name);
    snprintf(cx.plpath, sizeof cx.plpath, "%s", pls[m->arg].path);
    char sub[48];
    snprintf(sub, sizeof sub, "%s", trc(pl_n, "%d titre", "%d titres"));
    gc_t it[5] = {{IC_NEXT, tr("Lire ensuite"), S_NEXT, 0, 0}, {IC_END, tr("En dernier"), S_END, 0, 0}, {IC_EDIT, tr("Modifier"), S_EDIT, 0, 0},
                  {"Aa", tr("Renommer"), S_REN, 0, 0}, {IC_RM, tr("Supprimer"), S_DEL, 1, 0}};
    sheet_open(pls[m->arg].name, sub, it, 5);
}
void ui_power_menu(void)
{
    gc_t it[3] = {{LV_SYMBOL_POWER, tr("Éteindre"), S_PWROFF, 1, 0}, {LV_SYMBOL_REFRESH, tr("Redémarrer"), S_REBOOT, 0, 0}, {"↩", tr("Annuler"), 0, 0, 0}};
    cx_clear();
    sheet_open(tr("Alimentation"), tr("La lecture sera arrêtée"), it, 3);
    sh_power = 1;
}
void ui_power_close(void) { if (sh_power) { sh_power = 0; sheet_close(); } }

/* ---- firmware update (r3.upt on the card) and return to the HiBy player */
#define FW_FILE "/mnt/sd_0/r3.upt"
#define FW_TITLE tr("Mise à jour du firmware")
static int fw_power_ok(void) { return !g_bat.valid || g_bat.cap >= 30 || g_bat.usb_online || g_bat.ac_online; }
static void fw_message(const char *sub)
{
    gc_t it[1] = {{"↩", tr("Fermer"), 0, 0, 0}};
    sheet_open(FW_TITLE, sub, it, 1);
}
static void fw_ask(void)
{
    struct stat st;
    cx_clear();
    if (!sd_mounted()) fw_message(tr("Pas de carte SD"));
    else if (stat(FW_FILE, &st)) fw_message(tr("Aucun fichier r3.upt sur la carte"));
    else if (!fw_power_ok()) fw_message(tr("Batterie sous 30 % : branchez l'appareil"));
    else {
        if (!fw_start(FW_FILE)) L("firmware : verification lancee");   /* already in progress: wait for the same result */
        gc_t it[1] = {{"↩", tr("Annuler"), 0, 0, 0}};
        sheet_open(FW_TITLE, tr("Vérification de r3.upt…"), it, 1);
        sh_fw = 1;
    }
}
static void fw_poll(void)
{
    int res;
    char ver[40];
    if (!fw_done(&res, ver, sizeof ver)) return;
    L("firmware : verification de %s = %d (%s)", FW_FILE, res, ver);
    if (!sh_fw || lv_obj_has_flag(sh_ov, LV_OBJ_FLAG_HIDDEN)) return;   /* sheet closed in the meantime */
    if (res == FW_OK) {
        gc_t it[2] = {{LV_SYMBOL_REFRESH, tr("Redémarrer"), S_FW_GO, 1, 0}, {"↩", tr("Annuler"), 0, 0, 0}};
        sheet_open(FW_TITLE, tr("Fichier vérifié. Ne pas éteindre ensuite."), it, 2);
    }
    else fw_message(res == FW_MODEL ? tr("Ce fichier n'est pas pour le R3") :
                    res == FW_SUM ? tr("Fichier abîmé : empreinte fausse") :
                    res == FW_NOFILE ? tr("Fichier introuvable") : tr("Fichier incomplet ou illisible"));
}
static void hiby_ask(void)
{
    gc_t it[2] = {{LV_SYMBOL_REFRESH, tr("Ouvrir HiBy"), S_HIBY_GO, 0, 0}, {"↩", tr("Annuler"), 0, 0, 0}};
    cx_clear();
    sheet_open(tr("Interface HiBy"), tr("Au redémarrage suivant, retour ici"), it, 2);
}
static void sheet_act(int id)
{
    switch (id) {
    case S_TH_BLANK: case S_TH_DUP: case S_TH_DROP: case S_TH_DELOK: thm_sheet_act(id); break;
    case S_L_PLAY: case S_L_ADD: case S_L_DEL: title_act(id); break;
    case S_T15: case S_T30: case S_T45: case S_T60: case S_TOFF: timer_act(id); break;
    case S_SORT0: case S_SORT1: case S_SORT2: case S_SORT3: case S_SORT4: case S_SORT5: jm_sort_pick(id - S_SORT0); break;
    case S_JM_DL: case S_JA_PLAY: case S_JA_NEXT: case S_JA_END: case S_JA_DL: case S_JA_PL: jm_sheet_act(id); break;
    case S_JM_DLSTOP: dl_cancel(); ui_toast(tr("Téléchargement arrêté")); break;
    case S_BC_0: case S_BC_1: case S_BC_2: case S_BC_3: case S_BC_4: case S_BC_5: codec_set(id - S_BC_0); break;
    case S_Q_MAX: case S_Q_HIGH: case S_Q_ECO: quality_set(id == S_Q_MAX ? 0 : id == S_Q_HIGH ? 1 : 2); break;
    case S_R_PLAY: station_play(r_sel); break;
    case S_R_UP: case S_R_DN: radio_fav_move(r_sel, id == S_R_UP ? -1 : 1); favs_changed(); station_sheet(r_sel); break;
    case S_R_PIN:
        if (radio_fav_add(r_sel)) ui_toast(tr("12 favoris au maximum"));
        else { ui_toast(tr("Ajoutée aux favoris")); favs_changed(); }
        break;
    case S_R_UNPIN: radio_fav_remove(r_sel); ui_toast(tr("Retirée des favoris")); favs_changed(); break;
    case S_PWROFF: app_power(PW_OFF); break;
    case S_REBOOT: app_power(PW_REBOOT); break;
    case S_HIBY_GO: app_power(PW_HIBY); break;
    case S_LINE_GO: audio_set_out(AOUT_LINE); break;
    case S_COAX_GO: audio_set_out(AOUT_COAX); break;
    case S_PHONES_GO: audio_set_out(AOUT_PHONES); break;
    case S_FW_GO:
        if (!sd_mounted()) fw_message(tr("Pas de carte SD"));
        else if (!fw_power_ok()) fw_message(tr("Batterie sous 30 % : branchez l'appareil"));
        else app_power(PW_UPDATE);
        break;
    case S_PLAY: if (cx.lib && cx.n) { audio_play_queue(cx.lib, cx.idx, cx.n, 0); toast_n(TN_PLAY, cx.n); } cx_clear(); break;
    case S_NEXT: if (cx.lib && cx.n) { audio_queue_add(cx.lib, cx.idx, cx.n, 1); toast_n(TN_NEXT, cx.n); } cx_clear(); break;
    case S_END: if (cx.lib && cx.n) { audio_queue_add(cx.lib, cx.idx, cx.n, 0); toast_n(TN_END, cx.n); } cx_clear(); break;
    case S_TOPL: case S_SAVEQ: plw_open(cx.lib, cx.idx, cx.n, cx.name); cx_clear(); break;
    case S_PLRM:
        if (!pl_remove_from(cx.plpath, plrm_k)) { ui_toast(tr("Retiré de la playlist")); pl_view_changed(cx.plpath); }
        cx_clear();
        break;
    case S_EDIT:
        snprintf(ed_pl, sizeof ed_pl, "%s", cx.plpath);
        cx_clear();
        pl_reload_idx();
        ed_open(1, pl_n ? 0 : -1);
        break;
    case S_CLEARQ: audio_queue_clear_next(); cx_clear(); if (lv_screen_active() == scr_edit) { ed_sel = -1; } break;
    case S_REN:
        snprintf(nm_path, sizeof nm_path, "%s", cx.plpath);
        name_open(NM_RENAME, cx.name);
        break;
    case S_DEL: {
        char t[140];
        snprintf(t, sizeof t, tr("Supprimer « %.80s » ?"), cx.name);
        gc_t it[2] = {{IC_RM, tr("Supprimer"), S_DELOK, 1, 0}, {"↩", tr("Annuler"), 0, 0, 0}};
        sheet_open(t, tr("La playlist sera effacée de la carte"), it, 2);
        break;
    }
    case S_DELOK:
        if (pl_delete(cx.plpath)) ui_toast(tr("Suppression impossible"));
        cx_clear();
        if (stk[depth].kind == M_PLAYLIST && lv_screen_active() == scr_lib) pop();
        pl_after_edit();
        break;
    case S_WF_CONN: case S_WF_FORGET: case S_WF_FORGETOK: wf_sheet_act(id); break;
    case S_BT_CONN: case S_BT_DISC: case S_BT_FORGET: case S_BT_FORGETOK: bt_sheet_act(id); break;
    default: cx_clear(); break;
    }
}


/* ====================================================================== search (design B5: chips All / Artists / Albums / Tracks / Radios / Jamendo)
 * Local results come at once; the online ones (radio directory, Jamendo) leave 300 ms after the last key and
 * are added at the bottom of the list in order of arrival: the lines already shown never move. */
enum { SR_ART, SR_ALB, SR_TRK, SR_RAD, SR_RB, SR_JART, SR_JALB, SR_JTRK, SR_WAIT, SR_MSG, SR_SORT, SR_MORE };
enum { SF_ALL, SF_ART, SF_ALB, SF_TRK, SF_RAD, SF_JAM, SF_AU, SF_NV, SF_N };      /* SF_AU, SF_NV: Audius, Navidrome (never in "All") */
#define SR_NET_MIN 2                               /* at least this many characters before the first online request */
#define SR_NET_MS 300
#define SR_RAD_MAX 32
static lv_obj_t *sr_field, *sr_clear, *sr_hint, *sr_nav, *sr_chip[SF_N], *sr_chip_l[SF_N], *sr_chip_end, *sr_load;
static vlist_t vs;
static char sq[64];
static search_t sres;
static struct { int type, i; } *srr;
static int nsr, sr_kb_on, sr_depth, sr_filter;
static lv_timer_t *sr_tmr, *sr_net_tmr;
static int sr_rad[SR_RAD_MAX], sr_nrad;            /* built-in stations whose name (or group) matches */
static rbst_t *sr_rb;                              /* copy of the directory results */
static int sr_nrb, sr_rb_state, sr_first;          /* sr_first: 1 radios arrived first, 2 Jamendo first */
static unsigned sr_rb_tok, sr_sig;
static char sr_net_q[64];                          /* text the online requests were sent for ("": none) */
static const int SR_TOP = 134;                     /* top of the result list */
static void jm_push(int kind, int jkind, uint32_t id, const char *tag, const char *title);
static void jm_track_sheet(const lib_t *l, int i);
static void jm_album_sheet(uint32_t id, const char *tag, const char *name, const char *sub);
static void jm_sort_sheet(int kind, const char *what);

static int sr_online(int f) { return f == SF_ALL || f == SF_RAD || f == SF_JAM || f == SF_AU || f == SF_NV; }
static int sr_page_chip(int f) { return f == SF_JAM || f == SF_AU || f == SF_NV; }          /* a single source, by pages */
static int sr_jm_on(void) { return sr_filter != SF_ALL || src_on[SRC_JAM]; }             /* "All" without Jamendo if it is hidden */
static const char *sr_src_name(void) { return sr_filter == SF_NV ? "Navidrome" : sr_filter == SF_AU ? "Audius" : "Jamendo"; }
static int sr_u8len(const char *s) { int n = 0; for (; *s; s++) if ((*s & 0xC0) != 0x80) n++; return n; }
static void sr_trim(char *out, size_t n)           /* the query without spaces at the ends */
{
    snprintf(out, n, "%s", sq + strspn(sq, " "));
    for (size_t k = strlen(out); k && out[k - 1] == ' ';) out[--k] = 0;
}
static int sr_jk(void) { return sr_filter == SF_AU ? JQ_AU_SEARCH : sr_filter == SF_NV ? JQ_NV_SEARCH : JQ_SEARCH; }      /* search page of the current chip */
static jpage_t *sr_jm(void) { return sr_net_q[0] && sr_jm_on() ? jm_peek(sr_jk(), 0, sr_net_q) : NULL; }
static int sr_jm_state(void) { jpage_t *p = sr_jm(); return p ? p->state : 0; }
static int sr_jm_rows(void) { jpage_t *p = sr_jm(); return p && p->state == JS_OK ? p->n + p->nit : 0; }
static int sr_rb_busy(void) { return sr_net_q[0] && sr_rb_state == RB_BUSY; }
static int sr_jm_busy(void) { return sr_net_q[0] && sr_jm_state() == JS_LOADING; }
static void search_reset(void)
{
    search_free(&sres);
    free(srr); srr = NULL; nsr = 0;
}
static void sr_net_stop(void)                      /* gives up the requests in progress and forgets the online results */
{
    if (sr_rb_busy() && rb_token() == sr_rb_tok) rb_cancel();
    if (sr_jm_busy()) jm_cancel();
    free(sr_rb); sr_rb = NULL; sr_nrb = 0;
    sr_rb_state = 0; sr_net_q[0] = 0; sr_first = 0; sr_sig = 0;
}
static void sr_rb_copy(void)
{
    free(sr_rb);
    sr_rb = malloc(sizeof *sr_rb * RB_FIND_MAX);
    sr_nrb = 0;
    for (int i = 0; sr_rb && sr_nrb < RB_FIND_MAX && rb_get(i, &sr_rb[sr_nrb]); i++) {
        int dup = 0;                               /* already in the Radio tab: no duplicate */
        for (int k = 0; k < radio_n() && !dup; k++) dup = !strcasecmp(radio_station(k)->name, sr_rb[sr_nrb].name);
        if (!dup) sr_nrb++;
    }
}
static const char *sr_msg(void)                    /* explanation when nothing came from online */
{
    if (!sr_net_q[0]) return NULL;
    int f = sr_filter, js = sr_jm_state();
    int rb_bad = sr_rb_state == RB_ERR || sr_rb_state == RB_OFFLINE;
    int jm_bad = js == JS_ERR || js == JS_OFFLINE;
    int bad, off;
    if (f == SF_RAD) { bad = rb_bad; off = sr_rb_state == RB_OFFLINE; }
    else if (f == SF_AU) { bad = jm_bad; off = js == JS_OFFLINE; }
    else if (f == SF_NV) {
        if (js == JS_NOKEY) return nv_configured() ? tr("Compte Navidrome refusé (Réglages)") : tr("Navidrome à configurer (Réglages)");
        bad = jm_bad; off = js == JS_OFFLINE;
    }
    else if (f == SF_JAM) {
        if (js == JS_NOKEY) return tr("Identifiant Jamendo absent");
        bad = jm_bad; off = js == JS_OFFLINE;
    } else {                                       /* All: only if all the sources failed */
        bad = rb_bad && (!sr_jm_on() || jm_bad || js == JS_NOKEY);
        off = bad && (sr_rb_state == RB_OFFLINE || js == JS_OFFLINE);
    }
    if (!bad) return NULL;
    return off ? tr("Hors ligne") : tr("Pas de réponse · toucher pour réessayer");
}
static void sr_chips(void)
{
    static const char *const nmz[SF_N] = {N_("Tout"), N_("Artistes"), N_("Albums"), N_("Titres"), N_("Radios"), "Jamendo", "Audius", "Navidrome"};
    jpage_t *jp = sr_jm();
    int jn = jp && jp->state == JS_OK ? jp->n + jp->nit : 0;
    int cnt[SF_N] = {0, sres.nart, sres.nalb, sres.ntrk_total, sr_nrad + sr_nrb, sr_filter == SF_AU || sr_filter == SF_NV ? 0 : jn,
                     sr_filter == SF_AU ? jn : 0, sr_filter == SF_NV ? jn : 0};
    char b[40];
    int x = 12;
    for (int k = 0; k < SF_N; k++) {
        int hidden = (k == SF_JAM && !src_on[SRC_JAM]) || (k == SF_AU && !src_on[SRC_AU]) || (k == SF_NV && (!src_on[SRC_NV] || !nv_configured()));
        vis(sr_chip[k], !hidden);
        if (hidden) continue;
        if (k && cnt[k]) snprintf(b, sizeof b, "%s %d", tr(nmz[k]), cnt[k]); else snprintf(b, sizeof b, "%s", tr(nmz[k]));
        set_txt(sr_chip_l[k], b);
        int w = 24 + (int)lv_text_get_width(b, strlen(b), f13, 0);
        if (w < 56) w = 56;
        lv_obj_set_pos(sr_chip[k], x, 0);
        lv_obj_set_size(sr_chip[k], w, 40);
        lv_obj_set_width(sr_chip_l[k], w);
        x += w + 6;
        int on = k == sr_filter;
        theme_fill(sr_chip[k], on ? F_ACC : F_SF, 0);
        theme_text(sr_chip_l[k], on ? T_ON : T_TX);
    }
    lv_obj_set_pos(sr_chip_end, x + 6, 0);         /* margin to the right of the last one */
}
/* shown list: local, built-in radios, then online in order of arrival, finally the wait or a message.
 * reset: back to the top; otherwise the list only gets longer and the scroll stays in place. */
static void sr_rows(int reset)
{
    int all = sr_filter == SF_ALL;
    jpage_t *jp = sr_jm();
    int ok = jp && jp->state == JS_OK;
    int jn = ok ? jp->n : 0, nart = ok ? jp->nart : 0, nalb = ok ? jp->nit - jp->nart : 0;
    free(srr);
    srr = malloc(sizeof(*srr) * (size_t)(sres.nart + sres.nalb + sres.ntrk + sr_nrad + sr_nrb + nart + nalb + jn + 4));
    int sortrow = (sr_filter == SF_JAM || sr_filter == SF_AU) && sq[0];        /* first line: "Sort by" (never in "All") */
    nsr = 0;
#define ADD(t, k) do { srr[nsr].type = (t); srr[nsr].i = (k); nsr++; } while (0)
    if (srr) {
        if (all || sr_filter == SF_ART) for (int i = 0; i < sres.nart; i++) ADD(SR_ART, i);
        if (all || sr_filter == SF_ALB) for (int i = 0; i < sres.nalb; i++) ADD(SR_ALB, i);
        if (all || sr_filter == SF_TRK) for (int i = 0; i < sres.ntrk; i++) ADD(SR_TRK, i);
        if (all || sr_filter == SF_RAD) for (int i = 0; i < sr_nrad && i < (all ? 5 : sr_nrad); i++) ADD(SR_RAD, i);
        for (int k = 0; k < 2; k++) {
            int jm = sr_first == 2 ? k == 0 : k == 1;
            if (!jm && (all || sr_filter == SF_RAD)) for (int i = 0; i < sr_nrb && i < (all ? 4 : sr_nrb); i++) ADD(SR_RB, i);
            if (jm && (all || sr_page_chip(sr_filter))) {
                if (sortrow) ADD(SR_SORT, 0);
                for (int i = 0; i < nart && i < (all ? 3 : nart); i++) ADD(SR_JART, i);
                for (int i = 0; i < nalb && i < (all ? 3 : nalb); i++) ADD(SR_JALB, i);
                for (int i = 0; i < jn && i < (all ? 6 : jn); i++) ADD(SR_JTRK, i);
                if (!all && ok && jp->more) ADD(SR_MORE, 0);
            }
        }
    }
    int wait = srr && sr_net_q[0] && ((all && (sr_rb_busy() || sr_jm_busy())) || (sr_filter == SF_RAD && sr_rb_busy()) || (sr_page_chip(sr_filter) && sr_jm_busy()));
    const char *msg = sr_msg();
    if (srr && wait) ADD(SR_WAIT, 0);
    else if (srr && msg && (sr_filter == SF_RAD || sr_page_chip(sr_filter) || all)) ADD(SR_MSG, 0);
#undef ADD
    if (reset) vl_reset(&vs, nsr, 0);
    else {                                          /* same position: only the bottom changes */
        vs.n = nsr;
        lv_obj_set_pos(vs.spacer, 0, nsr > 0 ? nsr * vs.rh - 1 : 0);
        vl_update(&vs, 1);
    }
    if (wait) lv_obj_set_y(sr_load, (nsr - 1) * vs.rh + 17);
    loader_show(sr_load, wait);
    sr_chips();
    lv_obj_set_y(sr_hint, SR_TOP + 24 + (srr && sortrow ? 48 : 0));
    if (!sq[0]) { lv_label_set_text(sr_hint, tr("Cherche un artiste, un album, un titre ou une radio.\nLes accents et la casse sont ignorés.")); lv_obj_clear_flag(sr_hint, LV_OBJ_FLAG_HIDDEN); }
    else if (nsr <= (srr && sortrow ? 1 : 0)) {
        char b[120];
        snprintf(b, sizeof b, tr("Aucun résultat pour « %.40s »"), sq);
        lv_label_set_text(sr_hint, b);
        lv_obj_clear_flag(sr_hint, LV_OBJ_FLAG_HIDDEN);
    } else lv_obj_add_flag(sr_hint, LV_OBJ_FLAG_HIDDEN);
}
/* online requests for the typed text; retry: also repeats those that failed */
static void sr_net_go(int retry)
{
    char q[64];
    sr_trim(q, sizeof q);
    if (!sr_online(sr_filter) || sr_u8len(q) < SR_NET_MIN || (!retry && !strcmp(sr_net_q, q) && (sr_filter == SF_AU || sr_filter == SF_NV ? jm_peek(sr_jk(), 0, q) != NULL : sr_rb_state != 0))) return;
    sr_net_stop();
    snprintf(sr_net_q, sizeof sr_net_q, "%s", q);
    if (sr_filter != SF_AU && sr_filter != SF_NV) { /* Audius and Navidrome have their own request; the radio directory and Jamendo leave together */
        sr_rb_tok = rb_find(q);                     /* each one returns offline without requesting anything if Wi-Fi is off */
        sr_rb_state = rb_state();
    }
    if (!sr_jm_on()) { sr_rows(0); return; }
    if (retry) jm_retry(sr_jk(), 0, q); else jm_page(sr_jk(), 0, q);
    sr_rows(0);
}
static void sr_run(void)
{
    search_reset();
    int have = sq[0] != 0;
    double t0 = mono();
    if (have && lib) lib_search(lib, sq, &sres);
    sr_nrad = 0;
    for (int i = 0; have && i < radio_n() && sr_nrad < SR_RAD_MAX; i++) {
        const station_t *x = radio_station(i);
        if (lib_match(sq, x->name, radio_group_name(x->group))) sr_rad[sr_nrad++] = i;
    }
    if (have) L("recherche « %s » : %d artistes, %d albums, %d titres (%d), %d radios en %.1f ms", sq, sres.nart, sres.nalb, sres.ntrk, sres.ntrk_total, sr_nrad, (mono() - t0) * 1000);
    sr_rows(1);
}
static void sr_tmr_cb(lv_timer_t *t) { lv_timer_pause(t); sr_run(); }
static void sr_net_tmr_cb(lv_timer_t *t) { lv_timer_pause(t); sr_net_go(0); }
/* a tick of the interface: the directory or Jamendo answered */
static void sr_tick(void)
{
    static unsigned seen_rev_sr;
    if (cur.rev != seen_rev_sr) { seen_rev_sr = cur.rev; vl_update(&vs, 1); }      /* the line being played changes colour */
    if (!sr_net_q[0]) return;
    if (sr_rb_state == RB_BUSY) {
        if (rb_token() != sr_rb_tok) sr_rb_state = RB_ERR;          /* the Radio tab took the directory back */
        else if (rb_state() != RB_BUSY) { sr_rb_state = rb_state(); if (sr_rb_state == RB_OK) sr_rb_copy(); }
    }
    jpage_t *p = sr_jm();
    if (sr_jm_on() && (!p || p->state == JS_LOADING)) p = jm_page(sr_jk(), 0, sr_net_q);    /* page dropped from the cache, or request given up: start again */
    unsigned sig = (unsigned)sr_rb_state * 1000003u + (unsigned)sr_nrb * 7919u + (p ? (unsigned)p->state * 1009u + (unsigned)(p->n + p->nit) + (unsigned)p->more * 104729u : 0u);
    if (sig == sr_sig) return;
    sr_sig = sig;
    if (!sr_first) sr_first = sr_nrb ? 1 : sr_jm_rows() ? 2 : 0;
    sr_rows(0);
}
static void sr_leave(void)                          /* the screen is left: no more useless traffic */
{
    lv_timer_pause(sr_net_tmr);
    if (sr_rb_busy() || sr_jm_busy()) sr_net_stop();
}
static void sr_enter(void);
static void sr_changed(void)
{
    field_show(sr_field, sq, tr("Rechercher"), sr_kb_on);
    if (sq[0]) lv_obj_clear_flag(sr_clear, LV_OBJ_FLAG_HIDDEN); else lv_obj_add_flag(sr_clear, LV_OBJ_FLAG_HIDDEN);
    char q[64];
    sr_trim(q, sizeof q);
    if (strcmp(q, sr_net_q)) sr_net_stop();         /* the earlier requests and results are no longer valid */
    if (!sq[0]) { lv_timer_pause(sr_tmr); lv_timer_pause(sr_net_tmr); sr_run(); return; }
    lv_timer_reset(sr_tmr);                         /* debounce: local leaves 150 ms after the last key, online 300 ms */
    lv_timer_resume(sr_tmr);
    lv_timer_reset(sr_net_tmr);
    lv_timer_resume(sr_net_tmr);
}
static void sr_set_kb(int on)
{
    sr_kb_on = on;
    if (on) {
        kb_attach(scr_search, SH - KB_H, 0, sq, sizeof sq, sr_changed, sr_enter, 0);
        lv_obj_add_flag(sr_nav, LV_OBJ_FLAG_HIDDEN);
        lv_obj_set_height(vs.obj, SH - KB_H - SR_TOP);
    } else {
        lv_obj_add_flag(kb_box, LV_OBJ_FLAG_HIDDEN);
        lv_obj_clear_flag(sr_nav, LV_OBJ_FLAG_HIDDEN);
        lv_obj_set_height(vs.obj, NAV_Y - SR_TOP);
    }
    vl_update(&vs, 1);
    field_show(sr_field, sq, tr("Rechercher"), on);
}
static void sr_enter(void)                          /* "✓" of the keyboard: no more waiting */
{
    sr_set_kb(0);
    lv_timer_pause(sr_tmr);
    lv_timer_pause(sr_net_tmr);
    sr_run();
    sr_net_go(0);
}
static void search_open(void)
{
    go(scr_search);
    sr_set_kb(1);
    sr_changed();
    if (!sq[0]) sr_run();
    lv_obj_update_layout(sr_chip[sr_filter]);           /* chip already chosen (Audius, Navidrome): in view */
    lv_obj_scroll_to_view(sr_chip[sr_filter], LV_ANIM_OFF);
}
static void sr_fill(vlist_t *v, int slot, int i)
{
    char a[200] = "", b[200] = "", c[24] = "";
    int hl = 0, dim = 0;
    jpage_t *jp = sr_jm();
    switch (srr[i].type) {
    case SR_ART: {
        const art_t *x = &lib->arts[sres.art[srr[i].i]];
        snprintf(a, sizeof a, "%s", nm(LS(lib, x->name)));
        snprintf(b, sizeof b, trn(x->na, "Artiste · %d album", "Artiste · %d albums"), x->na);
        break;
    }
    case SR_ALB: {
        const alb_t *x = &lib->albs[sres.alb[srr[i].i]];
        int y = lib->tr[lib->alb_tracks[x->t0]].year;
        snprintf(a, sizeof a, "%s", *LS(lib, x->name) ? LS(lib, x->name) : tr("(sans album)"));
        if (y) snprintf(b, sizeof b, tr("Album · %s · %d"), nm(LS(lib, x->artist)), y); else snprintf(b, sizeof b, tr("Album · %s"), nm(LS(lib, x->artist)));
        break;
    }
    case SR_TRK: {
        const track_t *t = &lib->tr[sres.trk[srr[i].i]];
        snprintf(a, sizeof a, "%s", LS(lib, t->title));
        snprintf(b, sizeof b, tr("Titre · %s"), nm(LS(lib, t->artist)));
        if (t->dur_ms) fmt_dur(c, sizeof c, t->dur_ms);
        hl = cur.path[0] && !strcmp(cur.path, LS(lib, t->path));
        break;
    }
    case SR_RAD: {
        const station_t *x = radio_station(sr_rad[srr[i].i]);
        if (!x) break;
        snprintf(a, sizeof a, "%s", x->name);
        if (x->group == RGRP_OTHER) snprintf(b, sizeof b, tr("Radio · %s"), x->qual[0]);
        else snprintf(b, sizeof b, tr("Radio · %s · %s"), x->qual[0], radio_group_name(x->group));
        hl = sr_rad[srr[i].i] == playing_station();
        break;
    }
    case SR_RB: {
        const rbst_t *s = &sr_rb[srr[i].i];
        char br[16] = "";
        if (s->bitrate > 0 && strcasecmp(s->codec, "FLAC")) snprintf(br, sizeof br, " %d", s->bitrate);
        snprintf(a, sizeof a, "%s", s->name);
        snprintf(b, sizeof b, tr("Radio · %s%s%s%s"), s->codec, br, s->cc[0] ? " · " : "", s->cc);
        hl = is_playing_uuid(s->uuid);
        break;
    }
    case SR_JART: case SR_JALB: {
        if (!jp || !jp->it) break;
        const jitem_t *x = &jp->it[srr[i].type == SR_JART ? srr[i].i : jp->nart + srr[i].i];
        snprintf(a, sizeof a, "%s", x->name);
        if (srr[i].type == SR_JART) snprintf(b, sizeof b, tr("Artiste · %s"), sr_src_name());
        else snprintf(b, sizeof b, tr("Album · %s · %s"), x->sub, sr_src_name());
        break;
    }
    case SR_JTRK: {
        if (!jp || !jp->lib) break;
        const track_t *t = &jp->lib->tr[srr[i].i];
        snprintf(a, sizeof a, "%s", LS(jp->lib, t->title));
        snprintf(b, sizeof b, tr("Titre · %s · %s"), nm(LS(jp->lib, t->artist)), sr_src_name());
        if (t->dur_ms) fmt_dur(c, sizeof c, t->dur_ms);
        hl = cur.path[0] && !strcmp(cur.path, LS(jp->lib, t->path));
        break;
    }
    case SR_MSG: snprintf(a, sizeof a, "%s", sr_msg() ? sr_msg() : ""); dim = 1; break;
    case SR_SORT: snprintf(a, sizeof a, tr("Trier par : %s"), jm_sort_name(sr_jk(), jm_sort_get(sr_jk()))); snprintf(b, sizeof b, tr("Toucher pour changer")); dim = 1; break;
    case SR_MORE: snprintf(a, sizeof a, "%s", jp && jp->more == 2 ? tr("Chargement…") : tr("Voir plus")); break;
    default: break;                                 /* SR_WAIT: three dots on top */
    }
    row_set(v->row[slot], a, b, c, hl);
    if (dim) theme_text(lv_obj_get_child(v->row[slot], 0), T_TX2);
}
/* target of a local result line: tracks (malloc), name, subtitle */
static int *sr_collect(int i, int *n, char *name, size_t nn, char *sub, size_t ns)
{
    int *a = NULL;
    *n = 0; name[0] = sub[0] = 0;
    switch (srr[i].type) {
    case SR_ART: { int ri = sres.art[srr[i].i]; a = collect_artist(ri, n); snprintf(name, nn, "%s", nm(LS(lib, lib->arts[ri].name))); snprintf(sub, ns, tr("Artiste")); break; }
    case SR_ALB: {
        int ai = sres.alb[srr[i].i];
        a = collect_album(ai, n);
        snprintf(name, nn, "%s", *LS(lib, lib->albs[ai].name) ? LS(lib, lib->albs[ai].name) : tr("(sans album)"));
        snprintf(sub, ns, tr("Album · %s"), nm(LS(lib, lib->albs[ai].artist)));
        break;
    }
    default: {
        int ti = sres.trk[srr[i].i];
        a = collect_track(ti, n);
        snprintf(name, nn, "%s", LS(lib, lib->tr[ti].title));
        snprintf(sub, ns, "%s", nm(LS(lib, lib->tr[ti].artist)));
    }
    }
    return a;
}
static int sr_station(int i)                        /* station of the application for a radio line */
{
    if (srr[i].type == SR_RAD) return sr_rad[srr[i].i];
    const rbst_t *s = &sr_rb[srr[i].i];
    return radio_add_external(s->uuid, s->name, s->url, s->codec, s->bitrate, playing_station());
}
static void sr_open_jm(int kind, uint32_t id, const char *tag, const char *name)       /* online page; going back leads here */
{
    char t[96];
    snprintf(t, sizeof t, "%s", name);
    sr_set_kb(0);
    go(scr_lib);
    set_root(0);
    jm_push(M_JM_PAGE, kind, id, tag, t);
    sr_depth = depth;
}
static void sr_click(vlist_t *v, int i)
{
    (void)v;
    if (i >= nsr) return;
    char t[96];
    jpage_t *jp = sr_jm();
    switch (srr[i].type) {
    case SR_ART: {
        if (!lib) return;
        int ri = sres.art[srr[i].i];
        snprintf(t, sizeof t, "%s", nm(LS(lib, lib->arts[ri].name)));
        sr_set_kb(0);
        go(scr_lib);
        set_root(0);
        push(M_ALBUMS_OF, ri, t);
        sr_depth = depth;
        break;
    }
    case SR_ALB: {
        if (!lib) return;
        int ai = sres.alb[srr[i].i];
        snprintf(t, sizeof t, "%s", *LS(lib, lib->albs[ai].name) ? LS(lib, lib->albs[ai].name) : tr("(sans album)"));
        sr_set_kb(0);
        go(scr_lib);
        set_root(0);
        push(M_TRACKS_ALBUM, ai, t);
        sr_depth = depth;
        break;
    }
    case SR_TRK: if (lib) audio_play_queue(lib, sres.trk, sres.ntrk, srr[i].i); break;
    case SR_RAD: case SR_RB: station_play(sr_station(i)); break;
    case SR_JART: case SR_JALB:
        if (jp && jp->it) {
            const jitem_t x = jp->it[srr[i].type == SR_JART ? srr[i].i : jp->nart + srr[i].i];    /* copy: the page may be dropped */
            if (sr_filter == SF_NV) sr_open_jm(srr[i].type == SR_JART ? JQ_NV_ARTIST : JQ_NV_ALBUM, 0, x.sid, x.name);
            else sr_open_jm(srr[i].type == SR_JART ? JQ_ARTIST : JQ_ALBUM, x.id, "", x.name);
        }
        break;
    case SR_JTRK: if (jp && jp->lib) audio_play_queue(jp->lib, jp->idx, jp->n, srr[i].i); break;
    case SR_MSG: sr_net_go(1); break;
    case SR_SORT: jm_sort_sheet(sr_jk(), sr_filter == SF_AU ? tr("Recherche Audius") : tr("Recherche Jamendo")); break;     /* no sorting with Navidrome */
    case SR_MORE: if (jp) { jm_more(sr_jk(), 0, sr_net_q); sr_rows(0); } break;
    default: break;
    }
}
static int sr_rz(vlist_t *v, int i) { (void)v; (void)i; return RZ_NONE; }          /* design B5: lines without buttons; long press = sheet */
static int sr_thumb(vlist_t *v, int i, const char **p, const char **al, const char **ar)
{
    (void)v;
    static char tp[24];
    if (i >= nsr) return 0;
    *al = *ar = "";
    jpage_t *jp = sr_jm();
    int ti = -1;
    switch (srr[i].type) {
    case SR_ART: { if (!lib) return 0; const art_t *x = &lib->arts[sres.art[srr[i].i]]; if (x->na > 0) ti = lib->alb_tracks[lib->albs[x->a0].t0]; break; }
    case SR_ALB: if (!lib) return 0; ti = lib->alb_tracks[lib->albs[sres.alb[srr[i].i]].t0]; break;
    case SR_TRK: if (!lib) return 0; ti = sres.trk[srr[i].i]; break;
    case SR_RAD: snprintf(tp, sizeof tp, "radio:%d", sr_rad[srr[i].i]); *p = tp; return 40;
    case SR_RB: *p = ""; return 40;                 /* no logo: the place stays, aligned with the others */
    case SR_JART: case SR_JALB:
        if (!jp || !jp->it) return 0;
        *p = jp->it[srr[i].type == SR_JART ? srr[i].i : jp->nart + srr[i].i].img;
        return 40;
    case SR_JTRK: if (!jp || !jp->lib) return 0; *p = LS(jp->lib, jp->lib->tr[srr[i].i].genre); return 40;
    default: return 0;
    }
    if (ti < 0) return 0;
    return tr_thumb(lib, &lib->tr[ti], p, al, ar);
}
static void sr_act(vlist_t *v, int i, int which)
{
    (void)v;
    if (i >= nsr) return;
    int type = srr[i].type;
    if (type == SR_RAD || type == SR_RB) { station_sheet(sr_station(i)); return; }
    if (type == SR_JTRK) {
        jpage_t *jp = sr_jm();
        if (!jp || !jp->lib) return;
        if (which == RA_PLAY) audio_play_queue(jp->lib, jp->idx, jp->n, srr[i].i);
        else if (which == RA_PLUS) { audio_queue_add(jp->lib, &srr[i].i, 1, 0); toast_n(TN_END, 1); }
        else jm_track_sheet(jp->lib, srr[i].i);
        return;
    }
    if (type == SR_JALB) {
        jpage_t *jp = sr_jm();
        if (jp && jp->it) { const jitem_t *x = &jp->it[jp->nart + srr[i].i]; jm_album_sheet(x->id, x->sid, x->name, x->sub); }
        return;
    }
    if (type == SR_JART || type == SR_WAIT || type == SR_MSG || type == SR_SORT || type == SR_MORE) { sr_click(v, i); return; }
    if (!lib) return;
    int n; char name[96], sub[96];
    int *a = sr_collect(i, &n, name, sizeof name, sub, sizeof sub);
    if (!a) return;
    if (which == RA_PLAY) { audio_play_queue(lib, a, n, 0); toast_n(TN_PLAY, n); free(a); return; }
    if (which == RA_PLUS) { audio_queue_add(lib, a, n, 0); toast_n(TN_END, n); free(a); return; }
    cx_set(lib, a, n, name);                        /* long press: action sheet */
    if (n > 1) snprintf(sub + strlen(sub), sizeof sub - strlen(sub), tr(" · %d titres"), n);
    gc_t it[4] = {{IC_PLAY, tr("Lire"), S_PLAY, 0, 0}, {IC_NEXT, tr("Lire ensuite"), S_NEXT, 0, 0}, {IC_END, tr("En dernier"), S_END, 0, 0}, {IC_ADD, tr("Playlist…"), S_TOPL, 0, 0}};
    sheet_open(name, sub, it, 4);
}
static void sr_chip_cb(lv_event_t *e)
{
    int f = (int)(intptr_t)lv_event_get_user_data(e);
    int a = f == SF_AU || f == SF_NV ? f : 0, b = sr_filter == SF_AU || sr_filter == SF_NV ? sr_filter : 0;
    if (a != b) sr_net_stop();                                          /* another online source: start again from zero */
    sr_filter = f;
    sr_run();
    sr_net_go(0);                                   /* the local filters request nothing */
    lv_obj_update_layout(sr_chip[sr_filter]);
    lv_obj_scroll_to_view(sr_chip[sr_filter], LV_ANIM_ON);
}
static void build_search(void)
{
    scr_search = new_screen();
    lv_obj_add_event_cb(scr_search, gesture_cb, LV_EVENT_GESTURE, NULL);
    lv_obj_t *f = tap(scr_search, 12, 34, 336, 48, F_SF, 24, A_SR_FIELD);
    magnifier(f, 26, 24, F_TX2);
    sr_field = lbl(f, f16, T_TX2, 48, (48 - lv_font_get_line_height(f16)) / 2, 236, LEFT);
    sr_clear = tap(f, 336 - 52, 0, 52, 48, -1, 24, A_SR_CLEAR);
    icon_at(sr_clear, 'X', 26, 24, T_TX2);
    lv_obj_add_flag(sr_clear, LV_OBJ_FLAG_HIDDEN);
    lv_obj_t *row = obj(scr_search, 0, 88, SW, 40);        /* the chips scroll sideways: six do not fit */
    lv_obj_add_flag(row, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_scroll_dir(row, LV_DIR_HOR);
    lv_obj_set_scrollbar_mode(row, LV_SCROLLBAR_MODE_OFF);
    lv_obj_clear_flag(row, LV_OBJ_FLAG_SCROLL_ELASTIC);
    for (int k = 0; k < SF_N; k++) {
        sr_chip[k] = tap(row, 12, 0, 60, 40, F_SF, 20, A_SH0);
        lv_obj_remove_event_cb(sr_chip[k], act_cb);
        lv_obj_add_event_cb(sr_chip[k], sr_chip_cb, LV_EVENT_CLICKED, (void *)(intptr_t)k);
        lv_obj_set_ext_click_area(sr_chip[k], 4);
        sr_chip_l[k] = ico(sr_chip[k], "", f13, T_TX, 0, 0, 60, 40);
    }
    sr_chip_end = obj(row, 0, 0, 1, 1);
    vs.rh = 48;
    vl_build(&vs, scr_search, SR_TOP, NAV_Y - SR_TOP, sr_fill, sr_click);
    vs.act = sr_act;
    vs.rz = sr_rz;
    vs.thumb = sr_thumb;
    sr_load = loader_build(vs.obj, 0);                     /* in the list: scrolls with it, just below the last line */
    sr_hint = lbl(scr_search, f16, T_TX2, 20, SR_TOP + 24, SW - 40, CENTER);
    lv_label_set_long_mode(sr_hint, LV_LABEL_LONG_WRAP);
    lv_obj_set_height(sr_hint, 80);
    sr_nav = obj(scr_search, 0, 0, SW, SH);
    build_nav(sr_nav, 1);
    build_kb(scr_search);
    sr_tmr = lv_timer_create(sr_tmr_cb, 150, NULL);
    lv_timer_pause(sr_tmr);
    sr_net_tmr = lv_timer_create(sr_net_tmr_cb, SR_NET_MS, NULL);
    lv_timer_pause(sr_net_tmr);
    field_show(sr_field, sq, tr("Rechercher"), 0);
    sr_chips();
}

/* ====================================================================== library navigation */
static lv_obj_t *l_az, *l_az_btn, *l_az_lbl[27];
static int az_open;
static void az_close(void) { az_open = 0; lv_obj_add_flag(l_az, LV_OBJ_FLAG_HIDDEN); }
static int az_slot(char c) { return c >= 'A' && c <= 'Z' ? c - 'A' + 1 : 0; }
static void az_show(void)
{
    const model_t *m = &stk[depth];
    int has[27] = {0};
    for (int i = 0; i < m->n; i++) has[az_slot(lib_initial(az_name(m, i)))] = 1;
    for (int k = 0; k < 27; k++) theme_text(l_az_lbl[k], has[k] ? T_TX : T_TX2);
    az_open = 1;
    lv_obj_clear_flag(l_az, LV_OBJ_FLAG_HIDDEN);
}
/* first entry of rank >= k (sorted list: binary search) */
static int az_first(const model_t *m, int k)
{
    int a = 0, b = m->n;
    while (a < b) {
        int c = a + (b - a) / 2;
        if (lib_az_rank(az_name(m, c)) < k) a = c + 1; else b = c;
    }
    return a < m->n ? a : m->n - 1;
}
/* alphabet strip at the right edge of the long sorted lists, as in HiBy: put the finger down and slide, the list follows */
#define STR_W 24
#define STR_PAD 14                  /* shift of the line buttons to leave the strip free */
#define STR_N 28                    /* #, A..Z, other scripts */
#define STR_MIN 15                  /* entries: below this, the list is covered in one gesture */
static lv_obj_t *l_str, *l_str_lb[14], *l_bub, *l_bub_t;
static int str_k = -1;
static const char *str_name(int k)
{
    static char s[2];
    if (k >= 27) return "…";
    s[0] = k ? (char)('A' + k - 1) : '#';
    return s;
}
static void str_cb(lv_event_t *e)
{
    lv_event_code_t c = lv_event_get_code(e);
    lv_indev_t *d = lv_indev_active();
    if (c == LV_EVENT_PRESSED || c == LV_EVENT_PRESSING) {
        const model_t *m = &stk[depth];
        if (!d || !model_az(m) || m->n <= 0) return;
        lv_point_t p;
        lv_indev_get_point(d, &p);
        int top = lv_obj_get_y(l_str), h = lv_obj_get_height(l_str);
        int k = (p.y - top) * STR_N / (h > 0 ? h : 1);
        k = k < 0 ? 0 : k >= STR_N ? STR_N - 1 : k;
        if (c == LV_EVENT_PRESSING && k == str_k) return;
        str_k = k;
        int sc = az_first(m, k) * vl.rh, maxs = m->n * vl.rh - lv_obj_get_height(vl.obj);
        if (sc > maxs) sc = maxs;
        lv_obj_scroll_to_y(vl.obj, sc < 0 ? 0 : sc, LV_ANIM_OFF);
        set_txt(l_bub_t, str_name(k));
        int y = top + h * k / STR_N - 28;
        lv_obj_set_y(l_bub, y < top ? top : y > top + h - 64 ? top + h - 64 : y);
        lv_obj_clear_flag(l_bub, LV_OBJ_FLAG_HIDDEN);
    } else if (c == LV_EVENT_RELEASED || c == LV_EVENT_PRESS_LOST || c == LV_EVENT_INDEV_RESET) {
        str_k = -1;
        lv_obj_add_flag(l_bub, LV_OBJ_FLAG_HIDDEN);
    }
}
static void str_build(void)
{
    static const int8_t K[14] = {0, 3, 5, 7, 9, 11, 13, 15, 17, 19, 21, 23, 25, 27};       /* one letter out of two: 276 px for 28 ranks */
    l_str = obj(scr_lib, SW - STR_W, LIB_TOP1, STR_W, NAV_Y - LIB_TOP1);
    lv_obj_add_flag(l_str, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_clear_flag(l_str, LV_OBJ_FLAG_GESTURE_BUBBLE);
    lv_obj_add_event_cb(l_str, str_cb, LV_EVENT_ALL, NULL);
    for (int i = 0; i < 14; i++) {
        l_str_lb[i] = lbl(l_str, f13, T_TX2, 0, 0, STR_W, CENTER);
        lv_label_set_text(l_str_lb[i], str_name(K[i]));
        lv_obj_set_user_data(l_str_lb[i], (void *)(intptr_t)K[i]);
    }
    l_bub = fbox(scr_lib, SW - STR_W - 80, LIB_TOP1, 64, 64, F_ACC, 32);
    l_bub_t = ico(l_bub, "", f24, T_ON, 0, 0, 64, 64);
    lv_obj_add_flag(l_str, LV_OBJ_FLAG_HIDDEN);
    lv_obj_add_flag(l_bub, LV_OBJ_FLAG_HIDDEN);
}
static void str_refresh(int on, int top)
{
    vl.rpad = on ? STR_PAD : 0;
    lv_obj_add_flag(l_bub, LV_OBJ_FLAG_HIDDEN);
    vis(l_str, on);
    if (!on) return;
    int h = NAV_Y - top, lh = lv_font_get_line_height(f13);
    lv_obj_set_y(l_str, top);
    lv_obj_set_height(l_str, h);
    for (int i = 0; i < 14; i++) lv_obj_set_y(l_str_lb[i], (2 * (int)(intptr_t)lv_obj_get_user_data(l_str_lb[i]) + 1) * h / (2 * STR_N) - lh / 2);
}
static void az_jump(int k)
{
    const model_t *m = &stk[depth];
    int at = az_first(m, k);
    int maxs = m->n * vl.rh - lv_obj_get_height(vl.obj);
    int sc = at * vl.rh;
    if (sc > maxs) sc = maxs;
    if (sc < 0) sc = 0;
    az_close();
    vl_reset(&vl, m->n, sc);
}
static const char *plur(int n, const char *one, const char *many) { return n > 1 ? many : one; }
/* page subtitle: "3 albums · 33 tracks" */
static void page_sub(const model_t *m, char *o, size_t n)
{
    o[0] = 0;
    if (jm_view(m->kind)) { jm_sub(m, o, n); return; }
    if (!lib) return;
    switch (m->kind) {
    case M_ARTISTS: snprintf(o, n, "%s", trc(m->n, "%d artiste", "%d artistes")); break;
    case M_ALBUMS: snprintf(o, n, "%s", trc(m->n, "%d album", "%d albums")); break;
    case M_GENRES: snprintf(o, n, "%s", trc(m->n, "%d genre", "%d genres")); break;
    case M_PLAYLISTS: snprintf(o, n, "%s", trc(m->n, "%d playlist", "%d playlists")); break;
    case M_ALBUMS_OF: { const art_t *a = &lib->arts[m->arg]; snprintf(o, n, "%s · %s", trc(a->na, "%d album", "%d albums"), trc(a->ntr, "%d titre", "%d titres")); break; }
    case M_ALBUMS_GENRE: { const gen_t *g = &lib->gens[m->arg]; snprintf(o, n, "%s · %s", trc(g->nga, "%d album", "%d albums"), trc(g->ntr, "%d titre", "%d titres")); break; }
    case M_TRACKS_ALBUM: case M_TRACKS_GALB: {
        const int *l = m->kind == M_TRACKS_ALBUM ? lib->alb_tracks + lib->albs[m->arg].t0 : lib->gen_tracks + lib->galbs[m->arg].t0;
        uint64_t ms = 0;
        for (int i = 0; i < m->n; i++) ms += lib->tr[l[i]].dur_ms;
        snprintf(o, n, "%s · %d min", trc(m->n, "%d titre", "%d titres"), (int)((ms + 30000) / 60000));
        break;
    }
    case M_FOLDER: { const dv_t *d = &lib->dv[m->arg]; snprintf(o, n, "%s · %s", trc(d->nd, "%d dossier", "%d dossiers"), trc(d->nt, "%d titre", "%d titres")); break; }
    default: snprintf(o, n, "%s", trc(m->n, "%d titre", "%d titres")); break;
    }
}
static void top_refresh(void)
{
    const model_t *m = &stk[depth];
    int pa = page_has_playall(m), pl = m->kind == M_PLAYLIST, az = model_az(m) && m->kind != M_PLAYLISTS;
    int jd = jm_has_dlbtn(m), js = jm_has_sort(m);
    int right = pl || jd ? 12 + 104 + 8 + 48 + 8 : pa ? 12 + 104 + 8 : m->kind == M_PLAYLISTS ? 12 + 48 + 8 : az ? 12 + 64 + 8 : 12;
    const char *sn = js ? jm_sort_short(m->arg, jm_sort_get(m->arg)) : "";
    int sw = js ? (int)lv_text_get_width(sn, strlen(sn), f13, 0) : 0, cw = sw + 24 + 28;       /* sort pill: text + arrow */
    if (js) right = (pa ? 12 + 104 + 8 : 12) + cw + 8;
    int top = depth ? LIB_TOP1 : LIB_TOP0, by = depth ? 112 : 88;                /* line of the right buttons */
    if (depth) {
        char b[400] = "", sub[96];
        for (int i = 0; i <= depth; i++) {
            size_t l = strlen(b);
            snprintf(b + l, sizeof b - l, "%s%s", i ? "  ›  " : "", stk[i].title);
        }
        set_txt(l_crumb, b);
        lv_obj_clear_flag(l_crumb_t, LV_OBJ_FLAG_HIDDEN);
        page_sub(m, sub, sizeof sub);
        lv_obj_clear_flag(l_title, LV_OBJ_FLAG_HIDDEN);
        /* the large line shows the subtitle ("63 tracks"): the title is already in the breadcrumb */
        const char *t = sub[0] ? sub : m->title;
        int avail = SW - 12 - right;
        const lv_font_t *f = lv_text_get_width(t, strlen(t), f24, 0) > avail ? f20 : f24;
        lv_obj_set_style_text_font(l_title, f, 0);
        lv_obj_set_height(l_title, lv_font_get_line_height(f));
        lv_obj_set_y(l_title, 108 + (lv_font_get_line_height(f24) - lv_font_get_line_height(f)) / 2);
        set_txt(l_title, t);
        lv_obj_add_flag(l_sub, LV_OBJ_FLAG_HIDDEN);
    } else {
        lv_obj_add_flag(l_crumb_t, LV_OBJ_FLAG_HIDDEN);
        lv_obj_add_flag(l_sub, LV_OBJ_FLAG_HIDDEN);
        lv_obj_add_flag(l_title, LV_OBJ_FLAG_HIDDEN);                /* root: no "Library" title any more */
    }
    lv_obj_set_width(l_title, SW - 12 - right);
    lv_obj_set_y(l_all_btn, by);
    lv_obj_set_y(l_plus_btn, by - 4);
    lv_obj_set_y(l_menu_btn, by - 4);
    lv_obj_set_y(l_dl_btn, by - 4);
    vis(l_dl_btn, jd);
    if (js) {
        set_txt(l_sort_lb, sn);
        lv_obj_set_width(l_sort_lb, sw + 24);
        lv_obj_set_x(l_sort_ar, sw + 24);
        lv_obj_set_pos(l_sort_chip, (pa ? SW - 12 - 104 - 8 : SW - 12) - cw, by + 4);
        lv_obj_set_size(l_sort_chip, cw, 32);
    }
    vis(l_sort_chip, js);
    lv_obj_set_y(l_az_btn, by);
    lv_obj_set_height(l_az_btn, 40);
    lv_obj_set_pos(vl.obj, 0, top);
    lv_obj_set_height(vl.obj, NAV_Y - top);
    lv_obj_set_y(l_az, top); lv_obj_set_height(l_az, NAV_Y - top);
    str_refresh(az && m->n >= STR_MIN, top);
    lv_obj_set_y(l_empty, top + 100);
    if (pa) lv_obj_clear_flag(l_all_btn, LV_OBJ_FLAG_HIDDEN); else lv_obj_add_flag(l_all_btn, LV_OBJ_FLAG_HIDDEN);
    if (m->kind == M_PLAYLISTS) lv_obj_clear_flag(l_plus_btn, LV_OBJ_FLAG_HIDDEN); else lv_obj_add_flag(l_plus_btn, LV_OBJ_FLAG_HIDDEN);
    if (pl) lv_obj_clear_flag(l_menu_btn, LV_OBJ_FLAG_HIDDEN); else lv_obj_add_flag(l_menu_btn, LV_OBJ_FLAG_HIDDEN);
    if (az) lv_obj_clear_flag(l_az_btn, LV_OBJ_FLAG_HIDDEN); else lv_obj_add_flag(l_az_btn, LV_OBJ_FLAG_HIDDEN);
    az_close();
}
static void model_show(void)
{
    model_t *m = &stk[depth];
    if (m->kind == M_ROOT) root_refresh();
    if (m->kind == M_PLAYLISTS) { free(pls); pls = NULL; npl = lib ? pl_list(lib, app_playlist_dir(), &pls) : 0; }
    m->n = model_count(m);
    vl.rh = lib_rows_big(m->kind) || (m->kind == M_JM_PAGE && jm_big_rows(m)) ? 64 : ROW_H;
    top_refresh();
    vl_reset(&vl, m->n, m->scroll);
    if (jm_view(m->kind)) { lv_obj_add_flag(l_empty, LV_OBJ_FLAG_HIDDEN); jm_message(); return; }
    jm_message();                                     /* outside Jamendo: removes the wait */
    if (m->n == 0) {
        const char *t = scan_running && (!lib || !lib->ntr) ? tr("Analyse de la bibliothèque…")
                      : !lib || !lib->ntr ? tr("Aucune musique trouvée")
                      : m->kind == M_PLAYLISTS ? tr("Aucune playlist\n(fichiers .m3u dans le dossier Playlists de la carte)")
                      : m->kind == M_RECENT_PLAY ? tr("Rien n'a encore été joué")
                      : tr("(vide)");
        lv_obj_clear_flag(l_empty, LV_OBJ_FLAG_HIDDEN);
        lv_label_set_text(l_empty, t);
    } else lv_obj_add_flag(l_empty, LV_OBJ_FLAG_HIDDEN);
}
static void set_root(int unused)
{
    (void)unused;
    depth = 0;
    sr_depth = 0;
    data_free();
    model_t *m = &stk[0];
    memset(m, 0, sizeof *m);
    m->kind = M_ROOT;
    m->scroll = tab_scroll[0];
    snprintf(m->title, sizeof m->title, tr("Bibliothèque"));
    model_show();
}
static void push(int kind, int arg, const char *title)
{
    if (depth >= 7) return;
    stk[depth].scroll = lv_obj_get_scroll_y(vl.obj);
    if (depth == 0) tab_scroll[0] = stk[0].scroll;
    depth++;
    model_t *m = &stk[depth];
    memset(m, 0, sizeof *m);
    m->kind = kind; m->arg = arg;
    snprintf(m->title, sizeof m->title, "%s", title);
    model_show();
}
static void pop(void)
{
    if (!depth) return;
    int back_to_search = sr_depth && depth == sr_depth;
    depth--;
    model_show();
    if (back_to_search) { sr_depth = 0; go(scr_search); }
}

/* ====================================================================== covers */
static void box_scale(const uint16_t *s, int sw, uint16_t *d, int dw)
{
    for (int y = 0; y < dw; y++) {
        int y0 = y * sw / dw, y1 = (y + 1) * sw / dw;
        if (y1 <= y0) y1 = y0 + 1;
        for (int x = 0; x < dw; x++) {
            int x0 = x * sw / dw, x1 = (x + 1) * sw / dw;
            if (x1 <= x0) x1 = x0 + 1;
            unsigned r = 0, g = 0, b = 0, n = (unsigned)((y1 - y0) * (x1 - x0));
            for (int yy = y0; yy < y1; yy++)
                for (int xx = x0; xx < x1; xx++) {
                    uint16_t p = s[yy * sw + xx];
                    r += p >> 11; g += (p >> 5) & 63; b += p & 31;
                }
            d[y * dw + x] = (uint16_t)(((r / n) << 11) | ((g / n) << 5) | (b / n));
        }
    }
}
/* requests the cover of the current track. A read that fails for lack of memory leaves nothing in the cache: without a limit, each
 * answer would send the same request again endlessly */
static int cover_ask(void)
{
    static char p[400];
    static int tries;
    if (strcmp(p, cur.path)) { snprintf(p, sizeof p, "%s", cur.path); tries = 0; }
    if (cover_ev && ++tries > 2) return 0;
    cover_request(cur.path, cur.album, cur.artist);
    return 1;
}
/* cover of the next track, read in advance: at the track change it is already in the cache */
static void cover_prefetch(void)
{
    static char last[400];
    if (cover_wait || cur.radio || !q_lib || cur.qpos < 0 || cur.qpos + 1 >= q_n) return;
    const track_t *t = &q_lib->tr[q_idx[cur.qpos + 1]];
    const char *p = LS(q_lib, t->path);
    if (!strcmp(last, p) || lib_is_online(p)) return;
    snprintf(last, sizeof last, "%s", p);
    char cache[160];
    const char *al = LS(q_lib, t->album), *ar = LS(q_lib, t->artist);
    struct stat sb;
    cover_cache_name(p, al, ar, cache, sizeof cache);
    if (stat(cache, &sb)) cover_request(p, al, ar);
}
static void cover_show(void)
{
    cover_wait = 0;
    if (cur.radio) { radio_cover_show(); snprintf(cover_for, sizeof cover_for, "%s", cur.path); return; }
    if (lib_is_online(cur.path)) { jm_cover_show(); snprintf(cover_for, sizeof cover_for, "%s", cur.path); return; }
    if (!cur.path[0]) {
        lv_obj_add_flag(n_img, LV_OBJ_FLAG_HIDDEN); lv_obj_add_flag(h_img, LV_OBJ_FLAG_HIDDEN); lv_obj_add_flag(l_mini_img, LV_OBJ_FLAG_HIDDEN);
        return;
    }
    char cache[160];
    cover_cache_name(cur.path, cur.album, cur.artist, cache, sizeof cache);
    struct stat sb;
    int ok = 0;
    if (stat(cache, &sb) == 0) {
        if (sb.st_size == COVER_PX * COVER_PX * 2) {
            FILE *f = fopen(cache, "rb");
            if (f) { ok = fread(cover_buf, 1, sb.st_size, f) == (size_t)sb.st_size; fclose(f); }
        }
    } else cover_wait = cover_ask();
    if (ok) {
        cover_used(cache, sb.st_mtime);
        box_scale((const uint16_t *)cover_buf, COVER_PX, (uint16_t *)head_buf, HEAD_PX);
        box_scale((const uint16_t *)cover_buf, COVER_PX, (uint16_t *)mini_buf, MINI_PX);
        np_img_set(); lv_obj_clear_flag(n_img, LV_OBJ_FLAG_HIDDEN);
        lv_image_set_src(h_img, &head_dsc); lv_obj_invalidate(h_img); lv_obj_clear_flag(h_img, LV_OBJ_FLAG_HIDDEN);
        lv_image_set_src(l_mini_img, &mini_dsc); lv_obj_invalidate(l_mini_img); lv_obj_clear_flag(l_mini_img, LV_OBJ_FLAG_HIDDEN);
    } else {
        lv_obj_add_flag(n_img, LV_OBJ_FLAG_HIDDEN); lv_obj_add_flag(h_img, LV_OBJ_FLAG_HIDDEN); lv_obj_add_flag(l_mini_img, LV_OBJ_FLAG_HIDDEN);
    }
    snprintf(cover_for, sizeof cover_for, "%s", cur.path);
    unsigned hue = 0;
    for (const char *p = cur.album; *p; p++) hue = hue * 31 + (unsigned char)*p;
    lv_color_t c = lv_color_hsv_to_rgb(hue % 360, 55, 60);
    lv_obj_set_style_bg_color(n_ph, c, 0); lv_obj_set_style_bg_color(h_ph, c, 0); lv_obj_set_style_bg_color(l_mini_ph, c, 0);
}

/* ====================================================================== radio: favourite tiles, lists, playback */
#define RT_PX 156                                   /* side of a tile */
#define RT_H  (RT_PX + 54)
#define RT_Y0 30
/* a single list screen for the whole radio: only its content changes */
enum { RL_GROUP, RL_EXPLORE, RL_GENRES, RL_COUNTRIES, RL_RESULTS, RL_LIKED, RL_HIST };
typedef struct { const char *key, *name; } choice_t;
static const choice_t GENRES[] = {
    {"pop", "Pop"}, {"rock", "Rock"}, {"jazz", "Jazz"}, {"classical", N_("Classique")}, {"electronic", N_("Électro")}, {"house", "House"},
    {"techno", "Techno"}, {"ambient", "Ambient"}, {"chillout", "Chill"}, {"lounge", "Lounge"}, {"hiphop", "Hip-hop"}, {"rnb", "R'n'B"},
    {"soul", "Soul"}, {"funk", "Funk"}, {"blues", "Blues"}, {"reggae", "Reggae"}, {"metal", "Metal"}, {"indie", N_("Indé")},
    {"folk", "Folk"}, {"country", "Country"}, {"latin", N_("Latino")}, {"world music", N_("Musiques du monde")}, {"oldies", "Oldies"},
    {"80s", N_("Années 80")}, {"90s", N_("Années 90")}, {"soundtrack", N_("Bandes originales")}, {"news", N_("Actualités")}, {"talk", N_("Débats")}, {"sports", N_("Sport")},
};
static const choice_t COUNTRIES[] = {
    {"FR", N_("France")}, {"BE", N_("Belgique")}, {"CH", N_("Suisse")}, {"CA", N_("Canada")}, {"US", N_("États-Unis")}, {"GB", N_("Royaume-Uni")}, {"IE", N_("Irlande")},
    {"DE", N_("Allemagne")}, {"AT", N_("Autriche")}, {"NL", N_("Pays-Bas")}, {"IT", N_("Italie")}, {"ES", N_("Espagne")}, {"PT", N_("Portugal")}, {"SE", N_("Suède")},
    {"NO", N_("Norvège")}, {"DK", N_("Danemark")}, {"FI", N_("Finlande")}, {"PL", N_("Pologne")}, {"GR", N_("Grèce")}, {"BR", N_("Brésil")}, {"AR", N_("Argentine")},
    {"MX", N_("Mexique")}, {"JP", N_("Japon")}, {"KR", N_("Corée du Sud")}, {"AU", N_("Australie")}, {"NZ", N_("Nouvelle-Zélande")}, {"MA", N_("Maroc")},
    {"SN", N_("Sénégal")}, {"ZA", N_("Afrique du Sud")}, {"IN", N_("Inde")},
};
#define NGENRES ((int)(sizeof GENRES / sizeof GENRES[0]))
#define NCOUNTRIES ((int)(sizeof COUNTRIES / sizeof COUNTRIES[0]))
static const int KBPS[] = {0, 128, 192, 320};

static lv_obj_t *rad_sc, *rad_none, *rad_src[6], *rad_nliked, *rl_crumb, *rl_title, *rl_desc, *rl_msg, *rl_load, *rl_flac, *rl_flac_t, *rl_kbps, *rl_kbps_t;
static struct { lv_obj_t *b, *ph, *ini, *img, *name, *sub; int st, ok, held; unsigned rev; uint16_t *px; lv_image_dsc_t dsc; } tile[RADIO_FAV_MAX];
static vlist_t vr;
static int rl_mode, rl_group, rl_idx[64], rl_n;
static struct { char tag[24], cc[4], title[48]; int parent, flac, kbps, scroll; } rb;
static unsigned rb_seen;
static rtitle_t rl_hist[24];
static int rl_hist_n, rl_hist_st;
static rtitle_t rl_sel;                             /* title targeted by the action sheet */
static int rl_sel_k;
static uint16_t *thumbs[64];                        /* thumbnails of the built-in stations: read once */

/* 248x248 RGB565 file reduced to px; 0 if it does not exist */
static int rgb_read(const char *f, uint16_t *out, int px)
{
    FILE *h = fopen(f, "rb");
    if (!h) return 0;
    size_t n = RADIO_LOGO_PX * RADIO_LOGO_PX;
    uint16_t *big = px == RADIO_LOGO_PX ? out : malloc(n * 2);
    int ok = big && fread(big, 2, n, h) == n;
    fclose(h);
    if (ok && big != out) box_scale(big, RADIO_LOGO_PX, out, px);
    if (big != out) free(big);
    return ok;
}

#include "ui_nw.inc"
#include "ui_jm.inc"
static int logo_read(int st, uint16_t *out, int px)
{
    char f[160];
    radio_logo_file(st, f, sizeof f);
    return rgb_read(f, out, px);
}
static lv_color_t station_color(int st)
{
    const station_t *x = radio_station(st);
    unsigned h = 0;
    for (const char *p = x ? x->id : ""; *p; p++) h = h * 31 + (unsigned char)*p;
    return lv_color_hsv_to_rgb(h % 360, 55, 55);
}
/* thumbnail of a line: the picture, otherwise a square in the colour of the station */
static int logo_thumb(int st, uint16_t *out)
{
    int keep = st >= 0 && st < radio_n() && st < 64;
    if (keep && thumbs[st]) { memcpy(out, thumbs[st], TH_PX * TH_PX * 2); return 1; }
    if (logo_read(st, out, TH_PX)) {
        if (keep && (thumbs[st] = malloc(TH_PX * TH_PX * 2))) memcpy(thumbs[st], out, TH_PX * TH_PX * 2);
        return 1;
    }
    uint16_t c = lv_color_to_u16(station_color(st));
    for (int i = 0; i < TH_PX * TH_PX; i++) out[i] = c;
    return 1;
}
/* name written in the middle of a coloured background, for stations without a picture */
static lv_obj_t *station_name_on(lv_obj_t *ph, const lv_font_t *f, int w)
{
    lv_obj_t *l = lv_label_create(ph);
    lv_obj_remove_style_all(l);
    lv_obj_set_style_text_font(l, f, 0);
    lv_obj_set_style_text_align(l, CENTER, 0);
    lv_obj_set_style_text_color(l, lv_color_white(), 0);
    lv_obj_set_width(l, w);
    lv_label_set_long_mode(l, LV_LABEL_LONG_WRAP);
    lv_label_set_text(l, "");
    lv_obj_center(l);
    return l;
}
static const char *radio_state_text(void)
{
    if (cur.state != AS_PLAYING) return tr("Arrêté");
    switch (cur.rstate) {
    case SS_PLAY: return tr("En direct");
    case SS_BUFFER: return tr("Mise en mémoire…");
    case SS_RECONNECT: return tr("Reconnexion…");
    case SS_OFFLINE: case SS_FAILED: return tr("Hors ligne");
    default: return tr("Connexion…");
    }
}
static void station_play(int st)                    /* starts the station (without starting it again if it is already playing) */
{
    if (!radio_station(st)) return;
    if (st != playing_station() || cur.state != AS_PLAYING) audio_play_station(st);
    go(scr_np);
}
static void station_sheet(int st)
{
    const station_t *x = radio_station(st);
    if (!x) return;
    int f[RADIO_FAV_MAX], n = radio_favs(f, RADIO_FAV_MAX), k = -1;
    for (int i = 0; i < n; i++) if (f[i] == st) k = i;
    r_sel = st;
    char sub[96];
    if (k >= 0) {
        gc_t it[4] = {{IC_PLAY, tr("Lire"), S_R_PLAY, 0, 0}, {IC_UP, tr("Monter"), S_R_UP, 0, k == 0},
                      {IC_DN, tr("Descendre"), S_R_DN, 0, k == n - 1}, {IC_RM, tr("Retirer"), S_R_UNPIN, 0, 0}};
        snprintf(sub, sizeof sub, tr("%s · favori %d sur %d"), radio_group_name(x->group), k + 1, n);
        sheet_open(x->name, sub, it, 4);
    } else if (radio_is_fav(st)) {                   /* favourite of a hidden source */
        gc_t it[2] = {{IC_PLAY, tr("Lire"), S_R_PLAY, 0, 0}, {IC_RM, tr("Retirer"), S_R_UNPIN, 0, 0}};
        snprintf(sub, sizeof sub, tr("%s · favori, source masquée"), radio_group_name(x->group));
        sheet_open(x->name, sub, it, 2);
    } else {
        gc_t it[2] = {{IC_PLAY, tr("Lire"), S_R_PLAY, 0, 0}, {IC_ADD, tr("Épingler"), S_R_PIN, 0, 0}};
        sheet_open(x->name, radio_group_name(x->group), it, 2);
    }
}
static void tile_cb(lv_event_t *e)
{
    int k = (int)(intptr_t)lv_event_get_user_data(e);
    switch (lv_event_get_code(e)) {
    case LV_EVENT_PRESSED: tile[k].held = 0; break;
    case LV_EVENT_LONG_PRESSED: if (sw_moved) break; tile[k].held = 1; station_sheet(tile[k].st); break;
    case LV_EVENT_CLICKED: if (!tile[k].held && !sw_moved && tile[k].st >= 0) station_play(tile[k].st); break;
    default: break;
    }
}
/* Radio home: "Explore" bar at the top (always visible on arrival), favourites, then the stations and "Marked" */
#define RAD_TOP 82                              /* taken above the favourite tiles by the bar and the "Favourites" title */
#define RAD_LG 36                               /* logo of a group of stations */
static lv_obj_t *rad_head;                      /* "Stations" title, placed below the favourites */
static struct { lv_obj_t *img; lv_image_dsc_t dsc; uint16_t px[RAD_LG * RAD_LG]; int ok, tried; unsigned rev; } rlg[4];
static void radio_group_logos(void)
{
    static const char *const id[4] = {"rp-main", "fip", "kexp", "nts1"};
    for (int k = 0; k < 4; k++) {
        if (rlg[k].ok || (rlg[k].tried && rlg[k].rev == logo_seen)) continue;
        int st = radio_find(id[k]);
        if (st < 0) continue;
        rlg[k].tried = 1;
        rlg[k].rev = logo_seen;
        rlg[k].ok = logo_read(st, rlg[k].px, RAD_LG);
        radio_logo_request(st);
        if (!rlg[k].ok) continue;
        img_dsc(&rlg[k].dsc, (uint8_t *)rlg[k].px, RAD_LG);
        lv_image_set_src(rlg[k].img, &rlg[k].dsc);
        vis(rlg[k].img, 1);
    }
}
static void radio_refresh(void)
{
    int f[RADIO_FAV_MAX], n = radio_favs(f, RADIO_FAV_MAX), on = playing_station();
    for (int k = 0; k < RADIO_FAV_MAX; k++) {
        const station_t *x = k < n ? radio_station(f[k]) : NULL;
        vis(tile[k].b, x != NULL);
        if (!x) { free(tile[k].px); tile[k].px = NULL; tile[k].st = -1; continue; }
        int st = f[k];
        if (tile[k].st != st || (!tile[k].ok && tile[k].rev != logo_seen)) {
            if (!tile[k].px) tile[k].px = malloc(RT_PX * RT_PX * 2);
            tile[k].st = st;
            tile[k].rev = logo_seen;
            tile[k].ok = tile[k].px && logo_read(st, tile[k].px, RT_PX);
            radio_logo_request(st);                  /* downloads or refreshes the picture if needed */
            if (tile[k].ok) {
                img_dsc(&tile[k].dsc, (uint8_t *)tile[k].px, RT_PX);
                lv_image_set_src(tile[k].img, &tile[k].dsc);
                lv_obj_invalidate(tile[k].img);
            }
            vis(tile[k].img, tile[k].ok);
            set_txt(tile[k].ini, x->name);
            lv_obj_set_style_bg_color(tile[k].ph, station_color(st), 0);
        }
        set_txt(tile[k].name, x->name);
        theme_text(tile[k].name, st == on ? T_ACC : T_TX);
        char s[330];
        if (st != on) {                              /* current title if the station publishes it (Radio Paradise) */
            if (!radio_np_text(st, s, sizeof s)) snprintf(s, sizeof s, "%s", radio_group_name(x->group));
        } else if (cur.state != AS_PLAYING || cur.rstate != SS_PLAY || !cur.rsong) snprintf(s, sizeof s, "%s", radio_state_text());
        else snprintf(s, sizeof s, "%s%s%s", cur.rsong == 1 ? cur.artist : "", cur.rsong == 1 ? " - " : "", cur.title);
        set_txt(tile[k].sub, s);
    }
    unsigned hid = radio_hidden();
    int up = hid >> RGRP_OTHER & 1 ? 60 : 0;      /* without the "Explore" bar, everything moves up by as much */
    vis(rad_src[4], !up);
    lv_obj_set_y(rad_fhead, 64 - up);
    for (int k = 0; k < RADIO_FAV_MAX; k++) lv_obj_set_y(tile[k].b, RAD_TOP - up + RT_Y0 + k / 2 * RT_H);
    lv_obj_set_y(rad_none, RAD_TOP - up + RT_Y0 + 20);
    set_txt(rad_none, hid ? tr("Aucun favori à afficher") : tr("Appui long sur une station pour l'épingler"));
    int y = RAD_TOP - up + (n ? RT_Y0 + (n + 1) / 2 * RT_H + 2 : RT_Y0 + 64);
    vis(rad_none, !n);
    lv_obj_set_y(rad_head, y - 2);
    int ng = 0;                                      /* tiles of the shown sources, two per line */
    for (int c = 0; c < 4; c++) {
        int on_ = !(hid >> RAD_GROUPS[c] & 1);
        vis(rad_src[c], on_);
        if (!on_) continue;
        lv_obj_set_pos(rad_src[c], 12 + (ng & 1) * 174, y + SEC_H - 4 + ng / 2 * 68);
        ng++;
    }
    vis(rad_head, ng > 0);
    lv_obj_set_y(rad_src[5], ng ? y + SEC_H - 4 + (ng + 1) / 2 * 68 : y + 8);
    radio_group_logos();
    char b[32];
    int nl = radio_liked_n();
    snprintf(b, sizeof b, "%s", trc(nl, "%d titre", "%d titres"));
    set_txt(rad_nliked, b);
}
/* current titles of the favourites: only when this tab is on the screen (radio.c spaces out the requests) */
static void radio_poll(void)
{
    static double last;
    if (mono() - last < 2.0 || !app_screen_on()) return;
    last = mono();
    int f[RADIO_FAV_MAX], n = radio_favs(f, RADIO_FAV_MAX);
    for (int k = 0; k < n; k++) if (f[k] != playing_station()) radio_np_refresh(f[k]);
}
static void favs_changed(void)
{
    for (int k = 0; k < RADIO_FAV_MAX; k++) tile[k].st = -1;
    radio_refresh();
    vl_update(&vr, 1);
    if (cur.radio) q_refresh(0);
}

/* ---- list */
static void when_text(char *b, size_t n, long at, int day)
{
    time_t t = (time_t)at;
    struct tm tm;
    localtime_r(&t, &tm);
    if (tm.tm_year < 120) { b[0] = 0; return; }      /* clock not set yet */
    if (day) snprintf(b, n, "%d/%02d", tm.tm_mday, tm.tm_mon + 1);
    else snprintf(b, n, "%02d:%02d", tm.tm_hour, tm.tm_min);
}
static int is_playing_uuid(const char *uuid)
{
    const station_t *x = radio_station(playing_station());
    return x && !strncmp(x->id, "rb-", 3) && !strcmp(x->id + 3, uuid);
}
static void rl_fill(vlist_t *v, int slot, int i)
{
    char a[200] = "", b[200] = "", c[24] = "";
    int on = 0;
    switch (rl_mode) {
    case RL_GROUP: {
        const station_t *x = i < rl_n ? radio_station(rl_idx[i]) : NULL;
        if (!x) break;
        snprintf(a, sizeof a, "%s", x->name);
        snprintf(b, sizeof b, "%s%s", x->qual[0], radio_is_fav(rl_idx[i]) ? tr(" · favori") : "");
        on = rl_idx[i] == playing_station();
        break;
    }
    case RL_EXPLORE: {
        static const char *const t[3][2] = {{N_("Les plus écoutées"), N_("Tous genres, tous pays")}, {N_("Par genre"), N_("Pop, jazz, électro…")}, {N_("Par pays"), N_("France, Belgique, Japon…")}};
        if (i < 3) { snprintf(a, sizeof a, "%s", tr(t[i][0])); snprintf(b, sizeof b, "%s", tr(t[i][1])); }
        break;
    }
    case RL_GENRES: if (i < NGENRES) snprintf(a, sizeof a, "%s", tr(GENRES[i].name)); break;
    case RL_COUNTRIES: if (i < NCOUNTRIES) snprintf(a, sizeof a, "%s", tr(COUNTRIES[i].name)); break;
    case RL_RESULTS: {
        rbst_t s;
        if (!rb_get(i, &s)) break;
        char id[44], br[16] = "";
        snprintf(id, sizeof id, "rb-%s", s.uuid);
        if (s.bitrate > 0 && strcasecmp(s.codec, "FLAC")) snprintf(br, sizeof br, " %d", s.bitrate);
        snprintf(a, sizeof a, "%s", s.name);
        snprintf(b, sizeof b, "%s%s%s%s%s", s.codec, br, s.cc[0] ? " · " : "", s.cc, radio_is_fav(radio_find(id)) ? tr(" · favori") : "");
        on = is_playing_uuid(s.uuid);
        break;
    }
    case RL_LIKED: {
        rtitle_t t;
        if (!radio_liked_get(i, &t)) break;
        snprintf(a, sizeof a, "%s", t.title);
        snprintf(b, sizeof b, "%s%s%s", t.artist, t.artist[0] ? " · " : "", t.station);
        when_text(c, sizeof c, t.at, 1);
        break;
    }
    case RL_HIST:
        if (i >= rl_hist_n) break;
        snprintf(a, sizeof a, "%s", rl_hist[i].title);
        snprintf(b, sizeof b, "%s%s", rl_hist[i].artist, radio_is_liked(rl_hist[i].artist, rl_hist[i].title) ? (rl_hist[i].artist[0] ? tr(" · repéré") : tr("repéré")) : "");
        when_text(c, sizeof c, rl_hist[i].at, 0);
        break;
    }
    row_set(v->row[slot], a, b, c, on);
}
static int rl_rz(vlist_t *v, int i)
{
    (void)v; (void)i;
    return rl_mode == RL_GROUP || rl_mode == RL_RESULTS || rl_mode == RL_LIKED || rl_mode == RL_HIST ? RZ_DOTS : RZ_NONE;
}
static int rl_thumb(vlist_t *v, int i, const char **p, const char **al, const char **ar)
{
    (void)v;
    static char tp[24];
    if (rl_mode == RL_EXPLORE) {                          /* most listened: star; genres and countries: icons of the library */
        static const char *const ic[3] = {"icon:12", "icon:5", "icon:0"};
        _Static_assert(ICON_N > 12, "icons.h a regenerer");
        if (i < 0 || i >= 3) return 0;
        *p = ic[i]; *al = *ar = "";
        return 40;
    }
    if (rl_mode != RL_GROUP || i >= rl_n) return 0;
    snprintf(tp, sizeof tp, "radio:%d", rl_idx[i]);
    *p = tp; *al = *ar = "";
    return 40;
}
static void rl_message(void)
{
    const char *m = "";
    if (rl_mode == RL_RESULTS) {
        int s = rb_state();
        m = s == RB_OFFLINE ? tr("Hors ligne\nToucher pour réessayer") :
            s == RB_ERR ? tr("L'annuaire ne répond pas\nToucher pour réessayer") : s == RB_OK && !rb_count() ? tr("Aucune station") : "";
    } else if (rl_mode == RL_LIKED && !radio_liked_n())
        m = tr("Aucun titre repéré\nTouche le cœur pendant une radio");
    else if (rl_mode == RL_HIST && !rl_hist_n) {
        const station_t *x = radio_station(rl_hist_st);
        m = x && x->group == RGRP_FRANCE ? tr("Cette station n'annonce pas ses titres") : tr("Aucun titre pour l'instant");
    }
    set_txt(rl_msg, m);
    vis(rl_msg, m[0] != 0);
    loader_show(rl_load, rl_mode == RL_RESULTS && rb_state() == RB_BUSY);
}
static void chips_refresh(void)
{
    theme_fill(rl_flac, rb.flac ? F_ACC : F_SFHI, 0);
    theme_text(rl_flac_t, rb.flac ? T_ON : T_TX);
    char b[32];
    if (!rb.kbps) snprintf(b, sizeof b, tr("Tous débits"));
    else snprintf(b, sizeof b, tr("%d kbit/s et plus"), KBPS[rb.kbps]);
    set_txt(rl_kbps_t, b);
    theme_fill(rl_kbps, rb.kbps && !rb.flac ? F_ACC : F_SFHI, 0);
    theme_text(rl_kbps_t, rb.flac ? T_TX2 : rb.kbps ? T_ON : T_TX);
}
/* what each source contains, shown under the title of its list (for those discovering the device) */
static const char *rl_describe(int mode, int group)
{
    if (mode == RL_EXPLORE)
        return tr("L'annuaire communautaire Radio Browser : des dizaines de milliers de radios du monde entier, classées par genre et par pays. "
               "Leur disponibilité peut varier.");
    switch (group) {
    case RGRP_PARADISE:
        return tr("Radio américaine sans publicité, financée par ses auditeurs. Un mélange éclectique choisi par des programmateurs, "
               "pas par un algorithme. Plusieurs chaînes en FLAC, sans perte.");
    case RGRP_FRANCE:
        return tr("Les radios publiques françaises : FIP et ses webradios par genre, France Musique (classique, jazz, baroque, opéra), "
               "France Inter, France Culture, franceinfo et Mouv'.");
    case RGRP_KEXP:
        return tr("Radio associative de Seattle (90,3 FM), référence de la scène indépendante : rock, hip-hop, électro et musiques du monde, "
               "avec des sessions live. Programmée par des DJ.");
    case RGRP_NTS:
        return tr("Radio née à Londres en 2011, en direct 24 h sur 24 sur deux chaînes : des DJ et des collectifs du monde entier, très éclectique. "
               "Le flux annonce l'émission en cours, pas chaque morceau.");
    }
    return "";
}
/* (re)builds the list of the current mode */
static void rl_show(int mode, int scroll)
{
    rl_mode = mode;
    char crumb[96] = "Radio", title[64] = "";
    int n = 0;
    switch (mode) {
    case RL_GROUP:
        rl_n = 0;
        for (int i = 0; i < radio_n() && rl_n < 64; i++)
            if (radio_station(i)->group == rl_group) { rl_idx[rl_n++] = i; radio_logo_request(i); }
        n = rl_n;
        snprintf(title, sizeof title, "%s", radio_group_name(rl_group));
        break;
    case RL_EXPLORE: n = 3; snprintf(title, sizeof title, tr("Explorer")); break;
    case RL_GENRES: n = NGENRES; snprintf(crumb, sizeof crumb, tr("Radio  ›  Explorer")); snprintf(title, sizeof title, tr("Genres")); break;
    case RL_COUNTRIES: n = NCOUNTRIES; snprintf(crumb, sizeof crumb, tr("Radio  ›  Explorer")); snprintf(title, sizeof title, tr("Pays")); break;
    case RL_RESULTS:
        n = rb_count();
        snprintf(crumb, sizeof crumb, tr("Radio  ›  Explorer%s"), rb.parent == RL_GENRES ? tr("  ›  Genres") : rb.parent == RL_COUNTRIES ? tr("  ›  Pays") : "");
        snprintf(title, sizeof title, "%s", rb.title);
        break;
    case RL_LIKED: n = radio_liked_n(); snprintf(title, sizeof title, tr("Repérés")); break;
    case RL_HIST: {
        const station_t *x = radio_station(rl_hist_st);
        rl_hist_n = radio_hist(rl_hist_st, rl_hist, (int)(sizeof rl_hist / sizeof rl_hist[0]));
        n = rl_hist_n;
        snprintf(crumb, sizeof crumb, tr("En lecture  ›  %s"), x ? x->name : "");
        snprintf(title, sizeof title, tr("Derniers titres"));
        break;
    }
    }
    int top = mode == RL_RESULTS ? 134 : 92;
    if (mode == RL_GROUP || mode == RL_EXPLORE) {         /* no small "Radio" at the top: the title, a description, then the list */
        crumb[0] = 0;
        lv_obj_set_y(rl_title, 38);
        set_txt(rl_desc, rl_describe(mode, rl_group));
        lv_obj_set_y(rl_desc, 38 + lv_font_get_line_height(f24) + 2);
        lv_obj_clear_flag(rl_desc, LV_OBJ_FLAG_HIDDEN);
        lv_obj_update_layout(rl_desc);
        top = 38 + lv_font_get_line_height(f24) + 2 + lv_obj_get_height(rl_desc) + 10;
    } else {
        lv_obj_set_y(rl_title, 56);
        lv_obj_add_flag(rl_desc, LV_OBJ_FLAG_HIDDEN);
    }
    set_txt(rl_crumb, crumb);
    set_txt(rl_title, title);
    vis(rl_flac, mode == RL_RESULTS); vis(rl_kbps, mode == RL_RESULTS);
    if (mode == RL_RESULTS) chips_refresh();
    lv_obj_set_pos(vr.obj, 0, top);
    lv_obj_set_size(vr.obj, SW, NAV_Y - top);
    lv_obj_update_layout(vr.obj);
    vl_reset(&vr, n, scroll);
    rl_message();
    go(scr_rlist);
}
static void rlist_open(int group) { rl_group = group; rl_show(RL_GROUP, 0); }
static void rb_run(void)
{
    rb_search(rb.tag, rb.cc, rb.flac, KBPS[rb.kbps]);
    rb_seen = rb_rev();
    rl_show(RL_RESULTS, 0);
}
static void rb_open(int parent, const char *tag, const char *cc, const char *title)
{
    rb.parent = parent;
    rb.scroll = lv_obj_get_scroll_y(vr.obj);
    snprintf(rb.tag, sizeof rb.tag, "%s", tag);
    snprintf(rb.cc, sizeof rb.cc, "%s", cc);
    snprintf(rb.title, sizeof rb.title, "%s", title);
    rb_run();
}
static void rl_back(void)
{
    switch (rl_mode) {
    case RL_GENRES: case RL_COUNTRIES: rl_show(RL_EXPLORE, 0); break;
    case RL_RESULTS: rb_cancel(); rl_show(rb.parent, rb.scroll); break;
    case RL_HIST: go(scr_np); break;
    default: go(scr_radio); break;
    }
}
/* directory result -> station of the application */
static int rb_station(int i)
{
    rbst_t s;
    if (!rb_get(i, &s)) return -1;
    return radio_add_external(s.uuid, s.name, s.url, s.codec, s.bitrate, playing_station());
}
static void title_sheet(const rtitle_t *t, int k)
{
    rl_sel = *t;
    rl_sel_k = k;
    int liked = radio_is_liked(t->artist, t->title);
    gc_t it[3] = {{IC_PLAY, tr("La station"), S_L_PLAY, 0, radio_find(t->sid) < 0},
                  {liked ? IC_RM : IC_ADD, liked ? tr("Retirer") : tr("Repérer"), liked ? S_L_DEL : S_L_ADD, 0, 0}};
    char sub[180];
    snprintf(sub, sizeof sub, "%s%s%s", t->artist, t->artist[0] ? " · " : "", t->station);
    sheet_open(t->title, sub, it, 2);
}
static void rl_click(vlist_t *v, int i)
{
    (void)v;
    rtitle_t t;
    switch (rl_mode) {
    case RL_GROUP: if (i < rl_n) station_play(rl_idx[i]); break;
    case RL_EXPLORE:
        if (i == 0) rb_open(RL_EXPLORE, "", "", tr("Les plus écoutées"));
        else rl_show(i == 1 ? RL_GENRES : RL_COUNTRIES, 0);
        break;
    case RL_GENRES: if (i < NGENRES) rb_open(RL_GENRES, GENRES[i].key, "", tr(GENRES[i].name)); break;
    case RL_COUNTRIES: if (i < NCOUNTRIES) rb_open(RL_COUNTRIES, "", COUNTRIES[i].key, tr(COUNTRIES[i].name)); break;
    case RL_RESULTS: station_play(rb_station(i)); break;
    case RL_LIKED: if (radio_liked_get(i, &t)) title_sheet(&t, i); break;
    case RL_HIST: if (i < rl_hist_n) title_sheet(&rl_hist[i], i); break;
    }
}
static void rl_act(vlist_t *v, int i, int which)
{
    if (rl_mode == RL_GROUP) { if (i < rl_n) station_sheet(rl_idx[i]); }
    else if (rl_mode == RL_RESULTS) station_sheet(rb_station(i));
    else if (rl_mode == RL_LIKED || rl_mode == RL_HIST) rl_click(v, i);
    (void)which;
}
static void title_act(int id)
{
    if (id == S_L_PLAY) { station_play(radio_find(rl_sel.sid)); return; }
    if (id == S_L_DEL && rl_mode == RL_LIKED) radio_liked_remove(rl_sel_k);
    else radio_like_toggle(radio_find(rl_sel.sid), rl_sel.artist, rl_sel.title);
    ui_toast(id == S_L_ADD ? tr("Ajouté aux Repérés") : tr("Retiré des Repérés"));
    if (rl_mode == RL_LIKED) rl_show(RL_LIKED, lv_obj_get_scroll_y(vr.obj));
    else vl_update(&vr, 1);
}
static void rl_msg_cb(lv_event_t *e)
{
    (void)e;
    if (rl_mode == RL_RESULTS && (rb_state() == RB_ERR || rb_state() == RB_OFFLINE)) rb_run();
}
/* answer of the directory, or new title while the list is being looked at */
static void rl_tick(void)
{
    if (rl_mode == RL_RESULTS) loader_show(rl_load, rb_state() == RB_BUSY);   /* when coming back to the screen */
    if (rl_mode == RL_RESULTS && rb_rev() != rb_seen) {
        rb_seen = rb_rev();
        vl_reset(&vr, rb_count(), 0);
        rl_message();
    }
    if (rl_mode == RL_HIST) {
        rtitle_t t[1];
        if (radio_hist(rl_hist_st, t, 1) == 1 && (!rl_hist_n || t[0].at != rl_hist[0].at || strcmp(t[0].title, rl_hist[0].title)))
            rl_show(RL_HIST, lv_obj_get_scroll_y(vr.obj));
    }
}

static lv_obj_t *chip(lv_obj_t *p, int x, int w, int id, lv_obj_t **label)
{
    lv_obj_t *b = tap(p, x, 92, w, 34, F_SFHI, 17, id);
    *label = lbt(b, f13, T_TX, 0, 9, w, CENTER, "");
    return b;
}
static void build_radio(void)
{
    scr_radio = new_screen();
    lv_obj_add_event_cb(scr_radio, gesture_cb, LV_EVENT_GESTURE, NULL);
    rad_sc = lv_obj_create(scr_radio);
    lv_obj_remove_style_all(rad_sc);
    lv_obj_set_pos(rad_sc, 0, SB_H);
    lv_obj_set_size(rad_sc, SW, NAV_Y - SB_H);
    lv_obj_add_flag(rad_sc, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_EVENT_BUBBLE);
    lv_obj_set_scroll_dir(rad_sc, LV_DIR_VER);
    lv_obj_set_scrollbar_mode(rad_sc, LV_SCROLLBAR_MODE_OFF);
    lv_obj_clear_flag(rad_sc, LV_OBJ_FLAG_SCROLL_ELASTIC);
    lv_obj_set_style_pad_bottom(rad_sc, 12, 0);
    rad_fhead = obj(rad_sc, 0, 64, SW, SEC_H);                                  /* no "Radio" title any more: the tab already says it */
    set_section(rad_fhead, -6, SI_HEAD, tr("Favoris"));
    rad_none = lbt(rad_sc, f13, T_TX2, 14, RAD_TOP + RT_Y0 + 20, SW - 28, CENTER, tr("Appui long sur une station pour l'épingler"));
    for (int k = 0; k < RADIO_FAV_MAX; k++) {
        lv_obj_t *b = obj(rad_sc, 12 + (k & 1) * (RT_PX + 24), RAD_TOP + RT_Y0 + k / 2 * RT_H, RT_PX, RT_H - 8);
        lv_obj_add_flag(b, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLL_CHAIN_VER | LV_OBJ_FLAG_EVENT_BUBBLE);
        theme_pressed(b, F_SFHI);
        lv_obj_add_event_cb(b, tile_cb, LV_EVENT_PRESSED, (void *)(intptr_t)k);
        lv_obj_add_event_cb(b, tile_cb, LV_EVENT_LONG_PRESSED, (void *)(intptr_t)k);
        lv_obj_add_event_cb(b, tile_cb, LV_EVENT_CLICKED, (void *)(intptr_t)k);
        tile[k].b = b;
        tile[k].st = -1;
        tile[k].ph = fbox(b, 0, 0, RT_PX, RT_PX, F_SFHI, 12);
        tile[k].ini = station_name_on(tile[k].ph, f20, RT_PX - 16);
        tile[k].img = lv_image_create(b);
        lv_obj_add_flag(tile[k].img, LV_OBJ_FLAG_HIDDEN);
        add_corners(b, 0, 0, RT_PX, RT_PX, &cm_tile, F_BG);
        tile[k].name = lbl(b, f16, T_TX, 2, RT_PX + 5, RT_PX - 4, LEFT);
        tile[k].sub = lbl(b, f13, T_TX2, 2, RT_PX + 27, RT_PX - 4, LEFT);
    }
    static const char *const src[4] = {"Radio Paradise", "Radio France", "KEXP", "NTS"};
    static const int ids[6] = {A_RAD_GRP0, A_RAD_GRP1, A_RAD_GRP2, A_RAD_GRP3, A_RAD_EXPLORE, A_RAD_LIKED};
    for (int k = 0; k < 6; k++) {
        int wide = k >= 4;
        lv_obj_t *r = tap(rad_sc, 12 + (k < 4 ? (k & 1) * 174 : 0), 0, wide ? 336 : 162, k == 4 ? 52 : 60, F_SF, k == 4 ? 26 : 14, ids[k]);
        lv_obj_add_flag(r, LV_OBJ_FLAG_SCROLL_CHAIN_VER | LV_OBJ_FLAG_EVENT_BUBBLE);
        rad_src[k] = r;
        if (k < 4) {                                 /* a group: logo, name, number of stations */
            fbox(r, 8, 12, RAD_LG, RAD_LG, F_SFHI, 8);
            rlg[k].img = lv_image_create(r);
            lv_obj_set_pos(rlg[k].img, 8, 12);
            vis(rlg[k].img, 0);
            add_corners(r, 8, 12, RAD_LG, RAD_LG, &cm_th, F_SF);
            int c = 0;
            for (int i = 0; i < radio_n(); i++) c += radio_station(i)->group == RAD_GROUPS[k];
            char b[32];
            snprintf(b, sizeof b, "%s", trc(c, "%d station", "%d stations"));
            lbt(r, f16, T_TX, 52, 9, 108, LEFT, src[k]);
            lbt(r, f13, T_TX2, 52, 34, 108, LEFT, b);
        } else if (k == 4) {                         /* "Explore" bar */
            static lv_image_dsc_t d;
            d.header.magic = LV_IMAGE_HEADER_MAGIC; d.header.cf = LV_COLOR_FORMAT_A8;
            d.header.w = SICON_PX; d.header.h = SICON_PX; d.header.stride = SICON_PX;
            d.data_size = SICON_PX * SICON_PX; d.data = SICON_DATA[SI_GLOBE];
            lv_obj_set_y(r, 8);
            lv_obj_set_style_border_width(r, 2, 0);
            rad_bar = r;
            rad_globe = lv_image_create(r);
            lv_image_set_src(rad_globe, &d);
            lv_obj_set_pos(rad_globe, 10, 9);
            lv_obj_set_style_image_recolor_opa(rad_globe, LV_OPA_COVER, 0);
            lbt(r, f16, T_TX, 50, 14, 250, LEFT, tr("Explorer les radios du monde"));
            ico(r, LV_SYMBOL_RIGHT, S14, T_ACC, 304, 0, 22, 48);
        } else {                                     /* "Marked" */
            lv_obj_t *h;
            heart(r, 14, 18, T_ACC, &h);
            lbt(r, f16, T_TX, 52, 9, 240, LEFT, tr("Repérés"));
            rad_nliked = lbt(r, f13, T_TX2, 52, 34, 240, LEFT, "");
            ico(r, LV_SYMBOL_RIGHT, S14, T_TX2, 306, 0, 22, 60);
        }
    }
    rad_head = obj(rad_sc, 0, 0, SW, SEC_H);
    set_section(rad_head, -4, SI_WIFI, tr("Stations"));
    build_nav(scr_radio, 2);

    scr_rlist = new_screen();
    lv_obj_add_event_cb(scr_rlist, gesture_cb, LV_EVENT_GESTURE, NULL);
    lv_obj_t *c = tap(scr_rlist, 0, SB_H, SW, 30, -1, 0, A_RAD_BACK);
    rl_crumb = lbl(c, f13, T_TX2, 12, 6, SW - 24, LEFT);
    rl_title = lbl(scr_rlist, f24, T_TX, 12, 56, SW - 24, LEFT);
    rl_desc = lbl(scr_rlist, f13, T_TX2, 12, 70, SW - 24, LEFT);
    lv_label_set_long_mode(rl_desc, LV_LABEL_LONG_WRAP);
    lv_obj_set_height(rl_desc, LV_SIZE_CONTENT);
    lv_obj_add_flag(rl_desc, LV_OBJ_FLAG_HIDDEN);
    rl_flac = chip(scr_rlist, 12, 124, A_RB_FLAC, &rl_flac_t);
    set_txt(rl_flac_t, tr("Sans perte"));
    rl_kbps = chip(scr_rlist, 144, 180, A_RB_KBPS, &rl_kbps_t);
    vr.thumb = rl_thumb;
    vr.center_solo = 1;
    vl_build(&vr, scr_rlist, 92, NAV_Y - 92, rl_fill, rl_click);
    vr.rz = rl_rz;
    vr.act = rl_act;
    rl_load = loader_build(scr_rlist, 226);
    rl_msg = lbt(scr_rlist, f16, T_TX2, 20, 220, SW - 40, CENTER, "");
    lv_label_set_long_mode(rl_msg, LV_LABEL_LONG_WRAP);
    lv_obj_set_height(rl_msg, LV_SIZE_CONTENT);          /* messages on two lines */
    lv_obj_add_flag(rl_msg, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_HIDDEN);
    lv_obj_set_ext_click_area(rl_msg, 30);
    lv_obj_add_event_cb(rl_msg, rl_msg_cb, LV_EVENT_CLICKED, NULL);
    build_nav(scr_rlist, 2);
}

/* ---- player screen: heart, last titles, sleep timer */
static lv_obj_t *n_like_b, *n_like_bg, *n_like_ic, *n_like_on, *n_tim;

static const char *like_artist(void) { return cur.rsong == 1 ? cur.artist : ""; }
static void like_refresh(void)
{
    int show = cur.radio && cur.rsong;
    vis(n_like_b, show);
    if (!show) return;
    int on = radio_is_liked(like_artist(), cur.title);
    vis(n_like_bg, on); vis(n_like_on, on); vis(n_like_ic, !on);
}
static void like_toggle(void)
{
    if (!cur.radio || !cur.rsong) return;
    int r = radio_like_toggle(cur.radio - 1, like_artist(), cur.title);
    ui_toast(r < 0 ? tr("Impossible d'enregistrer") : r ? tr("Ajouté aux Repérés") : tr("Retiré des Repérés"));
    like_refresh();
}
static int timer_left_s(void)
{
    double l = cur.sleep_at ? cur.sleep_at - mono() : 0;
    return l > 0 ? (int)(l + 0.999) : 0;
}
static void timer_refresh(void)
{
    static int shown = -1;                          /* called at each tick: redraw only if the value changes */
    char b[16] = "Zz";
    int s = timer_left_s();
    if ((s + 59) / 60 == shown) return;
    shown = (s + 59) / 60;
    if (s) snprintf(b, sizeof b, "%d′", (s + 59) / 60);
    set_txt(n_tim, b);
    theme_text(n_tim, s ? T_ACC : T_TX2);
}
static void timer_sheet(void)
{
    int s = timer_left_s();
    gc_t it[5] = {{"15", tr("minutes"), S_T15, 0, 0}, {"30", tr("minutes"), S_T30, 0, 0}, {"45", tr("minutes"), S_T45, 0, 0},
                  {"60", tr("minutes"), S_T60, 0, 0}, {IC_RM, tr("Désactiver"), S_TOFF, 0, !s}};
    char sub[80];
    if (s) snprintf(sub, sizeof sub, tr("Arrêt dans %d min"), (s + 59) / 60);
    else snprintf(sub, sizeof sub, tr("La lecture s'arrête en baissant le son"));
    sheet_open(tr("Minuterie de sommeil"), sub, it, 5);
}
static void timer_act(int id)
{
    int min = id == S_TOFF ? 0 : (id - S_T15 + 1) * 15;
    audio_set_timer(min * 60);
    char b[48];
    if (min) snprintf(b, sizeof b, tr("Arrêt dans %d min"), min); else snprintf(b, sizeof b, tr("Minuterie désactivée"));
    ui_toast(b);
}
static void np_list(void)                           /* radio: last titles of the station; otherwise the queue */
{
    if (!cur.radio) { go(scr_home); return; }
    rl_hist_st = cur.radio - 1;
    rl_show(RL_HIST, 0);
}
/* cover on radio: the one of the title (Radio Paradise), otherwise the picture of the station, otherwise its name on a coloured background */
static void radio_cover_show(void)
{
    int st = cur.radio - 1;
    const station_t *x = radio_station(st);
    if (!x) return;
    int ok = 0;
    if (cur.art[0]) {
        if (radio_art_ready(cur.art)) ok = rgb_read(radio_art_file(), (uint16_t *)cover_buf, COVER_PX);
        else if (app_screen_on()) { radio_art_request(cur.art); cover_wait = 1; }
    }
    if (!ok) {
        ok = logo_read(st, (uint16_t *)cover_buf, COVER_PX);
        if (!ok) radio_logo_request(st);
    }
    if (ok) {
        box_scale((const uint16_t *)cover_buf, COVER_PX, (uint16_t *)head_buf, HEAD_PX);
        box_scale((const uint16_t *)cover_buf, COVER_PX, (uint16_t *)mini_buf, MINI_PX);
        np_img_set();
        lv_image_set_src(h_img, &head_dsc); lv_obj_invalidate(h_img);
        lv_image_set_src(l_mini_img, &mini_dsc); lv_obj_invalidate(l_mini_img);
    }
    vis(n_img, ok); vis(h_img, ok); vis(l_mini_img, ok);
    set_txt(n_phname, x->name); set_txt(h_phname, x->name);
    lv_color_t c = station_color(st);
    lv_obj_set_style_bg_color(n_ph, c, 0); lv_obj_set_style_bg_color(h_ph, c, 0); lv_obj_set_style_bg_color(l_mini_ph, c, 0);
}
/* a live stream has no progress bar, no shuffle and no repeat: the state takes their place */
static void radio_mode_ui(void)
{
    static int was = -1;
    int on = cur.radio > 0;
    if (on != was) {
        was = on;
        lv_obj_t *loc[] = {n_slider, n_t0, n_t1, n_shuf_b, n_rep_b, h_slider, h_t0, h_t1, h_shuf_b, h_rep_b, n_phic, h_phic};
        for (unsigned i = 0; i < sizeof loc / sizeof loc[0]; i++) vis(loc[i], !on);
        vis(n_live, on); vis(h_live, on); vis(n_phname, on); vis(h_phname, on);
    }
    vis(h_local, on && cur.qlen > 0);
    like_refresh();
    timer_refresh();
    if (!on) return;
    set_txt(n_live, radio_state_text());
    set_txt(h_live, radio_state_text());
    char b[96];
    fmt_line(b, sizeof b, 0); set_txt(h_fmt, b);
    set_txt(n_fmt, b);
    lv_obj_clear_flag(n_fmt, LV_OBJ_FLAG_HIDDEN);
}

/* ====================================================================== state / timers */
static void times_set(lv_obj_t *t0, lv_obj_t *t1, uint32_t pos, uint32_t dur)
{
    char a[16], b[24] = "-";
    fmt_dur(a, sizeof a, pos);
    if (dur > pos) { char t[16]; fmt_dur(t, sizeof t, dur - pos); snprintf(b, sizeof b, "-%s", t); }
    set_txt(t0, a);
    set_txt(t1, b);
}
static void sb_refresh(void)
{
    lv_obj_t *act = lv_screen_active();
    if (act == scr_home || act == scr_np || !cur.title[0]) { lv_label_set_text(sb_mid, ""); return; }
    char b[330];
    snprintf(b, sizeof b, "%s%s%s", cur.title, cur.artist[0] ? " - " : "", cur.artist);
    set_txt(sb_mid, b);
}
static void refresh_state(int full)
{
    char b[96];
    static int mg_radio = -2; static char mg_path[400];          /* magic equalizer: track or station different from the last one seen */
    if (cur.radio != mg_radio || strcmp(mg_path, cur.path)) {
        mg_radio = cur.radio;
        snprintf(mg_path, sizeof mg_path, "%s", cur.path);
        eq_magic_track();
    }
    int newtrack = full || strcmp(cover_for, cur.path);
    if (newtrack) {
        const char *ti = cur.title[0] ? cur.title : "-";
        char sub[330];
        snprintf(sub, sizeof sub, "%s%s%s", cur.artist, cur.album[0] ? " - " : "", cur.album);
        set_txt(h_title, ti); set_txt(n_title, ti); set_txt(l_mini_title, cur.title[0] ? cur.title : tr("Aucune lecture"));
        set_txt(h_sub, sub); set_txt(n_sub, sub); set_txt(l_mini_sub, cur.artist);
        fmt_line(b, sizeof b, 0); set_txt(h_fmt, b);
        fmt_line(b, sizeof b, 1); set_txt(n_fmt, b);
        if (b[0]) lv_obj_clear_flag(n_fmt, LV_OBJ_FLAG_HIDDEN); else lv_obj_add_flag(n_fmt, LV_OBJ_FLAG_HIDDEN);
        cover_show();
        vl_update(&vl, 1);
        lyr_track();
    }
    queue_sync(0);
    cover_prefetch();                                     /* also when the queue changes (shuffle, addition) */
    if (!cur.radio && lib_is_online(cur.path)) {          /* network state: format line */
        fmt_line(b, sizeof b, 0); set_txt(h_fmt, b);
        fmt_line(b, sizeof b, 1); set_txt(n_fmt, b);
        lv_obj_clear_flag(n_fmt, LV_OBJ_FLAG_HIDDEN);
    }
    np_dl_refresh();
    np_fav_refresh();
    if (cur.radio) { if (newtrack) { q_refresh(0); vl_update(&vr, 1); } }
    else if (newtrack || q_shown != q_rev || vq.n != q_count()) { q_refresh(newtrack); q_shown = q_rev; if (newtrack) vl_update(&vr, 1); }
    radio_mode_ui();
    if (lv_screen_active() == scr_radio) radio_refresh();
    static char hist_last[400];
    if (cur.state == AS_PLAYING && !cur.radio && cur.path[0] && !lib_is_online(cur.path) && strcmp(hist_last, cur.path)) {
        snprintf(hist_last, sizeof hist_last, "%s", cur.path);
        rec_push(cur.path);
    }
    int pl = cur.state == AS_PLAYING;
    play_icon(h_play, pl, 2); play_icon(n_play, pl, 3); play_icon(lv_obj_get_child(l_mini_play, 0), pl, 2);
    set_toggle(n_shuf_b, n_shuf, cur.shuffle); set_toggle(h_shuf_b, h_shuf, cur.shuffle);
    set_toggle(n_rep_b, n_rep, cur.repeat); set_toggle(h_rep_b, h_rep, cur.repeat);
    const char *rs = cur.repeat == 2 ? LV_SYMBOL_LOOP "1" : LV_SYMBOL_LOOP;
    set_txt(n_rep, rs); set_txt(h_rep, rs);
    if (cur.err[0]) set_txt(n_fmt, tr(cur.err));
    sb_refresh();
}
static void tick_cb(lv_timer_t *t)
{
    (void)t;
    astatus_t s;
    audio_get_status(&s);
    unsigned prev = seen_rev;
    cur = s;
    fw_poll();
    if (lv_screen_active() == scr_dac) dac_refresh();
    int om = audio_out_msg();
    if (om) {
        ui_toast(om == 1 ? tr("Câble retiré : retour au casque") : om == 2 ? tr("Casque branché : retour au casque")
                 : om == 3 ? tr("Sortie ligne quittée : retour au casque") : tr("DSD128 et plus : prises casque seulement"));
        if (lv_screen_active() == scr_out) out_refresh();
        if (lv_screen_active() == scr_set) settings_refresh();
    }
    if (audio_bt_codec_fell()) { ui_toast(tr("Codec refusé par le casque : automatique")); if (lv_screen_active() == scr_bt) bt_status_refresh(); }
    if (s.rev != prev) { seen_rev = s.rev; refresh_state(0); }
    if (radio_logo_rev() != logo_seen) {             /* a station picture has just arrived */
        logo_seen = radio_logo_rev();
        if (cur.radio) cover_show();
        lv_obj_t *a = lv_screen_active();
        if (a == scr_radio) radio_refresh();
        else if (a == scr_rlist) vl_update(&vr, 1);
        else if (a == scr_home && cur.radio) vl_update(&vq, 1);
    }
    if (lv_screen_active() != scr_rlist) loader_show(rl_load, 0);
    jm_tick();
    if (lv_screen_active() == scr_search) sr_tick();
    if (lv_screen_active() == scr_radio) radio_poll();
    else if (lv_screen_active() == scr_rlist) rl_tick();
    else if (lv_screen_active() == scr_np) timer_refresh();
    {   /* ReplayGain gain changed during the track (setting): updates the format line */
        static float last_rg;
        if (s.rg_db - last_rg > 0.05f || last_rg - s.rg_db > 0.05f) {
            char b[96];
            last_rg = s.rg_db;
            fmt_line(b, sizeof b, 0); set_txt(h_fmt, b);
            fmt_line(b, sizeof b, 1); set_txt(n_fmt, b);
            if (b[0]) lv_obj_clear_flag(n_fmt, LV_OBJ_FLAG_HIDDEN); else lv_obj_add_flag(n_fmt, LV_OBJ_FLAG_HIDDEN);
        }
    }
    lv_obj_t *act = lv_screen_active();
    int per = s.dur_ms ? (int)((uint64_t)s.pos_ms * 1000 / s.dur_ms) : 0;
    if (act == scr_np && !seeking) { lv_slider_set_value(n_slider, per, LV_ANIM_OFF); times_set(n_t0, n_t1, s.pos_ms, s.dur_ms); lyr_tick(s.pos_ms); }
    else if (act == scr_home && !seeking) { lv_slider_set_value(h_slider, per, LV_ANIM_OFF); times_set(h_t0, h_t1, s.pos_ms, s.dur_ms); }
    else if (act == scr_lib) lv_bar_set_value(l_mini_bar, per, LV_ANIM_OFF);
    else if (act == scr_set) settings_refresh();
    m5_tick();
    sv_tick();
}
static void slider_cb(lv_event_t *e)
{
    lv_obj_t *sl = lv_event_get_target(e);
    lv_event_code_t c = lv_event_get_code(e);
    int home = sl == h_slider;
    if (c == LV_EVENT_PRESSED) seeking = 1;
    else if (c == LV_EVENT_VALUE_CHANGED)
        times_set(home ? h_t0 : n_t0, home ? h_t1 : n_t1, (uint32_t)((uint64_t)lv_slider_get_value(sl) * cur.dur_ms / 1000), cur.dur_ms);
    else if (c == LV_EVENT_RELEASED || c == LV_EVENT_PRESS_LOST) {
        if (seeking && cur.dur_ms) audio_seek_ms((uint32_t)((uint64_t)lv_slider_get_value(sl) * cur.dur_ms / 1000));
        seeking = 0;
    } else if (c == LV_EVENT_INDEV_RESET) seeking = 0;               /* slider hidden while it is held: the bar starts again */
}

/* ====================================================================== actions */
static void sr_leave(void);
static lv_obj_t *np_ret;                           /* screen from which playback was opened: the arrow goes back to it (otherwise the queue) */
static void np_back(void) { go(np_ret == scr_lib ? scr_lib : scr_home); }
static void screen_shown(lv_obj_t *scr);
static void go(lv_obj_t *scr)
{
    if (lv_screen_active() == scr) return;
    if (scr == scr_np) np_ret = lv_screen_active();
    if (lv_screen_active() == scr_search) sr_leave();
    lv_screen_load(scr);
    screen_shown(scr);
    m5_enter(scr);
}
static void screen_shown(lv_obj_t *scr)             /* the screen has just been shown: update what only follows on the screen */
{
    if (scr == scr_np || scr == scr_home) { seeking = 0; tick_cb(NULL); }
    if (scr == scr_set) { cache_measure(); settings_refresh(); }
    if (scr == scr_radio) radio_refresh();
    if (scr == scr_rlist) vl_update(&vr, 1);
    if (scr == scr_thm) thm_fill();
    if (scr == scr_rg) rg_refresh();
    if (scr == scr_eq) eq_refresh();
    if (scr == scr_flt) flt_refresh();
    if (scr == scr_out) out_refresh();
    if (scr == scr_rshow) rshow_refresh();
    sb_refresh();
}
static void act_cb(lv_event_t *e)
{
    int id = (int)(intptr_t)lv_event_get_user_data(e);
    if (id >= A_KEY0) { kb_press(id - A_KEY0); return; }
    if (sw_moved) return;                                         /* swipe started from a button */
    if (id >= A_AZ0) { az_jump(id - A_AZ0); return; }
    if (id >= A_SRC0 && id < A_SRC0 + SA_N) {
        if (id == A_SRC0 + SA_OPEN) { src_refresh(); go(scr_src); }
        else if (id == A_SRC0 + SA_NPFAV) fav_open();
        else src_act(id);
        return;
    }
    if (id >= A_PRE0 && id < A_PRE0 + EQ_NPRESETS) { eq_act(id); return; }
    if (id >= A_RG0 && id < A_RG0 + 3) { dsp_set_rg_mode(id - A_RG0); rg_refresh(); app_save_req(); return; }
    if (sv_act(id)) return;
    if (id < A_RG0 && m5_act(id)) { if (lv_screen_active() == scr_set) settings_refresh(); return; }
    switch (id) {
    case A_PREV: audio_prev(); break;
    case A_PLAY: audio_toggle(); break;
    case A_NEXT: audio_next(); break;
    case A_SHUF: audio_set_shuffle(!cur.shuffle); break;
    case A_REP: audio_set_repeat((cur.repeat + 1) % 3); break;
    case A_TO_HOME: go(scr_home); break;
    case A_NP_BACK: np_back(); break;
    case A_TO_NP: go(scr_np); break;
    case A_NAV_LIB:                                 /* already in the library: the tab goes back */
        if (lv_screen_active() != scr_lib) go(scr_lib);
        else if (az_open) az_close();
        else if (depth) pop();
        else lv_obj_scroll_to_y(vl.obj, 0, LV_ANIM_ON);
        break;
    case A_NAV_SEARCH: search_open(); break;
    case A_NAV_RADIO:                               /* same in the radios */
        if (lv_screen_active() == scr_rlist && rl_mode != RL_HIST) rl_back();
        else if (lv_screen_active() == scr_radio) lv_obj_scroll_to_y(rad_sc, 0, LV_ANIM_ON);
        else go(scr_radio);
        break;
    case A_RAD_BACK: rl_back(); break;
    case A_RAD_EXPLORE: rl_show(RL_EXPLORE, 0); break;
    case A_RAD_LIKED: rl_show(RL_LIKED, 0); break;
    case A_RB_FLAC: rb.flac = !rb.flac; rb_run(); break;
    case A_RB_KBPS: if (!rb.flac) { rb.kbps = (rb.kbps + 1) % (int)(sizeof KBPS / sizeof KBPS[0]); rb_run(); } break;
    case A_NP_LIST: np_list(); break;
    case A_LIKE: like_toggle(); break;
    case A_TIMER: timer_sheet(); break;
    case A_RESUME: app_set_resume(!app_get_resume()); break;
    case A_RQ_OPEN: quality_sheet(); break;
    case A_RSHOW_OPEN: go(scr_rshow); break;
    case A_LANG_OPEN: go(scr_lang); break;
    case A_LANG0 ... A_LANG_LAST: app_set_lang(id - A_LANG0); break;
    case A_RSHOW0: case A_RSHOW1: case A_RSHOW2: case A_RSHOW3: case A_RSHOW4: rshow_toggle(id - A_RSHOW0); break;
    case A_NB_M: case A_NB_P: app_set_nbuf(step_of(NBUF_STEPS, 6, app_get_nbuf(), id == A_NB_P ? 1 : -1)); break;
    case A_CC_M: case A_CC_P: app_set_covmax(step_of(CCMAX_STEPS, 5, app_get_covmax(), id == A_CC_P ? 1 : -1)); cache_measure(); break;
    case A_CC_CLEAR: cache_clear_act(); break;
    case A_DL_DIR: { char d[64]; app_get_dldir(d, sizeof d); name_open(NM_DLDIR, d); break; }
    case A_RAD_GRP0: case A_RAD_GRP1: case A_RAD_GRP2: case A_RAD_GRP3: rlist_open(RAD_GROUPS[id - A_RAD_GRP0]); break;
    case A_RAD_LEAVE: audio_radio_leave(); break;
    case A_SR_FIELD: sr_set_kb(1); break;
    case A_SR_CLEAR: sq[0] = 0; sr_changed(); sr_set_kb(1); break;
    case A_PLAYALL: play_all_page(); break;
    case A_JM_DL: jm_dl_page(); break;
    case A_JM_SORT: jm_sort_page(); break;
    case A_NP_DL: np_dl(); break;
    case A_EQ_MAGIC: eq_magic_act(); break;
    case A_LYRICS: lyr_toggle(); break;
    case A_ED_DONE: ed_done(); break;
    case A_ED_MENU: ed_menu(); break;
    case A_PL_NEW: cx_clear(); name_open(NM_NEW, ""); break;
    case A_PL_MENU: pl_menu(); break;
    case A_NM_OK: nm_commit(); break;
    case A_NM_CANCEL: cx_clear(); go(nm_ret); break;
    case A_NAV_SET: go(scr_set); break;
    case A_BACK: pop(); break;
    case A_AZ: if (az_open) az_close(); else az_show(); break;
    case A_THE:
        lib_set_skip_the(!lib_get_skip_the());
        if (lib) lib_rebuild_views(lib);
        memset(tab_scroll, 0, sizeof tab_scroll);
        set_root(0);
        app_save_req();
        break;
    case A_CAP_M: app_set_cap(cur.att_cap + 5 > 200 ? 200 : cur.att_cap + 5); break;
    case A_CAP_P: app_set_cap(cur.att_cap - 5 < 0 ? 0 : cur.att_cap - 5); break;
    case A_SL_M: case A_SL_P: {
        static const int steps[] = {0, 2, 5, 10, 15, 30};
        int sm = app_get_sleep_min(), k = 0, n = (int)(sizeof steps / sizeof steps[0]);
        for (int i = 0; i < n; i++) if (steps[i] <= sm) k = i;
        k += id == A_SL_P ? 1 : -1;
        if (k < 0) k = 0;
        if (k >= n) k = n - 1;
        app_set_sleep_min(steps[k]);
        break;
    }
    case A_PO_M: case A_PO_P: {
        static const int steps[] = {0, 10, 20, 30, 60, 120};
        int m = app_get_auto_off(), k = 0, n = (int)(sizeof steps / sizeof steps[0]);
        for (int i = 0; i < n; i++) if (steps[i] <= m) k = i;
        k += id == A_PO_P ? 1 : -1;
        app_set_auto_off(steps[k < 0 ? 0 : k >= n ? n - 1 : k]);
        break;
    }
    case A_RESCAN: app_rescan(); break;
    case A_THEME_OPEN: go(scr_thm); break;
    case A_ABOUT: go(scr_about); break;
    case A_RG_OPEN: go(scr_rg); break;
    case A_EQ_OPEN: go(scr_eq); break;
    case A_FLT_OPEN: go(scr_flt); break;
    case A_FLT0: case A_FLT1: case A_FLT2: audio_set_filter(id - A_FLT0); app_save_req(); flt_refresh(); break;
    case A_OUT_OPEN: go(scr_out); break;
    case A_GAIN: audio_set_gain((audio_get_gain() + 1) % VG_N); app_save_req(); break;
    case A_OUT0: case A_OUT1: case A_OUT2: out_ask(id - A_OUT0); break;
    case A_EQ_TOG: case A_EQ_RESET: eq_act(id); break;
    case A_SET_BACK: go(scr_set); break;
    case A_USB_STORAGE: app_usb_choice(1); break;
    case A_USB_IGNORE: app_usb_choice(0); break;
    case A_USB_DAC: app_usb_choice(2); break;
    case A_DAC_QUIT: app_dac_quit(); break;
    }
    if (lv_screen_active() == scr_set) settings_refresh();
}
/* swipe down from the top bar or the player: player view. Own detection (distance only, no minimum speed
 * like the LVGL gesture): 36 px down, more vertical than horizontal, as soon as the finger has covered them */
static void topdrag_cb(lv_event_t *e)
{
    static lv_point_t p0; static int armed;
    lv_event_code_t c = lv_event_get_code(e);
    lv_indev_t *in = lv_indev_active();
    if (!in) return;
    lv_point_t p;
    lv_indev_get_point(in, &p);
    if (c == LV_EVENT_PRESSED) { p0 = p; armed = 1; return; }
    if (c == LV_EVENT_RELEASED || c == LV_EVENT_PRESS_LOST) { armed = 0; return; }
    if (c != LV_EVENT_PRESSING || !armed) return;
    int dx = p.x - p0.x, dy = p.y - p0.y;
    lv_obj_t *a = lv_screen_active();
    if (dy < 36 || dy < 2 * (dx < 0 ? -dx : dx)) return;
    armed = 0;
    if (a == scr_np || a == scr_usb || a == scr_dac || (scr_chg && a == scr_chg)) return;
    if (!cur.path[0] && cur.radio <= 0) { ui_toast(tr("Rien en lecture")); return; }
    swipe_lock();
    go(scr_np);
}
static void gesture_cb(lv_event_t *e)
{
    if (lv_indev_get_gesture_dir(lv_indev_active()) != LV_DIR_RIGHT) return;
    swipe_lock();
    lv_obj_t *s = lv_event_get_current_target(e);
    if (s == scr_lib) { if (az_open) az_close(); else if (depth) pop(); else go(scr_home); }
    else if (s == scr_np) np_back();
    else if (s == scr_set || s == scr_radio) go(scr_home);
    else if (s == scr_rlist) rl_back();
    else if (s == scr_thm) thm_back();
    else if (s == scr_ted) ted_cancel();
    else if (s == scr_rg || s == scr_flt || s == scr_out || s == scr_eq || s == scr_wf || s == scr_clk || s == scr_about || s == scr_src || s == scr_rshow || s == scr_lang || s == scr_svs) go(scr_set);
    else if (s == scr_svl) go(scr_svs);
    else if (s == scr_tz || s == scr_man) go(scr_clk);
    else if (s == scr_bt) go(scr_set);
    else if (s == scr_wpw) go(scr_wf);
    else if (s == scr_search) { if (sr_kb_on) sr_set_kb(0); else go(scr_home); }
    else if (s == scr_name) { cx_clear(); go(nm_ret); }
    else if (s == scr_edit) ed_done();
}

/* ====================================================================== construction */
static lv_obj_t *magnifier(lv_obj_t *p, int cx, int cy, int role)
{
    fbox(p, cx - 9, cy - 9, 14, 14, role, LV_RADIUS_CIRCLE);
    fbox(p, cx - 7, cy - 7, 10, 10, F_SF, LV_RADIUS_CIRCLE);
    lv_obj_t *h = fbox(p, cx + 2, cy + 2, 3, 8, role, 1);
    lv_obj_set_style_transform_pivot_x(h, 1, 0); lv_obj_set_style_transform_pivot_y(h, 0, 0);
    lv_obj_set_style_transform_rotation(h, -450, 0);
    return h;
}
/* antenna: a dot and two pairs of waves, as strokes (same size as the neighbouring glyphs) */
static void antenna(lv_obj_t *p, int cx, int cy, int on)
{
    static const pt_t r1[] = {{16, 8}, {17, 10}, {18, 12}, {17, 14}, {16, 16}};
    static const pt_t r2[] = {{19, 4}, {21, 8}, {22, 12}, {21, 16}, {19, 20}};
    static const pt_t l1[] = {{8, 8}, {7, 10}, {6, 12}, {7, 14}, {8, 16}};
    static const pt_t l2[] = {{5, 4}, {3, 8}, {2, 12}, {3, 16}, {5, 20}};
    int role = on ? T_ACC : T_TX2;
    lv_obj_t *b = obj(p, cx - 12, cy - 12, 24, 24);
    poly(b, r1, 5, 2, role); poly(b, r2, 5, 2, role); poly(b, l1, 5, 2, role); poly(b, l2, 5, 2, role);
    fbox(b, 9, 9, 6, 6, on ? F_ACC : F_TX2, LV_RADIUS_CIRCLE);
}
/* bottom bar: icons only (20 px), 4 equal columns; the active tab has the accent colour and a line */
static void build_nav(lv_obj_t *s, int act)
{
    fbox(s, 0, NAV_Y, SW, SH - NAV_Y, F_SF, 0);
    fbox(s, 0, NAV_Y, SW, 1, F_SEP, 0);
    static const char *ic[4] = {LV_SYMBOL_AUDIO, "", "", LV_SYMBOL_SETTINGS};
    static const int ids[4] = {A_NAV_LIB, A_NAV_SEARCH, A_NAV_RADIO, A_NAV_SET};
    int h = SH - NAV_Y, w = SW / 4;
    static const int POS[4] = {0, 2, 1, 3};           /* place of each tab: library, radio, search, settings */
    for (int i = 0; i < 4; i++) {
        int on = i == act, fill = on ? F_ACC : F_TX2;
        lv_obj_t *t = tap(s, POS[i] * w, NAV_Y, w, h, -1, 0, ids[i]);
        if (i == 1) {                                  /* magnifier */
            int cx = w / 2, cy = h / 2;
            fbox(t, cx - 11, cy - 11, 18, 18, fill, LV_RADIUS_CIRCLE);
            fbox(t, cx - 8, cy - 8, 12, 12, F_SF, LV_RADIUS_CIRCLE);
            lv_obj_t *k = fbox(t, cx + 3, cy + 3, 4, 11, fill, 2);
            lv_obj_set_style_transform_pivot_x(k, 2, 0); lv_obj_set_style_transform_pivot_y(k, 0, 0);
            lv_obj_set_style_transform_rotation(k, -450, 0);
        } else if (i == 2)
            antenna(t, w / 2, h / 2, on);
        else
            ico(t, ic[i], S20, on ? T_ACC : T_TX2, 0, 0, w, h);
        if (on) fbox(t, w / 2 - 18, h - 5, 36, 3, F_ACC, 1);
    }
}
static void build_sbar(void)
{
    lv_obj_t *top = lv_layer_top();
    lv_obj_t *bg = sb_bg = fbox(top, 0, 0, SW, SB_H, F_BG, 0);
    lv_obj_add_flag(bg, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(bg, topdrag_cb, LV_EVENT_ALL, NULL);                 /* swipe down from the top bar: player view */
    sb_clk = lbl(bg, f13, T_TX2, 10, 5, 70, LEFT);
    sb_wf = ico(bg, LV_SYMBOL_WIFI, S14, T_TX2, SW - 90, 4, 20, 20);
    lv_obj_add_flag(sb_wf, LV_OBJ_FLAG_HIDDEN);
    sb_bt = ico(bg, LV_SYMBOL_BLUETOOTH, S14, T_ACC, SW - 112, 4, 20, 20);
    lv_obj_add_flag(sb_bt, LV_OBJ_FLAG_HIDDEN);
    sb_mid = lbl(bg, f13, T_ACC, 92, 5, SW - 184, CENTER);        /* centred, accent colour (design) */
    sb_pct = lbl(bg, f13, T_TX2, SW - 92, 5, 66, RIGHT);
    sb_ico = ico(bg, LV_SYMBOL_BATTERY_FULL, S14, T_TX2, SW - 26, 4, 22, 20);
}

static void build_home(void)
{
    scr_home = new_screen();
    lv_obj_t *head = tap(scr_home, 0, SB_H, SW, 160, F_SF, 0, A_TO_NP);
    h_ph = fbox(head, 12, 10, HEAD_PX, HEAD_PX, F_SFHI, 10);
    h_phic = ico(head, LV_SYMBOL_AUDIO, S28, T_TX2, 12, 10, HEAD_PX, HEAD_PX);
    h_phname = station_name_on(h_ph, f16, HEAD_PX - 12);
    h_img = lv_image_create(head);
    lv_obj_set_pos(h_img, 12, 10);
    lv_obj_add_flag(h_img, LV_OBJ_FLAG_HIDDEN);
    add_corners(head, 12, 10, HEAD_PX, HEAD_PX, &cm_head, F_SF);
    h_title = lbl(head, f20, T_TX, 132, 8, 216, LEFT);
    h_sub = lbl(head, f13, T_TX2, 132, 34, 216, LEFT);
    h_fmt = lbl(head, f13, T_ACC, 132, 54, 216, LEFT);
    lv_obj_t *b;
    b = tap(head, 132, 72, 52, 48, -1, 24, A_PREV); ico(b, LV_SYMBOL_PREV, S20, T_TX, 0, 0, 52, 48);
    b = tap(head, 196, 70, 52, 52, F_ACC, 26, A_PLAY); h_play = ico(b, LV_SYMBOL_PLAY, S20, T_ON, 0, 0, 52, 52);
    b = tap(head, 260, 72, 52, 48, -1, 24, A_NEXT); ico(b, LV_SYMBOL_NEXT, S20, T_TX, 0, 0, 52, 48);
    h_slider = mk_slider(head, 12, 130, 336, 4, 0);
    lv_obj_add_event_cb(h_slider, slider_cb, LV_EVENT_ALL, NULL);
    h_t0 = lbl(head, f13, T_TX2, 12, 137, 80, LEFT);
    h_t1 = lbl(head, f13, T_TX2, 268, 137, 80, RIGHT);
    h_live = lbl(head, f13, T_ACC, 12, 133, 336, CENTER);
    lv_obj_add_flag(h_live, LV_OBJ_FLAG_HIDDEN);
    h_hdr = lbl(scr_home, f13, T_TX2, 12, 203, 236, LEFT);
    h_shuf_b = tap(scr_home, 252, 188, 48, 48, -1, 24, A_SHUF); h_shuf = ico(h_shuf_b, LV_SYMBOL_SHUFFLE, S14, T_TX2, 0, 0, 48, 48);
    h_rep_b = tap(scr_home, 300, 188, 48, 48, -1, 24, A_REP); h_rep = ico(h_rep_b, LV_SYMBOL_LOOP, S14, T_TX2, 0, 0, 48, 48);
    h_local = tap(scr_home, SW - 12 - 120, 193, 120, 38, F_SF, 19, A_RAD_LEAVE);     /* during a radio */
    ico(h_local, tr("Ma musique"), f13, T_TX, 0, 0, 120, 38);
    lv_obj_add_flag(h_local, LV_OBJ_FLAG_HIDDEN);
    vq.thumb = q_thumb;
    vl_build(&vq, scr_home, 238, NAV_Y - 238, q_fill, q_click);
    vq.rz = q_rz;
    vq.act = q_act;
    build_nav(scr_home, -1);
}

static void build_lib(void)
{
    scr_lib = new_screen();
    lv_obj_add_event_cb(scr_lib, gesture_cb, LV_EVENT_GESTURE, NULL);
    lv_obj_t *mini = tap(scr_lib, 0, SB_H, SW, 52, F_SF, 0, A_TO_NP);
    lv_obj_add_event_cb(mini, topdrag_cb, LV_EVENT_ALL, NULL);              /* swipe down: player view */
    l_mini_bar = lv_bar_create(mini);
    lv_obj_remove_style_all(l_mini_bar);
    lv_obj_set_pos(l_mini_bar, 0, 0);
    lv_obj_set_size(l_mini_bar, SW, 3);
    lv_bar_set_range(l_mini_bar, 0, 1000);
    theme_fill(l_mini_bar, F_SEP, LV_PART_MAIN);
    theme_fill(l_mini_bar, F_ACC, LV_PART_INDICATOR);
    l_mini_ph = fbox(mini, 10, 6, MINI_PX, MINI_PX, F_SFHI, 7);
    l_mini_img = lv_image_create(mini);
    lv_obj_set_pos(l_mini_img, 10, 6);
    lv_obj_add_flag(l_mini_img, LV_OBJ_FLAG_HIDDEN);
    add_corners(mini, 10, 6, MINI_PX, MINI_PX, &cm_mini, F_SF);
    l_mini_title = lbl(mini, f16, T_TX, 60, 5, 226, LEFT);
    l_mini_sub = lbl(mini, f13, T_TX2, 60, 27, 226, LEFT);
    lv_label_set_text(l_mini_title, tr("Aucune lecture"));
    lv_obj_t *b = tap(mini, 296, 2, 52, 48, F_SFHI, 24, A_PLAY);
    l_mini_play = b;
    ico(b, LV_SYMBOL_PLAY, S20, T_TX, 0, 0, 52, 48);
    /* header of the pages (design B2): breadcrumb (touch = go up one level), large title, subtitle */
    l_back = tap(scr_lib, 0, 84, 56, 48, -1, 24, A_BACK);
    lv_obj_add_flag(l_back, LV_OBJ_FLAG_HIDDEN);                 /* no arrow any more: the breadcrumb and the right swipe go up */
    l_crumb_t = tap(scr_lib, 0, 84, SW, 30, -1, 0, A_BACK);
    l_crumb = lbl(l_crumb_t, f13, T_TX2, 12, 6, SW - 24, LEFT);
    l_title = lbl(scr_lib, f24, T_TX, 12, 108, SW - 24, LEFT);
    l_sub = lbl(scr_lib, f13, T_TX2, 12, 140, SW - 24, LEFT);
    l_az_btn = tap(scr_lib, SW - 76, 84, 64, 48, F_SF, 24, A_AZ);
    ico(l_az_btn, "A–Z", f16, T_TX, 0, 0, 64, 48);
    /* design B2: "Play all" (accent pill); playlists: "+" ring; open playlist: "Play all" + "···" ring */
    l_all_btn = tap(scr_lib, SW - 12 - 104, 88, 104, 40, F_ACC, 20, A_PLAYALL);
    ico(l_all_btn, tr("Tout lire"), f16, T_ON, 0, 0, 104, 40);
    lv_obj_t *pb = ring_btn(scr_lib, SW - 12 - 48, 84, IC_ADD, f24, act_cb, (void *)(intptr_t)A_PL_NEW);
    l_plus_btn = lv_obj_get_parent(pb);
    pb = ring_btn(scr_lib, SW - 12 - 104 - 8 - 48, 84, "···", f20, act_cb, (void *)(intptr_t)A_PL_MENU);
    l_menu_btn = lv_obj_get_parent(pb);
    lv_obj_add_flag(l_all_btn, LV_OBJ_FLAG_HIDDEN);
    lv_obj_add_flag(l_plus_btn, LV_OBJ_FLAG_HIDDEN);
    lv_obj_add_flag(l_menu_btn, LV_OBJ_FLAG_HIDDEN);
    vl_build(&vl, scr_lib, LIB_TOP0, NAV_Y - LIB_TOP0, lib_fill, lib_click);
    vl.rz = lib_rz;
    vl.thumb = lib_thumb;
    vl.act = lib_act;
    l_empty = lbl(scr_lib, f16, T_TX2, 20, LIB_TOP0 + 100, SW - 40, CENTER);
    lv_label_set_long_mode(l_empty, LV_LABEL_LONG_WRAP);
    lv_obj_set_height(l_empty, 50);
    jm_build();
    str_build();
    /* A–Z grid: 6 columns, keys 52x54 */
    static char lt[27][2];
    l_az = fbox(scr_lib, 0, LIB_TOP0, SW, NAV_Y - LIB_TOP0, F_BG, 0);
    lv_obj_add_flag(l_az, LV_OBJ_FLAG_CLICKABLE);
    for (int k = 0; k < 27; k++) {
        lt[k][0] = k ? 'A' + k - 1 : '#';
        lv_obj_t *t = tap(l_az, 12 + (k % 6) * 56, 4 + (k / 6) * 52, 52, 48, F_SF, 12, A_AZ0 + k);
        l_az_lbl[k] = ico(t, lt[k], f20, T_TX, 0, 0, 52, 48);
    }
    lv_obj_add_flag(l_az, LV_OBJ_FLAG_HIDDEN);
    build_nav(scr_lib, 0);
}

static void build_np(void)
{
    scr_np = new_screen();
    lv_obj_add_event_cb(scr_np, gesture_cb, LV_EVENT_GESTURE, NULL);
    /* arrow and menu on the line of the cover (no screen title any more) */
    lv_obj_t *b = tap(scr_np, 0, SB_H, 52, 48, -1, 24, A_NP_BACK);
    ico(b, LV_SYMBOL_DOWN, S20, T_TX, 0, 0, 52, 48);
    b = tap(scr_np, SW - 52, SB_H, 52, 48, -1, 24, A_NP_LIST);
    ico(b, LV_SYMBOL_LIST, S20, T_TX, 0, 0, 52, 48);
    b = tap(scr_np, SW - 52, SB_H + 52, 52, 48, -1, 24, A_TIMER);
    n_tim = lbt(b, f16, T_TX2, 0, 15, 52, CENTER, "Zz");
    /* magic equalizer: turns the equalizer on or off by itself from the genre of the track (solid star on an accent disc = active) */
    n_mg = tap(scr_np, SW - 52, SB_H + 104, 52, 48, -1, 24, A_EQ_MAGIC);
    n_mg_bg = fbox(n_mg, 6, 4, 40, 40, F_ACC, LV_RADIUS_CIRCLE);
    {
        static const pt_t sp[] = {{12, 2.5f}, {14.6f, 9.4f}, {21.5f, 12}, {14.6f, 14.6f}, {12, 21.5f}, {9.4f, 14.6f}, {2.5f, 12}, {9.4f, 9.4f}, {12, 2.5f}};
        for (int k = 0; k < 2; k++) {
            lv_obj_t *o = obj(n_mg, 14, 12, 24, 24);
            lv_obj_t *l = lv_line_create(o);
            lv_obj_remove_style_all(l);
            lv_obj_set_size(l, 24, 24);
            lv_obj_clear_flag(l, LV_OBJ_FLAG_CLICKABLE);
            lv_obj_set_style_line_width(l, 2, 0);
            lv_obj_set_style_line_rounded(l, 1, 0);
            lv_line_set_points(l, sp, 9);
            theme_text(l, k ? T_ON : T_TX2);
            if (k) n_mg_on = o; else n_mg_off = o;
        }
    }
    /* lyrics: shows the lyrics of the tag over the cover (accent disc = shown; faded icon = the track has none).
     * Icon: three lines of text and a quaver; colours set by lyr_btn_refresh */
    n_ly = tap(scr_np, SW - 52, SB_H + 156, 52, 48, -1, 24, A_LYRICS);
    n_ly_bg = fbox(n_ly, 6, 4, 40, 40, F_ACC, LV_RADIUS_CIRCLE);
    lv_obj_add_flag(n_ly_bg, LV_OBJ_FLAG_HIDDEN);
    {
        static const pt_t lb1[] = {{3, 5}, {14, 5}}, lb2[] = {{3, 10}, {14, 10}}, lb3[] = {{3, 15}, {10, 15}};
        static const pt_t lst[] = {{23, 7}, {20, 4}, {20, 18}}, lhd[] = {{16, 18}, {18, 18}};
        n_ly_ic = obj(n_ly, 14, 12, 24, 24);
        poly(n_ly_ic, lb1, 2, 2, T_TX); poly(n_ly_ic, lb2, 2, 2, T_TX); poly(n_ly_ic, lb3, 2, 2, T_TX);
        poly(n_ly_ic, lst, 3, 2, T_TX); poly(n_ly_ic, lhd, 2, 5, T_TX);
    }
    lv_obj_add_flag(n_ly, LV_OBJ_FLAG_HIDDEN);                       /* shown by lyr_track (local tracks only) */
    n_dl = tap(scr_np, 0, SB_H + 104, 52, 48, -1, 24, A_NP_DL);        /* below the heart; moves up to its place if there is none */
    n_dl_t = ico(n_dl, LV_SYMBOL_DOWNLOAD, S20, T_TX2, 0, 0, 52, 48);
    lv_obj_add_flag(n_dl, LV_OBJ_FLAG_HIDDEN);
    n_fav = tap(scr_np, 0, SB_H + 52, 52, 48, -1, 24, A_SRC0 + SA_NPFAV);         /* put the track into a playlist (ui_fav.inc) */
    n_fav_bg = fbox(n_fav, 6, 4, 40, 40, F_ACC, LV_RADIUS_CIRCLE);
    heart(n_fav, 14, 12, T_TX2, &n_fav_ic);
    heart(n_fav, 14, 12, T_ON, &n_fav_on);
    lv_obj_add_flag(n_fav, LV_OBJ_FLAG_HIDDEN);
    const int cy = SB_H + 4;                                    /* top of the cover */
    n_ph = fbox(scr_np, 56, cy, COVER_PX, COVER_PX, F_SFHI, 14);
    n_phic = ico(scr_np, LV_SYMBOL_AUDIO, S28, T_TX2, 56, cy, COVER_PX, COVER_PX);
    n_phname = station_name_on(n_ph, f24, COVER_PX - 24);
    n_img = lv_image_create(scr_np);
    lv_obj_set_pos(n_img, 56, cy);
    lv_obj_add_flag(n_img, LV_OBJ_FLAG_HIDDEN);
    add_corners(scr_np, 56, cy, COVER_PX, COVER_PX, &cm_np, F_BG);
    n_title = lbl(scr_np, f24, T_TX, 12, 292, 336, CENTER);
    n_sub = lbl(scr_np, f16, T_TX2, 12, 326, 336, CENTER);
    n_fmt = lv_label_create(scr_np);
    lv_obj_remove_style_all(n_fmt);
    lv_obj_set_style_text_font(n_fmt, f13, 0);
    theme_text(n_fmt, T_TX2);
    theme_fill(n_fmt, F_SFHI, 0);
    lv_obj_set_style_radius(n_fmt, 10, 0);
    lv_obj_set_style_pad_hor(n_fmt, 10, 0);
    lv_obj_set_style_pad_ver(n_fmt, 2, 0);
    lv_label_set_text(n_fmt, "");
    lv_obj_align(n_fmt, LV_ALIGN_TOP_MID, 0, 358);
    n_t0 = lbl(scr_np, f13, T_TX2, 8, 394, 44, RIGHT);
    n_slider = mk_slider(scr_np, 60, 400, 240, 6, 1);
    lv_obj_add_event_cb(n_slider, slider_cb, LV_EVENT_ALL, NULL);
    n_t1 = lbl(scr_np, f13, T_TX2, 308, 394, 48, LEFT);
    n_live = lbl(scr_np, f13, T_ACC, 12, 394, 336, CENTER);
    lv_obj_add_flag(n_live, LV_OBJ_FLAG_HIDDEN);
    static const int cx[5] = {36, 108, 180, 252, 324};
    const int by = 420;
    n_shuf_b = tap(scr_np, cx[0] - 24, by, 48, 56, -1, 16, A_SHUF); n_shuf = ico(n_shuf_b, LV_SYMBOL_SHUFFLE, S20, T_TX2, 0, 0, 48, 56);
    b = tap(scr_np, cx[1] - 24, by, 48, 56, -1, 16, A_PREV); ico(b, LV_SYMBOL_PREV, S28, T_TX, 0, 0, 48, 56);
    b = tap(scr_np, cx[2] - 28, by, 56, 56, F_ACC, 28, A_PLAY); n_play = ico(b, LV_SYMBOL_PLAY, S28, T_ON, 0, 0, 56, 56);
    b = tap(scr_np, cx[3] - 24, by, 48, 56, -1, 16, A_NEXT); ico(b, LV_SYMBOL_NEXT, S28, T_TX, 0, 0, 48, 56);
    n_rep_b = tap(scr_np, cx[4] - 24, by, 48, 56, -1, 16, A_REP); n_rep = ico(n_rep_b, LV_SYMBOL_LOOP, S20, T_TX2, 0, 0, 48, 56);
    /* heart of a title heard on the radio, in place of "shuffle": solid disc once marked */
    n_like_b = tap(scr_np, cx[0] - 24, by, 48, 56, -1, 16, A_LIKE);
    n_like_bg = fbox(n_like_b, 4, 8, 40, 40, F_ACC, LV_RADIUS_CIRCLE);
    heart(n_like_b, 12, 16, T_TX, &n_like_ic);
    heart(n_like_b, 12, 16, T_ON, &n_like_on);
    lv_obj_add_flag(n_like_b, LV_OBJ_FLAG_HIDDEN);
    lyr_ov_build();                                             /* last: above the cover and its corners */
}

static lv_obj_t *card(lv_obj_t *p, int y, int h) { return fbox(p, 12, y, 336, h, F_SF, 14); }
static void section(lv_obj_t *p, int y, const char *t) { lbt(p, f13, T_TX2, 20, y, 300, LEFT, t); }
static void stepper(lv_obj_t *c, int y, int idm, int idp)
{
    lv_obj_t *b = tap(c, 224, y, 48, 48, F_SFHI, 12, idm);
    ico(b, LV_SYMBOL_MINUS, S14, T_TX, 0, 0, 48, 48);
    b = tap(c, 280, y, 48, 48, F_SFHI, 12, idp);
    ico(b, LV_SYMBOL_PLUS, S14, T_TX, 0, 0, 48, 48);
}
/* ====================================================================== ReplayGain / equalizer (milestone 4) */
static lv_obj_t *rg_row[3], *rg_chk[3], *set_rg_val, *set_eq_val;
static lv_obj_t *eq_pre_b[EQ_NPRESETS], *eq_pre_l[EQ_NPRESETS], *eq_tog_trk, *eq_tog_knob, *eq_val[EQ_N], *eq_knob[EQ_N], *eq_track[EQ_N], *eq_zero[EQ_N], *eq_title;
static const char *const RG_NAME[3] = {N_("Désactivé"), N_("Piste"), N_("Album")};
#define EQ_Y0 240                      /* top of the slider tracks */
#define EQ_H 144                       /* useful height of a track: +-12 dB, 6 px per dB */
#define EQ_PXDB 6
static void eq_read(int *on, int *pre, int g[EQ_N]) { int c[EQ_N]; dsp_get_eq(on, pre, c); dsp_eq_preset_gains(*pre, g); }
static void eq_apply(int on, int pre, const int *custom)
{
    int c[EQ_N];
    if (custom) memcpy(c, custom, sizeof c); else dsp_get_eq(NULL, NULL, c);
    dsp_magic_drop();                                      /* manual setting: the magic equalizer stops */
    dsp_set_eq(on, pre, c);
    app_save_req();
    eq_magic_refresh();
}
/* Jamendo: genre of the page the queue was started from ("charts" by genre); Jamendo tracks have no genre tag */
static struct { const lib_t *lib; char key[40]; } jm_genre_hint;
static void jm_hint_set(const lib_t *l, const char *key, const char *name)
{
    jm_genre_hint.lib = l;
    snprintf(jm_genre_hint.key, sizeof jm_genre_hint.key, "%s", name && *name ? name : key ? key : "");
}
/* text the preset is deduced from: genre of the file, name of the radio station, or genre of the Jamendo page.
 * Returns 0 if the track is a local file missing from the library (nothing is touched) */
static const char *mg_src = N_("Genre");                   /* where the text comes from (for the information window) */
static int magic_text(char *o, size_t n)
{
    o[0] = 0;
    mg_src = tr("Genre");
    if (cur.radio > 0) {
        const station_t *s = radio_station(cur.radio - 1);
        mg_src = tr("Station");
        if (s) snprintf(o, n, "%s", s->name);
    } else if (!strncmp(cur.path, "jm:", 3)) {
        mg_src = tr("Genre Jamendo");
        if (jm_genre_hint.lib && jm_genre_hint.lib == q_lib) snprintf(o, n, "%s", jm_genre_hint.key);
    } else if (!strncmp(cur.path, "au:", 3)) {            /* Audius: the genre is in the "album" field of the track */
        const track_t *t = np_online();
        mg_src = tr("Genre Audius");
        if (t) snprintf(o, n, "%s", LS(q_lib, t->album));
    } else if (cur.path[0] == '/') {
        int i = lib ? lib_find_path(lib, cur.path) : -1;
        if (i < 0) return 0;
        snprintf(o, n, "%s", LS(lib, lib->tr[i].genre));
    }
    return 1;
}
static void eq_magic_refresh(void)
{
    int on = dsp_magic_get();
    if (on) { lv_obj_clear_flag(n_mg_bg, LV_OBJ_FLAG_HIDDEN); lv_obj_clear_flag(n_mg_on, LV_OBJ_FLAG_HIDDEN); lv_obj_add_flag(n_mg_off, LV_OBJ_FLAG_HIDDEN); }
    else { lv_obj_add_flag(n_mg_bg, LV_OBJ_FLAG_HIDDEN); lv_obj_add_flag(n_mg_on, LV_OBJ_FLAG_HIDDEN); lv_obj_clear_flag(n_mg_off, LV_OBJ_FLAG_HIDDEN); }
}
/* new track: the magic equalizer chooses the preset from the genre (local track outside the library: nothing is touched) */
static void eq_magic_track(void)
{
    if (!dsp_magic_get() || (!cur.path[0] && cur.radio <= 0)) return;
    char g[160];
    if (!magic_text(g, sizeof g)) return;
    int ap = dsp_magic_apply(g);
    L("egaliseur magique : « %s » -> %d", g, ap);
    if (ap != -2) app_save_req();
}
static void eq_magic_act(void)
{
    char l2[200] = "";
    if (dsp_magic_get()) {
        dsp_magic_set(0);
        int on, pre;
        dsp_get_eq(&on, &pre, NULL);
        snprintf(l2, sizeof l2, tr("Votre réglage manuel est rétabli"));
        mg_modal(0, NULL, on ? tr(EQ_PRESET_NAME[pre]) : tr("Égaliseur coupé"), l2);
    } else {
        dsp_magic_set(1);
        char g[160];
        int known = (cur.path[0] || cur.radio > 0) && magic_text(g, sizeof g);
        int p = known ? dsp_magic_apply(g) : -3;
        if (!known) mg_modal(1, NULL, tr("En attente d'un titre"), tr("Le réglage suivra le genre de chaque titre"));
        else if (p >= 0) { snprintf(l2, sizeof l2, "%s : %s", mg_src, g); mg_modal(1, NULL, tr(EQ_PRESET_NAME[p]), l2); }
        else mg_modal(1, NULL, tr("Égaliseur coupé"), g[0] ? tr("Aucune présentation pour ce genre") : tr("Aucun genre reconnu pour ce titre"));
    }
    app_save_req();
    eq_magic_refresh();
    if (lv_screen_active() == scr_eq) eq_refresh();
}
/* ====================================================================== lyrics (player screen)
 * Read at each local track change (the button tells whether there are any). The mode is not remembered: off at each startup.
 * The labels point into lyr.buf (static text): they are always destroyed before lyr_free (lyr_drop). */
#define LYR_HOLD_MS 3000                                   /* after a touch on the list: no automatic scrolling */
static lyr_t lyr;
static char lyr_path[400];                                 /* track the loaded lyrics come from ("": none) */
static int lyr_on;                                         /* lyrics mode (button); stays active on a track without lyrics */
static int lyr_cur = -2;                                   /* highlighted line; -1 before the first one; -2: to be placed again without animation */
static int lyr_pend;                                       /* recentring delayed by a touch */
static int lyr_hold;                                       /* recent touch: lyr_hold_t = its time (lv_tick) */
static uint32_t lyr_hold_t;
static lv_style_t ly_st;                                   /* shared style of the lines */
static int lyr_held(void)
{
    if (lyr_hold && lv_tick_elaps(lyr_hold_t) >= LYR_HOLD_MS) lyr_hold = 0;      /* difference of ticks: no worry about overflow */
    return lyr_hold;
}
static void lyr_touch_cb(lv_event_t *e)
{
    (void)e;
    lyr_hold = 1;
    lyr_hold_t = lv_tick_get();
    lyr_pend = 1;
}
/* forgets the lyrics: labels first (they point into lyr.buf), then the text */
static void lyr_drop(void)
{
    if (ly_list) lv_obj_clean(ly_list);
    lyr_free(&lyr);
    lyr_path[0] = 0;
    lyr_cur = -2; lyr_pend = 0; lyr_hold = 0;
}
static void lyr_line_opa(int i, lv_opa_t o)
{
    lv_obj_t *l = i >= 0 ? lv_obj_get_child(ly_list, i) : NULL;
    if (l) lv_obj_set_style_text_opa(l, o, 0);
}
/* puts the centre of line i (0 before the first one) at the centre of the list */
static void lyr_scroll(int i, lv_anim_enable_t anim)
{
    lv_obj_t *l = lv_obj_get_child(ly_list, i < 0 ? 0 : i);
    if (!l) return;
    lv_obj_update_layout(ly_list);
    lv_area_t a, b;
    lv_obj_get_coords(l, &a);
    lv_obj_get_coords(ly_list, &b);
    int32_t y = (a.y1 + a.y2) / 2 - b.y1 + lv_obj_get_scroll_y(ly_list) - lv_obj_get_height(ly_list) / 2;
    lv_obj_scroll_to_y(ly_list, y, anim);
}
static void lyr_btn_refresh(void)
{
    int has = lyr.n > 0, act = has && lyr_on;
    int n = (int)lv_obj_get_child_count(n_ly_ic);
    vis(n_ly_bg, act);
    for (int k = 0; k < n; k++) theme_text(lv_obj_get_child(n_ly_ic, k), act ? T_ON : has ? T_TX : T_TX2);
    lv_obj_set_style_opa(n_ly_ic, has ? LV_OPA_COVER : LV_OPA_40, 0);
}
/* one label per line; synchronized: vertical margins of half a list so that the first and last lines can be centred */
static void lyr_render(void)
{
    double t0 = mono();
    int pv = lyr.synced ? COVER_PX / 2 : 12;
    lv_obj_clean(ly_list);
    lv_obj_set_style_pad_top(ly_list, pv, 0);
    lv_obj_set_style_pad_bottom(ly_list, pv, 0);
    for (int i = 0; i < lyr.n; i++) {
        lv_obj_t *l = lv_label_create(ly_list);
        lv_obj_remove_style_all(l);
        lv_obj_add_style(l, &ly_st, 0);
        if (lyr.synced) lv_obj_set_style_text_opa(l, LV_OPA_50, 0);
        lv_label_set_long_mode(l, LV_LABEL_LONG_WRAP);
        lv_label_set_text_static(l, lyr.lines[i].text ? lyr.lines[i].text : "");
    }
    lyr_cur = -2; lyr_pend = 0; lyr_hold = 0;
    if (lyr.synced) lyr_tick(cur.pos_ms);
    else lv_obj_scroll_to_y(ly_list, 0, LV_ANIM_OFF);
    L("paroles : %d lignes affichees en %d ms", lyr.n, (int)((mono() - t0) * 1000 + 0.5));
}
/* veil visible if the mode is active and the track has lyrics; otherwise hidden (the mode stays active) */
static void lyr_show(void)
{
    int on = lyr_on && lyr.n > 0;
    vis(ly_ov, on);
    if (!on) { lyr_pend = 0; lyr_hold = 0; return; }
    if (!lv_obj_get_child_count(ly_list)) lyr_render();
    else if (lyr.synced) { lyr_line_opa(lyr_cur, LV_OPA_50); lyr_cur = -2; lyr_tick(cur.pos_ms); }    /* opened again: place it without animation */
}
/* new track (refresh_state): never the lyrics of the previous one. Radio, online, nothing: button and veil hidden */
static void lyr_track(void)
{
    int local = !cur.radio && cur.path[0] && !lib_is_online(cur.path);
    lyr_drop();
    if (local) {
        double t0 = mono();
        int r = lyr_load(cur.path, &lyr);
        snprintf(lyr_path, sizeof lyr_path, "%s", cur.path);
        L("paroles : %s -> %s, %d lignes, %d ms", cur.path, r ? "aucune" : lyr.synced ? "synchronisees" : "texte", lyr.n, (int)((mono() - t0) * 1000 + 0.5));
    }
    vis(n_ly, local);
    lyr_btn_refresh();
    lyr_show();
}
static void lyr_toggle(void)
{
    if (lyr.n <= 0) { ui_toast(tr("Pas de paroles")); return; }
    lyr_on = !lyr_on;
    lyr_show();
    lyr_btn_refresh();
}
/* tick of the player screen: current line; animated scroll to the next line only, jump otherwise (forward, back, new track) */
static void lyr_tick(uint32_t pos_ms)
{
    if (!ly_ov || lv_obj_has_flag(ly_ov, LV_OBJ_FLAG_HIDDEN) || !lyr.synced) return;
    if (strcmp(lyr_path, cur.path)) { lyr_track(); return; }                 /* track changed without going through refresh_state */
    int i = lyr_line_at(&lyr, pos_ms), prev = lyr_cur;
    if (i != prev) {
        lyr_line_opa(prev, LV_OPA_50);
        lyr_line_opa(i, LV_OPA_COVER);
        lyr_cur = i;
        if (lyr_held()) lyr_pend = 1;
        else { lyr_scroll(i, prev != -2 && i == prev + 1 ? LV_ANIM_ON : LV_ANIM_OFF); lyr_pend = 0; }
    } else if (lyr_pend && !lyr_held()) {                                    /* end of the pause after a touch: back to the current line */
        lyr_scroll(i, LV_ANIM_ON);
        lyr_pend = 0;
    }
}
/* black veil over the cover (same position, size and corners), scrolling list of the lines; a gesture there does not leave the screen */
static void lyr_ov_build(void)
{
    lv_style_init(&ly_st);
    lv_style_set_text_font(&ly_st, f16);
    lv_style_set_text_color(&ly_st, lv_color_white());
    lv_style_set_text_align(&ly_st, LV_TEXT_ALIGN_CENTER);
    lv_style_set_width(&ly_st, COVER_PX - 24);
    lv_style_set_height(&ly_st, LV_SIZE_CONTENT);
    ly_ov = obj(scr_np, 56, SB_H + 4, COVER_PX, COVER_PX);
    lv_obj_set_style_bg_color(ly_ov, lv_color_black(), 0);
    lv_obj_set_style_bg_opa(ly_ov, LV_OPA_60, 0);
    lv_obj_set_style_radius(ly_ov, 14, 0);
    lv_obj_clear_flag(ly_ov, LV_OBJ_FLAG_GESTURE_BUBBLE);
    ly_list = obj(ly_ov, 0, 0, COVER_PX, COVER_PX);
    lv_obj_add_flag(ly_list, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_clear_flag(ly_list, LV_OBJ_FLAG_GESTURE_BUBBLE);
    lv_obj_set_scroll_dir(ly_list, LV_DIR_VER);
    lv_obj_set_scrollbar_mode(ly_list, LV_SCROLLBAR_MODE_OFF);
    lv_obj_set_style_pad_hor(ly_list, 12, 0);
    lv_obj_set_style_pad_ver(ly_list, 12, 0);
    lv_obj_set_style_pad_row(ly_list, 8, 0);
    lv_obj_set_flex_flow(ly_list, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(ly_list, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_add_event_cb(ly_list, lyr_touch_cb, LV_EVENT_PRESSED, NULL);
    lv_obj_add_event_cb(ly_list, lyr_touch_cb, LV_EVENT_PRESSING, NULL);
    lv_obj_add_event_cb(ly_list, lyr_touch_cb, LV_EVENT_RELEASED, NULL);        /* long drag: the pause counts from the release */
    lv_obj_add_flag(ly_ov, LV_OBJ_FLAG_HIDDEN);
}
static void rg_refresh(void)
{
    int m = dsp_get_rg_mode();
    for (int i = 0; i < 3; i++) {
        theme_fill(rg_row[i], i == m ? F_SFHI : F_SF, 0);
        if (i == m) lv_obj_clear_flag(rg_chk[i], LV_OBJ_FLAG_HIDDEN); else lv_obj_add_flag(rg_chk[i], LV_OBJ_FLAG_HIDDEN);
    }
}
static void eq_refresh(void)
{
    int on, pre, g[EQ_N];
    eq_read(&on, &pre, g);
    for (int i = 0; i < EQ_NPRESETS; i++) {
        theme_fill(eq_pre_b[i], i == pre ? F_ACC : F_SF, 0);
        theme_text(eq_pre_l[i], i == pre ? T_ON : T_TX);
    }
    theme_fill(eq_tog_trk, on ? F_ACC : F_SFHI, 0);
    theme_fill(eq_tog_knob, on ? F_BG : F_TX2, 0);
    lv_obj_set_x(eq_tog_knob, on ? 26 : 4);
    for (int i = 0; i < EQ_N; i++) {
        char b[8];
        snprintf(b, sizeof b, "%+d", g[i]);
        if (!g[i]) snprintf(b, sizeof b, "0");
        set_txt(eq_val[i], b);
        theme_text(eq_val[i], on ? T_TX : T_TX2);
        lv_obj_set_y(eq_knob[i], EQ_Y0 + EQ_H / 2 - g[i] * EQ_PXDB - 15);
        theme_fill(eq_knob[i], on ? (i ? F_TX : F_TX2) : F_SEP, 0);
    }
}
static void eq_slider_cb(lv_event_t *e)
{
    int i = (int)(intptr_t)lv_event_get_user_data(e);
    lv_indev_t *d = lv_indev_active();
    if (!d) return;
    lv_point_t p;
    lv_indev_get_point(d, &p);
    int g = (EQ_Y0 + EQ_H / 2 - p.y + (p.y < EQ_Y0 + EQ_H / 2 ? EQ_PXDB / 2 : -EQ_PXDB / 2)) / EQ_PXDB;
    if (g > EQ_MAX_DB) g = EQ_MAX_DB;
    if (g < -EQ_MAX_DB) g = -EQ_MAX_DB;
    int on, pre, cur_g[EQ_N];
    eq_read(&on, &pre, cur_g);
    if (cur_g[i] == g && pre == EQ_CUSTOM) return;
    cur_g[i] = g;                                   /* a slider touched: switch to "Custom" with the displayed values */
    eq_apply(on, EQ_CUSTOM, cur_g);
    eq_refresh();
}
static void eq_act(int id)
{
    int on, pre, g[EQ_N];
    eq_read(&on, &pre, g);
    if (id == A_EQ_TOG) { eq_apply(!on, pre, NULL); }
    else if (id == A_EQ_RESET) { int z[EQ_N] = {0}; eq_apply(on, EQ_FLAT, z); }
    else if (id >= A_PRE0 && id < A_PRE0 + EQ_NPRESETS) eq_apply(1, id - A_PRE0, NULL);
    eq_refresh();
}
static void build_rg(void)
{
    scr_rg = new_screen();
    lv_obj_add_event_cb(scr_rg, gesture_cb, LV_EVENT_GESTURE, NULL);
    lv_obj_t *b = tap(scr_rg, 0, SB_H, 56, 48, -1, 24, A_SET_BACK);
    ico(b, LV_SYMBOL_LEFT, S20, T_TX, 0, 0, 56, 48);
    lbt(scr_rg, f24, T_TX, 56, 34, 250, LEFT, "ReplayGain");
    for (int i = 0; i < 3; i++) {
        lv_obj_t *r = tap(scr_rg, 8, 88 + i * 56, 344, 52, F_SF, 12, A_RG0 + i);
        rg_row[i] = r;
        lbt(r, f16, T_TX, 12, 14, 200, LEFT, tr(RG_NAME[i]));
        rg_chk[i] = ico(r, LV_SYMBOL_OK, S14, T_ACC, 314, 0, 24, 52);
    }
    lv_obj_t *t = lbt(scr_rg, f13, T_TX2, 16, 266, 328, LEFT,
                      tr("Piste : chaque titre est ramené au même niveau.\nAlbum : garde les écarts voulus entre les titres d'un album.\nLe gain n'est jamais appliqué au-delà de la crête du fichier (pas d'écrêtage). Les fichiers ne sont pas modifiés."));
    lv_label_set_long_mode(t, LV_LABEL_LONG_WRAP);
    lv_obj_set_height(t, 130);
}
/* ====================================================================== DAC filter and wired output */
static lv_obj_t *flt_chk[3], *out_chk[3];
static void choice_screen(lv_obj_t **scr, const char *title, const char *const name[3], const int icon[3], const char *const help[3], const char *foot, int act0, lv_obj_t *chk[3])
{
    *scr = new_screen();
    lv_obj_add_event_cb(*scr, gesture_cb, LV_EVENT_GESTURE, NULL);
    lv_obj_t *b = tap(*scr, 0, SB_H, 56, 48, -1, 24, A_SET_BACK);
    ico(b, LV_SYMBOL_LEFT, S20, T_TX, 0, 0, 56, 48);
    lbt(*scr, f24, T_TX, 56, 34, 290, LEFT, title);
    for (int i = 0; i < 3; i++) {
        lv_obj_t *r = tap(*scr, 8, 82 + i * 90, 344, 86, F_SF, 12, act0 + i);
        acc_icon(r, 10, 3, icon[i]);
        lbt(r, f16, T_TX, 48, 8, 260, LEFT, tr(name[i]));
        chk[i] = ico(r, LV_SYMBOL_OK, S14, T_ACC, 314, 0, 24, 36);
        lv_obj_t *h = lbt(r, f13, T_TX2, 12, 33, 322, LEFT, tr(help[i]));
        lv_label_set_long_mode(h, LV_LABEL_LONG_WRAP);
        lv_obj_set_height(h, 50);
    }
    lv_obj_t *t = lbt(*scr, f13, T_TX2, 16, 358, 328, LEFT, foot);
    lv_label_set_long_mode(t, LV_LABEL_LONG_WRAP);
    lv_obj_set_height(t, NAV_Y - 358);
}
/* ====================================================================== radios shown (display only) */
static lv_obj_t *rsh_trk[5], *rsh_kn[5], *rsh_img[4];
static int rsh_bit(int k) { return k < 4 ? RAD_GROUPS[k] : RGRP_OTHER; }
static void rshow_refresh(void)
{
    radio_group_logos();
    for (int k = 0; k < 4; k++) {
        if (rlg[k].ok) lv_image_set_src(rsh_img[k], &rlg[k].dsc);
        vis(rsh_img[k], rlg[k].ok);
    }
    for (int k = 0; k < 5; k++) tg_set(rsh_trk[k], rsh_kn[k], !(radio_hidden() >> rsh_bit(k) & 1));
}
static void rshow_toggle(int k)
{
    radio_hidden_set(radio_hidden() ^ 1u << rsh_bit(k));
    app_save_req();
    favs_changed();
    rshow_refresh();
}
/* language: each name in its own language; the choice relaunches the interface */
static void build_lang(void)
{
    scr_lang = new_screen();
    lv_obj_add_event_cb(scr_lang, gesture_cb, LV_EVENT_GESTURE, NULL);
    lv_obj_t *b = tap(scr_lang, 0, SB_H, 56, 48, -1, 24, A_SET_BACK);
    ico(b, LV_SYMBOL_LEFT, S20, T_TX, 0, 0, 56, 48);
    lbt(scr_lang, f24, T_TX, 56, 34, 290, LEFT, tr("Langue"));
    lv_obj_t *c = card(scr_lang, 78, LANG_N * 44);
    for (int i = 0; i < LANG_N; i++) {
        lv_obj_t *r = tap(c, 0, i * 44, 336, 43, -1, 14, A_LANG0 + i);
        lbt(r, f16, i == i18n_lang() ? T_ACC : T_TX, 16, 11, 260, LEFT, LANG_NAME[i]);
        if (i == i18n_lang()) ico(r, LV_SYMBOL_OK, S14, T_ACC, 304, 0, 24, 43);
        if (i) fbox(c, 12, i * 44 - 1, 312, 1, F_SEP, 0);
    }
    lv_obj_t *t = lbt(scr_lang, f13, T_TX2, 16, 78 + LANG_N * 44 + 8, 328, LEFT, tr("L'interface redémarre pour changer de langue."));
    lv_label_set_long_mode(t, LV_LABEL_LONG_WRAP);
}
static void build_rshow(void)
{
    static const char *const name[5] = {"Radio Paradise", "Radio France", "KEXP", "NTS", N_("Radios du monde")};
    scr_rshow = new_screen();
    lv_obj_add_event_cb(scr_rshow, gesture_cb, LV_EVENT_GESTURE, NULL);
    lv_obj_t *b = tap(scr_rshow, 0, SB_H, 56, 48, -1, 24, A_SET_BACK);
    ico(b, LV_SYMBOL_LEFT, S20, T_TX, 0, 0, 56, 48);
    lbt(scr_rshow, f24, T_TX, 56, 34, 290, LEFT, tr("Radios affichées"));
    lv_obj_t *c = card(scr_rshow, 82, 5 * 56);
    for (int k = 0; k < 5; k++) {
        lv_obj_t *r = tap(c, 0, k * 56, 336, 55, -1, 14, A_RSHOW0 + k);
        if (k < 4) {
            fbox(r, 8, 10, RAD_LG, RAD_LG, F_SFHI, 8);
            rsh_img[k] = lv_image_create(r);
            lv_obj_set_pos(rsh_img[k], 8, 10);
            add_corners(r, 8, 10, RAD_LG, RAD_LG, &cm_th, F_SF);
        } else acc_icon(r, 11, 13, SI_GLOBE);
        lbt(r, f16, T_TX, 54, 16, 214, LEFT, tr(name[k]));
        rsh_trk[k] = fbox(r, 278, 15, 46, 26, F_SFHI, 13);
        rsh_kn[k] = fbox(r, 280, 17, 22, 22, F_TX2, 11);
        if (k) fbox(c, 12, k * 56 - 1, 312, 1, F_SEP, 0);
    }
    lv_obj_t *t = lbt(scr_rshow, f13, T_TX2, 16, 374, 328, LEFT,
                      tr("Éteint : la source n'apparaît plus sur la page Radio, ses favoris non plus. Rien n'est supprimé."));
    lv_label_set_long_mode(t, LV_LABEL_LONG_WRAP);
    lv_obj_set_height(t, NAV_Y - 374);
    rshow_refresh();
}
static void build_flt(void)
{
    static const char *const N[3] = {N_("Net"), N_("Doux"), N_("Phase minimale")};
    static const char *const H[3] = {N_("Garde tous les aigus jusqu'à 20 kHz.\nLe plus fidèle sur le papier."),
                                     N_("Adoucit les tout derniers aigus\n(un peu moins forts à 20 kHz)."),
                                     N_("Aigus comme « Net ». Aucun écho avant\nles coups secs, un peu plus après.")};
    static const int I[3] = {SI_SHARP, SI_SOFT, SI_MINPH};
    choice_screen(&scr_flt, tr("Filtre numérique"), N, I, H, tr("La différence est subtile : essayez pendant un titre, le changement est immédiat. Sans effet en Bluetooth ni en coaxial."), A_FLT0, flt_chk);
}
static void build_out(void)
{
    static const char *const N[3] = {N_("Casque"), N_("Ligne (ampli, voiture)"), N_("Coaxial (numérique)")};
    static const char *const H[3] = {N_("Prise 3,5 ou 2,5 mm, selon celle qui est branchée. Volume réglable."),
                                     N_("Prise 3,5 mm, volume fixe au maximum.\nJamais avec un casque."),
                                     N_("Vers un convertisseur externe. Le volume se règle sur l'appareil relié.")};
    static const int I[3] = {SI_HEAD, SI_LINE, SI_COAX};
    choice_screen(&scr_out, tr("Sortie"), N, I, H, tr("Retour sur Casque au redémarrage, quand le câble de ligne est retiré (ou par Vol -), et quand un casque est branché en coaxial."), A_OUT0, out_chk);
}
static void flt_refresh(void)
{
    for (int i = 0; i < 3; i++) {
        if (i == audio_get_filter()) lv_obj_clear_flag(flt_chk[i], LV_OBJ_FLAG_HIDDEN); else lv_obj_add_flag(flt_chk[i], LV_OBJ_FLAG_HIDDEN);
    }
}
static void out_refresh(void)
{
    astatus_t s;
    audio_get_status(&s);
    for (int i = 0; i < 3; i++) {
        if (!s.bt && i == s.outm) lv_obj_clear_flag(out_chk[i], LV_OBJ_FLAG_HIDDEN); else lv_obj_add_flag(out_chk[i], LV_OBJ_FLAG_HIDDEN);
    }
}
static void out_ask(int m)
{
    astatus_t s;
    audio_get_status(&s);
    if (s.bt) { ui_toast(tr("Indisponible en Bluetooth")); return; }
    if (m == s.outm) return;
    if (m == AOUT_PHONES) { audio_set_out(m); return; }
    if (m == AOUT_LINE && !audio_line_ready()) { ui_toast(tr("Branchez d'abord le câble (3,5 mm)")); return; }
    gc_t it[2] = {{LV_SYMBOL_OK, tr("Activer"), m == AOUT_LINE ? S_LINE_GO : S_COAX_GO, m == AOUT_LINE, 0}, {"↩", tr("Annuler"), 0, 0, 0}};
    cx_clear();
    if (m == AOUT_LINE) sheet_open(tr("Sortie ligne : volume au maximum"), tr("Aucun casque sur cette prise ?"), it, 2);
    else sheet_open(tr("Coaxial : signal à plein niveau"), tr("Baissez d'abord l'appareil relié"), it, 2);
}
int ui_jack_ask(void)
{
    static const char HP[] = {3, SI_HEAD + 1, 0}, LN[] = {3, SI_LINE + 1, 0};
    if (sheet_up()) return 0;
    gc_t it[2] = {{HP, tr("Casque"), S_PHONES_GO, 0, 0}, {LN, tr("Ligne"), S_LINE_GO, 1, 0}};
    sheet_open(tr("Câble branché (3,5 mm)"), tr("Ligne : volume au maximum, jamais un casque"), it, 2);
    sh_out = 1;
    sh_out_t = lv_tick_get();
    return 1;
}
void ui_jack_ask_close(void) { if (sh_out) { sh_out = 0; sheet_close(); } }
static void build_eq(void)
{
    scr_eq = new_screen();
    lv_obj_add_event_cb(scr_eq, gesture_cb, LV_EVENT_GESTURE, NULL);
    lv_obj_t *b = tap(scr_eq, 0, SB_H, 56, 48, -1, 24, A_SET_BACK);
    ico(b, LV_SYMBOL_LEFT, S20, T_TX, 0, 0, 56, 48);
    eq_title = lbt(scr_eq, f24, T_TX, 56, 34, 200, LEFT, tr("Égaliseur"));
    lv_obj_t *tg = tap(scr_eq, SW - 12 - 52, SB_H + 6, 52, 36, -1, 18, A_EQ_TOG);
    eq_tog_trk = fbox(tg, 0, 5, 52, 26, F_SFHI, 13);
    eq_tog_knob = fbox(tg, 4, 7, 22, 22, F_TX2, 11);
    for (int i = 0; i < EQ_NPRESETS; i++) {
        lv_obj_t *c = tap(scr_eq, 12 + (i % 3) * 116, 80 + (i / 3) * 44, 110, 40, F_SF, 10, A_PRE0 + i);
        eq_pre_b[i] = c;
        eq_pre_l[i] = ico(c, tr(EQ_PRESET_NAME[i]), f16, T_TX, 0, 0, 110, 40);
    }
    static const char *const nm_b[EQ_N] = {N_("Pré"), "60", "230", "910", "3,6k", "14k"};
    for (int i = 0; i < EQ_N; i++) {
        int cx = 40 + 56 * i;
        eq_val[i] = lbl(scr_eq, f13, T_TX, cx - 28, 214, 56, CENTER);
        eq_track[i] = fbox(scr_eq, cx - 3, EQ_Y0, 6, EQ_H, F_SFHI, 3);
        eq_zero[i] = fbox(scr_eq, cx - 12, EQ_Y0 + EQ_H / 2, 24, 2, F_TX2, 0);
        eq_knob[i] = fbox(scr_eq, cx - 15, EQ_Y0 + EQ_H / 2 - 15, 30, 30, F_TX, LV_RADIUS_CIRCLE);
        lv_obj_t *z = obj(scr_eq, cx - 28, EQ_Y0 - 20, 56, EQ_H + 40);        /* touch area: touch or slide */
        lv_obj_add_flag(z, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_add_event_cb(z, eq_slider_cb, LV_EVENT_PRESSING, (void *)(intptr_t)i);
        lv_obj_add_event_cb(z, eq_slider_cb, LV_EVENT_PRESSED, (void *)(intptr_t)i);
        lbt(scr_eq, f13, T_TX2, cx - 28, EQ_Y0 + EQ_H + 12, 56, CENTER, i == 4 && i18n_dec() == '.' ? "3.6k" : tr(nm_b[i]));
    }
    lbt(scr_eq, f13, T_TX2, 0, 414, SW, CENTER, tr("Gain en dB, bande en Hz · contourné quand désactivé"));
    lv_obj_t *r = tap(scr_eq, 0, 438, SW, 42, F_SF, 0, A_EQ_RESET);
    ico(r, tr("Réinitialiser"), f16, T_TX2, 0, 0, SW, 42);
}

/* ====================================================================== milestone 5: Wi-Fi, date and time, brightness */
#define WF_MAX 14
static wnet_t wf_net[WF_MAX];
static int wf_n;
static lv_obj_t *wg_trk, *wg_knob, *wg_sub;
static void wg_row_refresh(void)
{
    int ws = wg_state();
    tg_set(wg_trk, wg_knob, wgapp_on());
    set_txt(wg_sub, wgapp_error() == -1 ? tr("Pas de wireguard.conf sur la carte")
        : wgapp_error() ? tr("wireguard.conf illisible")
        : !wgapp_on() ? tr("Navidrome hors de chez soi")
        : wg_why() == WG_SILENT ? tr("Le serveur VPN ne répond pas")
        : wg_why() == WG_REFUSED ? tr("Le serveur VPN refuse la clé")
        : wg_why() == WG_UP_MUTE ? tr("VPN joint, Navidrome muet")
        : ws == WG_UP ? tr("Tunnel établi")
        : ws == WG_WAIT ? tr("En attente du serveur…") : tr("Activé pour Navidrome"));
}
static lv_obj_t *wf_stat1, *wf_stat2, *wf_trk, *wf_knob, *wf_box, *wf_row[WF_MAX], *wf_rt[WF_MAX], *wf_rs[WF_MAX], *wf_bar[WF_MAX][4], *wf_sbar[4], *wf_msg, *wf_hdr;
static uint32_t wf_scan_t, wf_pend_t;
static int wf_scanning;
static char wf_pend[40];
static int wf_sel;
static char wpw_ssid[40], wpw_buf[68];
static lv_obj_t *wpw_title, *wpw_field, *wpw_err;
static lv_obj_t *clk_time, *clk_date, *clk_tzv, *clk_atrk, *clk_aknob, *clk_nows, *tz_chk[24], *tz_row[24];
static lv_obj_t *man_val[5];
static int man_v[5];                                   /* day, month, year, hour, minute */
static int ntp_user;                                   /* sync requested by hand: toast with the result */
static const char *const JOUR[7] = {N_("dimanche"), N_("lundi"), N_("mardi"), N_("mercredi"), N_("jeudi"), N_("vendredi"), N_("samedi")};
static const char *const MOIS[12] = {N_("janvier"), N_("février"), N_("mars"), N_("avril"), N_("mai"), N_("juin"), N_("juillet"), N_("août"), N_("septembre"), N_("octobre"), N_("novembre"), N_("décembre")};

static void tg_set(lv_obj_t *trk, lv_obj_t *kn, int on)
{
    theme_fill(trk, on ? F_ACC : F_SFHI, 0);
    theme_fill(kn, on ? F_BG : F_TX2, 0);
    lv_obj_set_x(kn, lv_obj_get_style_x(trk, 0) + (on ? lv_obj_get_style_width(trk, 0) - 24 : 2));
}
/* signal strength indicator: 0 (very weak) to 4 bars; usual thresholds for a 2.4 GHz link */
static int sig_bars(int rssi) { return rssi >= -55 ? 4 : rssi >= -67 ? 3 : rssi >= -77 ? 2 : rssi >= -87 ? 1 : 0; }
static const char *sig_word(int rssi) { return rssi >= -55 ? tr("Signal excellent") : rssi >= -67 ? tr("Signal bon") : rssi >= -77 ? tr("Signal moyen") : rssi >= -87 ? tr("Signal faible") : tr("Signal très faible"); }
static void bars_set(lv_obj_t *const *bar, int n, int on_role)
{
    for (int k = 0; k < 4; k++) theme_fill(bar[k], k < n ? on_role : F_SEP, 0);
}
static void wf_summary(char *b, size_t n)
{
    const wstat_t *w = net_wifi();
    switch (w->state) {
    case WF_OFF: snprintf(b, n, tr("Désactivé")); break;
    case WF_BUSY: snprintf(b, n, "…"); break;
    case WF_DISC: snprintf(b, n, tr("Non connecté")); break;
    case WF_CONN: snprintf(b, n, tr("Connexion…")); break;
    default: snprintf(b, n, "%s%s%s", w->ssid, w->ip[0] ? " · " : "", w->ip);
    }
}
static void clk_fmt(char *b, size_t n)
{
    if (!clk_valid()) { snprintf(b, n, "--:--"); return; }
    time_t t = time(NULL);
    struct tm tm;
    localtime_r(&t, &tm);
    snprintf(b, n, "%02d:%02d", tm.tm_hour, tm.tm_min);
}
static void sb_clock_refresh(void)
{
    char b[16];
    if (clk_valid()) clk_fmt(b, sizeof b); else b[0] = 0;
    set_txt(sb_clk, b);
    sv_bar_refresh();
    const wstat_t *w = net_wifi();
    if (w->state == WF_ON || w->state == WF_CONN) lv_obj_clear_flag(sb_wf, LV_OBJ_FLAG_HIDDEN); else lv_obj_add_flag(sb_wf, LV_OBJ_FLAG_HIDDEN);
    theme_text(sb_wf, w->state == WF_ON ? T_TX2 : T_ACC);
}
/* ---- Wi-Fi: list */
static void wf_rows(void)
{
    wf_n = wifi_list(wf_net, WF_MAX);
    for (int i = 0; i < WF_MAX; i++) {
        if (i >= wf_n) { lv_obj_add_flag(wf_row[i], LV_OBJ_FLAG_HIDDEN); continue; }
        const wnet_t *w = &wf_net[i];
        char s[96];
        snprintf(s, sizeof s, "%s%s%s", w->cur ? tr("Connecté · ") : w->netid >= 0 ? tr("Enregistré · ") : "",
                 w->unsup == 1 ? tr("WPA3 non pris en charge") : w->unsup == 2 ? tr("Entreprise non pris en charge") : w->secure ? tr("Protégé") : tr("Ouvert"), w->rssi ? "" : tr(" · absent"));
        lv_obj_clear_flag(wf_row[i], LV_OBJ_FLAG_HIDDEN);
        set_txt(wf_rt[i], w->ssid); theme_text(wf_rt[i], w->cur ? T_ACC : w->unsup ? T_TX2 : T_TX);
        set_txt(wf_rs[i], s);
        for (int k = 0; k < 4; k++) { if (w->rssi) lv_obj_clear_flag(wf_bar[i][k], LV_OBJ_FLAG_HIDDEN); else lv_obj_add_flag(wf_bar[i][k], LV_OBJ_FLAG_HIDDEN); }
        bars_set(wf_bar[i], sig_bars(w->rssi), w->cur ? F_ACC : F_TX);
    }
    lv_obj_set_height(wf_box, wf_n * 52 + 8);
}
static void wf_status_refresh(void)
{
    const wstat_t *w = net_wifi();
    char a[80], b[96] = "";
    int on = w->state != WF_OFF;
    switch (w->state) {
    case WF_OFF: snprintf(a, sizeof a, tr("Wi-Fi désactivé")); break;
    case WF_BUSY: snprintf(a, sizeof a, tr("Un instant…")); break;
    case WF_DISC: snprintf(a, sizeof a, tr("Non connecté")); break;
    case WF_CONN: snprintf(a, sizeof a, tr("Connexion…")); break;
    default:
        snprintf(a, sizeof a, tr("Connecté · %s"), w->ssid);
        snprintf(b, sizeof b, "%s%s%s", w->ip, w->ip[0] ? " · " : "", sig_word(w->rssi));
    }
    set_txt(wf_stat1, a); set_txt(wf_stat2, b);
    tg_set(wf_trk, wf_knob, on);
    for (int k = 0; k < 4; k++) { if (w->state == WF_ON) lv_obj_clear_flag(wf_sbar[k], LV_OBJ_FLAG_HIDDEN); else lv_obj_add_flag(wf_sbar[k], LV_OBJ_FLAG_HIDDEN); }
    bars_set(wf_sbar, sig_bars(w->rssi), F_ACC);
    if (!on) lv_obj_clear_flag(wf_msg, LV_OBJ_FLAG_HIDDEN); else lv_obj_add_flag(wf_msg, LV_OBJ_FLAG_HIDDEN);
    if (!on) { lv_obj_add_flag(wf_hdr, LV_OBJ_FLAG_HIDDEN); lv_obj_add_flag(wf_box, LV_OBJ_FLAG_HIDDEN); }
    else { lv_obj_clear_flag(wf_hdr, LV_OBJ_FLAG_HIDDEN); lv_obj_clear_flag(wf_box, LV_OBJ_FLAG_HIDDEN); }
}
static void wf_open(void)
{
    net_refresh();
    wf_scan_t = 0; wf_scanning = 0;
    go(scr_wf);
    wf_status_refresh();
    wf_rows();
}
static void wf_tick(void)
{
    uint32_t now = lv_tick_get();
    const wstat_t *w = net_wifi();
    if (w->state != WF_OFF && w->state != WF_BUSY) {
        if (!wf_scanning && (!wf_scan_t || now - wf_scan_t > 12000)) { if (wifi_scan() == 0) { wf_scanning = 1; wf_scan_t = now; } else wf_scan_t = now - 8000; }
        if (wf_scanning && now - wf_scan_t > 3500) { wf_scanning = 0; wf_rows(); }
    }
    if (wf_pend[0]) {
        if (w->state == WF_ON && !strcmp(w->ssid, wf_pend)) { char t[100]; snprintf(t, sizeof t, tr("Connecté à %s"), wf_pend); ui_toast(t); wf_pend[0] = 0; }
        else if (now - wf_pend_t > 20000) { ui_toast(tr("Connexion impossible (mot de passe ?)")); wf_pend[0] = 0; }
    }
}
static void wf_connect_to(const char *ssid)
{
    snprintf(wf_pend, sizeof wf_pend, "%s", ssid);
    wf_pend_t = lv_tick_get();
    net_refresh();
    char t[100];
    snprintf(t, sizeof t, tr("Connexion à %.60s…"), ssid);
    ui_toast(t);
}
static void wpw_changed(void) { field_show(wpw_field, wpw_buf, tr("Mot de passe"), 1); set_txt(wpw_err, ""); }
static void wf_status_refresh(void);
static void wpw_commit(void)
{
    if (strlen(wpw_buf) < 8) { set_txt(wpw_err, tr("8 caractères minimum.")); return; }
    if (wifi_add(wpw_ssid, wpw_buf)) { set_txt(wpw_err, tr("Enregistrement impossible.")); return; }
    wf_connect_to(wpw_ssid);
    go(scr_wf);
    wf_status_refresh();
    wf_rows();
}
static void wf_row_act(int i)
{
    if (i < 0 || i >= wf_n) return;
    const wnet_t *w = &wf_net[i];
    wf_sel = i;
    if (w->unsup && w->netid < 0) { ui_toast(w->unsup == 1 ? tr("WPA3 non pris en charge par cet appareil") : tr("Réseaux d'entreprise non pris en charge")); return; }
    if (w->netid >= 0) {
        gc_t it[2] = {{IC_PLAY, tr("Se connecter"), S_WF_CONN, 0, w->cur}, {IC_RM, tr("Oublier"), S_WF_FORGET, 1, 0}};
        sheet_open(w->ssid, w->cur ? tr("Réseau actuel") : tr("Réseau enregistré"), it, 2);
    } else if (!w->secure) {
        if (wifi_add(w->ssid, NULL) == 0) wf_connect_to(w->ssid); else ui_toast(tr("Enregistrement impossible"));
    } else {
        snprintf(wpw_ssid, sizeof wpw_ssid, "%s", w->ssid);
        wpw_buf[0] = 0;
        set_txt(wpw_title, w->ssid);
        set_txt(wpw_err, "");
        go(scr_wpw);
        kb_attach(scr_wpw, SH - KB_H, 0, wpw_buf, 64, wpw_changed, wpw_commit, 0);
        field_show(wpw_field, wpw_buf, tr("Mot de passe"), 1);
    }
}
static void wf_sheet_act(int id)
{
    if (wf_sel < 0 || wf_sel >= wf_n) return;
    const wnet_t *w = &wf_net[wf_sel];
    if (id == S_WF_CONN) {
        if (wifi_connect_known(w->netid) == 0) wf_connect_to(w->ssid); else ui_toast(tr("Connexion impossible"));
    } else if (id == S_WF_FORGET) {
        char t[120];
        snprintf(t, sizeof t, tr("Oublier « %.70s » ?"), w->ssid);
        gc_t it[2] = {{IC_RM, tr("Oublier"), S_WF_FORGETOK, 1, 0}, {"↩", tr("Annuler"), 0, 0, 0}};
        sheet_open(t, tr("Le mot de passe enregistré sera effacé"), it, 2);
    } else if (id == S_WF_FORGETOK) {
        if (wifi_forget(w->netid) == 0) ui_toast(tr("Réseau oublié")); else ui_toast(tr("Échec"));
        net_refresh();
        wf_rows();
    }
}
/* ---- date and time */
static void clk_screen_refresh(void)
{
    char b[96];
    time_t t = time(NULL);
    struct tm tm;
    localtime_r(&t, &tm);
    if (clk_valid()) {
        snprintf(b, sizeof b, "%02d:%02d", tm.tm_hour, tm.tm_min); set_txt(clk_time, b);
        snprintf(b, sizeof b, tr("%s %d %s %d · %s"), tr(JOUR[tm.tm_wday]), tm.tm_mday, tr(MOIS[tm.tm_mon]), tm.tm_year + 1900, tm.tm_zone ? tm.tm_zone : "");
    } else { set_txt(clk_time, "--:--"); snprintf(b, sizeof b, tr("Heure non réglée")); }
    set_txt(clk_date, b);
    set_txt(clk_tzv, tr(TZ_LIST[clk_get_tz()].name));
    tg_set(clk_atrk, clk_aknob, net_get_auto_ntp());
    int ns = ntp_state();
    const wstat_t *w = net_wifi();
    if (ns == NTP_RUN) snprintf(b, sizeof b, tr("Synchronisation en cours…"));
    else if (clk_synced()) { struct tm s; time_t ts = clk_synced(); localtime_r(&ts, &s); snprintf(b, sizeof b, tr("Dernier réglage : %02d:%02d"), s.tm_hour, s.tm_min); }
    else if (ns == NTP_FAIL) snprintf(b, sizeof b, tr("Échec de la dernière synchronisation"));
    else snprintf(b, sizeof b, w->state == WF_ON ? tr("Pas encore synchronisée") : tr("Nécessite le Wi-Fi"));
    set_txt(clk_nows, b);
}
/* place on the screen: +7 (added last in TZ_LIST) goes between India and China */
#define TZ_LAST_POS 7
static int tz_pos(int i) { return i == TZ_N - 1 ? TZ_LAST_POS : i >= TZ_LAST_POS ? i + 1 : i; }
static void tz_refresh(void)
{
    for (int i = 0; i < TZ_N; i++) {
        theme_fill(tz_row[i], i == clk_get_tz() ? F_SFHI : F_SF, 0);
        if (i == clk_get_tz()) lv_obj_clear_flag(tz_chk[i], LV_OBJ_FLAG_HIDDEN); else lv_obj_add_flag(tz_chk[i], LV_OBJ_FLAG_HIDDEN);
    }
}
static int man_dim(int y, int m)
{
    static const int d[12] = {31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31};
    return m == 2 && ((y % 4 == 0 && y % 100) || y % 400 == 0) ? 29 : d[m - 1];
}
static void man_refresh(void)
{
    char b[16];
    int dm = man_dim(man_v[2], man_v[1]);
    if (man_v[0] > dm) man_v[0] = dm;
    for (int i = 0; i < 5; i++) { snprintf(b, sizeof b, i == 2 ? "%d" : "%02d", man_v[i]); set_txt(man_val[i], b); }
}
static void man_open(void)
{
    time_t t = time(NULL);
    struct tm tm;
    localtime_r(&t, &tm);
    man_v[0] = tm.tm_mday; man_v[1] = tm.tm_mon + 1; man_v[2] = clk_valid() ? tm.tm_year + 1900 : 2026; man_v[3] = tm.tm_hour; man_v[4] = tm.tm_min;
    if (!clk_valid()) { man_v[0] = 1; man_v[1] = 1; man_v[3] = 12; man_v[4] = 0; }
    man_refresh();
    go(scr_man);
}
static void man_step(int col, int dir)
{
    static const int lo[5] = {1, 1, 2025, 0, 0}, hi[5] = {31, 12, 2045, 23, 59};
    int h = col == 0 ? man_dim(man_v[2], man_v[1]) : hi[col];
    man_v[col] += dir;
    if (man_v[col] > h) man_v[col] = lo[col];
    if (man_v[col] < lo[col]) man_v[col] = h;
    man_refresh();
}
static void man_cb(lv_event_t *e) { int id = (int)(intptr_t)lv_event_get_user_data(e); man_step(id % 10 % 5, id % 10 < 5 ? 1 : -1); }

/* ====================================================================== milestone 6: Bluetooth (A2DP audio output) */
#define BT_MAX 10
static bdev_t bt_dv[BT_MAX];
static int bt_n, bt_sel;
static lv_obj_t *bt_stat1, *bt_stat2, *bt_trk, *bt_knob, *bt_box, *bt_msg, *bt_hdr, *bt_scanb, *bt_scanl, *bt_icon, *bt_codrow, *bt_codval, *bt_volrow, *bt_vollb, *bt_volb[2], *bt_list_sc;
static int hv_own;                                         /* 1: the connected device only obeys its own volume buttons, ours are grey */
static lv_obj_t *bt_row[BT_MAX], *bt_rt[BT_MAX], *bt_rs[BT_MAX], *bt_bar[BT_MAX][4];
static uint32_t bt_poll_t;
static int bt_autoscan;
static char bt_routed[18], bt_pend[40];
static unsigned bt_seen_seq;
static void bt_summary(char *b, size_t n)
{
    const bstat_t *s = bt_status();
    if (s->state == BTS_NA) snprintf(b, n, tr("Indisponible"));
    else if (s->state == BTS_OFF) snprintf(b, n, tr("Désactivé"));
    else if (s->cur_mac[0]) snprintf(b, n, tr("Connecté · %s"), s->cur_name);
    else snprintf(b, n, tr("Activé"));
}
static void bt_rows(void)
{
    const bstat_t *s = bt_status();
    bt_n = s->state == BTS_ON ? bt_list(bt_dv, BT_MAX) : 0;
    for (int i = 0; i < BT_MAX; i++) {
        if (i >= bt_n) { lv_obj_add_flag(bt_row[i], LV_OBJ_FLAG_HIDDEN); continue; }
        const bdev_t *d = &bt_dv[i];
        lv_obj_clear_flag(bt_row[i], LV_OBJ_FLAG_HIDDEN);
        set_txt(bt_rt[i], d->name); theme_text(bt_rt[i], d->connected ? T_ACC : T_TX);
        set_txt(bt_rs[i], d->connected ? tr("Connecté") : d->paired ? (d->rssi ? tr("Associé · à portée") : tr("Associé")) : tr("À associer"));
        for (int k = 0; k < 4; k++) { if (d->rssi) lv_obj_clear_flag(bt_bar[i][k], LV_OBJ_FLAG_HIDDEN); else lv_obj_add_flag(bt_bar[i][k], LV_OBJ_FLAG_HIDDEN); }
        bars_set(bt_bar[i], sig_bars(d->rssi), d->connected ? F_ACC : F_TX);
    }
    lv_obj_set_height(bt_box, bt_n * 52 + 8);
    if (s->state != BTS_ON) { set_txt(bt_msg, s->state == BTS_NA ? tr("Bluetooth indisponible sur cet appareil.") : tr("Activez le Bluetooth pour voir les appareils.")); lv_obj_clear_flag(bt_msg, LV_OBJ_FLAG_HIDDEN); }
    else if (!bt_n) { set_txt(bt_msg, bt_scanning() ? tr("Recherche en cours…") : tr("Aucun casque trouvé. Mettez-le en mode association, puis touchez « Rechercher ».")); lv_obj_clear_flag(bt_msg, LV_OBJ_FLAG_HIDDEN); }
    else lv_obj_add_flag(bt_msg, LV_OBJ_FLAG_HIDDEN);
}
static const char *const BTC_LABEL[BTC_N] = {N_("Automatique"), "SBC", "AAC", "aptX", "LDAC", "LDAC Max"};
static void bt_layout(int conn)                        /* the "Codec" and "Headset volume" lines are inserted below the state when headphones are connected */
{
    int dy = conn ? 112 : 0;
    lv_obj_set_y(bt_hdr, 158 + dy);
    lv_obj_set_y(bt_scanb, 148 + dy);
    lv_obj_set_y(bt_msg, 200 + dy);
    lv_obj_set_y(bt_list_sc, 182 + dy);
    lv_obj_set_height(bt_list_sc, SH - 182 - dy);
    if (conn) { lv_obj_clear_flag(bt_codrow, LV_OBJ_FLAG_HIDDEN); lv_obj_clear_flag(bt_volrow, LV_OBJ_FLAG_HIDDEN); }
    else { lv_obj_add_flag(bt_codrow, LV_OBJ_FLAG_HIDDEN); lv_obj_add_flag(bt_volrow, LV_OBJ_FLAG_HIDDEN); }
}
static int btc_base(int c) { return c == BTC_LDACHQ ? BTC_LDAC : c; }     /* the codec of the link, whatever the bitrate */
static void bt_status_refresh(void)
{
    const bstat_t *s = bt_status();
    char a[96], b[96] = "";
    int on = s->state == BTS_ON;
    if (s->state == BTS_NA) snprintf(a, sizeof a, tr("Bluetooth indisponible"));
    else if (s->state == BTS_OFF) snprintf(a, sizeof a, s->job == BTJ_POWER ? tr("Un instant…") : tr("Bluetooth désactivé"));
    else if (s->cur_mac[0]) { snprintf(a, sizeof a, tr("Connecté · %s"), s->cur_name); snprintf(b, sizeof b, tr("Le son sort par le Bluetooth")); }
    else { snprintf(a, sizeof a, tr("Activé · aucun appareil connecté")); snprintf(b, sizeof b, tr("Sortie : prise casque")); }
    if (s->job == BTJ_CONNECT || s->job == BTJ_RECALL) snprintf(b, sizeof b, tr("Connexion en cours…"));
    else if (s->job == BTJ_DISCONNECT) snprintf(b, sizeof b, tr("Déconnexion…"));
    else if (s->job == BTJ_FORGET) snprintf(b, sizeof b, tr("Suppression…"));
    else if (s->job == BTJ_POWER && s->state == BTS_ON) snprintf(b, sizeof b, tr("Un instant…"));
    set_txt(bt_stat1, a); set_txt(bt_stat2, b);
    tg_set(bt_trk, bt_knob, on);
    theme_text(bt_icon, s->cur_mac[0] ? T_ACC : T_TX2);
    if (on) { lv_obj_clear_flag(bt_hdr, LV_OBJ_FLAG_HIDDEN); lv_obj_clear_flag(bt_scanb, LV_OBJ_FLAG_HIDDEN); lv_obj_clear_flag(bt_box, LV_OBJ_FLAG_HIDDEN); }
    else { lv_obj_add_flag(bt_hdr, LV_OBJ_FLAG_HIDDEN); lv_obj_add_flag(bt_scanb, LV_OBJ_FLAG_HIDDEN); lv_obj_add_flag(bt_box, LV_OBJ_FLAG_HIDDEN); }
    bt_layout(on && s->cur_mac[0]);
    int cod = audio_get_bt_codec(), act = 0;
    unsigned cmask = 0;
    if (!s->cur_mac[0] || !btcaps_get(s->cur_mac, &cmask, &act) || act >= BTC_N) act = 0;
    char cv[64], ca[32];
    if (act && !cod) snprintf(cv, sizeof cv, "%s · %s", tr(BTC_LABEL[cod]), BTC_LABEL[act]);     /* "Automatic · AAC" */
    else if (act && act != btc_base(cod)) { snprintf(ca, sizeof ca, tr("actif : %s"), BTC_LABEL[act]); snprintf(cv, sizeof cv, "%s · %s", tr(BTC_LABEL[cod]), ca); }
    else snprintf(cv, sizeof cv, "%s", tr(BTC_LABEL[cod]));
    set_txt(bt_codval, cv);
    int hv = s->cur_mac[0] ? btfreq_volume() : -1;
    if (hv >= 0) snprintf(cv, sizeof cv, tr("Volume du casque : %d %%"), (hv * 100 + 63) / 127);
    set_txt(bt_vollb, hv >= 0 ? cv : tr("Volume du casque"));
    for (int i = 0; i < 2; i++) {
        lv_obj_set_style_opa(bt_volb[i], hv_own ? LV_OPA_30 : LV_OPA_COVER, 0);
        if (hv_own) lv_obj_clear_flag(bt_volb[i], LV_OBJ_FLAG_CLICKABLE); else lv_obj_add_flag(bt_volb[i], LV_OBJ_FLAG_CLICKABLE);
    }
    set_txt(bt_scanl, bt_scanning() ? tr("Recherche…") : tr("Rechercher"));
    theme_text(bt_scanl, bt_scanning() ? T_TX2 : T_ACC);
}
static void bt_enter(void)
{
    bt_poll_t = lv_tick_get();
    bt_autoscan = 1;
    bt_refresh();
    bt_status_refresh();
    bt_rows();
}
static void codec_sheet(void)
{
    const bstat_t *bs = bt_status();
    unsigned mask = 0;
    int act = 0;
    int known = bs->cur_mac[0] && btcaps_get(bs->cur_mac, &mask, &act);
    int cur_c = audio_get_bt_codec();
    gc_t it[BTC_N];
    char sub[120];
    static char ic[BTC_N][4];
    for (int i = 0; i < BTC_N; i++) {                                   /* order of BTC_x: from the lowest to the highest quality */
        ic[i][0] = 2; ic[i][1] = 'A' + i; ic[i][2] = i == cur_c ? '*' : ' ';
        it[i].icon = ic[i];
        it[i].label = tr(BTC_LABEL[i]);
        it[i].id = S_BC_0 + i;
        it[i].danger = 0;
        it[i].off = known && i > 0 && i != cur_c && !(mask >> btc_base(i) & 1) && !(mask & BTCAPS_OTHER && i >= BTC_APTX);   /* the headphones do not announce it */
    }
    /* one line about the codec in use (otherwise the chosen one); bitrates measured when sending (RAPPORT §89, §90) */
    static const char *const INFO[BTC_N] = {NULL,
        N_("SBC : universel, basique · ~330 kbit/s"), N_("AAC : bon à petit débit · ~310 kbit/s"),
        N_("aptX : débit constant · ~350 kbit/s"), N_("LDAC : débit adaptatif · ~310 kbit/s"),
        N_("LDAC Max : le plus fidèle · ~940 kbit/s")};
    int c = cur_c;
    if (known && act > 0 && act < BTC_N && !(cur_c == BTC_LDACHQ && act == BTC_LDAC)) c = act;
    const char *info = c == BTC_AAC && audio_get_bt_low() ? N_("AAC : débit réduit · ~200 kbit/s")
        : c != BTC_AUTO ? INFO[c]
        : known ? N_("Automatique : le meilleur disponible") : N_("Codecs du casque non lus : tous proposés");
    snprintf(sub, sizeof sub, "%s", tr(info));
    cx_clear();
    sheet_open(tr("Codec Bluetooth"), sub, it, BTC_N);
}
/* the volume keys of the player only change the signal; this one asks the headset to change its own volume, by one step (by a key, or by a level
 * for those that ignore the keys: hsvol.h).
 * The result is only known if the headset tells its volume: it comes a moment later, through ui_bt_event. */
static uint32_t hv_t;
static int hv_ask, hv_last = -1;
static hsvol_t hv_h;
static lv_timer_t *hv_tmr;
static void hv_toast(int v, int end)                           /* end: 1 maximum, -1 minimum */
{
    char t[96];
    if (end > 0 || v == 127) snprintf(t, sizeof t, "%s", tr("Volume du casque : maximum"));
    else if (end < 0 || v == 0) snprintf(t, sizeof t, "%s", tr("Volume du casque : minimum"));
    else { int p = (v * 100 + 63) / 127; snprintf(t, sizeof t, tr("Volume du casque : %d %%"), p < 1 ? 1 : p > 99 ? 99 : p); }
    ui_toast(t);
}
static int hv_set(const char *mac, int v)
{
    int r = btbus_volume_set(mac, v);
    L("bt : volume du casque = %d -> %d", v, r);
    return r;
}
#define HV_FILE DATA_DIR "/bt_novol"                       /* devices that ignore both volume commands (hsvol.h) */
static void hv_result(const char *mac, int obeys)
{
    int n = hsvol_saved(HV_FILE, mac);
    if (obeys) { if (n) hsvol_save(HV_FILE, mac, 0); return; }
    if (n < HSV_GIVEUP) hsvol_save(HV_FILE, mac, n + 1);
    hv_own = 1;
    L("bt : the headset does not change its volume (%d), buttons disabled", n + 1);
    ui_toast(tr("Réglez le volume sur le casque"));
    bt_status_refresh();
}
static void hv_tick(lv_timer_t *t)
{
    int knew = hv_h.obeys || hv_h.worked;
    const char *mac = bt_status()->cur_mac;
    int v = mac[0] ? hsvol_tick(&hv_h, btfreq_volume(), lv_tick_get()) : HSV_NONE;
    if (v >= 0) {
        L("bt : keys without effect on the headset, level sent instead");
        hv_ask = 1; hv_t = lv_tick_get();
        hv_set(mac, v);
    } else if (v == HSV_LOST) hv_result(mac, 0);
    if (mac[0] && !knew && (hv_h.obeys || hv_h.worked)) hv_result(mac, 1);
    if (!mac[0] || !hv_h.waiting) lv_timer_pause(t);
}
static void bt_headset_vol(int up)
{
    const char *mac = bt_status()->cur_mac;
    if (!mac[0] || hv_own) return;
    int knew = hv_h.obeys || hv_h.worked, to = hsvol_press(&hv_h, btfreq_volume(), up, lv_tick_get()), r = 0;
    if (!knew && (hv_h.obeys || hv_h.worked)) hv_result(mac, 1);
    if (hv_h.waiting) {
        if (!hv_tmr) hv_tmr = lv_timer_create(hv_tick, 100, NULL);
        lv_timer_resume(hv_tmr);
    }
    if (to == HSV_END) { hv_toast(btfreq_volume(), up ? 1 : -1); return; }
    if (to >= 0) r = hv_set(mac, to);
    else { r = btbus_volume(mac, up); L("bt : volume du casque %s -> %d", up ? "+" : "-", r); }
    static int last_v = -1, last_up;
    int v = btfreq_volume(), end = !r && to == HSV_KEY && btfreq_volume_end(v, up, last_v, last_up, lv_tick_elaps(hv_t));
    last_v = v; last_up = up;
    hv_ask = !r; hv_t = lv_tick_get();
    if (end) hv_toast(v, up ? 1 : -1);                /* already at the end: nothing will change */
    else if (!r && v >= 0) hv_toast(v, 0);            /* the level it last told, replaced as soon as it tells another one */
    else ui_toast(r ? tr("Le casque ne répond pas") : up ? tr("Volume du casque +") : tr("Volume du casque −"));
}
static void codec_set(int c)
{
    audio_set_bt_codec(c);
    app_save_req();
    bt_status_refresh();
    ui_toast(c ? tr("Codec imposé") : tr("Codec automatique"));
}
static void bt_open_screen(void)
{
    go(scr_bt);
    bt_enter();
}
static void bt_ui_tick(void)
{
    uint32_t now = lv_tick_get();
    const bstat_t *s = bt_status();
    if (s->state == BTS_ON && bt_autoscan && !s->job && !s->cur_mac[0]) { bt_autoscan = 0; bt_scan(); bt_status_refresh(); }
    if (now - bt_poll_t > 5000 && !s->job) { bt_poll_t = now; bt_refresh(); btcaps_refresh(); }
    if (btcaps_changed()) bt_status_refresh();
}
static void bt_toggle(void)
{
    const bstat_t *s = bt_status();
    if (s->state == BTS_NA) { ui_toast(tr("Bluetooth indisponible")); return; }
    if (s->job && s->job != BTJ_RECALL) { ui_toast(tr("Un instant…")); return; }
    int on = s->state != BTS_ON;
    if (bt_power(on) == 0) { bt_remember(on); bt_autoscan = 1; bt_status_refresh(); }
}
static void bt_scan_tap(void)
{
    const bstat_t *s = bt_status();
    if (s->state != BTS_ON || (s->job && s->job != BTJ_RECALL)) return;
    if (bt_scan() == 0) { bt_status_refresh(); bt_rows(); }
}
static void bt_row_act(int i)
{
    if (i < 0 || i >= bt_n) return;
    const bdev_t *d = &bt_dv[i];
    const bstat_t *s = bt_status();
    bt_sel = i;
    if (s->job && s->job != BTJ_RECALL) { ui_toast(tr("Un instant…")); return; }
    if (!d->paired) {
        if (bt_connect(d->mac, 1) == 0) { snprintf(bt_pend, sizeof bt_pend, "%s", d->name); ui_toast(tr("Association…")); bt_status_refresh(); }
        else ui_toast(tr("Impossible pour l'instant"));
        return;
    }
    gc_t it[2] = {{d->connected ? IC_PLAY : IC_PLAY, d->connected ? tr("Se déconnecter") : tr("Se connecter"), d->connected ? S_BT_DISC : S_BT_CONN, 0, 0}, {IC_RM, tr("Oublier"), S_BT_FORGET, 1, 0}};
    sheet_open(d->name, d->connected ? tr("Appareil actuel") : tr("Appareil associé"), it, 2);
}
static void bt_sheet_act(int id)
{
    if (bt_sel < 0 || bt_sel >= bt_n) return;
    const bdev_t *d = &bt_dv[bt_sel];
    if (id == S_BT_CONN) {
        if (bt_connect(d->mac, 0) == 0) { snprintf(bt_pend, sizeof bt_pend, "%s", d->name); ui_toast(tr("Connexion…")); } else ui_toast(tr("Impossible pour l'instant"));
    } else if (id == S_BT_DISC) {
        if (bt_disconnect(d->mac) == 0) ui_toast(tr("Déconnexion…")); else ui_toast(tr("Impossible pour l'instant"));
    } else if (id == S_BT_FORGET) {
        char t[120];
        snprintf(t, sizeof t, tr("Oublier « %.70s » ?"), d->name);
        gc_t it[2] = {{IC_RM, tr("Oublier"), S_BT_FORGETOK, 1, 0}, {"↩", tr("Annuler"), 0, 0, 0}};
        sheet_open(t, tr("L'association sera supprimée"), it, 2);
    } else if (id == S_BT_FORGETOK) {
        if (bt_forget(d->mac) == 0) { hsvol_save(HV_FILE, d->mac, 0); ui_toast(tr("Appareil oublié")); } else ui_toast(tr("Impossible pour l'instant"));
    }
    bt_status_refresh();
}
void ui_bt_event(void)
{
    const bstat_t *s = bt_status();
    int hv = btfreq_volume();
    if (hv != hv_last) {
        int had = hv_last;
        hv_last = hv;
        if (hv >= 0 && (had >= 0 || (hv_ask && lv_tick_elaps(hv_t) < 2000))) hv_toast(hv, 0);    /* also when changed on the headset; not the level told at the connection */
    }
    /* audio output: follows the connected device */
    if (strcmp(s->cur_mac, bt_routed)) {
        int had = bt_routed[0];
        memset(&hv_h, 0, sizeof hv_h);
        hv_own = s->cur_mac[0] && hsvol_saved(HV_FILE, s->cur_mac) >= HSV_GIVEUP;
        if (hv_own) L("bt : volume buttons disabled, this headset only obeys its own");
        snprintf(bt_routed, sizeof bt_routed, "%s", s->cur_mac);
        int paused = 0;
        if (had && !s->cur_mac[0]) {                    /* headphones gone: pause, so as not to go on through the jack */
            astatus_t as;
            audio_get_status(&as);
            if (as.state == AS_PLAYING) audio_pause();
            paused = as.state != AS_IDLE;               /* the engine may have noticed before us */
        }
        audio_set_bt(bt_routed);
        char t[96];
        if (s->cur_mac[0]) { snprintf(t, sizeof t, tr("Sortie : %.60s"), s->cur_name); ui_toast(t); }
        else if (had) ui_toast(paused ? tr("Bluetooth déconnecté : pause") : tr("Bluetooth déconnecté : sortie casque filaire"));
    }
    if (s->seq != bt_seen_seq) {
        bt_seen_seq = s->seq;
        if (s->last_job == BTJ_CONNECT && !s->last_ok) ui_toast(tr("Connexion impossible"));
        if (s->last_job == BTJ_POWER && !s->last_ok && s->state != BTS_ON) { /* normal turning off, or failed turning on */ }
    }
    if (s->cur_mac[0]) lv_obj_clear_flag(sb_bt, LV_OBJ_FLAG_HIDDEN); else lv_obj_add_flag(sb_bt, LV_OBJ_FLAG_HIDDEN);
    lv_obj_set_width(sb_mid, s->cur_mac[0] ? SW - 208 : SW - 184);     /* the title stops before the Bluetooth icon */
    lv_obj_t *a = lv_screen_active();
    if (a == scr_bt) { bt_status_refresh(); bt_rows(); }
    if (a == scr_set) settings_refresh();
}
static void build_bt(void)
{
    scr_bt = new_screen();
    lv_obj_add_event_cb(scr_bt, gesture_cb, LV_EVENT_GESTURE, NULL);
    lv_obj_t *b = tap(scr_bt, 0, SB_H, 56, 48, -1, 24, A_SET_BACK);
    ico(b, LV_SYMBOL_LEFT, S20, T_TX, 0, 0, 56, 48);
    lbt(scr_bt, f24, T_TX, 56, 34, 200, LEFT, "Bluetooth");
    lv_obj_t *tg = tap(scr_bt, SW - 12 - 52, SB_H + 6, 52, 36, -1, 18, A_BT_TOG);
    bt_trk = fbox(tg, 0, 5, 52, 26, F_SFHI, 13);
    bt_knob = fbox(tg, 4, 7, 22, 22, F_TX2, 11);
    lv_obj_t *c = card(scr_bt, 80, 64);
    bt_stat1 = lbl(c, f16, T_TX, 14, 10, 270, LEFT);
    bt_stat2 = lbl(c, f13, T_TX2, 14, 36, 270, LEFT);
    bt_icon = ico(c, LV_SYMBOL_BLUETOOTH, S20, T_TX2, 296, 0, 32, 64);
    bt_hdr = lbt(scr_bt, f13, T_TX2, 20, 158, 200, LEFT, tr("APPAREILS AUDIO"));
    bt_scanb = tap(scr_bt, SW - 12 - 130, 148, 130, 32, -1, 16, A_BT_SCAN);
    bt_scanl = ico(bt_scanb, tr("Rechercher"), f13, T_ACC, 0, 0, 130, 32);
    bt_msg = lbl(scr_bt, f16, T_TX2, 20, 200, 320, CENTER);
    lv_label_set_long_mode(bt_msg, LV_LABEL_LONG_WRAP);
    lv_obj_set_height(bt_msg, 90);
    bt_codrow = tap(scr_bt, 8, 150, 344, 48, F_SF, 12, A_BT_CODEC);
    lbt(bt_codrow, f16, T_TX, 14, 12, 150, LEFT, tr("Codec"));
    bt_codval = lbl(bt_codrow, f16, T_ACC, 120, 12, 170, RIGHT);
    ico(bt_codrow, LV_SYMBOL_RIGHT, S14, T_TX2, 300, 0, 34, 48);
    lv_obj_add_flag(bt_codrow, LV_OBJ_FLAG_HIDDEN);
    bt_volrow = fbox(scr_bt, 8, 206, 344, 48, F_SF, 12);
    bt_vollb = lbt(bt_volrow, f16, T_TX, 14, 12, 210, LEFT, tr("Volume du casque"));
    b = tap(bt_volrow, 232, 0, 52, 48, -1, 12, A_BT_VM); bt_volb[0] = b; ico(b, LV_SYMBOL_MINUS, S14, T_TX, 0, 0, 52, 48);
    b = tap(bt_volrow, 288, 0, 52, 48, -1, 12, A_BT_VP); bt_volb[1] = b; ico(b, LV_SYMBOL_PLUS, S14, T_TX, 0, 0, 52, 48);
    lv_obj_add_flag(bt_volrow, LV_OBJ_FLAG_HIDDEN);
    lv_obj_t *sc = lv_obj_create(scr_bt);
    bt_list_sc = sc;
    lv_obj_remove_style_all(sc);
    lv_obj_set_pos(sc, 0, 182);
    lv_obj_set_size(sc, SW, SH - 182);
    lv_obj_add_flag(sc, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_EVENT_BUBBLE);
    lv_obj_set_scroll_dir(sc, LV_DIR_VER);
    lv_obj_set_scrollbar_mode(sc, LV_SCROLLBAR_MODE_OFF);
    lv_obj_clear_flag(sc, LV_OBJ_FLAG_SCROLL_ELASTIC);
    bt_box = obj(sc, 0, 0, SW, 8);
    for (int i = 0; i < BT_MAX; i++) {
        lv_obj_t *r = tap(bt_box, 8, 4 + i * 52, 344, 48, F_SF, 12, A_BTN0 + i);
        lv_obj_add_flag(r, LV_OBJ_FLAG_SCROLL_CHAIN_VER);
        bt_row[i] = r;
        bt_rt[i] = lbl(r, f16, T_TX, 12, 4, 260, LEFT);
        bt_rs[i] = lbl(r, f13, T_TX2, 12, 26, 260, LEFT);
        for (int k = 0; k < 4; k++) bt_bar[i][k] = fbox(r, 300 + k * 9, 36 - (8 + k * 5), 6, 8 + k * 5, F_SEP, 1);
        lv_obj_add_flag(r, LV_OBJ_FLAG_HIDDEN);
    }
    lv_obj_set_style_pad_bottom(sc, 8, 0);
}
/* ---- actions of milestone 5: returns 1 if the identifier is handled */
static void bl_slider_cb(lv_event_t *e)
{
    lv_obj_t *s = lv_event_get_target(e);
    app_set_bl(8 + lv_slider_get_value(s) * 247 / 1000);
    char b[16];
    snprintf(b, sizeof b, "%d %%", (app_get_bl() - 8) * 100 / 247);
    set_txt(set_bl_val, b);
}
static int m5_act(int id)
{
    if (id >= A_WFN0 && id < A_WFN0 + WF_MAX) { wf_row_act(id - A_WFN0); return 1; }
    if (id >= A_BTN0 && id < A_BTN0 + BT_MAX) { bt_row_act(id - A_BTN0); return 1; }
    if (id >= A_TZ0 && id < A_TZ0 + TZ_N) { clk_set_tz(id - A_TZ0); tz_refresh(); clk_screen_refresh(); app_save_req(); return 1; }
    switch (id) {
    case A_WF_OPEN: wf_open(); return 1;
    case A_WF_TOG: {
        const wstat_t *w = net_wifi();
        if (w->state == WF_BUSY) return 1;
        int on = w->state == WF_OFF;
        if (on) unlink(DATA_DIR "/nowifi");                     /* read at startup: Wi-Fi left off if turned off here */
        else { FILE *f = fopen(DATA_DIR "/nowifi", "w"); if (f) fclose(f); }
        wifi_set(on);
        net_refresh();
        wf_status_refresh();
        return 1;
    }
    case A_WPW_OK: wpw_commit(); return 1;
    case A_WPW_CANCEL: go(scr_wf); return 1;
    case A_CLK_OPEN: go(scr_clk); return 1;
    case A_CLK_BACK: go(scr_clk); return 1;
    case A_TZ_OPEN: go(scr_tz); return 1;
    case A_NTP_AUTO: net_set_auto_ntp(!net_get_auto_ntp()); clk_screen_refresh(); app_save_req(); return 1;
    case A_NTP_NOW:
        if (net_wifi()->state != WF_ON) ui_toast(tr("Connectez d'abord le Wi-Fi"));
        else if (ntp_start() == 0) { ntp_user = 1; clk_screen_refresh(); }
        return 1;
    case A_MAN_OPEN: man_open(); return 1;
    case A_MAN_OK:
        if (clk_set_manual(man_v[2], man_v[1], man_v[0], man_v[3], man_v[4]) == 0) { ui_toast(tr("Heure réglée")); app_save_req(); go(scr_clk); } else ui_toast(tr("Réglage impossible"));
        return 1;
    case A_WF_SLP: net_set_sleep_off(!net_get_sleep_off()); app_save_req(); return 1;
    case A_WG_TOG: {
        int e = wgapp_set(!wgapp_on());
        if (e) ui_toast(e == -1 ? tr("Pas de wireguard.conf sur la carte") : tr("wireguard.conf illisible"));
        reach_reset();
        app_save_req();
        wg_row_refresh();
        return 1;
    }
    case A_BT_LOW:
        if (!btlow_available(BTLOW_SRC)) ui_toast(tr("Indisponible avec ce firmware"));
        else { audio_set_bt_low(!audio_get_bt_low()); app_save_req(); }
        return 1;
    case A_FW_UPD: fw_ask(); return 1;
    case A_FW_HIBY: hiby_ask(); return 1;
    case A_BT: bt_open_screen(); return 1;
    case A_BT_CODEC: codec_sheet(); return 1;
    case A_BT_VM: case A_BT_VP: bt_headset_vol(id == A_BT_VP); return 1;
    case A_BT_TOG: bt_toggle(); return 1;
    case A_BT_SCAN: bt_scan_tap(); return 1;
    }
    return 0;
}
void ui_net_event(void)
{
    sb_clock_refresh();
    lv_obj_t *a = lv_screen_active();
    if (a == scr_wf) { wf_status_refresh(); wg_row_refresh(); }
    if (a == scr_set) settings_refresh();
    if (a == scr_clk) clk_screen_refresh();
    int ns = ntp_state();
    static int last_ns;
    if (ns != last_ns) {
        last_ns = ns;
        if (ns == NTP_OK) { app_save_req(); if (ntp_user) ui_toast(tr("Heure synchronisée")); }
        else if (ns == NTP_FAIL && ntp_user) ui_toast(tr("Synchronisation impossible"));
        if (ns == NTP_OK || ns == NTP_FAIL) ntp_user = 0;
    }
}
static void m5_tick(void)                 /* every 250 ms */
{
    static int last_min = -1;
    time_t t = time(NULL);
    if (t / 60 != last_min) { last_min = (int)(t / 60); sb_clock_refresh(); if (lv_screen_active() == scr_clk) clk_screen_refresh(); }
    lv_obj_t *a = lv_screen_active();
    if (a == scr_wf) { wf_tick(); wg_row_refresh(); }
    if (a == scr_bt) bt_ui_tick();
}
static void build_wifi(void)
{
    scr_wf = new_screen();
    lv_obj_add_event_cb(scr_wf, gesture_cb, LV_EVENT_GESTURE, NULL);
    lv_obj_t *b = tap(scr_wf, 0, SB_H, 56, 48, -1, 24, A_SET_BACK);
    ico(b, LV_SYMBOL_LEFT, S20, T_TX, 0, 0, 56, 48);
    lbt(scr_wf, f24, T_TX, 56, 34, 200, LEFT, "Wi-Fi");
    lv_obj_t *tg = tap(scr_wf, SW - 12 - 52, SB_H + 6, 52, 36, -1, 18, A_WF_TOG);
    wf_trk = fbox(tg, 0, 5, 52, 26, F_SFHI, 13);
    wf_knob = fbox(tg, 4, 7, 22, 22, F_TX2, 11);
    lv_obj_t *c = card(scr_wf, 80, 64);
    wf_stat1 = lbl(c, f16, T_TX, 14, 10, 270, LEFT);
    wf_stat2 = lbl(c, f13, T_TX2, 14, 36, 250, LEFT);
    for (int k = 0; k < 4; k++) wf_sbar[k] = fbox(c, 292 + k * 10, 50 - (8 + k * 6), 7, 8 + k * 6, F_SEP, 1);
    lv_obj_t *wc = card(scr_wf, 152, 56);
    lv_obj_t *wr = tap(wc, 0, 0, 336, 56, -1, 14, A_WG_TOG);
    lbt(wr, f16, T_TX, 14, 7, 250, LEFT, "WireGuard");
    wg_sub = lbl(wr, f13, T_TX2, 14, 31, 256, LEFT);
    wg_trk = fbox(wr, 278, 15, 46, 26, F_SFHI, 13);
    wg_knob = fbox(wr, 280, 17, 22, 22, F_TX2, 11);
    wf_hdr = lbt(scr_wf, f13, T_TX2, 20, 222, 300, LEFT, tr("RÉSEAUX"));
    wf_msg = lbl(scr_wf, f16, T_TX2, 20, 254, 320, CENTER);
    set_txt(wf_msg, tr("Activez le Wi-Fi pour voir les réseaux."));
    lv_label_set_long_mode(wf_msg, LV_LABEL_LONG_WRAP);
    lv_obj_set_height(wf_msg, 60);
    lv_obj_t *sc = lv_obj_create(scr_wf);
    lv_obj_remove_style_all(sc);
    lv_obj_set_pos(sc, 0, 240);
    lv_obj_set_size(sc, SW, SH - 240);
    lv_obj_add_flag(sc, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_EVENT_BUBBLE);
    lv_obj_set_scroll_dir(sc, LV_DIR_VER);
    lv_obj_set_scrollbar_mode(sc, LV_SCROLLBAR_MODE_OFF);
    lv_obj_clear_flag(sc, LV_OBJ_FLAG_SCROLL_ELASTIC);
    wf_box = obj(sc, 0, 0, SW, 8);
    for (int i = 0; i < WF_MAX; i++) {
        lv_obj_t *r = tap(wf_box, 8, 4 + i * 52, 344, 48, F_SF, 12, A_WFN0 + i);
        lv_obj_add_flag(r, LV_OBJ_FLAG_SCROLL_CHAIN_VER);
        wf_row[i] = r;
        wf_rt[i] = lbl(r, f16, T_TX, 12, 4, 220, LEFT);
        wf_rs[i] = lbl(r, f13, T_TX2, 12, 26, 230, LEFT);
        for (int k = 0; k < 4; k++) wf_bar[i][k] = fbox(r, 300 + k * 9, 36 - (8 + k * 5), 6, 8 + k * 5, F_SEP, 1);
        lv_obj_add_flag(r, LV_OBJ_FLAG_HIDDEN);
    }
    lv_obj_set_style_pad_bottom(sc, 8, 0);
    lv_obj_set_scroll_dir(sc, LV_DIR_VER);
}
static void build_wpw(void)
{
    scr_wpw = new_screen();
    lv_obj_t *b = tap(scr_wpw, 8, 34, 100, 44, -1, 22, A_WPW_CANCEL);
    ico(b, tr("Annuler"), f16, T_TX2, 0, 0, 100, 44);
    b = tap(scr_wpw, SW - 12 - 120, 36, 120, 40, F_ACC, 20, A_WPW_OK);
    ico(b, tr("Connecter"), f16, T_ON, 0, 0, 120, 40);
    lbt(scr_wpw, f13, T_TX2, 16, 92, SW - 32, LEFT, tr("Mot de passe du réseau"));
    wpw_title = lbl(scr_wpw, f20, T_TX, 16, 110, SW - 32, LEFT);
    fbox(scr_wpw, 12, 146, 336, 48, F_SF, 24);
    wpw_field = lbl(scr_wpw, f16, T_TX, 28, 146 + (48 - lv_font_get_line_height(f16)) / 2, 304, LEFT);
    wpw_err = lbl(scr_wpw, f13, T_ERR, 16, 202, SW - 32, LEFT);
}
static void build_clock(void)
{
    scr_clk = new_screen();
    lv_obj_add_event_cb(scr_clk, gesture_cb, LV_EVENT_GESTURE, NULL);
    lv_obj_t *b = tap(scr_clk, 0, SB_H, 56, 48, -1, 24, A_SET_BACK);
    ico(b, LV_SYMBOL_LEFT, S20, T_TX, 0, 0, 56, 48);
    lbt(scr_clk, f24, T_TX, 56, 34, 280, LEFT, tr("Date et heure"));
    lv_obj_t *c = card(scr_clk, 84, 84);
    clk_time = lbl(c, f24, T_TX, 16, 10, 300, LEFT);
    clk_date = lbl(c, f13, T_TX2, 16, 50, 308, LEFT);
    c = tap(scr_clk, 12, 182, 336, 56, F_SF, 14, A_TZ_OPEN);
    lbt(c, f16, T_TX, 12, 16, 130, LEFT, tr("Fuseau horaire"));
    clk_tzv = lbl(c, f13, T_TX2, 130, 19, 168, RIGHT);
    ico(c, LV_SYMBOL_RIGHT, S14, T_TX2, 306, 0, 22, 56);
    c = tap(scr_clk, 12, 248, 336, 56, F_SF, 14, A_NTP_AUTO);
    lbt(c, f16, T_TX, 12, 8, 250, LEFT, tr("Synchronisation auto"));
    lbt(c, f13, T_TX2, 12, 33, 250, LEFT, tr("À chaque connexion Wi-Fi"));
    clk_atrk = fbox(c, 278, 15, 46, 26, F_SFHI, 13);
    clk_aknob = fbox(c, 280, 17, 22, 22, F_TX2, 11);
    c = tap(scr_clk, 12, 314, 336, 56, F_SF, 14, A_NTP_NOW);
    lbt(c, f16, T_TX, 12, 8, 300, LEFT, tr("Synchroniser maintenant"));
    clk_nows = lbl(c, f13, T_TX2, 12, 33, 300, LEFT);
    c = tap(scr_clk, 12, 380, 336, 56, F_SF, 14, A_MAN_OPEN);
    lbt(c, f16, T_TX, 12, 16, 250, LEFT, tr("Régler à la main"));
    ico(c, LV_SYMBOL_RIGHT, S14, T_TX2, 306, 0, 22, 56);
}
static void build_tz(void)
{
    scr_tz = new_screen();
    lv_obj_add_event_cb(scr_tz, gesture_cb, LV_EVENT_GESTURE, NULL);
    lv_obj_t *b = tap(scr_tz, 0, SB_H, 56, 48, -1, 24, A_CLK_BACK);
    ico(b, LV_SYMBOL_LEFT, S20, T_TX, 0, 0, 56, 48);
    lbt(scr_tz, f24, T_TX, 56, 34, 280, LEFT, tr("Fuseau horaire"));
    lv_obj_t *sc = lv_obj_create(scr_tz);
    lv_obj_remove_style_all(sc);
    lv_obj_set_pos(sc, 0, 80);
    lv_obj_set_size(sc, SW, SH - 80);
    lv_obj_add_flag(sc, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_EVENT_BUBBLE);
    lv_obj_set_scroll_dir(sc, LV_DIR_VER);
    lv_obj_set_scrollbar_mode(sc, LV_SCROLLBAR_MODE_OFF);
    lv_obj_clear_flag(sc, LV_OBJ_FLAG_SCROLL_ELASTIC);
    lv_obj_set_style_pad_bottom(sc, 8, 0);
    for (int i = 0; i < TZ_N && i < 24; i++) {
        lv_obj_t *r = tap(sc, 8, tz_pos(i) * 52, 344, 48, F_SF, 12, A_TZ0 + i);
        lv_obj_add_flag(r, LV_OBJ_FLAG_SCROLL_CHAIN_VER);
        tz_row[i] = r;
        lbt(r, f16, T_TX, 12, 6, 200, LEFT, tr(TZ_LIST[i].name));
        char z[48];
        snprintf(z, sizeof z, "%s", TZ_LIST[i].tz);
        lbt(r, f13, T_TX2, 12, 28, 260, LEFT, z);
        tz_chk[i] = ico(r, LV_SYMBOL_OK, S14, T_ACC, 310, 0, 24, 48);
    }
    obj(sc, 0, TZ_N * 52 + 8, 4, 4);
}
static void build_manual(void)
{
    scr_man = new_screen();
    lv_obj_add_event_cb(scr_man, gesture_cb, LV_EVENT_GESTURE, NULL);
    lv_obj_t *b = tap(scr_man, 0, SB_H, 56, 48, -1, 24, A_CLK_BACK);
    ico(b, LV_SYMBOL_LEFT, S20, T_TX, 0, 0, 56, 48);
    lbt(scr_man, f24, T_TX, 56, 34, 280, LEFT, tr("Régler à la main"));
    static const char *const nm_c[5] = {N_("Jour"), N_("Mois"), N_("Année"), N_("Heure"), N_("Min")};
    static const int cxs[5] = {40, 104, 180, 256, 320};
    for (int i = 0; i < 5; i++) {
        lbt(scr_man, f13, T_TX2, cxs[i] - 32, 106, 64, CENTER, tr(nm_c[i]));
        for (int k = 0; k < 2; k++) {
            lv_obj_t *o = obj(scr_man, cxs[i] - 30, k ? 226 : 128, 60, 48);
            theme_pressed(o, F_SFHI);
            lv_obj_set_style_radius(o, 12, 0);
            lv_obj_add_flag(o, LV_OBJ_FLAG_CLICKABLE);
            ico(o, k ? LV_SYMBOL_DOWN : LV_SYMBOL_UP, S14, T_TX, 0, 0, 60, 48);
            void *ud = (void *)(intptr_t)(i + k * 5);
            lv_obj_add_event_cb(o, man_cb, LV_EVENT_SHORT_CLICKED, ud);
            lv_obj_add_event_cb(o, man_cb, LV_EVENT_LONG_PRESSED_REPEAT, ud);
        }
        man_val[i] = lbl(scr_man, f24, T_TX, cxs[i] - 32, 178, 64, CENTER);
    }
    lbt(scr_man, f13, T_TX2, 16, 296, SW - 32, CENTER, tr("Heure du fuseau choisi. La synchro NTP la corrige."));
    lv_obj_t *o = tap(scr_man, 12, 330, 336, 52, F_ACC, 26, A_MAN_OK);
    ico(o, tr("Enregistrer"), f16, T_ON, 0, 0, 336, 52);
}

static void m5_enter(lv_obj_t *scr)
{
    if (scr == scr_wf) { wf_status_refresh(); wg_row_refresh(); }
    if (scr == scr_clk) clk_screen_refresh();
    if (scr == scr_tz) tz_refresh();
    if (scr == scr_bt) bt_enter();
}

static void build_settings(void)
{
    scr_set = new_screen();
    lv_obj_add_event_cb(scr_set, gesture_cb, LV_EVENT_GESTURE, NULL);
    lv_obj_t *sc = lv_obj_create(scr_set);
    lv_obj_remove_style_all(sc);
    lv_obj_set_pos(sc, 0, SB_H);
    lv_obj_set_size(sc, SW, NAV_Y - SB_H);
    lv_obj_add_flag(sc, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_EVENT_BUBBLE);
    lv_obj_set_scroll_dir(sc, LV_DIR_VER);
    lv_obj_set_scrollbar_mode(sc, LV_SCROLLBAR_MODE_OFF);
    lv_obj_clear_flag(sc, LV_OBJ_FLAG_SCROLL_ELASTIC);
    lv_obj_set_style_pad_bottom(sc, 16, 0);
    int y = 0;                                              /* no page title: the bottom tab tells it */
    set_section(sc, y, SI_WIFI, tr("RÉSEAU"));
    lv_obj_t *c = card(sc, y + SEC_H, 120);
    lv_obj_t *r = tap(c, 0, 0, 276, 60, -1, 14, A_WF_OPEN);
    acc_icon(r, 8, 15, SI_WIFI);
    lbt(r, f16, T_TX, 46, 8, 210, LEFT, "Wi-Fi");
    set_wf_sub = lbl(r, f13, T_TX2, 46, 34, 230, LEFT);
    r = tap(c, 262, 0, 74, 60, -1, 14, A_WF_TOG);
    set_wf_trk = fbox(r, 16, 17, 46, 26, F_SFHI, 13);
    set_wf_knob = fbox(r, 18, 19, 22, 22, F_TX2, 11);
    fbox(c, 12, 60, 312, 1, F_SEP, 0);
    r = tap(c, 0, 61, 276, 59, -1, 14, A_BT);
    acc_icon(r, 8, 15, SI_BT);
    lbt(r, f16, T_TX, 46, 8, 210, LEFT, "Bluetooth");
    set_bt_sub = lbl(r, f13, T_TX2, 46, 33, 230, LEFT);
    r = tap(c, 262, 61, 74, 59, -1, 14, A_BT_TOG);
    set_bt_trk = fbox(r, 16, 17, 46, 26, F_SFHI, 13);
    set_bt_knob = fbox(r, 18, 19, 22, 22, F_TX2, 11);
    y += SEC_H + 120 + 10;
    set_section(sc, y, SI_SUN, tr("AFFICHAGE"));
    c = card(sc, y + SEC_H, 174);
    acc_icon(c, 8, 6, SI_SUN);
    lbt(c, f16, T_TX, 46, 10, 150, LEFT, tr("Luminosité"));
    set_bl_val = lbl(c, f13, T_TX2, 200, 13, 124, RIGHT);
    set_bl_sl = mk_slider(c, 20, 46, 296, 4, 1);
    lv_obj_add_event_cb(set_bl_sl, bl_slider_cb, LV_EVENT_VALUE_CHANGED, NULL);
    fbox(c, 12, 66, 312, 1, F_SEP, 0);
    r = tap(c, 0, 67, 336, 53, -1, 14, A_THEME_OPEN);
    acc_icon(r, 8, 11, SI_THEME);
    lbt(r, f16, T_TX, 46, 15, 140, LEFT, tr("Thème"));
    set_theme_val = lbl(r, f13, T_TX2, 192, 18, 108, RIGHT);
    ico(r, LV_SYMBOL_RIGHT, S14, T_TX2, 306, 0, 22, 53);
    fbox(c, 12, 120, 312, 1, F_SEP, 0);
    r = tap(c, 0, 121, 336, 53, -1, 14, A_SV_OPEN);
    acc_icon(r, 8, 11, SI_PICTURE);
    lbt(r, f16, T_TX, 46, 15, 170, LEFT, tr("Économiseur d'écran"));
    set_sv_val = lbl(r, f13, T_TX2, 216, 18, 84, RIGHT);
    ico(r, LV_SYMBOL_RIGHT, S14, T_TX2, 306, 0, 22, 53);
    y += SEC_H + 174 + 10;
    set_section(sc, y, SI_HEAD, tr("LECTURE"));
    c = card(sc, y + SEC_H, 64);
    acc_icon(c, 8, 17, SI_CAP);
    lbt(c, f16, T_TX, 46, 10, 174, LEFT, tr("Plafond de volume"));
    set_cap = lbl(c, f13, T_TX2, 46, 34, 174, LEFT);
    stepper(c, 8, A_CAP_M, A_CAP_P);
    y += SEC_H + 64 + 10;
    c = card(sc, y, 280);
    static const struct { const char *name; int act, icon; } snd[5] = {{N_("Sortie"), A_OUT_OPEN, SI_OUT}, {N_("Filtre numérique"), A_FLT_OPEN, SI_FILTER},
                                                                       {"ReplayGain", A_RG_OPEN, SI_LEVELS}, {N_("Égaliseur"), A_EQ_OPEN, SI_EQ}, {N_("Gain"), A_GAIN, SI_CAP}};
    for (int i = 0; i < 5; i++) {
        r = tap(c, 0, i * 56, 336, 55, -1, 14, snd[i].act);
        acc_icon(r, 8, 12, snd[i].icon);
        lbt(r, f16, T_TX, 46, 15, 150, LEFT, tr(snd[i].name));
        lv_obj_t *v = lbl(r, f13, T_TX2, 192, 18, 108, RIGHT);
        if (i == 0) set_out_val = v; else if (i == 1) set_flt_val = v; else if (i == 2) set_rg_val = v; else if (i == 3) set_eq_val = v; else set_gain_val = v;
        if (i < 4) ico(r, LV_SYMBOL_RIGHT, S14, T_TX2, 306, 0, 22, 55);         /* gain: each touch goes to the next one */
        if (i) fbox(c, 12, i * 56 - 1, 312, 1, F_SEP, 0);
    }
    y += 280 + 10;
    set_section(sc, y, SI_BOOKS, tr("BIBLIOTHÈQUE"));
    c = tap(sc, 12, y + SEC_H, 336, 56, F_SF, 14, A_THE);
    acc_icon(c, 8, 13, SI_SORT);
    lbt(c, f16, T_TX, 46, 16, 226, LEFT, tr("Ignorer « The » au tri"));
    set_the_trk = fbox(c, 278, 15, 46, 26, F_SFHI, 13);
    set_the_knob = fbox(c, 280, 17, 22, 22, F_TX2, 11);
    y += SEC_H + 56 + 10;
    set_section(sc, y, SI_GLOBE, tr("EN LIGNE"));
    c = card(sc, y + SEC_H, 112);
    r = tap(c, 0, 0, 336, 56, -1, 14, A_SRC0 + SA_OPEN);
    acc_icon(r, 8, 13, SI_USER);
    lbt(r, f16, T_TX, 46, 7, 256, LEFT, tr("Sources et comptes"));
    lbt(r, f13, T_TX2, 46, 31, 258, LEFT, tr("Navidrome, Jamendo, Audius, réseau"));
    ico(r, LV_SYMBOL_RIGHT, S14, T_TX2, 306, 0, 22, 56);
    fbox(c, 12, 56, 312, 1, F_SEP, 0);
    r = tap(c, 0, 57, 336, 55, -1, 14, A_RSHOW_OPEN);
    acc_icon(r, 8, 12, SI_EYE);
    lbt(r, f16, T_TX, 46, 15, 160, LEFT, tr("Radios affichées"));
    set_rshow_val = lbl(r, f13, T_TX2, 208, 18, 92, RIGHT);
    ico(r, LV_SYMBOL_RIGHT, S14, T_TX2, 306, 0, 22, 55);
    y += 112 + 10;
    c = card(sc, y + SEC_H, 296);
    r = tap(c, 0, 0, 336, 56, -1, 14, A_RQ_OPEN);
    acc_icon(r, 8, 13, SI_RADIO);
    lbt(r, f16, T_TX, 46, 16, 160, LEFT, tr("Qualité des radios"));
    set_rq_val = lbl(r, f13, T_TX2, 208, 19, 92, RIGHT);
    ico(r, LV_SYMBOL_RIGHT, S14, T_TX2, 306, 0, 22, 56);
    fbox(c, 12, 56, 312, 1, F_SEP, 0);
    acc_icon(c, 8, 74, SI_WAIT);
    lbt(c, f16, T_TX, 46, 67, 174, LEFT, tr("Tampon réseau"));
    set_nb_sub = lbl(c, f13, T_TX2, 46, 91, 176, LEFT);
    stepper(c, 65, A_NB_M, A_NB_P);
    fbox(c, 12, 121, 312, 1, F_SEP, 0);
    acc_icon(c, 8, 139, SI_PICTURE);
    lbt(c, f16, T_TX, 46, 132, 176, LEFT, tr("Cache des pochettes"));
    set_cc_sub = lbl(c, f13, T_TX2, 46, 156, 176, LEFT);
    stepper(c, 130, A_CC_M, A_CC_P);
    fbox(c, 12, 186, 312, 1, F_SEP, 0);
    r = tap(c, 0, 187, 336, 52, -1, 14, A_CC_CLEAR);
    acc_icon(r, 8, 11, SI_TRASH);
    lbt(r, f16, T_TX, 46, 14, 140, LEFT, tr("Vider le cache"));
    set_cc_all = lbl(r, f13, T_TX2, 188, 17, 136, RIGHT);
    fbox(c, 12, 239, 312, 1, F_SEP, 0);
    r = tap(c, 0, 240, 336, 56, -1, 14, A_DL_DIR);
    acc_icon(r, 8, 13, SI_FOLDER);
    lbt(r, f16, T_TX, 46, 7, 256, LEFT, tr("Dossier de téléchargement"));
    set_dl_sub = lbl(r, f13, T_TX2, 46, 31, 258, LEFT);
    ico(r, LV_SYMBOL_RIGHT, S14, T_TX2, 306, 0, 22, 56);
    y += SEC_H + 296 + 10;
    set_section(sc, y, SI_POWER, tr("AU DÉMARRAGE"));
    c = tap(sc, 12, y + SEC_H, 336, 56, F_SF, 14, A_RESUME);
    acc_icon(c, 8, 13, SI_RESUME);
    lbt(c, f16, T_TX, 46, 7, 228, LEFT, tr("Reprendre la lecture"));
    lbt(c, f13, T_TX2, 46, 31, 230, LEFT, tr("Dernière station ou dernier titre"));
    set_res_trk = fbox(c, 278, 15, 46, 26, F_SFHI, 13);
    set_res_knob = fbox(c, 280, 17, 22, 22, F_TX2, 11);
    y += SEC_H + 56 + 10;
    set_section(sc, y, SI_GEAR, tr("SYSTÈME"));
    c = card(sc, y + SEC_H, 482);
    acc_icon(c, 8, 17, SI_MOON);
    lbt(c, f16, T_TX, 46, 10, 174, LEFT, tr("Veille profonde"));
    set_sleep = lbl(c, f13, T_TX2, 46, 34, 174, LEFT);
    stepper(c, 8, A_SL_M, A_SL_P);
    fbox(c, 12, 64, 312, 1, F_SEP, 0);
    acc_icon(c, 8, 82, SI_POWER);
    lbt(c, f16, T_TX, 46, 75, 174, LEFT, tr("Extinction auto"));
    set_aoff = lbl(c, f13, T_TX2, 46, 99, 174, LEFT);
    stepper(c, 73, A_PO_M, A_PO_P);
    fbox(c, 12, 129, 312, 1, F_SEP, 0);
    r = tap(c, 0, 130, 336, 56, -1, 0, A_WF_SLP);
    acc_icon(r, 8, 13, SI_WIFIOFF);
    lbt(r, f16, T_TX, 46, 7, 228, LEFT, tr("Couper le Wi-Fi en veille"));
    lbt(r, f13, T_TX2, 46, 31, 228, LEFT, tr("Rallumé au réveil"));
    set_wsl_trk = fbox(r, 278, 15, 46, 26, F_SFHI, 13);
    set_wsl_knob = fbox(r, 280, 17, 22, 22, F_TX2, 11);
    fbox(c, 12, 186, 312, 1, F_SEP, 0);
    r = tap(c, 0, 187, 336, 52, -1, 0, A_CLK_OPEN);
    acc_icon(r, 8, 11, SI_CLOCK);
    lbt(r, f16, T_TX, 46, 14, 200, LEFT, tr("Date et heure"));
    set_clk_val = lbl(r, f13, T_TX2, 248, 17, 52, RIGHT);
    ico(r, LV_SYMBOL_RIGHT, S14, T_TX2, 306, 0, 22, 52);
    fbox(c, 12, 239, 312, 1, F_SEP, 0);
    r = tap(c, 0, 240, 336, 52, -1, 0, A_LANG_OPEN);
    acc_icon(r, 8, 11, SI_LANG);
    lbt(r, f16, T_TX, 46, 14, 140, LEFT, tr("Langue"));
    lbt(r, f13, T_TX2, 168, 17, 132, RIGHT, LANG_NAME[i18n_lang()]);
    ico(r, LV_SYMBOL_RIGHT, S14, T_TX2, 306, 0, 22, 52);
    fbox(c, 12, 292, 312, 1, F_SEP, 0);
    r = tap(c, 0, 293, 336, 52, -1, 0, A_RESCAN);
    acc_icon(r, 8, 11, SI_REFRESH);
    lbt(r, f16, T_TX, 46, 14, 270, LEFT, tr("Rescanner la bibliothèque"));
    fbox(c, 12, 345, 312, 1, F_SEP, 0);
    set_scan = lbl(c, f13, T_TX2, 46, 354, 280, LEFT);
    set_info = lbl(c, f13, T_TX2, 46, 376, 280, LEFT);
    fbox(c, 12, 402, 312, 1, F_SEP, 0);
    acc_icon(c, 8, 419, SI_INFO);
    lbt(c, f16, T_TX, 46, 412, 140, LEFT, HIBYUI_NAME);               /* version number + build identifier */
    lbt(c, f16, T_ACC, 150, 412, 174, RIGHT, HIBYUI_VERSION);
    set_ver = lbl(c, f13, T_TX2, 46, 436, 280, LEFT);
    { char u[96]; snprintf(u, sizeof u, tr("D'après %s"), HIBYUI_UPSTREAM); lbt(c, f13, T_TX2, 46, 456, 280, LEFT, u); }
    y += SEC_H + 482 + 10;
    set_section(sc, y, SI_BATT, tr("BATTERIE"));
    c = card(sc, y + SEC_H, 80);
    acc_icon(c, 8, 25, SI_BOLT);
    set_bat = lbl(c, f24, T_TX, 46, 8, 278, LEFT);
    set_bat2 = lbl(c, f13, T_TX2, 46, 46, 282, LEFT);
    y += SEC_H + 80 + 10;
    set_section(sc, y, SI_DEVICE, tr("APPAREIL"));
    c = card(sc, y + SEC_H, 56);
    r = tap(c, 0, 0, 336, 56, -1, 14, A_ABOUT);
    acc_icon(r, 8, 13, SI_SHEET);
    lbt(r, f16, T_TX, 46, 7, 256, LEFT, tr("Fiche technique"));
    lbt(r, f13, T_TX2, 46, 31, 260, LEFT, tr("Son, formats, Bluetooth, certification"));
    ico(r, LV_SYMBOL_RIGHT, S14, T_TX2, 306, 0, 22, 56);
    y += SEC_H + 56 + 10;
    set_section(sc, y, SI_FLASK, tr("EXPÉRIMENTAL"));
    c = card(sc, y + SEC_H, 56);
    r = tap(c, 0, 0, 336, 56, -1, 14, A_BT_LOW);
    acc_icon(r, 8, 13, SI_GAUGE);
    lbt(r, f16, T_TX, 46, 7, 228, LEFT, tr("Débit Bluetooth réduit"));
    lbt(r, f13, T_TX2, 46, 31, 232, LEFT, tr("AAC 196 kbit/s, contre les coupures"));
    set_low_trk = fbox(r, 278, 15, 46, 26, F_SFHI, 13);
    set_low_knob = fbox(r, 280, 17, 22, 22, F_TX2, 11);
    y += SEC_H + 56 + 10;
    set_section(sc, y, SI_CHIP, tr("FIRMWARE"));
    c = card(sc, y + SEC_H, 113);
    r = tap(c, 0, 0, 336, 56, -1, 14, A_FW_UPD);
    acc_icon(r, 8, 13, SI_UPLOAD);
    lbt(r, f16, T_TX, 46, 7, 256, LEFT, tr("Mettre à jour le firmware"));
    lbt(r, f13, T_TX2, 46, 31, 258, LEFT, tr("Fichier r3.upt sur la carte SD"));
    ico(r, LV_SYMBOL_RIGHT, S14, T_TX2, 306, 0, 22, 56);
    fbox(c, 12, 56, 312, 1, F_SEP, 0);
    r = tap(c, 0, 57, 336, 56, -1, 14, A_FW_HIBY);
    acc_icon(r, 8, 13, SI_UTURN);
    lbt(r, f16, T_TX, 46, 7, 256, LEFT, tr("Interface HiBy d'origine"));
    lbt(r, f13, T_TX2, 46, 31, 258, LEFT, tr("Redémarre sur le lecteur HiBy"));
    ico(r, LV_SYMBOL_RIGHT, S14, T_TX2, 306, 0, 22, 56);
    build_nav(scr_set, 3);
}

/* ------------------------------------------------------------- technical sheet
 * Only values read on the device or in its firmware (RAPPORT §34). Solid pill: tested;
 * empty pill: the support is there, but not tested with this interface. */
typedef struct { const char *t; int on; } chip_t;
/* pills laid out in lines in card c, from y on; returns the bottom of the last line */
static int chips(lv_obj_t *c, int y, const chip_t *v, int n)
{
    int x = 12;
    for (int i = 0; i < n; i++) {
        lv_point_t sz;
        lv_text_get_size(&sz, v[i].t, f13, 0, 0, LV_COORD_MAX, LV_TEXT_FLAG_NONE);
        int w = sz.x + 18;
        if (x + w > 324) { x = 12; y += 36; }
        lv_obj_t *b = fbox(c, x, y, w, 28, v[i].on ? F_ACC : F_TX2, 14);
        if (!v[i].on) fbox(b, 1, 1, w - 2, 26, F_SF, 13);
        ico(b, v[i].t, f13, v[i].on ? T_ON : T_TX2, 0, 0, w, 28);
        x += w + 6;
    }
    return y + 28;
}
/* "name ... value" lines of a card; returns its height */
static int spec_rows(lv_obj_t *p, int y, const char *const v[][2], int n)
{
    lv_obj_t *c = card(p, y, n * 40);
    for (int i = 0; i < n; i++) {
        if (i) fbox(c, 12, i * 40, 312, 1, F_SEP, 0);
        lbt(c, f13, T_TX2, 12, i * 40 + 12, 96, LEFT, tr(v[i][0]));
        lbt(c, f16, T_TX, 108, i * 40 + 9, 216, RIGHT, tr(v[i][1]));
    }
    return n * 40;
}
static void build_about(void)
{
    scr_about = new_screen();
    lv_obj_add_event_cb(scr_about, gesture_cb, LV_EVENT_GESTURE, NULL);
    lv_obj_t *back = tap(scr_about, 0, SB_H, 56, 48, -1, 24, A_SET_BACK);
    ico(back, LV_SYMBOL_LEFT, S20, T_TX, 0, 0, 56, 48);
    lbt(scr_about, f24, T_TX, 56, 34, 290, LEFT, tr("Fiche technique"));
    lv_obj_t *sc = lv_obj_create(scr_about);
    lv_obj_remove_style_all(sc);
    lv_obj_set_pos(sc, 0, 76);
    lv_obj_set_size(sc, SW, SH - 76);
    lv_obj_add_flag(sc, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_EVENT_BUBBLE);
    lv_obj_set_scroll_dir(sc, LV_DIR_VER);
    lv_obj_set_scrollbar_mode(sc, LV_SCROLLBAR_MODE_OFF);
    lv_obj_clear_flag(sc, LV_OBJ_FLAG_SCROLL_ELASTIC);
    lv_obj_set_style_pad_bottom(sc, 16, 0);

    int y = 4;
    lv_obj_t *c = card(sc, y, 64);
    lbt(c, f24, T_TX, 12, 6, 310, LEFT, "HiBy R3");
    lbt(c, f13, T_TX2, 12, 40, 310, LEFT, tr("1re génération · base firmware 3.7"));
    y += 64 + 14;

    section(sc, y, tr("SON FILAIRE"));
    c = card(sc, y + 18, 108);
    lbt(c, f24, T_ACC, 0, 8, 168, CENTER, tr("24 bits"));
    lbt(c, f13, T_TX2, 0, 42, 168, CENTER, tr("résolution"));
    lbt(c, f24, T_ACC, 168, 8, 168, CENTER, tr("384 kHz"));
    lbt(c, f13, T_TX2, 168, 42, 168, CENTER, tr("fréquence maximale"));
    fbox(c, 12, 68, 312, 1, F_SEP, 0);
    lbt(c, f16, T_TX, 12, 77, 312, CENTER, tr("DAC ESS Sabre ES9028 · casque 3,5 mm"));
    y += 18 + 108 + 14;

    static const chip_t lossless[] = {{"FLAC", 1}, {"ALAC", 1}, {"WAV", 1}, {"AIFF", 1}, {"DSD", 1}, {"APE", 0}};
    static const chip_t lossy[] = {{"MP3", 1}, {"AAC", 1}, {"OGG", 1}, {"Opus", 1}, {"WMA", 1}};
    section(sc, y, tr("FICHIERS LUS"));
    c = card(sc, y + 18, 172);
    lbt(c, f13, T_TX2, 12, 8, 312, LEFT, tr("Sans perte"));
    chips(c, 30, lossless, 6);
    lbt(c, f13, T_TX2, 12, 76, 312, LEFT, tr("Compressés"));
    chips(c, 98, lossy, 5);
    lbt(c, f13, T_TX2, 12, 142, 312, LEFT, tr("DSD sans conversion, donc sans égaliseur."));
    y += 18 + 172 + 14;

    static const chip_t codecs[] = {{"AAC", 1}, {"SBC", 0}, {"aptX", 0}, {"LDAC", 0}, {"UAT", 0}};
    section(sc, y, "BLUETOOTH");
    c = card(sc, y + 18, 150);
    lbt(c, f24, T_ACC, 12, 6, 312, LEFT, "Bluetooth 4.0 + EDR");
    lbt(c, f13, T_TX2, 12, 40, 312, LEFT, tr("Jusqu'à 3 Mbit/s · profil audio A2DP 1.2"));
    fbox(c, 12, 66, 312, 1, F_SEP, 0);
    lbt(c, f13, T_TX2, 12, 76, 312, LEFT, tr("Codecs vers le casque"));
    chips(c, 102, codecs, 5);
    y += 18 + 150 + 6;
    lbt(sc, f13, T_TX2, 20, y, 320, LEFT, tr("Pleine : essayé. Vide : présent, pas essayé."));
    y += 18 + 14;

    static const char *const net[][2] = {{"Wi-Fi", N_("802.11 b/g/n, 2,4 GHz")}, {N_("Sécurité"), "WPA2"}, {"USB", N_("Transfert de fichiers")}};
    section(sc, y, tr("CONNEXIONS"));
    y += 18 + spec_rows(sc, y + 18, net, 3) + 14;

    static const char *const hw[][2] = {{N_("Processeur"), "Ingenic X1000"}, {N_("Mémoire"), N_("56 Mo")}, {N_("Écran"), N_("360 × 480, tactile")}, {N_("Musique"), N_("Carte microSD")}};
    section(sc, y, tr("MATÉRIEL"));
    y += 18 + spec_rows(sc, y + 18, hw, 4) + 14;

    section(sc, y, tr("CERTIFICATION"));
    c = card(sc, y + 18, 64);
    lbt(c, f16, T_TX, 12, 9, 312, LEFT, "Giteki  R 208-180130");
    lbt(c, f13, T_TX2, 12, 36, 312, LEFT, tr("Conformité radio, Japon"));
}

#include "ui_thm.inc"
#include "ui_src.inc"
#include "ui_fav.inc"

static void build_dac(void)
{
    scr_dac = new_screen();
    lbt(scr_dac, f24, T_TX, 15, 120, 330, CENTER, tr("Mode DAC USB"));
    dac_l1 = lbl(scr_dac, f20, T_TX, 15, 176, 330, CENTER);
    dac_l2 = lbl(scr_dac, f13, T_TX2, 25, 214, 310, CENTER);
    lv_label_set_long_mode(dac_l2, LV_LABEL_LONG_WRAP);
    lv_obj_set_height(dac_l2, 60);
    lv_obj_t *b = tap(scr_dac, 40, 360, 280, 52, F_SF, 26, A_DAC_QUIT);
    ico(b, tr("Quitter le mode DAC"), f16, T_TX, 0, 0, 280, 52);
}
static void dac_refresh(void)
{
    dacst_t d;
    dac_status(&d);
    char b[64];
    if (d.streaming && d.rate > 0) {
        if (d.rate % 1000) snprintf(b, sizeof b, tr("%d,%d kHz · 24 bits"), d.rate / 1000, d.rate % 1000 / 100);
        else snprintf(b, sizeof b, tr("%d kHz · 24 bits"), d.rate / 1000);
        set_txt(dac_l1, b);
        set_txt(dac_l2, tr("Lecture du son de l'ordinateur\nVolume : touches Vol+ et Vol-, ou glisser le doigt"));
    } else if (d.running && d.fmt && d.fmt != 1) {
        set_txt(dac_l1, tr("Format non pris en charge"));
        set_txt(dac_l2, tr("Le DSD natif n'est pas disponible\nen mode DAC."));
    } else {
        set_txt(dac_l1, d.running ? tr("En attente du son…") : tr("Démarrage…"));
        set_txt(dac_l2, tr("Choisissez « R3 » comme sortie audio\nsur l'ordinateur, puis lancez la lecture."));
    }
}
static void build_usb(void)
{
    scr_usb = new_screen();
    build_dac();
    lbt(scr_usb, f24, T_TX, 15, 150, 330, CENTER, tr("Mode stockage USB"));
    lv_obj_t *m = lbl(scr_usb, f16, T_TX2, 25, 200, 310, CENTER);
    lv_label_set_long_mode(m, LV_LABEL_LONG_WRAP);
    lv_obj_set_height(m, 140);
    lv_label_set_text(m, tr("La carte SD est à l'ordinateur.\nLa lecture est désactivée.\n\nÉjectez le volume sur l'ordinateur,\npuis débranchez le câble."));

    usb_prompt = obj(lv_layer_top(), 0, 0, SW, SH);
    lv_obj_set_style_bg_color(usb_prompt, lv_color_black(), 0);          /* veil: translucent black in every theme */
    lv_obj_set_style_bg_opa(usb_prompt, LV_OPA_70, 0);
    lv_obj_add_flag(usb_prompt, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_t *cd = fbox(usb_prompt, 22, 100, 316, 282, F_SFHI, 16);
    lbt(cd, f24, T_TX, 10, 14, 296, CENTER, tr("Câble USB détecté"));
    lv_obj_t *m2 = lbl(cd, f13, T_TX2, 14, 54, 288, CENTER);
    lv_label_set_long_mode(m2, LV_LABEL_LONG_WRAP);
    lv_obj_set_height(m2, 54);
    lv_label_set_text(m2, tr("Stockage : la carte SD passe à l'ordinateur.\nDAC : le R3 joue le son de l'ordinateur."));
    lv_obj_t *b = tap(cd, 20, 116, 276, 48, F_ACC, 24, A_USB_STORAGE);
    ico(b, tr("Stockage"), f16, T_ON, 0, 0, 276, 48);
    b = tap(cd, 20, 170, 276, 48, F_SF, 24, A_USB_DAC);
    ico(b, "DAC USB", f16, T_TX, 0, 0, 276, 48);
    b = tap(cd, 20, 224, 276, 48, F_SF, 24, A_USB_IGNORE);
    ico(b, tr("Ignorer (charge seule)"), f16, T_TX, 0, 0, 276, 48);
    lv_obj_add_flag(usb_prompt, LV_OBJ_FLAG_HIDDEN);

    toast_lbl = lv_label_create(lv_layer_top());
    lv_obj_remove_style_all(toast_lbl);
    lv_obj_set_style_text_font(toast_lbl, f16, 0);
    theme_text(toast_lbl, T_TX);
    theme_fill(toast_lbl, F_SFHI, 0);
    lv_obj_set_style_pad_all(toast_lbl, 10, 0);
    lv_obj_set_style_radius(toast_lbl, 10, 0);
    lv_obj_set_style_max_width(toast_lbl, SW - 24, 0);
    lv_obj_align(toast_lbl, LV_ALIGN_CENTER, 0, -120);
    lv_obj_add_flag(toast_lbl, LV_OBJ_FLAG_HIDDEN);
}

/* ====================================================================== settings: refresh */
static const char *bat_sym(const bat_t *b)
{
    if (b->usb_online || b->ac_online) return LV_SYMBOL_CHARGE;
    int c = b->cap;
    return c >= 88 ? LV_SYMBOL_BATTERY_FULL : c >= 63 ? LV_SYMBOL_BATTERY_3 : c >= 38 ? LV_SYMBOL_BATTERY_2 : c >= 13 ? LV_SYMBOL_BATTERY_1 : LV_SYMBOL_BATTERY_EMPTY;
}
static const char *const RQ_NAME[3] = {"Max", N_("Haute"), N_("Économie")};
static const int NBUF_STEPS[6] = {2, 4, 6, 8, 12, 15}, CCMAX_STEPS[5] = {2, 3, 4, 5, 6};
static int step_of(const int *v, int n, int cur, int d)           /* value next to cur in the list, in direction d */
{
    int k = 0;
    for (int i = 0; i < n; i++) if (v[i] <= cur) k = i;
    k += d;
    return v[k < 0 ? 0 : k >= n ? n - 1 : k];
}
static void quality_sheet(void)
{
    int q = app_get_rq();
    gc_t it[3] = {{q == 0 ? LV_SYMBOL_OK : " ", "Max", S_Q_MAX, 0, 0}, {q == 1 ? LV_SYMBOL_OK : " ", tr("Haute"), S_Q_HIGH, 0, 0},
                  {q == 2 ? LV_SYMBOL_OK : " ", tr("Économie"), S_Q_ECO, 0, 0}};
    cx_clear();
    sheet_open(tr("Qualité des radios"), tr("Max : FLAC si la station en propose"), it, 3);
}
static void quality_set(int q)
{
    app_set_rq(q);
    if (cur.radio && cur.state == AS_PLAYING) audio_play_station(cur.radio - 1);      /* the station starts again with the new quality */
    settings_refresh();
}
static void cache_clear_act(void)
{
    long before = app_cache_bytes();
    app_cache_clear();
    cache_measure();
    char b[64];
    long freed = before - cache_b;
    snprintf(b, sizeof b, tr("Cache vidé · %ld,%ld Mo libérés"), freed / 1048576, freed % 1048576 * 10 / 1048576);
    ui_toast(b);
    settings_refresh();
}
static void settings_refresh(void)
{
    char b[160];
    if (!g_bat.valid) snprintf(b, sizeof b, "--");
    else if (g_bat.left_min < 0) snprintf(b, sizeof b, "%d %%", g_bat.cap);
    else {                                                              /* remaining time at the current use */
        char l[48];
        snprintf(l, sizeof l, tr("~%d h %02d"), g_bat.left_min / 60, g_bat.left_min % 60);
        snprintf(b, sizeof b, "%d %%  ·  %s", g_bat.cap, l);
    }
    set_txt(set_bat, b);
    const char *src = (g_bat.usb_online || g_bat.ac_online) ? tr("USB branché") : tr("Sur batterie");
    snprintf(b, sizeof b, "%d.%02d V · %s · %s", g_bat.mv / 1000, (g_bat.mv % 1000) / 10, src, g_bat.status);
    set_txt(set_bat2, b);
    if (!cur.att_cap) snprintf(b, sizeof b, tr("Aucun : plein volume"));
    else snprintf(b, sizeof b, tr("%s%d%s dB sous le maximum"), "−", cur.att_cap / 2, cur.att_cap % 2 ? tr(",5") : "");
    set_txt(set_cap, b);
    static const char *const OUT_SHORT[3] = {N_("Casque"), N_("Ligne"), N_("Coaxial")}, *const FLT_SHORT[3] = {N_("Net"), N_("Doux"), N_("Phase minimale")};
    astatus_t as;
    audio_get_status(&as);
    set_txt(set_out_val, as.bt ? "Bluetooth" : tr(OUT_SHORT[as.outm]));
    set_txt(set_flt_val, tr(FLT_SHORT[audio_get_filter()]));
    static const char *const GAIN_NAME[VG_N] = {N_("Gain faible"), N_("Gain moyen"), N_("Gain élevé")};
    set_txt(set_gain_val, tr(GAIN_NAME[audio_get_gain()]));
    int sm = app_get_sleep_min();
    if (sm) snprintf(b, sizeof b, tr("%d min"), sm); else snprintf(b, sizeof b, tr("désactivée"));
    set_txt(set_sleep, b);
    sm = app_get_auto_off();
    if (sm) snprintf(b, sizeof b, tr("après %d min sans activité"), sm); else snprintf(b, sizeof b, tr("désactivée"));
    set_txt(set_aoff, b);
    set_txt(set_theme_val, thm_label(theme_index()));
    set_txt(set_sv_val, sv_mode_label());
    wf_summary(b, sizeof b);
    { lv_point_t sz; lv_text_get_size(&sz, b, f13, 0, 0, LV_COORD_MAX, LV_TEXT_FLAG_NONE);     /* name + address too long: the name alone, */
      if (sz.x > 230 && net_wifi()->ssid[0] && strstr(b, net_wifi()->ssid) == b)   /* the address stays in the Wi-Fi screen */
          snprintf(b, sizeof b, "%s", net_wifi()->ssid); }
    set_txt(set_wf_sub, b);
    tg_set(set_wf_trk, set_wf_knob, net_wifi()->state != WF_OFF);
    bt_summary(b, sizeof b);
    set_txt(set_bt_sub, b);
    tg_set(set_bt_trk, set_bt_knob, bt_status()->state == BTS_ON);
    tg_set(set_wsl_trk, set_wsl_knob, net_get_sleep_off());
    tg_set(set_low_trk, set_low_knob, audio_get_bt_low());
    tg_set(set_res_trk, set_res_knob, app_get_resume());
    set_txt(set_rq_val, tr(RQ_NAME[app_get_rq()]));
    {
        int nh = 0;
        for (unsigned m = radio_hidden(); m; m >>= 1) nh += m & 1;
        if (nh) snprintf(b, sizeof b, "%s", trc(nh, "%d masquée", "%d masquées")); else snprintf(b, sizeof b, "%s", tr("Toutes"));
        set_txt(set_rshow_val, b);
    }
    snprintf(b, sizeof b, tr("%d s de musique en réserve"), app_get_nbuf());
    set_txt(set_nb_sub, b);
    snprintf(b, sizeof b, tr("%ld,%ld Mo sur %d Mo"), cover_b / 1048576, cover_b % 1048576 * 10 / 1048576, app_get_covmax());
    set_txt(set_cc_sub, b);
    snprintf(b, sizeof b, tr("%ld,%ld Mo en tout"), cache_b / 1048576, cache_b % 1048576 * 10 / 1048576);
    set_txt(set_cc_all, b);
    { char d[64]; app_get_dldir(d, sizeof d); snprintf(b, sizeof b, tr("Carte SD : %s"), d); set_txt(set_dl_sub, b); }
    clk_fmt(b, sizeof b);
    set_txt(set_clk_val, b);
    if (!lv_slider_is_dragged(set_bl_sl)) lv_slider_set_value(set_bl_sl, (app_get_bl() - 8) * 1000 / 247, LV_ANIM_OFF);
    snprintf(b, sizeof b, "%d %%", (app_get_bl() - 8) * 100 / 247);
    set_txt(set_bl_val, b);
    set_txt(set_rg_val, tr(RG_NAME[dsp_get_rg_mode()]));
    { int eon, epre; dsp_get_eq(&eon, &epre, NULL); set_txt(set_eq_val, eon ? tr(EQ_PRESET_NAME[epre]) : tr("Désactivé")); }
    int the = lib_get_skip_the();
    theme_fill(set_the_trk, the ? F_ACC : F_SFHI, 0);
    theme_fill(set_the_knob, the ? F_BG : F_TX2, 0);
    lv_obj_set_x(set_the_knob, the ? 300 : 280);
    int done, n = scan_progress(&done);
    if (!done) snprintf(b, sizeof b, tr("Analyse en cours : %d fichiers"), n);
    else snprintf(b, sizeof b, tr("%d pistes · %d albums · %d artistes"), lib ? lib->ntr : 0, lib ? lib->nalbs : 0, lib ? lib->narts : 0);
    set_txt(set_scan, b);
    mem_t mm;
    sys_mem(&mm);
    snprintf(b, sizeof b, tr("RAM disponible : %ld Mo sur %ld"), mm.avail / 1024, mm.total / 1024);
    set_txt(set_info, b);
    snprintf(b, sizeof b, tr("Construction %s · %s"), HIBYUI_BUILD_NO " · " HIBYUI_BUILD, HIBYUI_DATE);
    set_txt(set_ver, b);
}
/* ====================================================================== public API */
void ui_battery(const bat_t *b)
{
    g_bat = *b;
    if (!b->valid) return;
    char t[16];
    int role = (b->usb_online || b->ac_online) ? T_ACC : b->cap <= 15 ? T_ERR : T_TX2;
    snprintf(t, sizeof t, "%d %%", b->cap);
    set_txt(sb_pct, t); theme_text(sb_pct, role);
    set_txt(sb_ico, bat_sym(b)); theme_text(sb_ico, role);
    sv_bar_refresh();
    if (lv_screen_active() == scr_set) settings_refresh();
    if (scr_chg) chg_refresh();
}
static void toast_hide_cb(lv_timer_t *t) { (void)t; lv_obj_add_flag(toast_lbl, LV_OBJ_FLAG_HIDDEN); lv_timer_pause(toast_tmr); }
const char *ui_version(void)
{
    static char v[64];
    if (!v[0]) snprintf(v, sizeof v, "%s (%s, %s)", HIBYUI_VERSION, HIBYUI_BUILD_NO "-" HIBYUI_BUILD, HIBYUI_DATE);
    return v;
}
void ui_toast(const char *m)
{
    lv_label_set_text(toast_lbl, m);
    lv_obj_clear_flag(toast_lbl, LV_OBJ_FLAG_HIDDEN);
    lv_obj_align(toast_lbl, LV_ALIGN_CENTER, 0, -120);
    lv_timer_reset(toast_tmr);
    lv_timer_resume(toast_tmr);
}
void ui_usb_prompt(int show)
{
    if (show) lv_obj_clear_flag(usb_prompt, LV_OBJ_FLAG_HIDDEN); else lv_obj_add_flag(usb_prompt, LV_OBJ_FLAG_HIDDEN);
}
void ui_usb_mode(int on)
{
    lv_screen_load(on ? scr_usb : scr_chg ? scr_chg : scr_home);
    if (on) ui_usb_prompt(0);
    sb_refresh();
}
/* charge-only mode: the device was turned on by the cable. Big percentage, state of the charge, how to start */
static void chg_refresh(void)
{
    char b[16];
    if (g_bat.valid) snprintf(b, sizeof b, "%d %%", g_bat.cap); else snprintf(b, sizeof b, "--");
    set_txt(chg_pct, b);
    set_txt(chg_st, !strcmp(g_bat.status, "Full") ? tr("Charge terminée") : !strcmp(g_bat.status, "Charging") ? tr("En charge") : tr("USB branché"));
}
void ui_charge(const lv_font_t *big)
{
    if (!scr_chg) {
        scr_chg = new_screen();
        lv_obj_t *s = lbl(scr_chg, &lv_font_montserrat_28, T_ACC, 0, 120, SW, CENTER);
        lv_label_set_text(s, LV_SYMBOL_CHARGE);
        chg_pct = lbl(scr_chg, big ? big : f24, T_TX, 0, 170, SW, CENTER);
        chg_st = lbl(scr_chg, f20, T_TX2, 0, 290, SW, CENTER);
        lbt(scr_chg, f13, T_TX2, 20, 420, SW - 40, CENTER, tr("Maintenez Power pour démarrer"));
    }
    chg_refresh();
    lv_screen_load(scr_chg);
    sb_refresh();
}
void ui_dac_mode(int on)
{
    if (on) { dac_refresh(); ui_usb_prompt(0); }
    lv_screen_load(on ? scr_dac : scr_chg ? scr_chg : scr_home);
    sb_refresh();
}
int ui_get_tab(void) { return tab; }
void ui_set_tab(int t) { if (t >= 0 && t < R_N) tab = t; }      /* last open category (remembered; the library always opens on the menu) */
void ui_settings_open(void) { go(scr_set); }
int ui_get_theme(void) { return theme_persist_id(); }              /* what main.c saves */
static void theme_applied(void);
void ui_set_theme(int idx)
{
    if (idx < 0 || idx >= theme_count()) return;
    theme_set(idx);
    theme_applied();
}
/* after any change of the active theme */
static void theme_applied(void)
{
    corners_recolor();
    if (vl.obj) vl_update(&vl, 1);                  /* icons of the menu: accent colour of the new theme */
    thm_refresh();
    set_txt(set_theme_val, thm_label(theme_index()));
    app_save_req();
}
void ui_set_gray(int on) { theme_set_gray(on); corners_recolor(); }
void ui_show_page(const char *n)
{
    if (!strcmp(n, "home")) go(scr_home);
    else if (!strcmp(n, "lib")) go(scr_lib);
    else if (!strcmp(n, "np")) go(scr_np);
    else if (!strcmp(n, "set")) go(scr_set);
    else if (!strcmp(n, "thm")) go(scr_thm);
    else if (!strcmp(n, "about")) go(scr_about);
    else if (!strcmp(n, "src")) { src_refresh(); go(scr_src); }
    else if (!strcmp(n, "rg")) go(scr_rg);
    else if (!strcmp(n, "flt")) go(scr_flt);
    else if (!strcmp(n, "out")) go(scr_out);
    else if (!strcmp(n, "rshow")) go(scr_rshow);
    else if (!strcmp(n, "lang")) go(scr_lang);
    else if (!strcmp(n, "saver")) sv_act(A_SV_OPEN);
    else if (!strcmp(n, "savers")) sv_act(A_SV_FILE);
    else if (!strcmp(n, "eq")) go(scr_eq);
    else if (!strcmp(n, "wifi")) go(scr_wf);
    else if (!strcmp(n, "clock")) go(scr_clk);
    else if (!strcmp(n, "tz")) go(scr_tz);
    else if (!strcmp(n, "man")) man_open();
    else if (!strcmp(n, "wpw")) go(scr_wpw);
    else if (!strcmp(n, "bt")) bt_open_screen();
    else if (!strcmp(n, "search")) search_open();
    else if (!strcmp(n, "radio")) go(scr_radio);
    else if (!strcmp(n, "rparadise")) rlist_open(RGRP_PARADISE);
    else if (!strcmp(n, "rfrance")) rlist_open(RGRP_FRANCE);
    else if (!strcmp(n, "explore")) rl_show(RL_EXPLORE, 0);
    else if (!strcmp(n, "liked")) rl_show(RL_LIKED, 0);
    else if (!strcmp(n, "hist")) np_list();
}
void ui_search_set(const char *q)                 /* test: direct input into the search */
{
    search_open();
    snprintf(sq, sizeof sq, "%s", q);
    sr_changed();
    lv_timer_pause(sr_tmr);
    lv_timer_pause(sr_net_tmr);
    sr_run();
    sr_net_go(0);
}
void ui_search_filter(int f) { if (f >= 0 && f < SF_N) { sr_filter = f; sr_run(); sr_net_go(0); lv_obj_update_layout(sr_chip[f]); lv_obj_scroll_to_view(sr_chip[f], LV_ANIM_OFF); } }
void ui_sheet_close(void) { sheet_close(); }
void ui_open_np(void) { go(scr_np); }
void ui_close_np(void) { if (lv_screen_active() == scr_np) go(scr_home); }
lib_t *ui_lib(void) { return lib; }
void ui_wake(void) { if (cur.radio) cover_show(); lv_obj_invalidate(lv_screen_active()); lv_obj_invalidate(lv_layer_top()); }

/* ====================================================================== volume bar overlay
 * Physical keys or finger: a press on Vol+/Vol- shows a panel with a vertical bar; the whole screen serves as
 * touch surface: the thumb slides up / down, anywhere, **relatively** (the starting value is the one at the
 * moment of the touch, nothing to aim at). The panel closes 1.5 s after the last action; a simple touch closes it. */
#define VOL_DRAG_PX  320            /* slide that covers 0 -> 100 % */
#define VOL_UP_P10_S 400            /* fastest rise: 40 % per second (a sudden gesture does not go up at once) */
#define VOL_CARD_W   148
#define VOL_CARD_H   400
#define VOL_BAR_W    96
#define VOL_BAR_Y    58
#define VOL_BAR_H    286
static lv_obj_t *vol_fill, *vol_num, *vol_ico;
static int vol_touch, vol_moved, vol_y0, vol_p0, vol_out;   /* finger down, has moved, starting y, starting % x10, applied % x10 */
static uint32_t vol_t_last;

static void vol_hide_cb(lv_timer_t *t) { (void)t; if (vol_touch) return; lv_obj_add_flag(vol_ov, LV_OBJ_FLAG_HIDDEN); lv_timer_pause(vol_tmr); }
static int vol_bt;                                           /* Bluetooth: no DAC, own scale (volscale.h) */
static int vol_top(void) { return vol_bt ? 1000 : vs_max(audio_get_gain(), cur.att_cap) * 10; }
static int vol_pct10(void)
{
    if (!vol_bt) return vs_pct(audio_get_gain(), cur.att, cur.att_cap) * 10;
    return vs_bt_pct(audio_get_gain(), cur.att, cur.att_cap) * 10;
}
static int vol_att_of(int p10)
{
    if (!vol_bt) return vs_att_cap(audio_get_gain(), (p10 + 5) / 10, cur.att_cap);
    return vs_bt_att(audio_get_gain(), (p10 + 5) / 10, cur.att_cap);
}
static void vol_draw(int p10)
{
    int h = VOL_BAR_H * p10 / 1000;
    lv_obj_set_y(vol_fill, VOL_BAR_H - h);
    lv_obj_set_height(vol_fill, h);
    char b[16];
    snprintf(b, sizeof b, "%d %%", (p10 + 5) / 10);
    set_txt(vol_num, b);
    set_txt(vol_ico, p10 == 0 ? LV_SYMBOL_MUTE : p10 < 500 ? LV_SYMBOL_VOLUME_MID : LV_SYMBOL_VOLUME_MAX);
}
static void vol_cb(lv_event_t *e)
{
    lv_event_code_t c = lv_event_get_code(e);
    lv_point_t p = {0, 0};
    lv_indev_t *d = lv_indev_active();
    if (d) lv_indev_get_point(d, &p);
    if (c == LV_EVENT_PRESSED) {
        vol_touch = 1; vol_moved = 0; vol_y0 = p.y; vol_p0 = vol_out; vol_t_last = lv_tick_get();
        lv_timer_pause(vol_tmr);
    } else if (c == LV_EVENT_PRESSING && vol_touch) {
        uint32_t now = lv_tick_get(), dt = now - vol_t_last;
        vol_t_last = now;
        if (p.y - vol_y0 > 8 || vol_y0 - p.y > 8) vol_moved = 1;
        int tgt = vol_p0 + (vol_y0 - p.y) * 1000 / VOL_DRAG_PX;
        if (tgt < 0) tgt = 0;
        if (tgt > vol_top()) tgt = vol_top();
        int out = vol_out;
        if (tgt <= out) out = tgt;                                   /* lowering: at once */
        else { int up = (int)(dt * VOL_UP_P10_S / 1000); if (up < 1) up = 1; out = tgt - out > up ? out + up : tgt; }
        if (out != vol_out) {
            int a = vol_att_of(out);
            vol_out = out;
            audio_vol_set(a);
            cur.att = a;                                             /* the engine will confirm through its state */
            vol_draw(out);
        }
    } else if (c == LV_EVENT_RELEASED || c == LV_EVENT_PRESS_LOST) {
        vol_touch = 0;
        lv_timer_reset(vol_tmr);
        lv_timer_resume(vol_tmr);
    } else if (c == LV_EVENT_CLICKED && !vol_moved) {
        lv_obj_add_flag(vol_ov, LV_OBJ_FLAG_HIDDEN);                 /* simple touch: close */
        lv_timer_pause(vol_tmr);
    }
}
int ui_vol_shown(void) { return !lv_obj_has_flag(vol_ov, LV_OBJ_FLAG_HIDDEN); }
void ui_vol_flash(void)
{
    astatus_t s;
    audio_get_status(&s);
    cur.att = s.att; cur.att_cap = s.att_cap; vol_bt = s.bt;
    if (!s.bt && s.outm != AOUT_PHONES) {
        lv_obj_add_flag(vol_ov, LV_OBJ_FLAG_HIDDEN);
        ui_toast(s.outm == AOUT_LINE ? tr("Sortie ligne : volume fixe (Vol - la quitte)") : tr("Coaxial : volume sur l'appareil relié"));
        return;
    }
    if (!vol_touch) { vol_out = vol_pct10(); vol_draw(vol_out); }
    lv_obj_clear_flag(vol_ov, LV_OBJ_FLAG_HIDDEN);
    lv_obj_move_foreground(vol_ov);
    if (!vol_touch) { lv_timer_reset(vol_tmr); lv_timer_resume(vol_tmr); }
}
static void build_vol(void)
{
    vol_ov = obj(lv_layer_top(), 0, 0, SW, SH);
    lv_obj_set_style_bg_color(vol_ov, lv_color_black(), 0);            /* veil: translucent black in every theme */
    lv_obj_set_style_bg_opa(vol_ov, LV_OPA_50, 0);
    lv_obj_add_flag(vol_ov, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(vol_ov, vol_cb, LV_EVENT_ALL, NULL);
    lv_obj_t *cd = fbox(vol_ov, (SW - VOL_CARD_W) / 2, (SH - VOL_CARD_H) / 2, VOL_CARD_W, VOL_CARD_H, F_SF, 28);
    vol_num = lbl(cd, S28, T_TX, 0, 14, VOL_CARD_W, CENTER);
    lv_obj_set_height(vol_num, 34);
    lv_obj_t *bar = fbox(cd, (VOL_CARD_W - VOL_BAR_W) / 2, VOL_BAR_Y, VOL_BAR_W, VOL_BAR_H, F_SFHI, 34);
    lv_obj_set_style_clip_corner(bar, true, 0);
    vol_fill = fbox(bar, 0, VOL_BAR_H, VOL_BAR_W, 0, F_ACC, 0);
    vol_ico = ico(cd, LV_SYMBOL_VOLUME_MAX, S28, T_TX2, 0, VOL_BAR_Y + VOL_BAR_H + 4, VOL_CARD_W, VOL_CARD_H - VOL_BAR_Y - VOL_BAR_H - 8);
    lv_obj_add_flag(vol_ov, LV_OBJ_FLAG_HIDDEN);
    vol_tmr = lv_timer_create(vol_hide_cb, 1500, NULL);
    lv_timer_pause(vol_tmr);
}
/* ---- information window of the magic equalizer: accent disc + star, state in large, chosen preset */
static lv_obj_t *mg_ov, *mg_card, *mg_disc, *mg_spk_on, *mg_spk_off, *mg_state, *mg_l1, *mg_l2;
static lv_timer_t *mg_tmr;
#define MG_W 280
#define MG_H 236
static void mg_hide_cb(lv_timer_t *t) { (void)t; lv_obj_add_flag(mg_ov, LV_OBJ_FLAG_HIDDEN); lv_timer_pause(mg_tmr); }
static void mg_click_cb(lv_event_t *e) { (void)e; mg_hide_cb(NULL); }
static void mg_anim_y(void *o, int32_t v) { lv_obj_set_style_translate_y(o, v, 0); }
static void mg_modal(int on, const char *state_extra, const char *l1, const char *l2)
{
    (void)state_extra;
    theme_fill(mg_disc, on ? F_ACC : F_SFHI, 0);
    if (on) { lv_obj_clear_flag(mg_spk_on, LV_OBJ_FLAG_HIDDEN); lv_obj_add_flag(mg_spk_off, LV_OBJ_FLAG_HIDDEN); }
    else { lv_obj_add_flag(mg_spk_on, LV_OBJ_FLAG_HIDDEN); lv_obj_clear_flag(mg_spk_off, LV_OBJ_FLAG_HIDDEN); }
    set_txt(mg_state, on ? tr("Activé") : tr("Désactivé"));
    theme_text(mg_state, on ? T_ACC : T_TX2);
    set_txt(mg_l1, l1);
    set_txt(mg_l2, l2);
    lv_obj_clear_flag(mg_ov, LV_OBJ_FLAG_HIDDEN);
    lv_anim_t a;                                                  /* the card rises by 18 px in 200 ms */
    lv_anim_init(&a);
    lv_anim_set_var(&a, mg_card);
    lv_anim_set_exec_cb(&a, mg_anim_y);
    lv_anim_set_values(&a, 18, 0);
    lv_anim_set_duration(&a, 200);
    lv_anim_set_path_cb(&a, lv_anim_path_ease_out);
    lv_anim_start(&a);
    lv_timer_reset(mg_tmr);
    lv_timer_resume(mg_tmr);
}
static void build_mg(void)
{
    mg_ov = obj(lv_layer_top(), 0, 0, SW, SH);
    lv_obj_set_style_bg_color(mg_ov, lv_color_black(), 0);
    lv_obj_set_style_bg_opa(mg_ov, LV_OPA_50, 0);
    lv_obj_add_flag(mg_ov, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(mg_ov, mg_click_cb, LV_EVENT_CLICKED, NULL);
    mg_card = fbox(mg_ov, (SW - MG_W) / 2, (SH - MG_H) / 2, MG_W, MG_H, F_SF, 24);
    mg_disc = fbox(mg_card, (MG_W - 72) / 2, 22, 72, 72, F_ACC, LV_RADIUS_CIRCLE);
    static const pt_t sp[] = {{20, 4.2f}, {24.3f, 15.7f}, {35.8f, 20}, {24.3f, 24.3f}, {20, 35.8f}, {15.7f, 24.3f}, {4.2f, 20}, {15.7f, 15.7f}, {20, 4.2f}};
    for (int k = 0; k < 2; k++) {
        lv_obj_t *o = obj(mg_disc, 16, 16, 40, 40);
        lv_obj_t *l = lv_line_create(o);
        lv_obj_remove_style_all(l);
        lv_obj_set_size(l, 40, 40);
        lv_obj_clear_flag(l, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_set_style_line_width(l, 3, 0);
        lv_obj_set_style_line_rounded(l, 1, 0);
        lv_line_set_points(l, sp, 9);
        theme_text(l, k ? T_ON : T_TX2);
        if (k) mg_spk_on = o; else mg_spk_off = o;
    }
    lbt(mg_card, f16, T_TX2, 0, 104, MG_W, CENTER, tr("Égaliseur magique"));
    mg_state = lbl(mg_card, f24, T_ACC, 0, 128, MG_W, CENTER);
    fbox(mg_card, (MG_W - 40) / 2, 168, 40, 2, F_SEP, 1);
    mg_l1 = lbl(mg_card, f20, T_TX, 12, 178, MG_W - 24, CENTER);
    mg_l2 = lbl(mg_card, f13, T_TX2, 12, 208, MG_W - 24, CENTER);
    lv_obj_add_flag(mg_ov, LV_OBJ_FLAG_HIDDEN);
    mg_tmr = lv_timer_create(mg_hide_cb, 2600, NULL);
    lv_timer_pause(mg_tmr);
}
void ui_audio_event(void)
{
    audio_drain_events();
    astatus_t s;
    audio_get_status(&s);
    cur = s;
    seen_rev = s.rev;
    refresh_state(0);
    if (sv_is_on()) sv_tick();
}
void ui_cover_event(void)
{
    int fl = cover_drain_events();
    if (fl & 1) { cover_ev = 1; cover_show(); cover_ev = 0; cover_prefetch(); if (sv_is_on()) sv_tick(); }
    if (fl & 4) sv_tick();
    if (fl & 2) {                                   /* thumbnail ready: redraws the lines of the visible list */
        lv_obj_t *act = lv_screen_active();
        vlist_t *ls[] = {&vl, &vq, &vs, &ve};
        for (int k = 0; k < 4; k++) if (ls[k]->obj && lv_obj_get_screen(ls[k]->obj) == act && ls[k]->thumb) vl_update(ls[k], 1);
    }
}
void ui_scan_tick(void)
{
    int done;
    int n = scan_progress(&done);
    scan_running = !done;
    if (stk[depth].n == 0 && !lv_obj_has_flag(l_empty, LV_OBJ_FLAG_HIDDEN)) {
        char b[96];
        if (scan_running && (!lib || !lib->ntr)) snprintf(b, sizeof b, tr("Analyse de la bibliothèque…\n%d fichiers"), n);
        else snprintf(b, sizeof b, "%s", lib && lib->ntr ? tr("(vide)") : tr("Aucune musique trouvée"));
        lv_label_set_text(l_empty, b);
    }
}
void ui_set_lib(lib_t *l)
{
    lib_t *old = lib;
    if (!sh_out) sheet_close();            /* that question does not depend on the library (scan finished just after the start) */
    cx_clear();
    search_reset();
    lib = l;
    if (sq[0]) sr_run(); else vl_reset(&vs, 0, 0);
    int t = tab;
    if (stk[depth].kind == M_PLAYLISTS || stk[depth].kind == M_PLAYLIST) {       /* an open playlist stays open (download) */
        stk[depth].scroll = lv_obj_get_scroll_y(vl.obj);
        data_free();
        if (stk[depth].kind == M_PLAYLIST && stk[depth].arg < npl) pl_open(pls[stk[depth].arg].path);
        model_show();
    } else if (jm_view(stk[depth].kind)) {            /* the Jamendo pages do not depend on the index */
        stk[depth].scroll = lv_obj_get_scroll_y(vl.obj);      /* the list does not move (new scan after a download) */
        data_free();
        model_show();
    } else {
        memset(tab_scroll, 0, sizeof tab_scroll);
        set_root(t);
    }
    if (lv_screen_active() == scr_edit && ed_src == 1) { pl_open(ed_pl); ed_refresh(1); }     /* "Edit" open: read again */
    if (old) lib_unref(old);
}

static void img_dsc(lv_image_dsc_t *d, uint8_t *buf, int px)
{
    memset(d, 0, sizeof *d);
    d->header.magic = LV_IMAGE_HEADER_MAGIC;
    d->header.cf = LV_COLOR_FORMAT_RGB565;
    d->header.w = px; d->header.h = px; d->header.stride = px * 2;
    d->data_size = px * px * 2;
    d->data = buf;
}

#include "ui_saver.inc"

void ui_init(const lv_font_t *a13, const lv_font_t *a16, const lv_font_t *a20, const lv_font_t *a24, lib_t *l, int scanning, int theme)
{
    { lv_indev_t *d = lv_indev_get_next(NULL); if (d) lv_indev_add_event_cb(d, swipe_track_cb, LV_EVENT_ALL, NULL); }
    f13 = a13; f16 = a16; f20 = a20; f24 = a24;
    scan_running = scanning;
    theme_init(theme);
    cover_buf = calloc(1, COVER_PX * COVER_PX * 2);
    head_buf = calloc(1, HEAD_PX * HEAD_PX * 2);
    mini_buf = calloc(1, MINI_PX * MINI_PX * 2);
    img_dsc(&cover_dsc, cover_buf, COVER_PX);
    img_dsc(&head_dsc, head_buf, HEAD_PX);
    img_dsc(&mini_dsc, mini_buf, MINI_PX);

    cmask_make(&cm_np, 14); cmask_make(&cm_head, 10); cmask_make(&cm_mini, 7); cmask_make(&cm_th, 4); cmask_make(&cm_tile, 12);
    build_sbar();
    build_home();
    build_lib();
    build_np();
    eq_magic_refresh();
    build_radio();
    build_settings();
    build_themes();
    build_ted();
    build_cp();
    build_about();
    src_load();
    build_src();
    build_fav();
    build_rg();
    build_flt();
    build_out();
    build_rshow();
    build_lang();
    build_saver();
    build_saver_set();
    build_eq();
    build_wifi();
    build_bt();
    build_wpw();
    build_clock();
    build_tz();
    build_manual();
    build_usb();
    build_search();
    build_name();
    build_edit();
    lv_obj_add_event_cb(scr_name, gesture_cb, LV_EVENT_GESTURE, NULL);
    build_sheet();

    build_vol();
    build_mg();
    toast_tmr = lv_timer_create(toast_hide_cb, 2500, NULL);
    lv_timer_pause(toast_tmr);

    lv_timer_create(tick_cb, 250, NULL);
    audio_get_status(&cur);
    lib = l;
    set_root(0);
    thm_refresh();
    corners_recolor();
    lv_screen_load(scr_home);
    seen_rev = (unsigned)-1;
    tick_cb(NULL);
    refresh_state(1);
}
