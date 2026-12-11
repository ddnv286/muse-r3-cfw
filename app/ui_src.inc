/* ui_src.inc : ecran « Sources en ligne » des Reglages (inclus par ui.c) : ce que la Bibliotheque affiche, compte
 * Navidrome, identifiant Jamendo. Les valeurs vont dans DATA_DIR/online.conf (subsonic.c). */

static lv_obj_t *src_trk[SRC_N], *src_knob[SRC_N], *src_nv_url, *src_nv_user, *src_nv_pass, *src_nv_test, *src_jm_val;

static void src_load(void)
{
    for (int i = 0; i < SRC_N; i++) src_on[i] = onl_flag(SRC_KEY[i], 1);
}
static void src_refresh(void)
{
    char v[160], b[200];
    for (int i = 0; i < SRC_N; i++) tg_set(src_trk[i], src_knob[i], src_on[i]);
    set_txt(src_nv_url, onl_get("navidrome_url", v, sizeof v) ? v : tr("À saisir (ex. 192.168.1.10:4533)"));
    set_txt(src_nv_user, onl_get("navidrome_user", v, sizeof v) ? v : tr("À saisir"));
    set_txt(src_nv_pass, onl_get("navidrome_pass", v, sizeof v) ? "••••••••" : tr("À saisir"));
    if (onl_get("jamendo_client_id", v, sizeof v)) {
        size_t l = strlen(v);
        snprintf(b, sizeof b, tr("Enregistrée, finit par « %s »"), v + (l > 4 ? l - 4 : 0));
        set_txt(src_jm_val, b);
    } else set_txt(src_jm_val, tr("Aucune : Jamendo ne répondra pas"));
}
/* ligne de l'essai de connexion : a chaque tic tant que l'ecran est montre */
static void src_tick(void)
{
    char m[96];
    int s = nv_test_state(m, sizeof m);
    set_txt(src_nv_test, s == 1 ? tr("Connexion…") : s == 2 ? m : tr("Vérifie l'adresse et le compte"));
}
/* les listes deja recues ne valent plus : la Bibliotheque repart de son menu */
static void src_changed(void)
{
    jm_forget(-1);
    memset(tab_scroll, 0, sizeof tab_scroll);
    set_root(0);
    src_refresh();
}
/* retour de la saisie au clavier ; 0 si la valeur est acceptee */
static const char *src_commit(int mode, const char *text)
{
    char v[160];
    snprintf(v, sizeof v, "%s", text);
    if (mode != NM_NVPASS) {                               /* un mot de passe est pris tel quel */
        size_t l = strlen(v);
        while (l && v[l - 1] == ' ') v[--l] = 0;
        memmove(v, v + strspn(v, " "), strlen(v + strspn(v, " ")) + 1);
    }
    if (mode == NM_NVURL) {
        char u[NV_URL_MAX + 1];
        if (v[0] && nv_clean_url(v, u, sizeof u)) return tr("Adresse invalide (ex. 192.168.1.10:4533)");
        if (onl_set("navidrome_url", v[0] ? u : "")) return tr("Impossible d'enregistrer");
    } else if (mode == NM_NVUSER) {
        if (strlen(v) > NV_USER_MAX) return tr("Identifiant trop long");
        if (onl_set("navidrome_user", v)) return tr("Impossible d'enregistrer");
    } else if (mode == NM_NVPASS) {
        if (!v[0]) return NULL;                            /* champ laisse vide : l'ancien reste */
        if (strlen(v) > NV_PASS_MAX) return tr("Mot de passe trop long");
        if (onl_set("navidrome_pass", v)) return tr("Impossible d'enregistrer");
    } else {
        if (v[0] && (strlen(v) >= 40 || strspn(v, "0123456789abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ") != strlen(v)))
            return tr("Lettres et chiffres seulement");
        if (onl_set("jamendo_client_id", v)) return tr("Impossible d'enregistrer");
        jm_key_reload();
    }
    nv_reload();
    src_changed();
    if (mode != NM_JMKEY && nv_configured()) nv_test_start();
    return NULL;
}
static void src_act(int id)
{
    char v[160] = "";
    int k = id - A_SRC0;
    if (k < SRC_N) {
        src_on[k] = !src_on[k];
        onl_set(SRC_KEY[k], src_on[k] ? "" : "0");
        src_changed();
    } else if (k == SA_URL) { onl_get("navidrome_url", v, sizeof v); name_open(NM_NVURL, v); }
    else if (k == SA_USER) { onl_get("navidrome_user", v, sizeof v); name_open(NM_NVUSER, v); }
    else if (k == SA_PASS) name_open(NM_NVPASS, "");
    else if (k == SA_TEST) { nv_test_start(); src_tick(); }
    else if (k == SA_JMKEY) { onl_get("jamendo_client_id", v, sizeof v); name_open(NM_JMKEY, v); }
}
static lv_obj_t *src_row(lv_obj_t *c, int y, int act, const char *name, int arrow)
{
    lv_obj_t *r = tap(c, 0, y, 336, 56, -1, 14, A_SRC0 + act);
    lv_obj_add_flag(r, LV_OBJ_FLAG_SCROLL_CHAIN_VER);
    lbt(r, f16, T_TX, 12, 7, 250, LEFT, name);
    lv_obj_t *sub = lbl(r, f13, T_TX2, 12, 31, arrow ? 288 : 250, LEFT);
    if (arrow) ico(r, LV_SYMBOL_RIGHT, S14, T_TX2, 306, 0, 22, 56);
    if (y) fbox(c, 12, y, 312, 1, F_SEP, 0);
    return sub;
}
static void build_src(void)
{
    scr_src = new_screen();
    lv_obj_add_event_cb(scr_src, gesture_cb, LV_EVENT_GESTURE, NULL);
    lv_obj_t *back = tap(scr_src, 0, SB_H, 56, 48, -1, 24, A_SET_BACK);
    ico(back, LV_SYMBOL_LEFT, S20, T_TX, 0, 0, 56, 48);
    lbt(scr_src, f24, T_TX, 56, 34, 290, LEFT, tr("Sources en ligne"));
    lv_obj_t *sc = lv_obj_create(scr_src);
    lv_obj_remove_style_all(sc);
    lv_obj_set_pos(sc, 0, 80);
    lv_obj_set_size(sc, SW, SH - 80);
    lv_obj_add_flag(sc, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_EVENT_BUBBLE);
    lv_obj_set_scroll_dir(sc, LV_DIR_VER);
    lv_obj_set_scrollbar_mode(sc, LV_SCROLLBAR_MODE_OFF);
    lv_obj_clear_flag(sc, LV_OBJ_FLAG_SCROLL_ELASTIC);
    lv_obj_set_style_pad_bottom(sc, 16, 0);
    int y = 0;
    section(sc, y, tr("DANS LA BIBLIOTHÈQUE"));
    lv_obj_t *c = card(sc, y + 22, SRC_N * 56);
    static const char *const name[SRC_N] = {"Navidrome", "Jamendo", "Audius", N_("Réseau (DLNA)")};
    static const char *const desc[SRC_N] = {N_("Ton serveur de musique"), N_("Musique libre en ligne"), N_("Musique indépendante en ligne"), N_("Serveurs du Wi-Fi")};
    for (int i = 0; i < SRC_N; i++) {
        lv_obj_t *sub = src_row(c, i * 56, i, tr(name[i]), 0);
        set_txt(sub, tr(desc[i]));
        lv_obj_t *r = lv_obj_get_parent(sub);
        src_trk[i] = fbox(r, 278, 15, 46, 26, F_SFHI, 13);
        src_knob[i] = fbox(r, 280, 17, 22, 22, F_TX2, 11);
    }
    y += 22 + SRC_N * 56 + 16;
    section(sc, y, "NAVIDROME");
    c = card(sc, y + 22, 4 * 56);
    src_nv_url = src_row(c, 0, SA_URL, tr("Adresse du serveur"), 1);
    src_nv_user = src_row(c, 56, SA_USER, tr("Identifiant"), 1);
    src_nv_pass = src_row(c, 112, SA_PASS, tr("Mot de passe"), 1);
    src_nv_test = src_row(c, 168, SA_TEST, tr("Tester la connexion"), 1);
    y += 22 + 4 * 56 + 16;
    section(sc, y, "JAMENDO");
    c = card(sc, y + 22, 56);
    src_jm_val = src_row(c, 0, SA_JMKEY, tr("Clé API (client_id)"), 1);
    lbt(sc, f13, T_TX2, 20, y + 22 + 62, 320, LEFT, tr("Clé gratuite sur devportal.jamendo.com"));
}
