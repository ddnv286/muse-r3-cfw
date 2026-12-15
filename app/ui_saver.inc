/* ui_saver.inc: screensaver, included by ui.c. When the screen was about to go off (main.c), it shows instead the cover of the
 * current track or the pictures of the card, for sv_cfg.min minutes. It is a separate LVGL screen: the other screens are not
 * redrawn underneath. Swiping up goes back to the previous screen, without triggering anything.
 * It also serves as the lock screen: prepared when the screen goes off (ui_saver_arm), it is already there when Power turns it on. */
#include <dirent.h>
#include "picfit.h"

#ifndef SV_ROOT
#define SV_ROOT "/mnt/sd_0"
#endif
#define SV_MAX 300                      /* pictures read in the folder */
#define SV_SLIDE_MS 30000               /* duration of a picture when they rotate */
#define SV_ART 360                      /* edge-to-edge cover, text below */
static saver_cfg_t sv_cfg = {SV_OFF, 5, ""};
static const int SV_MIN_STEPS[] = {1, 2, 5, 10, 30, 60};
static const char *const SV_MODE_NAME[SV_N] = {N_("Désactivé"), N_("Pochette"), N_("Images")};

static lv_obj_t *scr_sv, *sv_box, *sv_bar, *sv_clk, *sv_pct, *sv_bat, *sv_hint, *sv_img, *sv_ph, *sv_phic, *sv_phname, *sv_title, *sv_sub, *sv_prev;
static lv_image_dsc_t sv_dsc;
static uint16_t *sv_px;                 /* allocated at the first use, then kept */
static int sv_on;                       /* 0 stopped, 1 waiting for its first picture (the previous screen stays), 2 shown */
static int sv_fail;                     /* no readable picture: the next request is refused, the screen goes off */
static int sv_mode;                     /* current mode (the settings may change in the meantime) */
static unsigned sv_req;                 /* large picture requested; 0: none */
static char (*sv_name)[160];            /* names of the pictures, sorted */
static int sv_nname, sv_at = -1, sv_bad;
static char sv_dir[64];
static uint32_t sv_shown_t;
static char sv_key[400]; static int sv_kradio; static unsigned sv_crev; static int sv_had;
static int sv_has;                      /* sv_px holds a picture of the folder: sv_hname, dated sv_htime */
static char sv_hname[160]; static time_t sv_htime;
/* cover: what is on the screen stays in place until what follows is ready */
static int sv_done, sv_txt, sv_now;     /* picture / text of the current track already set; sv_now: wait for nothing */
static int sv_big;                      /* the original (sharp) picture is shown */
static uint32_t sv_t0, sv_hash;         /* start of the track; fingerprint of the small cover shown, 0: none */
static lv_timer_t *sv_hint_tmr;
#define SV_TXT_MS 400                   /* longest wait for the text, then for the picture */
#define SV_ART_MS 1500

saver_cfg_t *ui_saver_cfg(void) { return &sv_cfg; }
static const char *sv_mode_label(void) { return tr(SV_MODE_NAME[sv_cfg.mode]); }

/* ---------------------------------------------------------------------- folder */
static int sv_is_image(const char *n)
{
    const char *e = strrchr(n, '.');
    return n[0] != '.' && e && (!strcasecmp(e, ".jpg") || !strcasecmp(e, ".jpeg") || !strcasecmp(e, ".png"));
}
static int sv_cmp(const void *a, const void *b) { return fold_cmp(a, b); }
static void sv_scan(void)
{
    static const char *const D[] = {SV_ROOT "/screensavers", SV_ROOT "/screensaver"};
    if (!sv_name && !(sv_name = malloc(SV_MAX * sizeof *sv_name))) return;
    sv_nname = 0;
    for (int k = 0; k < 2 && !sv_nname; k++) {
        DIR *d = opendir(D[k]);
        if (!d) continue;
        snprintf(sv_dir, sizeof sv_dir, "%s", D[k]);
        struct dirent *e;
        while ((e = readdir(d)) && sv_nname < SV_MAX)
            if (sv_is_image(e->d_name) && strlen(e->d_name) < sizeof *sv_name) snprintf(sv_name[sv_nname++], sizeof *sv_name, "%s", e->d_name);
        closedir(d);
    }
    qsort(sv_name, (size_t)sv_nname, sizeof *sv_name, sv_cmp);
}
static int sv_find(const char *n) { for (int i = 0; n[0] && i < sv_nname; i++) if (!strcmp(sv_name[i], n)) return i; return -1; }

