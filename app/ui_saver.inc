/* ui_saver.inc : economiseur d'ecran, inclus par ui.c. Quand l'ecran allait s'eteindre (main.c), il montre a la place la pochette du
 * titre en cours ou les images de la carte, pendant sv_cfg.min minutes. C'est un ecran LVGL a part : les autres ecrans ne se
 * redessinent pas dessous. Toucher l'ecran revient a l'ecran d'avant, sans rien declencher. */
#include <dirent.h>
#include "picfit.h"

#ifndef SV_ROOT
#define SV_ROOT "/mnt/sd_0"
#endif
#define SV_MAX 300                      /* images lues dans le dossier */
#define SV_SLIDE_MS 30000               /* duree d'une image quand elles defilent */
#define SV_ART 360                      /* pochette bord a bord, texte dessous */
static saver_cfg_t sv_cfg = {SV_OFF, 5, ""};
static const int SV_MIN_STEPS[] = {1, 2, 5, 10, 30, 60};
static const char *const SV_MODE_NAME[SV_N] = {N_("Désactivé"), N_("Pochette"), N_("Images")};

static lv_obj_t *scr_sv, *sv_img, *sv_ph, *sv_phic, *sv_phname, *sv_title, *sv_sub, *sv_prev;
static lv_image_dsc_t sv_dsc;
static uint16_t *sv_px;                 /* alloue a la premiere utilisation, puis garde */
static int sv_on;                       /* 0 arrete, 1 attend sa premiere image (l'ecran d'avant reste), 2 affiche */
static int sv_fail;                     /* aucune image lisible : la prochaine demande est refusee, l'ecran s'eteint */
static int sv_mode;                     /* mode en cours (les reglages peuvent changer pendant ce temps) */
static unsigned sv_req;                 /* grande image demandee ; 0 : aucune */
static char (*sv_name)[160];            /* noms des images, tries */
static int sv_nname, sv_at = -1, sv_bad;
static char sv_dir[64];
static uint32_t sv_shown_t;
static char sv_key[400]; static int sv_kradio; static unsigned sv_crev; static int sv_big, sv_had;

saver_cfg_t *ui_saver_cfg(void) { return &sv_cfg; }
static const char *sv_mode_label(void) { return tr(SV_MODE_NAME[sv_cfg.mode]); }

/* ---------------------------------------------------------------------- dossier */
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

/* ---------------------------------------------------------------------- affichage */
static void sv_set_img(int h)
{
    sv_dsc.header.h = (uint32_t)h;
    sv_dsc.data_size = (uint32_t)(BIG_W * h * 2);
    sv_dsc.data = (const uint8_t *)sv_px;
    lv_image_set_src(sv_img, &sv_dsc);
    lv_obj_invalidate(sv_img);
}
static void sv_show(void)
{
    if (sv_on == 2) return;
    sv_on = 2;
    sheet_close();
    toast_hide_cb(NULL);
    sv_prev = lv_screen_active();
    int art = sv_mode == SV_COVER;
    vis(sv_title, art); vis(sv_sub, art); vis(sv_ph, art);
    vis(sb_bg, 0);
    lv_screen_load(scr_sv);
}
static void sv_next(void)                          /* demande l'image suivante (ou l'image choisie) */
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
    if (r < 0) {                                   /* illisible : la suivante ; si toutes le sont, on s'arrete la */
        int n = sv_find(sv_cfg.file) >= 0 ? 1 : sv_nname;
        if (++sv_bad < n) { sv_next(); return; }
        sv_bad = 0;
        if (sv_on == 1) { sv_on = 0; sv_fail = 1; if (lv_screen_active() == scr_svs) ui_toast(tr("Image illisible")); } else sv_shown_t = lv_tick_get();
        return;
    }
    sv_bad = 0;
    sv_shown_t = lv_tick_get();
    sv_set_img(BIG_H);
    vis(sv_img, 1);
    sv_show();
}
/* pochette : la petite, deja prete, est agrandie tout de suite ; pour un fichier local, l'image d'origine la remplace ensuite */
static void sv_tick_cover(void)
{
    set_txt(sv_title, cur.title[0] ? cur.title : "-");
    set_txt(sv_sub, cur.artist);
    int small = !lv_obj_has_flag(n_img, LV_OBJ_FLAG_HIDDEN);
    int fresh = strcmp(sv_key, cur.path) || sv_kradio != cur.radio;
    if (fresh) {
        snprintf(sv_key, sizeof sv_key, "%s", cur.path);
        sv_kradio = cur.radio;
        sv_big = 0;
        sv_req = !cur.radio && cur.path[0] && !lib_is_online(cur.path) ? big_request(1, cur.path) : 0;
    }
    if (sv_req) {
        int r = big_take(sv_req, sv_px, SV_ART * SV_ART * 2);
        if (r) sv_req = 0;
        if (r > 0) { sv_big = 1; sv_set_img(SV_ART); }
    }
    if (!sv_big && (fresh || sv_crev != cover_rev || small != sv_had)) {
        if (small) { pic_up565((const uint16_t *)cover_buf, COVER_PX, sv_px, SV_ART); sv_set_img(SV_ART); }
        sv_crev = cover_rev;
        sv_had = small;
    }
    vis(sv_img, sv_big || small);
    lv_obj_set_style_bg_color(sv_ph, lv_obj_get_style_bg_color(n_ph, 0), 0);      /* sans pochette : meme fond que dans la vue de lecture */
    vis(sv_phic, !cur.radio);
    set_txt(sv_phname, cur.radio ? lv_label_get_text(n_phname) : "");
}
static void sv_tick(void)
{
    if (!sv_on) return;
    if (sv_mode == SV_COVER) sv_tick_cover(); else sv_tick_images();
}

