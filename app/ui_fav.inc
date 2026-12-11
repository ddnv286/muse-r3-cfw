/* ui_fav.inc : la fenetre des playlists (inclus par ui.c), la meme partout : coeur de l'ecran de lecture, « Playlist… » des
 * feuilles et de « Modifier », « En playlist… » de la file. La derniere employee est proposee ; pour un titre seul, « Retirer »
 * si elle l'a deja. Jamais de doublon ; les titres de serveurs sont telecharges ; un titre Navidrome range seul devient
 * favori, et ne l'est plus quand aucune playlist ne le garde. La radio a son propre coeur ; Jamendo et Audius restent dehors. */
#define PL_LAST DATA_DIR "/pl_last"
#define FV_W 320
#define FV_ROWS 64
static struct {
    lv_obj_t *ov, *card, *title, *sub, *list, *msg, *neu, *cancel, *ok, *ok_l, *unstar, *mark[FV_ROWS], *scr;
    pl_info_t *pls;
    int npls, sel, has;
    lib_t *lib;                                         /* titres vises : gardes meme si la lecture avance */
    int *idx, n;
    char path[600], name[96];                           /* path : le titre, s'il est seul */
} fv;

static void pl_last_set(const char *path)
{
    FILE *f = fopen(PL_LAST, "w");
    if (f) { fprintf(f, "%s\n", path); fclose(f); }
    fav_stale = 1;
}
static void pl_last_get(char *out, size_t n)
{
    out[0] = 0;
    FILE *f = fopen(PL_LAST, "r");
    if (!f) return;
    if (fgets(out, (int)n, f)) out[strcspn(out, "\n")] = 0;
    fclose(f);
}
static int fav_in_any(const char *trk)
{
    pl_info_t *p = NULL;
    int n = lib ? pl_list(lib, app_playlist_dir(), &p) : 0, r = 0;
    for (int i = 0; i < n && !r; i++) r = pl_find(lib, p[i].path, trk, dl_card_path) >= 0;
    free(p);
    return r;
}
/* range des titres dans plpath et le dit (created : la playlist vient d'etre creee) */
static void pl_add_to(const char *plpath, const char *plname, const lib_t *l, const int *idx, int n, int created)
{
    int *a = malloc(sizeof(int) * (size_t)(n + 1));
    int k = a ? pl_missing(lib, plpath, l, idx, n, dl_card_path, a) : -1;
    if (k < 0 || (k && pl_append(l, plpath, a, k))) { free(a); ui_toast(tr("Écriture impossible (carte en lecture seule ?)")); return; }
    free(a);
    int got = pl_fetch(l, idx, n);
    char b[240];
    if (created) snprintf(b, sizeof b, tr("Playlist « %s » créée"), plname);
    else if (!k) snprintf(b, sizeof b, tr("Déjà dans « %s »"), plname);
    else if (n == 1) snprintf(b, sizeof b, tr("Ajouté à « %s »"), plname);
    else if (k == n) snprintf(b, sizeof b, tr("%d titres ajoutés à « %s »"), k, plname);
    else { int l = snprintf(b, sizeof b, trn(k, "%d titre ajouté à « %s »", "%d titres ajoutés à « %s »"), k, plname); if (l > 0 && l < (int)sizeof b) snprintf(b + l, sizeof b - l, " · %s", trc(n - k, "%d déjà là", "%d déjà là")); }
    if (got) snprintf(b + strlen(b), sizeof b - strlen(b), tr(" · téléchargement"));
    ui_toast(b);
    const char *path = LS(l, l->tr[idx[0]].path);
    if (n == 1 && !strncmp(path, "nv:", 3)) nv_star(path + 5, 1);       /* un titre seul : favori sur le serveur */
    pl_last_set(plpath);
    pl_view_changed(plpath);
}
/* retire la k-ieme entree ; un titre Navidrome qui n'est plus range nulle part n'est plus favori */
static int pl_remove_from(const char *plpath, int k)
{
    char net[600] = "";                                 /* entree d'un serveur, meme si c'est sa copie qui joue */
    pl_net_of(lib, plpath, k, net, sizeof net);
    if (pl_remove(lib, plpath, k)) { ui_toast(tr("Écriture impossible (carte en lecture seule ?)")); return -1; }
    fav_stale = 1;
    if (!strncmp(net, "nv:", 3) && !fav_in_any(net)) nv_star(net + 5, 0);
    return 0;
}
/* titre en cours, s'il peut aller dans une playlist */
static const track_t *fav_current(void)
{
    if (cur.radio || !cur.path[0] || !q_lib || cur.qpos < 0 || cur.qpos >= q_n) return NULL;
    const track_t *t = &q_lib->tr[q_idx[cur.qpos]];
    if (strcmp(LS(q_lib, t->path), cur.path)) return NULL;
    if (lib_is_online(cur.path) && !net_title(cur.path)) return NULL;
    return t;
}
static void np_fav_refresh(void)
{
    static char last[600];
    static int listed;
    const track_t *t = fav_current();
    vis(n_fav, t != NULL);
    lv_obj_set_y(n_dl, SB_H + (t ? 104 : 52));          /* colonne de gauche : le telechargement suit le coeur */
    if (!t) return;
    if (fav_stale || strcmp(last, cur.path)) {          /* les fichiers de playlists ne sont relus qu'au besoin */
        snprintf(last, sizeof last, "%s", cur.path);
        fav_stale = 0;
        listed = fav_in_any(cur.path);
    }
    int on = listed || (!strncmp(cur.path, "nv:", 3) && nv_starred(cur.path + 5, (t->pad & TRF_STAR) != 0));
    vis(n_fav_bg, on); vis(n_fav_on, on); vis(n_fav_ic, !on);
}
static void fav_close(void)
{
    if (!fv.lib) return;
    lv_obj_add_flag(fv.ov, LV_OBJ_FLAG_HIDDEN);
    lv_obj_clean(fv.list);
    free(fv.pls); fv.pls = NULL; fv.npls = 0;
    free(fv.idx); fv.idx = NULL; fv.n = 0;
    lib_unref(fv.lib); fv.lib = NULL;
}
/* l'ecran a change sous la fenetre (bouton, veille...) : elle se ferme */
static void fav_leave(lv_obj_t *act) { if (fv.lib && act != fv.scr) fav_close(); }
/* place « Nouvelle playlist » et les boutons sous le contenu, centre la carte */
static void fav_layout(void)
{
    int y = 72;
    if (fv.npls) {
        int body = fv.npls > 4 ? 216 : fv.npls * 48;    /* au-dela de 4 : la liste defile, la 5e depasse a moitie */
        lv_obj_set_height(fv.list, body);
        y += body;
        lv_obj_set_y(fv.neu, y);
        y += 48;
    } else y += 48;
    int unstar = fv.n == 1 && !fv.has && !strncmp(fv.path, "nv:", 3) && nv_starred(fv.path + 5, (fv.lib->tr[fv.idx[0]].pad & TRF_STAR) != 0);
    vis(fv.unstar, unstar);
    if (unstar) { lv_obj_set_y(fv.unstar, y); y += 36; }
    lv_obj_set_y(fv.cancel, y + 8);
    lv_obj_set_y(fv.ok, y + 8);
    int h = y + 8 + 44 + 14;
    lv_obj_set_height(fv.card, h);
    lv_obj_set_y(fv.card, SB_H + (SH - SB_H - h) / 2);
}
static void fav_mark(void)
{
    for (int k = 0; k < fv.npls; k++) {
        theme_fill(fv.mark[k], k == fv.sel ? F_ACC : F_SFHI, 0);
        theme_text(lv_obj_get_child(lv_obj_get_parent(fv.mark[k]), 1), k == fv.sel ? T_ACC : T_TX);
    }
    fv.has = fv.npls && fv.n == 1 && pl_find(lib, fv.pls[fv.sel].path, fv.path, dl_card_path) >= 0;
    set_txt(fv.ok_l, !fv.npls ? tr("Créer") : fv.has ? tr("Retirer") : tr("Ajouter"));
    fav_layout();
}
static void fav_row_cb(lv_event_t *e)
{
    fv.sel = (int)(intptr_t)lv_event_get_user_data(e);
    fav_mark();
}
/* la fenetre pour n titres de l (copies : l'appelant garde ses indices) */
static void plw_open(lib_t *l, const int *idx, int n, const char *name)
{
    if (!lib || !l || n <= 0) return;
    fav_close();
    fv.idx = malloc(sizeof(int) * (size_t)n);
    if (!fv.idx) return;
    for (int i = 0; i < n; i++) if (pl_eligible(l, &idx[i], 1)) fv.idx[fv.n++] = idx[i];
    if (!fv.n) { free(fv.idx); fv.idx = NULL; ui_toast(tr("Jamendo et Audius : pas dans les playlists")); return; }
    fv.lib = l; lib_ref(l);
    fv.scr = lv_screen_active();
    snprintf(fv.name, sizeof fv.name, "%s", name);
    snprintf(fv.path, sizeof fv.path, "%s", fv.n == 1 ? LS(l, l->tr[fv.idx[0]].path) : "");
    char sub[140];
    if (fv.n == 1) snprintf(sub, sizeof sub, "%s", name); else snprintf(sub, sizeof sub, tr("%s · %d titres"), name, fv.n);
    set_txt(fv.sub, sub);
    fv.npls = pl_list(lib, app_playlist_dir(), &fv.pls);
    if (fv.npls > FV_ROWS) fv.npls = FV_ROWS;
    set_txt(fv.title, fv.npls ? tr("Playlist") : tr("Aucune playlist"));
    vis(fv.list, fv.npls > 0);
    vis(fv.neu, fv.npls > 0);
    vis(fv.msg, !fv.npls);
    char last[320];
    pl_last_get(last, sizeof last);
    fv.sel = 0;
    for (int k = 0; k < fv.npls; k++) if (!strcmp(last, fv.pls[k].path)) fv.sel = k;
    for (int k = 0; k < fv.npls; k++) {
        lv_obj_t *r = tap(fv.list, 0, k * 48, FV_W - 16, 48, -1, 12, A_SH0);
        lv_obj_remove_event_cb(r, act_cb);
        lv_obj_add_event_cb(r, fav_row_cb, LV_EVENT_CLICKED, (void *)(intptr_t)k);
        lv_obj_add_flag(r, LV_OBJ_FLAG_SCROLL_CHAIN_VER);
        fv.mark[k] = fbox(r, 10, 16, 16, 16, F_SFHI, LV_RADIUS_CIRCLE);
        lbt(r, f16, T_TX, 38, 14, 196, LEFT, fv.pls[k].name);
        char c[24];
        snprintf(c, sizeof c, "%d", fv.pls[k].n);
        lbt(r, f13, T_TX2, FV_W - 76, 16, 48, RIGHT, c);
    }
    fav_mark();
    lv_obj_update_layout(fv.list);
    lv_obj_scroll_to_y(fv.list, fv.sel > 2 ? (fv.sel - 2) * 48 : 0, LV_ANIM_OFF);
    lv_obj_clear_flag(fv.ov, LV_OBJ_FLAG_HIDDEN);
    lv_obj_move_foreground(fv.ov);
}
static void fav_open(void)                              /* le coeur de l'ecran de lecture */
{
    const track_t *t = fav_current();
    if (t) plw_open(q_lib, &q_idx[cur.qpos], 1, LS(q_lib, t->title));
}
static void fav_new(void)                               /* clavier : les titres suivent dans la nouvelle playlist */
{
    int *a = dup_range(fv.idx, fv.n);
    if (a) cx_set(fv.lib, a, fv.n, fv.name);
    fav_close();
    name_open(NM_NEW, "");
}
static void fav_ok_cb(lv_event_t *e)
{
    (void)e;
    if (!fv.lib) return;
    if (!fv.npls) { fav_new(); return; }
    char plpath[320], name[96];
    snprintf(plpath, sizeof plpath, "%s", fv.pls[fv.sel].path);
    snprintf(name, sizeof name, "%s", fv.pls[fv.sel].name);
    int k = fv.has ? pl_find(lib, plpath, fv.path, dl_card_path) : -1;
    if (k < 0) pl_add_to(plpath, name, fv.lib, fv.idx, fv.n, 0);
    else if (!pl_remove_from(plpath, k)) {
        char b[140];
        snprintf(b, sizeof b, tr("Retiré de « %s »"), name);
        ui_toast(b);
        pl_last_set(plpath);
        pl_view_changed(plpath);
    }
    fav_close();
    np_fav_refresh();
}
static void fav_unstar_cb(lv_event_t *e)
{
    (void)e;
    if (!fv.lib) return;
    nv_fav_set(fv.path + 5, 0);
    fav_close();
    np_fav_refresh();
}
static void fav_neu_cb(lv_event_t *e) { (void)e; if (fv.lib) fav_new(); }
static void fav_cancel_cb(lv_event_t *e) { (void)e; fav_close(); }
static void fav_bg_cb(lv_event_t *e) { if (lv_event_get_target(e) == fv.ov) fav_close(); }
static lv_obj_t *fav_button(int x, int w, int fill, lv_event_cb_t cb)
{
    lv_obj_t *b = tap(fv.card, x, 0, w, 44, fill, 22, A_SH0);
    lv_obj_remove_event_cb(b, act_cb);
    lv_obj_add_event_cb(b, cb, LV_EVENT_CLICKED, NULL);
    return b;
}
static void build_fav(void)
{
    fv.ov = obj(lv_layer_top(), 0, 0, SW, SH);
    lv_obj_set_style_bg_color(fv.ov, lv_color_black(), 0);
    lv_obj_set_style_bg_opa(fv.ov, LV_OPA_60, 0);
    lv_obj_add_flag(fv.ov, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(fv.ov, fav_bg_cb, LV_EVENT_CLICKED, NULL);
    fv.card = fbox(fv.ov, (SW - FV_W) / 2, 80, FV_W, 300, F_SF, 24);
    lv_obj_add_flag(fv.card, LV_OBJ_FLAG_CLICKABLE);
    fv.title = lbl(fv.card, f20, T_TX, 16, 16, FV_W - 32, LEFT);
    fv.sub = lbl(fv.card, f13, T_TX2, 16, 46, FV_W - 32, LEFT);
    fv.list = lv_obj_create(fv.card);
    lv_obj_remove_style_all(fv.list);
    lv_obj_set_pos(fv.list, 8, 72);
    lv_obj_set_size(fv.list, FV_W - 16, 192);
    lv_obj_set_scroll_dir(fv.list, LV_DIR_VER);
    lv_obj_set_scrollbar_mode(fv.list, LV_SCROLLBAR_MODE_OFF);
    lv_obj_clear_flag(fv.list, LV_OBJ_FLAG_SCROLL_ELASTIC);
    fv.msg = lbl(fv.card, f16, T_TX2, 16, 84, FV_W - 32, LEFT);
    set_txt(fv.msg, tr("Crée d'abord une playlist."));
    fv.neu = fav_button(8, FV_W - 16, -1, fav_neu_cb);
    lv_obj_set_height(fv.neu, 48);
    lbt(fv.neu, f20, T_ACC, 11, (48 - lv_font_get_line_height(f20)) / 2, 20, LEFT, "+");
    lbt(fv.neu, f16, T_TX, 38, 14, 240, LEFT, tr("Nouvelle playlist…"));
    fv.unstar = fav_button(16, FV_W - 32, -1, fav_unstar_cb);
    lv_obj_set_height(fv.unstar, 36);
    ico(fv.unstar, tr("Retirer le favori Navidrome"), f13, T_TX2, 0, 0, FV_W - 32, 36);
    fv.cancel = fav_button(16, FV_W / 2 - 20, F_SFHI, fav_cancel_cb);
    ico(fv.cancel, tr("Annuler"), f16, T_TX, 0, 0, FV_W / 2 - 20, 44);
    fv.ok = fav_button(FV_W / 2 + 4, FV_W / 2 - 20, F_ACC, fav_ok_cb);
    fv.ok_l = lbl(fv.ok, f16, T_ON, 0, (44 - lv_font_get_line_height(f16)) / 2, FV_W / 2 - 20, CENTER);
    lv_obj_add_flag(fv.ov, LV_OBJ_FLAG_HIDDEN);
}