/* ---------------------------------------------------------------------- display */
static void sv_set_img(int h)
{
    sv_dsc.header.h = (uint32_t)h;
    sv_dsc.data_size = (uint32_t)(BIG_W * h * 2);
    sv_dsc.data = (const uint8_t *)sv_px;
    lv_image_set_src(sv_img, &sv_dsc);
    lv_obj_invalidate(sv_img);
}
/* clock and battery, same places as in the status bar. Fixed colours on a dark veil: readable on any picture and with any theme */
static void sv_bar_refresh(void)
{
    static int shown = -1;
    char b[16] = "";
    if (!sv_bar) return;
    if (clk_valid()) clk_fmt(b, sizeof b);
    set_txt(sv_clk, b);
    if (!g_bat.valid) return;
    snprintf(b, sizeof b, "%d %%", g_bat.cap);
    set_txt(sv_pct, b);
    set_txt(sv_bat, bat_sym(&g_bat));
    int c = g_bat.usb_online || g_bat.ac_online ? 0x7CD992 : g_bat.cap <= 15 ? 0xFF7A70 : 0xF2F2F2;
    if (c == shown) return;
    shown = c;
    lv_obj_set_style_text_color(sv_pct, lv_color_hex((uint32_t)c), 0);
    lv_obj_set_style_text_color(sv_bat, lv_color_hex((uint32_t)c), 0);
}
static void sv_show(void)
{
    if (sv_on == 2) return;
    sv_bar_refresh();
    sv_on = 2;
    sheet_close();
    toast_hide_cb(NULL);
    sv_prev = lv_screen_active();
    lv_obj_set_y(sv_box, 0);
    vis(sv_hint, 0);
    int art = sv_mode == SV_COVER;
    vis(sv_title, art); vis(sv_sub, art); vis(sv_ph, art);
    vis(sb_bg, 0);
    lv_screen_load(scr_sv);
}
static time_t sv_mtime(int i)
{
    char p[256];
    struct stat st;
    snprintf(p, sizeof p, "%s/%s", sv_dir, sv_name[i]);
    return stat(p, &st) ? 0 : st.st_mtime;
}
static void sv_next(void)                          /* requests the next picture (or the chosen one) */
{
    char p[256];
    int one = sv_find(sv_cfg.file);
    sv_at = one >= 0 ? one : (sv_at + 1) % sv_nname;
    snprintf(p, sizeof p, "%s/%s", sv_dir, sv_name[sv_at]);
    sv_req = big_request(0, p);
}
static void sv_tick_images(void)
{
    if (!sv_req) {
        if (sv_nname > 1 && sv_find(sv_cfg.file) < 0 && lv_tick_elaps(sv_shown_t) >= SV_SLIDE_MS) sv_next();
        return;
    }
    int r = big_take(sv_req, sv_px, BIG_W * BIG_H * 2);
    if (!r) return;
    sv_req = 0;
    if (r < 0) {                                   /* unreadable: the next one; if they all are, stop there */
        int n = sv_find(sv_cfg.file) >= 0 ? 1 : sv_nname;
        if (++sv_bad < n) { sv_next(); return; }
        sv_bad = 0;
        if (sv_on == 1) { sv_on = 0; sv_fail = 1; if (lv_screen_active() == scr_svs) ui_toast(tr("Image illisible")); }
        else if (!sv_has) ui_saver_stop();         /* lock screen left black: nothing to show */
        else sv_shown_t = lv_tick_get();
        return;
    }
    sv_bad = 0;
    sv_shown_t = lv_tick_get();
    sv_has = 1;
    snprintf(sv_hname, sizeof sv_hname, "%s", sv_name[sv_at]);
    sv_htime = sv_mtime(sv_at);
    sv_set_img(BIG_H);
    vis(sv_img, 1);
    sv_show();
}
/* cover: the small one (cache) is enlarged as soon as it is ready; for a local file, the original picture then replaces it.
 * At a track change, the old one stays shown in the meantime; same album: nothing moves, only the text changes. */
