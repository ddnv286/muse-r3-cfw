/* ui_nw.inc : « Réseau » dans la Bibliotheque : serveurs de musique DLNA / UPnP (inclus par ui.c, avant ui_jm.inc).
 * Les pages viennent de dlna.c : meme liste, memes gestes que Jamendo. Les titres d'un dossier forment une bibliotheque
 * partielle (la file les traite comme les autres) ; les sous-dossiers s'ouvrent comme des pages. */

static int nw_view(int kind) { return kind == M_NW_HOME || kind == M_NW_PAGE; }
static unsigned nw_last_scan;                                  /* heure (s) de la derniere recherche de serveurs */
static time_t nw_mono(void)
{
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return t.tv_sec;
}
static void nw_enter(void)                                     /* ouverture de la page des serveurs */
{
    time_t now = nw_mono();
    if (!nw_last_scan || !dn_nsrv() || now - (time_t)nw_last_scan > 120) { dn_scan(); nw_last_scan = (unsigned)now; }
}
static dpage_t *nw_cur(void)
{
    const model_t *m = &stk[depth];
    return m->kind == M_NW_PAGE ? dn_peek(m->arg, m->oid) : NULL;
}
static void nw_push(int srv, const char *oid, const char *title)
{
    if (depth >= 7) return;
    stk[depth].scroll = lv_obj_get_scroll_y(vl.obj);
    depth++;
    model_t *m = &stk[depth];
    memset(m, 0, sizeof *m);
    m->kind = M_NW_PAGE; m->arg = srv;
    snprintf(m->oid, sizeof m->oid, "%s", oid);
    snprintf(m->title, sizeof m->title, "%s", title);
    dn_page(srv, oid);
    model_show();
}
static int nw_count(const model_t *m)
{
    if (m->kind == M_NW_HOME) return dn_nsrv() + (dn_scanning() ? 0 : 1);
    dpage_t *p = dn_peek(m->arg, m->oid);
    if (!p || (p->state != DS_OK && !p->n)) return 0;
    return p->n + (p->more ? 1 : 0);
}
static int nw_playall(const model_t *m)
{
    dpage_t *p = m->kind == M_NW_PAGE ? dn_peek(m->arg, m->oid) : NULL;
    return p && p->nt > 0;
}
static void nw_sub(const model_t *m, char *o, size_t n)
{
    o[0] = 0;
    if (m->kind == M_NW_HOME) {
        int k = dn_nsrv();
        if (k) snprintf(o, n, "%s", trc(k, "%d serveur de musique", "%d serveurs de musique"));
        else snprintf(o, n, tr("Serveurs de musique"));
        return;
    }
    dpage_t *p = dn_peek(m->arg, m->oid);
    if (!p || !p->n) return;
    int nd = p->n - p->nt;
    char a[40] = "", b[40] = "", c[40] = "";
    if (nd) snprintf(a, sizeof a, "%s", trc(nd, "%d dossier", "%d dossiers"));
    if (p->nt) snprintf(b, sizeof b, "%s%s", nd ? " · " : "", trc(p->nt, "%d titre", "%d titres"));
    if (p->nskip) snprintf(c, sizeof c, " · %s", trc(p->nskip, "%d non lu", "%d non lus"));
    snprintf(o, n, "%s%s%s", a, b, c);
}
static void nw_message(const model_t *m, const char **t, int *wait)
{
    *t = ""; *wait = 0;
    if (m->kind == M_NW_HOME) {
        if (dn_scanning()) *wait = 1;
        else if (!dn_nsrv()) *t = tr("Aucun serveur trouvé\nToucher pour relancer");
        return;
    }
    dpage_t *p = dn_peek(m->arg, m->oid);
    if (p && p->state == DS_LOADING && lv_screen_active() == scr_lib) p = dn_page(m->arg, m->oid);
    int s = p ? p->state : DS_LOADING;
    *wait = s == DS_LOADING;
    *t = s == DS_OFFLINE ? tr("Hors ligne\nToucher pour réessayer")
       : s == DS_ERR ? tr("Le serveur ne répond pas\nToucher pour réessayer")
       : s == DS_DENIED ? tr("Accès refusé par ce serveur\nÀ autoriser dans ses réglages")
       : s == DS_OK && !p->n ? (p->nskip ? tr("Aucun titre lisible ici\n(format non géré par le R3)") : tr("Dossier vide")) : "";
}
static void nw_retry(void)
{
    const model_t *m = &stk[depth];
    if (m->kind == M_NW_HOME) { dn_scan(); nw_last_scan = (unsigned)nw_mono(); model_show(); return; }
    dpage_t *p = nw_cur();
    if (!p || (p->state != DS_OFFLINE && p->state != DS_ERR && p->state != DS_DENIED)) return;
    dn_retry(m->arg, m->oid);
    model_show();
}
static const char *nw_fmt(const char *path)
{
    static char b[8];
    dn_format_name(path, b, sizeof b);
    return b;
}
static void nw_fill(vlist_t *v, int slot, int i)
{
    const model_t *m = &stk[depth];
    char a[200] = "", b[200] = "", c[24] = "";
    int playing = 0;
    if (m->kind == M_NW_HOME) {
        if (i < dn_nsrv()) { snprintf(a, sizeof a, "%s", dn_srv_name(i)); snprintf(b, sizeof b, "%s", dn_srv_sub(i)); }
        else snprintf(a, sizeof a, tr("Chercher à nouveau"));
    } else {
        dpage_t *p = nw_cur();
        if (p && i >= p->n) snprintf(a, sizeof a, "%s", p->more == 2 ? tr("Chargement…") : tr("Voir plus"));
        else if (p) {
            const dlrow_t *r = &p->row[i];
            snprintf(a, sizeof a, "%s", r->name);
            if (r->ti >= 0 && p->lib) {
                const track_t *t = &p->lib->tr[r->ti];
                const char *ar = LS(p->lib, t->artist), *al = LS(p->lib, t->album);
                snprintf(b, sizeof b, "%s · %s%s%s", nw_fmt(LS(p->lib, t->path)), *ar ? nm(ar) : "", *ar && *al ? " - " : "", al);     /* le format d'abord : la fin de ligne est coupee */
                if (!*ar && !*al) snprintf(b, sizeof b, "%s", nw_fmt(LS(p->lib, t->path)));
                if (t->dur_ms) fmt_dur(c, sizeof c, t->dur_ms);
                playing = cur.path[0] && !strcmp(cur.path, LS(p->lib, t->path));
            } else snprintf(b, sizeof b, "%s", r->sub);
        }
    }
    row_set(v->row[slot], a, b, c, playing);
}
static int nw_rz(int i)
{
    const model_t *m = &stk[depth];
    if (m->kind == M_NW_HOME) return RZ_NONE;
    dpage_t *p = nw_cur();
    if (!p || i >= p->n) return RZ_NONE;
    return p->row[i].ti >= 0 ? RZ_PLUS : RZ_NONE;
}
static int nw_thumb_of(int i, const char **pp, const char **al, const char **ar)
{
    const model_t *m = &stk[depth];
    *al = *ar = "";
    if (m->kind == M_NW_HOME) return 0;
    dpage_t *p = nw_cur();
    if (!p || i >= p->n) return 0;
    int any = 0;
    for (int k = 0; k < p->n && !any; k++) {
        const dlrow_t *r = &p->row[k];
        any = r->ti >= 0 ? p->lib && *LS(p->lib, p->lib->tr[r->ti].genre) : r->img[0] != 0;
    }
    if (!any) return 0;
    const dlrow_t *r = &p->row[i];
    *pp = r->ti >= 0 ? (p->lib ? LS(p->lib, p->lib->tr[r->ti].genre) : "") : r->img;
    return 40;
}
static void nw_click(int i)
{
    const model_t *m = &stk[depth];
    if (m->kind == M_NW_HOME) {
        if (i < dn_nsrv()) nw_push(i, "0", dn_srv_name(i));
        else nw_retry();
        return;
    }
    dpage_t *p = nw_cur();
    if (!p) return;
    if (i >= p->n) { dn_more(m->arg, m->oid); vl_update(&vl, 1); return; }
    dlrow_t r = p->row[i];                                       /* copie : la nouvelle page peut chasser celle-ci */
    if (r.ti >= 0) { if (p->lib) { jm_hint_set(NULL, "", ""); audio_play_queue(p->lib, p->idx, p->nt, r.ti); } return; }
    nw_push(m->arg, r.oid, r.name);
}
static void nw_track_sheet(const lib_t *l, int i)
{
    const track_t *t = &l->tr[i];
    int *a = malloc(sizeof(int));
    if (!a) return;
    *a = i;
    cx_set((lib_t *)l, a, 1, LS(l, t->title));
    int have = dl_state(l, i);
    gc_t it[5] = {{IC_PLAY, tr("Lire"), S_PLAY, 0, 0}, {IC_NEXT, tr("Lire ensuite"), S_NEXT, 0, 0}, {IC_END, tr("En dernier"), S_END, 0, 0},
                  {have == 2 ? LV_SYMBOL_OK : LV_SYMBOL_DOWNLOAD, have == 2 ? tr("Sur la carte") : have ? tr("En cours") : tr("Télécharger"), S_JM_DL, 0, have},
                  {IC_ADD, tr("Playlist…"), S_TOPL, 0, 0}};
    char sub[128];
    snprintf(sub, sizeof sub, "%s · %s", nm(LS(l, t->artist)), nw_fmt(LS(l, t->path)));
    sheet_open(LS(l, t->title), sub, it, 5);
}
static void nw_act(int i, int which)
{
    dpage_t *p = nw_cur();
    if (!p || i >= p->n || p->row[i].ti < 0 || !p->lib) return;
    int ti = p->row[i].ti;
    if (which == RA_HOLD || which == RA_DOTS) nw_track_sheet(p->lib, ti);
    else if (which == RA_PLAY) { jm_hint_set(NULL, "", ""); audio_play_queue(p->lib, p->idx, p->nt, ti); }
    else { audio_queue_add(p->lib, &ti, 1, 0); toast_n(TN_END, 1); }
}
static void nw_play_all(void)
{
    dpage_t *p = nw_cur();
    if (p && p->lib && p->nt) { jm_hint_set(NULL, "", ""); audio_play_queue(p->lib, p->idx, p->nt, 0); toast_n(TN_PLAY, p->nt); }
}
