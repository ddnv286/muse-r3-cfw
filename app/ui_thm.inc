/* ui_thm.inc : choix du theme, themes personnels (creation de zero ou par copie) et selecteur de couleur au doigt.
 * Inclus par ui.c. Les apercus et pastilles portent des couleurs litterales : ce sont celles d'un autre theme que
 * l'actif. Le reste de ces ecrans garde le theme actif : un brouillon illisible ne bloque donc jamais l'editeur. */

#define TH_SLOTS (HB_NTHEMES + TH_USER_MAX)
#define CP_W 336
#define CP_H 170
#define CP_X 12
#define CP_Y 226
#define CP_HY 408
#define CP_HH 36

static lv_obj_t *thm_box, *thm_head, *thm_new, *thm_row[TH_SLOTS], *thm_chk[TH_SLOTS];
static int thm_pick;                                    /* la liste sert a choisir le theme a copier */

static void lit_bg(lv_obj_t *o, uint32_t c) { lv_obj_set_style_bg_color(o, lv_color_hex(c), 0); lv_obj_set_style_bg_opa(o, LV_OPA_COVER, 0); }
static void lit_tx(lv_obj_t *o, uint32_t c) { lv_obj_set_style_text_color(o, lv_color_hex(c), 0); }
static lv_obj_t *lit_box(lv_obj_t *p, int x, int y, int w, int h, int r)
{
    lv_obj_t *o = obj(p, x, y, w, h);
    lv_obj_set_style_radius(o, r, 0);
    return o;
}
/* zone tactile avec sa propre fonction (tap() passe par act_cb) */
static lv_obj_t *tapf(lv_obj_t *p, int x, int y, int w, int h, int fill, int r, lv_event_cb_t cb, int data)
{
    lv_obj_t *o = tap(p, x, y, w, h, fill, r, 0);
    lv_obj_remove_event_cb(o, act_cb);
    lv_obj_add_event_cb(o, cb, LV_EVENT_CLICKED, (void *)(intptr_t)data);
    return o;
}
#define EV_DATA(e) ((int)(intptr_t)lv_event_get_user_data(e))

/* ---------------------------------------------------------------- liste des themes */
static void ted_open(int k, const thuser_t *start);