static void sv_put_small(int small)
{
    uint32_t h = 0;
    if (small) {
        h = 2166136261u;
        for (int i = 0; i < COVER_PX * COVER_PX; i++) h = (h ^ ((const uint16_t *)cover_buf)[i]) * 16777619u;
        if (!h) h = 1;
    }
    sv_crev = cover_rev;
    sv_had = small;
    if (sv_done && h == sv_hash) return;
    int same = h && h == sv_hash;
    sv_done = 1;
    if (!same) {                                   /* another cover */
        sv_hash = h;
        sv_big = 0;
        sv_has = 0;
        if (small) { pic_up565((const uint16_t *)cover_buf, COVER_PX, sv_px, SV_ART); sv_set_img(SV_ART); }
        if (!cur.radio && cur.path[0] && !lib_is_online(cur.path)) sv_req = big_request(1, cur.path);
        else if (sv_req) { big_cancel(); sv_req = 0; }
    }
    vis(sv_img, small);
    lv_obj_set_style_bg_color(sv_ph, lv_obj_get_style_bg_color(n_ph, 0), 0);      /* without a cover: same background as in the player view */
    vis(sv_phic, !cur.radio);
    set_txt(sv_phname, cur.radio ? lv_label_get_text(n_phname) : "");
}
static void sv_tick_cover(void)
{
    if (strcmp(sv_key, cur.path) || sv_kradio != cur.radio) {
        snprintf(sv_key, sizeof sv_key, "%s", cur.path);
        sv_kradio = cur.radio;
        sv_done = sv_txt = 0;
        sv_t0 = lv_tick_get();
    }
    uint32_t el = lv_tick_elaps(sv_t0);
    int mine = !strcmp(cover_for, cur.path), small = mine && !lv_obj_has_flag(n_img, LV_OBJ_FLAG_HIDDEN);
    int known = small || (mine && !cover_wait) || sv_now;
    if (!sv_txt && (known || el >= SV_TXT_MS)) sv_txt = 1;
    if (sv_txt) { set_txt(sv_title, cur.title[0] ? cur.title : "-"); set_txt(sv_sub, cur.artist); }      /* also follows the title of a radio */
    if (sv_done ? sv_crev != cover_rev || small != sv_had : known || el >= SV_ART_MS) {
        if (sv_done && !small && sv_big) sv_had = small;       /* the sharp picture is enough */
        else sv_put_small(small);
    }
    if (sv_done && sv_req) {
        int r = big_take(sv_req, sv_px, SV_ART * SV_ART * 2);
        if (r) sv_req = 0;
        if (r > 0) { sv_big = 1; sv_set_img(SV_ART); vis(sv_img, 1); }
    }
}
static void sv_tick(void)
{
    if (!sv_on) return;
    if (sv_mode == SV_COVER) sv_tick_cover(); else sv_tick_images();
}