/* ---------------------------------------------------------------------- commandes (main.c) */
int ui_saver_on(void) { return sv_on; }
int ui_saver_start(void)
{
    lv_obj_t *a = lv_screen_active();
    if (sv_on) return 1;
    if (sv_fail) { sv_fail = 0; return 0; }
    if (sv_cfg.mode == SV_OFF || a == scr_usb || a == scr_dac) return 0;
    if (sv_cfg.mode == SV_COVER && !cur.path[0] && !cur.radio) return 0;       /* rien en lecture */
    if (!sv_px && !(sv_px = malloc(BIG_W * BIG_H * 2))) return 0;
    sv_mode = sv_cfg.mode;
    sv_req = 0;
    if (sv_mode == SV_COVER) {
        sv_on = 1;
        sv_key[0] = 1; sv_key[1] = 0;              /* aucun titre n'a cette cle : tout est a refaire */
        sv_had = -1;
        sv_tick();
        sv_show();
        return 1;
    }
    sv_scan();
    if (!sv_nname) return 0;
    if (sv_at >= sv_nname) sv_at = -1;
    sv_on = 1;
    sv_bad = 0;
    sv_next();
    return 1;
}
int ui_saver_stop(void)
{
    int was = sv_on;
    sv_on = 0;
    sv_fail = 0;
    if (!was) return 0;
    if (sv_req) { big_cancel(); sv_req = 0; }
    if (was < 2) return 0;
    vis(sb_bg, 1);
    if (lv_screen_active() != scr_sv) return 1;    /* un autre ecran a deja pris la place */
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
    sv_ph = fbox(scr_sv, 0, 0, SW, SV_ART, F_SF, 0);
    sv_phic = ico(sv_ph, LV_SYMBOL_AUDIO, S28, T_TX, 0, 0, SW, SV_ART);
    sv_phname = station_name_on(sv_ph, f24, SW - 48);
    sv_img = lv_image_create(scr_sv);
    lv_obj_set_pos(sv_img, 0, 0);
    sv_title = lbl(scr_sv, f20, T_TX, 16, 392, SW - 32, CENTER);
    sv_sub = lbl(scr_sv, f16, T_TX2, 16, 424, SW - 32, CENTER);
}

/* ---------------------------------------------------------------------- reglages */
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
    lv_obj_t *t = lbt(scr_svs, f13, T_TX2, 16, 418, 328, LEFT, tr("Images JPG ou PNG dans le dossier « screensavers » de la carte SD. Toucher l'écran pour revenir."));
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