/* nom libre : « Perso 1 », ou « Cerise 2 » pour une copie */
static const char *thm_label(int i) { return i < HB_NTHEMES ? tr(theme_get(i)->name) : theme_get(i)->name; }
static void thm_free_name(const char *base, int first, char *out, size_t n)
{
    char b[TH_NAME];
    snprintf(b, sizeof b, "%s", base);
    size_t l = strlen(b);                               /* « Cerise 2 » copie : on repart de « Cerise » */
    while (l && b[l - 1] >= '0' && b[l - 1] <= '9') l--;
    if (l && l < strlen(b) && b[l - 1] == ' ') b[l - 1] = 0;
    for (int num = first; num < 100; num++) {
        snprintf(out, n, "%.18s %d", b, num);
        int used = 0;
        for (int i = 0; i < theme_count(); i++) if (!strcmp(theme_get(i)->name, out)) used = 1;
        if (!used) return;
    }
}
static void thm_row_cb(lv_event_t *e)
{
    int i = EV_DATA(e);
    if (!thm_pick) { ui_set_theme(i); return; }
    thuser_t u;
    tu_from_theme(theme_get(i), &u);
    thm_free_name(thm_label(i), 2, u.name, sizeof u.name);
    thm_pick = 0;
    ted_open(-1, &u);
}
static void thm_edit_cb(lv_event_t *e)
{
    int k = EV_DATA(e);
    thuser_t u;
    tu_from_theme(theme_get(HB_NTHEMES + k), &u);
    ted_open(k, &u);
}
static void thm_add_row(int i, int y)
{
    const hb_theme_t *h = theme_get(i);
    int mine = i >= HB_NTHEMES && !thm_pick;
    lv_obj_t *r = tapf(thm_box, 8, y, 344, 52, F_SF, 12, thm_row_cb, i);
    thm_row[i] = r;
    lbt(r, f16, T_TX, 12, 16, 124, LEFT, thm_label(i));
    const uint32_t dots[5] = {h->bg, h->surface_hi, h->text, h->fill, h->error};
    for (int k = 0; k < (mine ? 3 : 5); k++) {          /* un theme personnel : trois pastilles et le crayon */
        fbox(r, 140 + k * 34, 9, 30, 34, F_SEP, 8);
        lit_bg(lit_box(r, 141 + k * 34, 10, 28, 32, 7), dots[mine ? (k == 0 ? 0 : k + 1) : k]);
    }
    if (mine) {
        lv_obj_t *b = tapf(r, 250, 2, 56, 48, F_SFHI, 10, thm_edit_cb, i - HB_NTHEMES);
        ico(b, LV_SYMBOL_EDIT, S20, T_TX, 0, 0, 56, 48);
    }
    thm_chk[i] = ico(r, LV_SYMBOL_OK, S14, T_ACC, 314, 0, 24, 52);
}
static void thm_refresh(void)
{
    for (int i = 0; i < TH_SLOTS; i++) {
        if (!thm_row[i]) continue;
        int on = i == theme_index() && !thm_pick;
        theme_fill(thm_row[i], on ? F_SFHI : F_SF, 0);
        vis(thm_chk[i], on);
    }
}
/* reconstruit la liste (ne pas appeler depuis le clic d'une de ses lignes) */
static void thm_fill(void)
{
    int32_t sy = lv_obj_get_scroll_y(thm_box);
    lv_obj_clean(thm_box);
    memset(thm_row, 0, sizeof thm_row);
    int y = 0, nu = theme_count() - HB_NTHEMES;
    if (nu > 0) {
        lbt(thm_box, f13, T_TX2, 20, y + 4, 300, LEFT, tr("MES THÈMES"));
        y += 26;
        for (int k = 0; k < nu; k++, y += 56) thm_add_row(HB_NTHEMES + k, y);
        lbt(thm_box, f13, T_TX2, 20, y + 4, 300, LEFT, tr("THÈMES"));
        y += 26;
    }
    for (int i = 0; i < HB_NTHEMES; i++, y += 56)                      /* les derniers de la table (Tierce) en tete */
        thm_add_row(i < HB_NFEATURED ? HB_NTHEMES - HB_NFEATURED + i : i - HB_NFEATURED, y);
    set_txt(thm_head, thm_pick ? tr("Copier quel thème ?") : tr("Thème"));
    vis(thm_new, !thm_pick);
    lv_obj_update_layout(thm_box);
    lv_obj_scroll_to_y(thm_box, sy, LV_ANIM_OFF);
    thm_refresh();
}
static void thm_back(void)
{
    if (thm_pick) { thm_pick = 0; thm_fill(); }
    else go(scr_set);
}
static void thm_back_cb(lv_event_t *e) { (void)e; thm_back(); }
static void thm_new_cb(lv_event_t *e)
{
    (void)e;
    if (theme_count() >= TH_SLOTS) { ui_toast(tr("8 thèmes personnels au maximum")); return; }
    gc_t it[2] = {{IC_ADD, tr("De zéro"), S_TH_BLANK, 0, 0}, {IC_EDIT, tr("Copier un thème"), S_TH_DUP, 0, 0}};
    sheet_open(tr("Nouveau thème"), tr("8 thèmes personnels au maximum"), it, 2);
}
static void build_themes(void)
{
    scr_thm = new_screen();
    lv_obj_add_event_cb(scr_thm, gesture_cb, LV_EVENT_GESTURE, NULL);
    lv_obj_t *b = tapf(scr_thm, 0, SB_H, 56, 48, -1, 24, thm_back_cb, 0);
    ico(b, LV_SYMBOL_LEFT, S20, T_TX, 0, 0, 56, 48);
    thm_head = lbt(scr_thm, f20, T_TX, 56, 38, 184, LEFT, tr("Thème"));
    thm_new = tapf(scr_thm, SW - 12 - 104, 32, 104, 40, F_ACC, 20, thm_new_cb, 0);
    ico(thm_new, tr("Nouveau"), f16, T_ON, 0, 0, 104, 40);
    thm_box = obj(scr_thm, 0, 80, SW, SH - 80);
    lv_obj_add_flag(thm_box, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_scroll_dir(thm_box, LV_DIR_VER);
    thm_fill();
}

/* ---------------------------------------------------------------- apercu d'un brouillon */
typedef struct { lv_obj_t *root, *bar, *b1, *b2, *play, *pico, *t1, *t2, *chip, *chipt, *line, *trk, *fill, *knob, *err; } prev_t;
static void prev_build(prev_t *v, lv_obj_t *p, int y)
{
    fbox(p, 11, y - 1, 338, 124, F_SEP, 15);            /* liseré : l'apercu reste visible si son fond est celui de l'ecran */
    v->root = lit_box(p, 12, y, 336, 122, 14);
    v->bar = lit_box(v->root, 8, 8, 320, 42, 10);
    v->b1 = lbt(v->bar, f13, T_TX, 12, 3, 220, LEFT, tr("Titre en cours"));
    v->b2 = lbt(v->bar, f13, T_TX2, 12, 22, 220, LEFT, tr("Artiste"));
    v->play = lit_box(v->bar, 278, 4, 34, 34, 17);
    v->pico = ico(v->play, LV_SYMBOL_PLAY, S14, T_ON, 2, 0, 34, 34);
    v->t1 = lbt(v->root, f16, T_TX, 18, 56, 170, LEFT, tr("Texte principal"));
    v->t2 = lbt(v->root, f13, T_TX2, 18, 78, 170, LEFT, tr("Texte secondaire"));
    v->chip = lit_box(v->root, 204, 60, 116, 30, 15);
    v->chipt = ico(v->chip, tr("Sélection"), f13, T_TX, 0, 0, 116, 30);
    v->line = lit_box(v->root, 16, 100, 304, 1, 0);
    v->trk = lit_box(v->root, 18, 108, 200, 6, 3);
    v->fill = lit_box(v->root, 18, 108, 90, 6, 3);
    v->knob = lit_box(v->root, 100, 104, 14, 14, 7);
    v->err = lbt(v->root, f13, T_ERR, 226, 102, 94, RIGHT, tr("Erreur"));
}
static void prev_paint(prev_t *v, const thuser_t *u)
{
    hb_theme_t t;
    tu_to_theme(u, &t);
    lit_bg(v->root, t.bg); lit_bg(v->bar, t.surface); lit_tx(v->b1, t.text); lit_tx(v->b2, t.text2);
    lit_bg(v->play, t.fill); lit_tx(v->pico, t.on_accent); lit_tx(v->t1, t.text); lit_tx(v->t2, t.text2);
    lit_bg(v->chip, t.surface_hi); lit_tx(v->chipt, t.text); lit_bg(v->line, t.sep); lit_bg(v->trk, t.sep);
    lit_bg(v->fill, t.fill); lit_bg(v->knob, t.text); lit_tx(v->err, t.error);
}
static void warn_show(lv_obj_t *l, const thuser_t *u)
{
    int block;
    const char *w = tu_warning(u, &block);
    set_txt(l, w ? tr(w) : tr("Lisible"));
    theme_text(l, w ? T_ERR : T_TX2);
}

/* ---------------------------------------------------------------- editeur d'un theme personnel */
static const char *const TK_LABEL[TK_N] = {N_("Fond"), N_("Surface"), N_("Surface élevée"), N_("Texte"), N_("Texte secondaire"), N_("Accent"), N_("Accent appuyé"), N_("Séparateur"), N_("Erreur")};
static const int TK_ORDER[TK_N] = {TK_BG, TK_TX, TK_ACC, TK_SF, TK_SFHI, TK_TX2, TK_SEP, TK_ACCPR, TK_ERR};   /* les trois principales d'abord */
static lv_obj_t *ted_box, *ted_name, *ted_warn, *ted_del, *ted_sw[TK_N], *ted_hex[TK_N];
static prev_t ted_pv, cp_pv;
static thuser_t ted, ted_orig;
static int ted_k;                                       /* theme personnel modifie, -1 : nouveau */

static void cp_open(int token);
static int ted_changed(void) { return ted_k < 0 || memcmp(&ted, &ted_orig, sizeof ted); }
static void ted_refresh(void)
{
    set_txt(ted_name, ted.name);
    prev_paint(&ted_pv, &ted);
    warn_show(ted_warn, &ted);
    for (int k = 0; k < TK_N; k++) {
        char h[12];
        snprintf(h, sizeof h, "#%06X", (unsigned)ted.c[k]);
        set_txt(ted_hex[k], h);
        lit_bg(ted_sw[k], ted.c[k]);
    }
    vis(ted_del, ted_k >= 0);
}
static void ted_open(int k, const thuser_t *start)
{
    ted_k = k;
    memset(&ted, 0, sizeof ted);                        /* ted_changed compare octet par octet */
    memcpy(ted.c, start->c, sizeof ted.c);
    snprintf(ted.name, sizeof ted.name, "%s", start->name);
    ted_orig = ted;
    ted_refresh();
    lv_obj_scroll_to_y(ted_box, 0, LV_ANIM_OFF);
    go(scr_ted);
}
static void ted_set_name(const char *s)
{
    memset(ted.name, 0, sizeof ted.name);
    snprintf(ted.name, sizeof ted.name, "%s", s);
    ted_refresh();
}
static void ted_leave(void) { go(scr_thm); }
static void ted_cancel(void)
{
    if (!ted_changed()) { ted_leave(); return; }
    gc_t it[2] = {{IC_RM, tr("Abandonner"), S_TH_DROP, 1, 0}, {"↩", tr("Continuer"), 0, 0, 0}};
    sheet_open(tr("Abandonner ce thème ?"), ted_k < 0 ? tr("Il ne sera pas créé") : tr("Les changements seront perdus"), it, 2);
}
static void ted_cancel_cb(lv_event_t *e) { (void)e; ted_cancel(); }
static void ted_ok_cb(lv_event_t *e)
{
    (void)e;
    int block;
    tu_warning(&ted, &block);
    if (block) { ui_toast(tr("Texte illisible : change le texte ou le fond")); return; }
    int k = theme_user_store(ted_k, &ted);
    if (k < 0) { ui_toast(tr("Enregistrement impossible")); return; }
    ui_set_theme(HB_NTHEMES + k);
    ted_leave();
}
static void ted_name_cb(lv_event_t *e) { (void)e; name_open(NM_THEME, ted.name); }
static void ted_row_cb(lv_event_t *e) { cp_open(EV_DATA(e)); }
static void ted_del_cb(lv_event_t *e)
{
    (void)e;
    char t[64];
    snprintf(t, sizeof t, tr("Supprimer « %s » ?"), ted_orig.name);
    gc_t it[2] = {{IC_RM, tr("Supprimer"), S_TH_DELOK, 1, 0}, {"↩", tr("Annuler"), 0, 0, 0}};
    sheet_open(t, tr("Ce thème personnel sera effacé"), it, 2);
}
static void build_ted(void)
{
    scr_ted = new_screen();
    lv_obj_add_event_cb(scr_ted, gesture_cb, LV_EVENT_GESTURE, NULL);
    lv_obj_t *b = tapf(scr_ted, 4, 32, 84, 42, -1, 21, ted_cancel_cb, 0);
    ico(b, tr("Annuler"), f16, T_TX2, 0, 0, 84, 42);
    b = tapf(scr_ted, 94, 32, 172, 42, F_SF, 21, ted_name_cb, 0);
    ted_name = ico(b, "", f16, T_TX, 8, 0, 130, 42);
    ico(b, LV_SYMBOL_EDIT, S14, T_TX2, 142, 0, 20, 42);
    b = tapf(scr_ted, SW - 12 - 72, 33, 72, 40, F_ACC, 20, ted_ok_cb, 0);
    ico(b, "OK", f16, T_ON, 0, 0, 72, 40);
    prev_build(&ted_pv, scr_ted, 82);
    ted_warn = lbl(scr_ted, f13, T_TX2, 16, 209, SW - 32, CENTER);
    ted_box = obj(scr_ted, 0, 232, SW, SH - 232);
    lv_obj_add_flag(ted_box, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_scroll_dir(ted_box, LV_DIR_VER);
    int y = 0;
    for (int n = 0; n < TK_N; n++, y += 52) {
        if (n == 3) { lbt(ted_box, f13, T_TX2, 20, y + 4, 320, LEFT, tr("AUTRES COULEURS (calculées, modifiables)")); y += 26; }
        int k = TK_ORDER[n];
        lv_obj_t *r = tapf(ted_box, 8, y, 344, 48, F_SF, 12, ted_row_cb, k);
        lbt(r, f16, T_TX, 12, 14, 160, LEFT, tr(TK_LABEL[k]));
        ted_hex[k] = lbl(r, f13, T_TX2, 176, 16, 100, RIGHT);
        fbox(r, 288, 6, 46, 36, F_SEP, 9);
        ted_sw[k] = lit_box(r, 289, 7, 44, 34, 8);
    }
    ted_del = tapf(ted_box, 8, y + 6, 344, 48, F_SF, 12, ted_del_cb, 0);
    ico(ted_del, tr("Supprimer ce thème"), f16, T_ERR, 0, 0, 344, 48);
}

/* ---------------------------------------------------------------- selecteur de couleur : carre saturation / luminosite et barre de teinte */
static lv_obj_t *cp_title, *cp_warn, *cp_sv, *cp_hue, *cp_mk, *cp_hm, *cp_new, *cp_old, *cp_hexl;
static uint16_t *cp_svbuf, *cp_huebuf;
static lv_image_dsc_t cp_svdsc, cp_huedsc;
static int cp_token, cp_touched, cp_drawn_h = -1;
static float cp_h, cp_s, cp_v;
static thuser_t cp_tmp;                                 /* le brouillon avec la couleur en cours */

static uint16_t rgb565(uint32_t c) { return (uint16_t)((c >> 8 & 0xF800) | (c >> 5 & 0x07E0) | (c >> 3 & 0x001F)); }
static void cp_dsc(lv_image_dsc_t *d, uint16_t *buf, int w, int h)
{
    memset(d, 0, sizeof *d);
    d->header.magic = LV_IMAGE_HEADER_MAGIC;
    d->header.cf = LV_COLOR_FORMAT_RGB565;
    d->header.w = (uint32_t)w; d->header.h = (uint32_t)h; d->header.stride = (uint32_t)w * 2;
    d->data_size = (uint32_t)w * h * 2;
    d->data = (const uint8_t *)buf;
}
static void cp_draw_sv(void)
{
    if ((int)cp_h == cp_drawn_h) return;
    cp_drawn_h = (int)cp_h;
    uint32_t pure = tu_hsv(cp_h, 1, 1);
    int pr = pure >> 16 & 255, pg = pure >> 8 & 255, pb = pure & 255;
    uint16_t *o = cp_svbuf;
    for (int y = 0; y < CP_H; y++) {
        int v = 256 - y * 256 / (CP_H - 1);
        for (int x = 0; x < CP_W; x++) {
            int s = x * 256 / (CP_W - 1);
            uint32_t r = (uint32_t)((255 - ((255 - pr) * s >> 8)) * v >> 8), g = (uint32_t)((255 - ((255 - pg) * s >> 8)) * v >> 8),
                     b = (uint32_t)((255 - ((255 - pb) * s >> 8)) * v >> 8);
            *o++ = rgb565(r << 16 | g << 8 | b);
        }
    }
    lv_image_cache_drop(&cp_svdsc);
    lv_obj_invalidate(cp_sv);
}
static void cp_show(void)
{
    uint32_t c = tu_hsv(cp_h, cp_s, cp_v);
    cp_tmp = ted;
    if (cp_touched) {
        cp_tmp.c[cp_token] = c;
        tu_derive(&cp_tmp, cp_token);
    }
    prev_paint(&cp_pv, &cp_tmp);
    warn_show(cp_warn, &cp_tmp);
    char h[12];
    snprintf(h, sizeof h, "#%06X", (unsigned)cp_tmp.c[cp_token]);
    set_txt(cp_hexl, h);
    lit_bg(cp_new, cp_tmp.c[cp_token]);
    lv_obj_set_pos(cp_mk, CP_X + (int)(cp_s * (CP_W - 1)) - 13, CP_Y + (int)((1 - cp_v) * (CP_H - 1)) - 13);
    lit_bg(cp_mk, cp_tmp.c[cp_token]);
    lv_obj_set_x(cp_hm, CP_X + (int)(cp_h / 360 * (CP_W - 1)) - 7);
    lit_bg(cp_hm, tu_hsv(cp_h, 1, 1));
}
static float clamp01(float x) { return x < 0 ? 0 : x > 1 ? 1 : x; }
static void cp_touch_cb(lv_event_t *e)
{
    int hue = EV_DATA(e);
    lv_point_t p;
    lv_indev_get_point(lv_indev_active(), &p);
    lv_area_t a;
    lv_obj_get_coords(hue ? cp_hue : cp_sv, &a);
    float x = clamp01((float)(p.x - a.x1) / (CP_W - 1)), y = clamp01((float)(p.y - a.y1) / (CP_H - 1));
    if (hue) {
        cp_h = x * 359.9f;
        cp_draw_sv();
    } else {
        cp_s = x;
        cp_v = 1 - y;
    }
    cp_touched = 1;
    cp_show();
}
static void cp_revert_cb(lv_event_t *e)
{
    (void)e;
    tu_to_hsv(ted.c[cp_token], &cp_h, &cp_s, &cp_v);
    cp_touched = 0;
    cp_draw_sv();
    cp_show();
}
static void cp_cancel_cb(lv_event_t *e) { (void)e; go(scr_ted); }
static void cp_ok_cb(lv_event_t *e)
{
    (void)e;
    if (cp_touched) ted = cp_tmp;
    ted_refresh();
    go(scr_ted);
}
static void cp_open(int token)
{
    if (!cp_svbuf) {                                    /* 115 Ko, pris au premier usage seulement */
        cp_svbuf = malloc((size_t)CP_W * CP_H * 2);
        if (!cp_svbuf) { ui_toast(tr("Mémoire insuffisante")); return; }
        cp_dsc(&cp_svdsc, cp_svbuf, CP_W, CP_H);
        cp_drawn_h = -1;
    }
    cp_token = token;
    cp_touched = 0;
    tu_to_hsv(ted.c[token], &cp_h, &cp_s, &cp_v);
    cp_draw_sv();
    lv_image_set_src(cp_sv, &cp_svdsc);
    set_txt(cp_title, tr(TK_LABEL[token]));
    lit_bg(cp_old, ted.c[token]);
    cp_show();
    go(scr_cp);
}
static lv_obj_t *cp_marker(lv_obj_t *p, int w, int h, int r)
{
    lv_obj_t *o = lit_box(p, CP_X, CP_Y, w, h, r);
    lv_obj_set_style_border_width(o, 3, 0);
    lv_obj_set_style_border_color(o, lv_color_hex(0xFFFFFF), 0);
    lv_obj_set_style_outline_width(o, 1, 0);
    lv_obj_set_style_outline_color(o, lv_color_hex(0x000000), 0);
    return o;
}
static void build_cp(void)
{
    scr_cp = new_screen();                              /* pas de geste « retour » : le doigt glisse dans tous les sens */
    lv_obj_t *b = tapf(scr_cp, 4, 32, 84, 42, -1, 21, cp_cancel_cb, 0);
    ico(b, tr("Annuler"), f16, T_TX2, 0, 0, 84, 42);
    cp_title = lbl(scr_cp, f16, T_TX, 92, 43, 176, CENTER);
    b = tapf(scr_cp, SW - 12 - 72, 33, 72, 40, F_ACC, 20, cp_ok_cb, 0);
    ico(b, "OK", f16, T_ON, 0, 0, 72, 40);
    prev_build(&cp_pv, scr_cp, 80);
    cp_warn = lbl(scr_cp, f13, T_TX2, 16, 206, SW - 32, CENTER);

    cp_sv = lv_image_create(scr_cp);
    lv_obj_set_pos(cp_sv, CP_X, CP_Y);
    lv_obj_set_size(cp_sv, CP_W, CP_H);
    lv_obj_add_flag(cp_sv, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(cp_sv, cp_touch_cb, LV_EVENT_PRESSED, (void *)0);
    lv_obj_add_event_cb(cp_sv, cp_touch_cb, LV_EVENT_PRESSING, (void *)0);

    cp_huebuf = malloc((size_t)CP_W * CP_HH * 2);
    if (cp_huebuf) {
        for (int x = 0; x < CP_W; x++) cp_huebuf[x] = rgb565(tu_hsv(x * 359.9f / (CP_W - 1), 1, 1));
        for (int y = 1; y < CP_HH; y++) memcpy(cp_huebuf + y * CP_W, cp_huebuf, CP_W * 2);
        cp_dsc(&cp_huedsc, cp_huebuf, CP_W, CP_HH);
    }
    cp_hue = lv_image_create(scr_cp);
    if (cp_huebuf) lv_image_set_src(cp_hue, &cp_huedsc);
    lv_obj_set_pos(cp_hue, CP_X, CP_HY);
    lv_obj_set_size(cp_hue, CP_W, CP_HH);
    lv_obj_add_flag(cp_hue, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(cp_hue, cp_touch_cb, LV_EVENT_PRESSED, (void *)1);
    lv_obj_add_event_cb(cp_hue, cp_touch_cb, LV_EVENT_PRESSING, (void *)1);

    cp_mk = cp_marker(scr_cp, 26, 26, 13);
    cp_hm = cp_marker(scr_cp, 14, CP_HH + 8, 6);
    lv_obj_set_y(cp_hm, CP_HY - 4);

    fbox(scr_cp, 11, 449, 62, 28, F_SEP, 8);
    cp_new = lit_box(scr_cp, 12, 450, 60, 26, 7);
    cp_hexl = lbl(scr_cp, f16, T_TX, 82, 453, 110, LEFT);
    b = tapf(scr_cp, 214, 446, 134, 34, F_SF, 17, cp_revert_cb, 0);
    ico(b, tr("Avant"), f13, T_TX2, 8, 0, 60, 34);
    cp_old = lit_box(b, 76, 5, 48, 24, 7);
}

/* ---------------------------------------------------------------- actions des feuilles */
static void thm_sheet_act(int id)
{
    if (id == S_TH_BLANK) {
        thuser_t u;
        tu_blank(&u);
        thm_free_name(tr("Perso"), 1, u.name, sizeof u.name);
        ted_open(-1, &u);
    } else if (id == S_TH_DUP) {
        thm_pick = 1;
        thm_fill();
        lv_obj_scroll_to_y(thm_box, 0, LV_ANIM_OFF);
    } else if (id == S_TH_DROP) {
        ted_leave();
    } else if (id == S_TH_DELOK && ted_k >= 0) {
        theme_user_remove(ted_k);
        ted_k = -1;
        theme_applied();
        ted_leave();
    }
}