/* ---------------------------------------------------------------------- commands (main.c) */
int ui_saver_on(void) { return sv_on; }
static int sv_is_on(void) { return sv_on && app_screen_on(); }
static int sv_one_ready(void)                       /* the chosen picture is already in memory */
{
    int i = sv_find(sv_cfg.file);
    return i >= 0 && sv_has && !strcmp(sv_hname, sv_name[i]) && sv_htime == sv_mtime(i);
}
int ui_saver_start(void)
{
    lv_obj_t *a = lv_screen_active();
    if (sv_on) return 1;
    if (sv_fail) { sv_fail = 0; return 0; }
    if (sv_cfg.mode == SV_OFF || a == scr_usb || a == scr_dac) return 0;
    if (sv_cfg.mode == SV_COVER && !cur.path[0] && !cur.radio) return 0;       /* nothing playing */
    if (!sv_px && !(sv_px = malloc(BIG_W * BIG_H * 2))) return 0;
    sv_mode = sv_cfg.mode;
    sv_req = 0;
    if (sv_mode == SV_COVER) {
        sv_on = 1;
        sv_key[0] = 1; sv_key[1] = 0;              /* no track has this key: everything has to be done again */
        sv_had = -1;
        sv_hash = 0;
        sv_big = 0;
        sv_now = 1;                                /* nothing on the screen to keep */
        sv_tick();
        sv_now = 0;
        sv_show();
        return 1;
    }
    sv_scan();
    if (!sv_nname) return 0;
    if (sv_at >= sv_nname) sv_at = -1;
    sv_on = 1;
    sv_bad = 0;
    if (sv_one_ready()) { sv_set_img(BIG_H); vis(sv_img, 1); sv_show(); }
    else sv_next();
    return 1;
}
/* the screen has just gone off: prepares what Power will show when turning it on */
void ui_saver_arm(void)
{
    if (sv_on == 2 && (lv_screen_active() != scr_sv || sv_cfg.mode != sv_mode)) ui_saver_stop();
    if (!sv_on) { ui_saver_start(); return; }
    if (sv_on < 2) return;
    lv_obj_set_y(sv_box, 0);
    vis(sv_hint, 0);
    if (sv_mode == SV_IMAGES && !sv_req && sv_nname > 1 && sv_find(sv_cfg.file) < 0 && lv_tick_elaps(sv_shown_t) >= 10000) sv_next();
}
/* Power turns the screen on: 1 if the lock screen is in place, 0: nothing to show, previous screen */
int ui_saver_lock(void)
{
    sv_bar_refresh();                              /* before the backlight: never an old time */
    if (sv_on == 2 && lv_screen_active() != scr_sv) { ui_saver_stop(); return 0; }
    if (!sv_on && !ui_saver_start()) return 0;
    if (sv_on == 1) {                              /* picture not read yet: the previous one, otherwise a plain background */
        if (sv_has) sv_set_img(BIG_H);
        vis(sv_img, sv_has);
        sv_show();
    } else sv_tick();
    return 1;
}
/* finger on the screensaver: the picture follows it up. Returns 1 when the gesture has opened it */
int ui_saver_drag(int dx, int dy, int up)
{
    if (sv_on != 2) return 0;
    int d = dy < 0 ? -dy : 0;
    if (d > LV_ABS(dx) && d >= (up ? 48 : 110)) { ui_saver_stop(); return 1; }
    lv_obj_set_y(sv_box, up || d < 8 ? 0 : -d);
    if (up) { vis(sv_hint, 1); lv_timer_reset(sv_hint_tmr); lv_timer_resume(sv_hint_tmr); }
    return 0;
}
static void sv_hint_cb(lv_timer_t *t) { vis(sv_hint, 0); lv_timer_pause(t); }
int ui_saver_stop(void)
{
    int was = sv_on;
    sv_on = 0;
    sv_fail = 0;
    if (!was) return 0;
    if (sv_req) { big_cancel(); sv_req = 0; }
    if (was < 2) return 0;
    vis(sb_bg, 1);
    if (lv_screen_active() != scr_sv) return 1;    /* another screen has already taken its place */
    lv_screen_load(sv_prev);
    screen_shown(sv_prev);
    return 1;
}
static void build_saver(void)
{
    scr_sv = new_screen();
    memset(&sv_dsc, 0, sizeof sv_dsc);
    sv_dsc.header.magic = LV_IMAGE_HEADER_MAGIC;
    sv_dsc.header.cf = LV_COLOR_FORMAT_RGB565;
    sv_dsc.header.w = BIG_W; sv_dsc.header.h = SV_ART; sv_dsc.header.stride = BIG_W * 2;
    sv_box = obj(scr_sv, 0, 0, SW, SH);
    sv_ph = fbox(sv_box, 0, 0, SW, SV_ART, F_SF, 0);
    sv_phic = ico(sv_ph, LV_SYMBOL_AUDIO, S28, T_TX, 0, 0, SW, SV_ART);
    sv_phname = station_name_on(sv_ph, f24, SW - 48);
    sv_img = lv_image_create(sv_box);
    lv_obj_set_pos(sv_img, 0, 0);
    sv_title = lbl(sv_box, f20, T_TX, 16, 392, SW - 32, CENTER);
    sv_sub = lbl(sv_box, f16, T_TX2, 16, 424, SW - 32, CENTER);
    sv_bar = obj(scr_sv, 0, 0, SW, SB_H);          /* not in sv_box: it stays in place while the picture follows the finger */
    lv_obj_set_style_bg_color(sv_bar, lv_color_black(), 0);
    lv_obj_set_style_bg_opa(sv_bar, LV_OPA_50, 0);
    sv_clk = lbl(sv_bar, f13, T_TX, 10, 5, 70, LEFT);
    sv_pct = lbl(sv_bar, f13, T_TX, SW - 92, 5, 66, RIGHT);
    sv_bat = ico(sv_bar, LV_SYMBOL_BATTERY_FULL, S14, T_TX, SW - 26, 4, 22, 20);
    lv_obj_set_style_text_color(sv_clk, lv_color_hex(0xF2F2F2), 0);
    sv_hint = fbox(scr_sv, 30, 446, SW - 60, 28, F_SFHI, 14);
    ico(sv_hint, LV_SYMBOL_UP, S14, T_TX, 8, 0, 24, 28);
    lbt(sv_hint, f13, T_TX, 32, 5, SW - 60 - 64, CENTER, tr("Glisser vers le haut pour ouvrir"));
    vis(sv_hint, 0);
    sv_hint_tmr = lv_timer_create(sv_hint_cb, 1800, NULL);
    lv_timer_pause(sv_hint_tmr);
}

/* ---------------------------------------------------------------------- settings */
static lv_obj_t *scr_svs, *scr_svl, *svs_chk[SV_N], *svs_min, *svs_file;
static vlist_t vsv;
static void svs_refresh(void)
{
    char b[96];
    for (int i = 0; i < SV_N; i++) vis(svs_chk[i], sv_cfg.mode == i);
    snprintf(b, sizeof b, tr("après %d min"), sv_cfg.min);
    set_txt(svs_min, b);
    set_txt(svs_file, sv_find(sv_cfg.file) >= 0 ? sv_cfg.file : tr("Toutes"));
}
static void svl_fill(vlist_t *v, int slot, int i)
{
    int one = sv_find(sv_cfg.file);
    if (!i) row_set(v->row[slot], tr("Toutes les images"), tr("À tour de rôle, 30 s chacune"), "", one < 0);
    else row_set(v->row[slot], sv_name[i - 1], "", "", one == i - 1);
}
static void svl_click(vlist_t *v, int i)
{
    (void)v;
    if (i > sv_nname) return;
    snprintf(sv_cfg.file, sizeof sv_cfg.file, "%s", i ? sv_name[i - 1] : "");
    sv_cfg.mode = SV_IMAGES;
    app_save_req();
    svs_refresh();
    go(scr_svs);
}
static void sv_no_image(void) { ui_toast(tr("Aucune image dans « screensavers »")); }
static int sv_act(int id)
{
    switch (id) {
    case A_SV_OPEN: sv_scan(); svs_refresh(); go(scr_svs); return 1;
    case A_SV_BACK: svs_refresh(); go(scr_svs); return 1;
    case A_SV0: case A_SV1: case A_SV2:
        sv_cfg.mode = id - A_SV0;
        if (sv_cfg.mode == SV_IMAGES) { sv_scan(); if (!sv_nname) sv_no_image(); }
        app_save_req();
        svs_refresh();
        return 1;
    case A_SV_M: case A_SV_P:
        sv_cfg.min = step_of(SV_MIN_STEPS, (int)(sizeof SV_MIN_STEPS / sizeof *SV_MIN_STEPS), sv_cfg.min, id == A_SV_P ? 1 : -1);
        app_save_req();
        svs_refresh();
        return 1;
    case A_SV_FILE:
        sv_scan();
        if (!sv_nname) { sv_no_image(); return 1; }
        vl_reset(&vsv, sv_nname + 1, 0);
        go(scr_svl);
        return 1;
    case A_SV_TEST:
        sv_fail = 0;
        if (sv_cfg.mode == SV_OFF) ui_toast(tr("Choisis d'abord un mode"));
        else if (!ui_saver_start()) { if (sv_cfg.mode == SV_COVER) ui_toast(tr("Rien en lecture")); else sv_no_image(); }
        return 1;
    }
    return 0;
}
static void build_saver_set(void)
{
    static const char *const name[SV_N] = {N_("Désactivé"), N_("Pochette et titre en cours"), N_("Images de la carte SD")};
    scr_svs = new_screen();
    lv_obj_add_event_cb(scr_svs, gesture_cb, LV_EVENT_GESTURE, NULL);
    lv_obj_t *b = tap(scr_svs, 0, SB_H, 56, 48, -1, 24, A_SET_BACK);
    ico(b, LV_SYMBOL_LEFT, S20, T_TX, 0, 0, 56, 48);
    lbt(scr_svs, f24, T_TX, 56, 34, 290, LEFT, tr("Économiseur d'écran"));
    lv_obj_t *c = card(scr_svs, 82, SV_N * 48);
    for (int i = 0; i < SV_N; i++) {
        lv_obj_t *r = tap(c, 0, i * 48, 336, 47, -1, 14, A_SV0 + i);
        lbt(r, f16, T_TX, 16, 13, 272, LEFT, tr(name[i]));
        svs_chk[i] = ico(r, LV_SYMBOL_OK, S14, T_ACC, 304, 0, 24, 47);
        if (i) fbox(c, 12, i * 48 - 1, 312, 1, F_SEP, 0);
    }
    c = card(scr_svs, 236, 117);
    lbt(c, f16, T_TX, 16, 10, 204, LEFT, tr("Éteindre l'écran"));
    svs_min = lbl(c, f13, T_TX2, 16, 34, 204, LEFT);
    stepper(c, 8, A_SV_M, A_SV_P);
    fbox(c, 12, 64, 312, 1, F_SEP, 0);
    lv_obj_t *r = tap(c, 0, 65, 336, 52, -1, 14, A_SV_FILE);
    lbt(r, f16, T_TX, 16, 15, 120, LEFT, tr("Image"));
    svs_file = lbl(r, f13, T_TX2, 136, 18, 164, RIGHT);
    ico(r, LV_SYMBOL_RIGHT, S14, T_TX2, 306, 0, 22, 52);
    b = tap(scr_svs, 12, 363, 336, 46, F_ACC, 14, A_SV_TEST);
    lbt(b, f16, T_ON, 0, 12, 336, CENTER, tr("Aperçu"));
    lv_obj_t *t = lbt(scr_svs, f13, T_TX2, 16, 418, 328, LEFT, tr("Images JPG ou PNG du dossier « screensavers » de la carte SD. S'affiche aussi quand Power rallume l'écran ; glisser vers le haut pour ouvrir."));
    lv_label_set_long_mode(t, LV_LABEL_LONG_WRAP);
    lv_obj_set_height(t, SH - 420);

    scr_svl = new_screen();
    lv_obj_add_event_cb(scr_svl, gesture_cb, LV_EVENT_GESTURE, NULL);
    b = tap(scr_svl, 0, SB_H, 56, 48, -1, 24, A_SV_BACK);
    ico(b, LV_SYMBOL_LEFT, S20, T_TX, 0, 0, 56, 48);
    lbt(scr_svl, f24, T_TX, 56, 34, 290, LEFT, tr("Image"));
    vsv.center_solo = 1;
    vl_build(&vsv, scr_svl, 82, SH - 82, svl_fill, svl_click);
}
