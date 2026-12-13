/* ui_jm.inc : Jamendo dans la Bibliotheque (inclus par ui.c : memes listes, memes gestes, memes feuilles).
 * Les listes viennent de jamendo.c ; une page de titres est une bibliotheque partielle, donc « lire » et « ajouter »
 * passent par la file comme pour la carte. Les actions sur un album ou une liste pas encore recus attendent la reponse. */

typedef struct { int kind; const char *name, *desc; } jm_entry_t;
static const jm_entry_t JM_HOME[] = {
    {JQ_POPULAR, N_("Populaires"), N_("Les titres de la semaine")}, {JQ_NEW, N_("Nouveautés"), N_("Albums des deux derniers mois")},
    {-1, N_("Par genre"), N_("Rock, jazz, électro…")}, {JQ_PLAYLISTS, N_("Playlists"), N_("Les « best of » des auditeurs")},
    {JQ_ARTISTS, N_("Artistes"), N_("Les plus écoutés")}, {JQ_ALBUMS, N_("Albums"), N_("Les plus écoutés cette semaine")},
    {JQ_TOP, N_("Titres"), N_("Les plus écoutés depuis toujours")},
};
#define JM_NHOME ((int)(sizeof JM_HOME / sizeof JM_HOME[0]))
/* Audius : tendances, underground, genres ; kind -2 : la recherche (puce « Audius » de l'ecran de recherche) */
static const jm_entry_t AU_HOME[] = {
    {JQ_AU_TREND, N_("Tendances"), N_("Les plus écoutés cette semaine")}, {JQ_AU_UNDER, "Underground", N_("Artistes émergents du moment")},
    {-1, N_("Par genre"), N_("Électro, lo-fi, hip-hop…")}, {-2, N_("Rechercher"), N_("Dans tout le catalogue Audius")},
};
#define AU_NHOME ((int)(sizeof AU_HOME / sizeof AU_HOME[0]))
static const choice_t AU_GENRES_L[] = {
    {"Electronic", N_("Électro")}, {"Hip-Hop/Rap", "Hip-hop / Rap"}, {"Lo-Fi", "Lo-fi"}, {"Chill", "Chill"}, {"Ambient", "Ambient"},
    {"House", "House"}, {"Deep House", "Deep house"}, {"Techno", "Techno"}, {"Trance", "Trance"}, {"Drum & Bass", "Drum & bass"},
    {"Dubstep", "Dubstep"}, {"Trap", "Trap"}, {"Pop", "Pop"}, {"Rock", "Rock"}, {"Alternative", N_("Alternatif")}, {"Punk", "Punk"},
    {"Metal", "Metal"}, {"Indie Pop", "Indie pop"}, {"R&B/Soul", "R&B / Soul"}, {"Funk", "Funk"}, {"Jazz", "Jazz"}, {"Blues", "Blues"},
    {"Classical", N_("Classique")}, {"Folk", "Folk"}, {"Acoustic", N_("Acoustique")}, {"Country", "Country"}, {"Reggae", "Reggae"},
    {"Latin", N_("Latino")}, {"World", N_("Musiques du monde")}, {"Soundtrack", N_("Bandes originales")}, {"Experimental", N_("Expérimental")},
    {"Hyperpop", "Hyperpop"}, {"Vaporwave", "Vaporwave"},
};
#define AU_NGENRES ((int)(sizeof AU_GENRES_L / sizeof AU_GENRES_L[0]))
static const choice_t JM_GENRES_L[] = {
    {"pop", "Pop"}, {"rock", "Rock"}, {"electronic", N_("Électro")}, {"hiphop", "Hip-hop"}, {"jazz", "Jazz"}, {"classical", N_("Classique")},
    {"ambient", "Ambient"}, {"chillout", "Chill"}, {"lounge", "Lounge"}, {"folk", "Folk"}, {"blues", "Blues"}, {"funk", "Funk"},
    {"reggae", "Reggae"}, {"metal", "Metal"}, {"punk", "Punk"}, {"indie", N_("Indé")}, {"country", "Country"}, {"latin", N_("Latino")},
    {"world", N_("Musiques du monde")}, {"dance", "Dance"}, {"soundtrack", N_("Bandes originales")}, {"acoustic", N_("Acoustique")},
    {"piano", "Piano"}, {"instrumental", "Instrumental"},
};
#define JM_NGENRES ((int)(sizeof JM_GENRES_L / sizeof JM_GENRES_L[0]))
/* Navidrome : ton serveur */
static const jm_entry_t NV_HOME[] = {
    {JQ_NV_ARTISTS, N_("Artistes"), N_("Par ordre alphabétique")}, {JQ_NV_ALBUMS, N_("Albums"), N_("Par titre d'album")},
    {JQ_NV_GENRES, N_("Genres"), N_("Albums par style de musique")},
    {JQ_NV_NEW, N_("Ajoutés récemment"), N_("Les derniers albums du serveur")}, {JQ_NV_PLAYED, N_("Écoutés récemment"), N_("Albums joués dernièrement")},
    {JQ_NV_RANDOM, N_("Au hasard"), N_("Cinquante albums tirés au sort")}, {JQ_NV_PLAYLISTS, N_("Playlists"), N_("Celles de ton serveur")},
    {JQ_NV_STARRED, N_("Favoris"), N_("Les titres marqués d'un cœur")}, {-2, N_("Rechercher"), N_("Dans tout ton serveur")},
};
#define NV_NHOME ((int)(sizeof NV_HOME / sizeof NV_HOME[0]))
static const jm_entry_t *jm_home_tab(int src, int *n)          /* src : 0 Jamendo, 1 Audius, 2 Navidrome */
{
    *n = src == 2 ? NV_NHOME : src ? AU_NHOME : JM_NHOME;
    return src == 2 ? NV_HOME : src ? AU_HOME : JM_HOME;
}
static const choice_t *jm_genres_tab(int src, int *n) { *n = src ? AU_NGENRES : JM_NGENRES; return src ? AU_GENRES_L : JM_GENRES_L; }
static const char *jm_src_name(int kind) { return jq_is_nv(kind) ? "Navidrome" : jq_is_au(kind) ? "Audius" : "Jamendo"; }
static const char *trk_src(const char *path) { return path[0] == 'n' ? "Navidrome" : path[0] == 'a' ? "Audius" : "Jamendo"; }

/* action en attente de la liste des titres d'un album ou d'une playlist */
enum { JA_NONE, JA_PLAY, JA_NEXT, JA_END, JA_DL, JA_PL };
static struct { int act, kind; uint32_t id; char tag[48]; } jm_pend;
static struct { int kind; uint32_t id; char tag[48], name[96]; } jm_sel;             /* cible de la feuille d'un album ou d'une liste */

static unsigned jm_img_seen;
static int jm_rescan_due;

static int jm_view(int kind) { return kind == M_JM_HOME || kind == M_JM_GENRES || kind == M_JM_PAGE || nw_view(kind); }
static jpage_t *jm_cur(void)
{
    const model_t *m = &stk[depth];
    return m->kind == M_JM_PAGE ? jm_peek(m->arg, m->jid, m->jtag) : NULL;
}
static void jm_push(int kind, int jkind, uint32_t id, const char *tag, const char *title)
{
    if (depth >= 7) return;
    stk[depth].scroll = lv_obj_get_scroll_y(vl.obj);
    depth++;
    model_t *m = &stk[depth];
    memset(m, 0, sizeof *m);
    m->kind = kind; m->arg = jkind; m->jid = id;
    snprintf(m->jtag, sizeof m->jtag, "%s", tag);
    snprintf(m->title, sizeof m->title, "%s", title);
    if (kind == M_JM_PAGE) jm_page(jkind, id, tag);          /* lance la demande */
    model_show();
}
static int jm_count(const model_t *m)
{
    int n;
    if (nw_view(m->kind)) return nw_count(m);
    if (m->kind == M_JM_HOME) { jm_home_tab(m->arg, &n); return n; }
    if (m->kind == M_JM_GENRES) { jm_genres_tab(m->arg, &n); return n; }
    jpage_t *p = jm_peek(m->arg, m->jid, m->jtag);
    if (!p || (p->state != JS_OK && !p->n)) return 0;
    return p->n + (p->more ? 1 : 0);
}
static int jm_big_rows(const model_t *m) { return m->kind == M_JM_PAGE && (m->arg == JQ_NEW || m->arg == JQ_ALBUMS || m->arg == JQ_ARTIST
    || m->arg == JQ_NV_ARTIST || m->arg == JQ_NV_GENRE || m->arg == JQ_NV_ALBUMS || m->arg == JQ_NV_NEW || m->arg == JQ_NV_PLAYED || m->arg == JQ_NV_RANDOM); }
static int jm_loaded(const model_t *m)                     /* des titres sont la : les boutons ont un sens */
{
    jpage_t *p = jm_peek(m->arg, m->jid, m->jtag);
    return p && p->n > 0;
}
static int jm_playall(const model_t *m) { return nw_view(m->kind) ? nw_playall(m) : m->kind == M_JM_PAGE && jq_is_tracks(m->arg) && jm_loaded(m); }
static int jm_has_sort(const model_t *m) { return m->kind == M_JM_PAGE && jm_sort_n(m->arg) > 0; }
static int jm_has_dlbtn(const model_t *m) { return m->kind == M_JM_PAGE && (m->arg == JQ_ALBUM || m->arg == JQ_PLAYLIST || m->arg == JQ_NV_ALBUM
    || m->arg == JQ_NV_PLAYLIST || m->arg == JQ_NV_STARRED) && jm_loaded(m); }

static void jm_sub(const model_t *m, char *o, size_t n)
{
    o[0] = 0;
    int k;
    if (nw_view(m->kind)) { nw_sub(m, o, n); return; }
    if (m->kind == M_JM_HOME) { snprintf(o, n, m->arg == 2 ? tr("Ton serveur de musique") : m->arg ? tr("Musique indépendante en ligne") : tr("Musique libre, à écouter en ligne")); return; }
    if (m->kind == M_JM_GENRES) { jm_genres_tab(m->arg, &k); snprintf(o, n, tr("%d genres"), k); return; }
    jpage_t *p = jm_peek(m->arg, m->jid, m->jtag);
    if (!p || !p->n) return;
    if (jq_is_tracks(m->arg)) snprintf(o, n, "%s", trc(p->n, "%d titre", "%d titres"));       /* la source est deja dans le fil d'Ariane */
    else if (jq_is_artists(m->arg)) snprintf(o, n, "%s", trc(p->n, "%d artiste", "%d artistes"));
    else if (jq_is_playlists(m->arg)) snprintf(o, n, "%s", trc(p->n, "%d playlist", "%d playlists"));
    else if (m->arg == JQ_NV_GENRES) snprintf(o, n, tr("%d genres"), p->n);
    else snprintf(o, n, "%s", trc(p->n, "%d album", "%d albums"));
}
/* message au milieu de la liste : attente (trois points) ou explication */
static void jm_message(void)
{
    const model_t *m = &stk[depth];
    const char *t = "";
    int wait = 0;
    if (nw_view(m->kind)) nw_message(m, &t, &wait);
    else if (m->kind == M_JM_PAGE) {
        jpage_t *p = jm_peek(m->arg, m->jid, m->jtag);
        if (p && p->state == JS_LOADING && lv_screen_active() == scr_lib) p = jm_page(m->arg, m->jid, m->jtag);   /* une recherche a pu abandonner la demande */
        int s = p ? p->state : JS_LOADING;
        wait = s == JS_LOADING;
        t = s == JS_OFFLINE ? tr("Hors ligne\nToucher pour réessayer")
          : s == JS_ERR ? (jq_is_nv(m->arg) ? tr("Navidrome ne répond pas\nToucher pour réessayer") : jq_is_au(m->arg) ? tr("Audius ne répond pas\nToucher pour réessayer") : tr("Jamendo ne répond pas\nToucher pour réessayer"))
          : s == JS_NOKEY ? (!jq_is_nv(m->arg) ? tr("Identifiant Jamendo absent ou refusé\n(Réglages › Sources en ligne)")
                             : nv_configured() ? tr("Compte Navidrome refusé\n(Réglages › Sources en ligne)") : tr("Navidrome à configurer\n(Réglages › Sources en ligne)"))
          : s == JS_OK && !p->n ? (m->arg == JQ_PLAYLIST || m->arg == JQ_NV_PLAYLIST ? tr("Cette playlist est vide") : tr("Rien à afficher")) : "";
    }
    loader_show(l_load, wait && lv_screen_active() == scr_lib);
    if (jm_view(m->kind)) {
        set_txt(l_empty, t);
        vis(l_empty, t[0] != 0);
    }
}
static void jm_retry_cb(lv_event_t *e)
{
    (void)e;
    if (nw_view(stk[depth].kind)) { nw_retry(); return; }
    const model_t *m = &stk[depth];
    jpage_t *p = jm_cur();
    if (!p || (p->state != JS_OFFLINE && p->state != JS_ERR && p->state != JS_NOKEY)) return;
    jm_retry(m->arg, m->jid, m->jtag);
    model_show();
}

static void jm_fill(vlist_t *v, int slot, int i)
{
    const model_t *m = &stk[depth];
    char a[200] = "", b[200] = "", c[24] = "";
    int playing = 0;
    int hn;
    if (nw_view(m->kind)) { nw_fill(v, slot, i); return; }
    if (m->kind == M_JM_HOME) { const jm_entry_t *h = jm_home_tab(m->arg, &hn); snprintf(a, sizeof a, "%s", tr(h[i].name)); snprintf(b, sizeof b, "%s", tr(h[i].desc)); }
    else if (m->kind == M_JM_GENRES) snprintf(a, sizeof a, "%s", tr(jm_genres_tab(m->arg, &hn)[i].name));
    else {
        jpage_t *p = jm_cur();
        if (p && i >= p->n) {
            snprintf(a, sizeof a, "%s", p->more == 2 ? tr("Chargement…") : tr("Voir plus"));
        } else if (p && jq_is_tracks(m->arg) && p->lib) {
            const track_t *t = &p->lib->tr[i];
            if (jq_is_album(m->arg) && t->trackno) snprintf(a, sizeof a, "%02d  %s", t->trackno, LS(p->lib, t->title));
            else snprintf(a, sizeof a, "%s", LS(p->lib, t->title));
            if (jq_is_album(m->arg) || !*LS(p->lib, t->album)) snprintf(b, sizeof b, "%s", nm(LS(p->lib, t->artist)));
            else snprintf(b, sizeof b, "%s - %s", nm(LS(p->lib, t->artist)), LS(p->lib, t->album));
            if (t->dur_ms) fmt_dur(c, sizeof c, t->dur_ms);
            playing = cur.path[0] && !strcmp(cur.path, LS(p->lib, t->path));
        } else if (p && p->it) {
            snprintf(a, sizeof a, "%s", p->it[i].name);
            snprintf(b, sizeof b, "%s", p->it[i].sub);
        }
    }
    row_set(v->row[slot], a, b, c, playing);
}
static int jm_rz(int i)
{
    if (nw_view(stk[depth].kind)) return nw_rz(i);
    const model_t *m = &stk[depth];
    jpage_t *p = jm_cur();
    if (!p || i >= p->n) return RZ_NONE;
    if (jq_is_tracks(m->arg)) return RZ_PLUS;
    return jq_is_artists(m->arg) || m->arg == JQ_NV_GENRES ? RZ_NONE : RZ_PLAYPLUS;
}
static int jm_thumb_of(int i, const char **p, const char **al, const char **ar)
{
    if (nw_view(stk[depth].kind)) return nw_thumb_of(i, p, al, ar);
    const model_t *m = &stk[depth];
    jpage_t *pg = jm_cur();
    if (!pg || i >= pg->n) return 0;
    *al = *ar = "";
    if (jq_is_tracks(m->arg)) {
        if (jq_is_album(m->arg) || !pg->lib) return 0;
        *p = LS(pg->lib, pg->lib->tr[i].genre);
        return **p ? 40 : 0;
    }
    if (!pg->it || m->arg == JQ_NV_GENRES || (!pg->it[i].img[0] && jq_is_playlists(m->arg))) return 0;       /* les playlists de Jamendo n'ont pas d'image */
    *p = pg->it[i].img;                                      /* vide : l'emplacement reste, aligne avec les autres */
    return jm_big_rows(m) ? 52 : 40;
}

/* ---- tri : feuille « Trier par » (pages de la Bibliotheque et ligne de tete de la recherche) */
static int jm_sort_kind = -1;                                 /* genre de page dont la feuille ouverte regle le tri */
static void jm_sort_sheet(int kind, const char *what)
{
    int n = jm_sort_n(kind), cur = jm_sort_get(kind);
    if (n <= 0) return;
    gc_t it[6];
    for (int i = 0; i < n && i < 6; i++) it[i] = (gc_t){i == cur ? LV_SYMBOL_OK : "", jm_sort_name(kind, i), S_SORT0 + i, 0, 0};
    jm_sort_kind = kind;
    sheet_open(tr("Trier par"), what, it, n);
}
static void jm_sort_page(void)
{
    const model_t *m = &stk[depth];
    if (m->kind != M_JM_PAGE) return;
    char w[128];
    snprintf(w, sizeof w, "%s · %s", m->title, jm_src_name(m->arg));
    jm_sort_sheet(m->arg, w);
}
static void jm_sort_pick(int i)
{
    int kind = jm_sort_kind;
    if (kind < 0 || i >= jm_sort_n(kind)) return;
    jm_sort_set(kind, i);
    char b[64];
    snprintf(b, sizeof b, tr("Tri : %s"), jm_sort_name(kind, i));
    ui_toast(b);
    if (lv_screen_active() == scr_search) { sr_net_stop(); sr_net_go(0); return; }       /* la recherche repart avec le nouveau tri */
    model_t *m = &stk[depth];
    if (m->kind == M_JM_PAGE && m->arg == kind) {
        m->scroll = 0;
        jm_page(m->arg, m->jid, m->jtag);                    /* relance la demande */
        model_show();
    }
}

/* ---- lecture, file, telechargement */
static void dl_request(const lib_t *l, const int *idx, int n)
{
    if (!sd_mounted()) { ui_toast(tr("Pas de carte SD")); return; }
    int allowed = 0, have = 0;
    for (int i = 0; i < n; i++)
        if (trk_can_dl(LS(l, l->tr[idx[i]].path), l->tr[idx[i]].pad)) { allowed++; if (dl_state(l, idx[i])) have++; }
    int k = dl_add(l, idx, n);
    char b[96];
    if (!allowed) snprintf(b, sizeof b, n > 1 ? tr("Aucun titre téléchargeable ici") : tr("L'artiste n'autorise pas le téléchargement"));
    else if (!k) snprintf(b, sizeof b, have ? tr("Déjà sur la carte") : tr("Téléchargement impossible"));
    else if (allowed < n) snprintf(b, sizeof b, "%s (%s)", trc(k, "%d titre à télécharger", "%d titres à télécharger"), trc(n - allowed, "%d non autorisé", "%d non autorisés"));
    else snprintf(b, sizeof b, "%s", trc(k, "%d titre à télécharger", "%d titres à télécharger"));
    ui_toast(b);
}
/* page d'un genre (« Pop », « Rock »...) : la file jouee en depend pour l'egaliseur magique */
static void jm_hint_page(const model_t *m, const jpage_t *p)
{
    if (m->kind == M_JM_PAGE && m->arg == JQ_GENRE) {
        const char *nm = "";
        for (int k = 0; k < JM_NGENRES; k++) if (!strcmp(JM_GENRES_L[k].key, m->jtag)) nm = JM_GENRES_L[k].name;
        jm_hint_set(p->lib, m->jtag, nm);
    } else jm_hint_set(NULL, "", "");               /* Audius : le genre est dans chaque titre */
}
static void jm_do(int act, jpage_t *p)
{
    if (!p->lib || !p->n) { ui_toast(p->state == JS_OK ? tr("Rien à lire") : jq_is_nv(p->kind) ? tr("Navidrome ne répond pas") : tr("Jamendo ne répond pas")); return; }
    if (act == JA_PLAY) { audio_play_queue(p->lib, p->idx, p->n, 0); toast_n(TN_PLAY, p->n); }
    else if (act == JA_NEXT) { audio_queue_add(p->lib, p->idx, p->n, 1); toast_n(TN_NEXT, p->n); }
    else if (act == JA_END) { audio_queue_add(p->lib, p->idx, p->n, 0); toast_n(TN_END, p->n); }
    else if (act == JA_PL) plw_open(p->lib, p->idx, p->n, jm_sel.name);
    else dl_request(p->lib, p->idx, p->n);
}
static void jm_with_tracks(int act, int kind, uint32_t id, const char *tag)
{
    jpage_t *p = jm_page(kind, id, tag);
    if (p->state == JS_OK) { jm_do(act, p); return; }
    if (p->state != JS_LOADING) jm_retry(kind, id, tag);
    jm_pend.act = act; jm_pend.kind = kind; jm_pend.id = id;
    snprintf(jm_pend.tag, sizeof jm_pend.tag, "%s", tag);
    ui_toast(tr("Un instant…"));
}
static void jm_click(int i)
{
    const model_t *m = &stk[depth];
    int hn;
    if (nw_view(m->kind)) { nw_click(i); return; }
    if (m->kind == M_JM_HOME) {
        const jm_entry_t *h = jm_home_tab(m->arg, &hn);
        if (h[i].kind == -2) { int f = m->arg == 2 ? SF_NV : SF_AU; if (f != sr_filter) sr_net_stop(); sr_filter = f; search_open(); }
        else if (h[i].kind < 0) jm_push(M_JM_GENRES, m->arg, 0, "", tr(h[i].name));
        else {
            if (jq_is_nv(h[i].kind) && h[i].kind != JQ_NV_ARTISTS && h[i].kind != JQ_NV_ALBUMS) jm_forget(h[i].kind);     /* ces listes changent */
            jm_push(M_JM_PAGE, h[i].kind, 0, "", tr(h[i].name));
        }
        return;
    }
    if (m->kind == M_JM_GENRES) {
        const choice_t *g = jm_genres_tab(m->arg, &hn);
        jm_push(M_JM_PAGE, m->arg ? JQ_AU_GENRE : JQ_GENRE, 0, g[i].key, tr(g[i].name));
        return;
    }
    jpage_t *p = jm_cur();
    if (!p) return;
    if (i >= p->n) {                                              /* « Voir plus » */
        jm_more(m->arg, m->jid, m->jtag);
        vl_update(&vl, 1);
        return;
    }
    if (jq_is_tracks(m->arg)) { if (p->lib) { jm_hint_page(m, p); audio_play_queue(p->lib, p->idx, p->n, i); } return; }
    jitem_t it = p->it[i];                                        /* copie : la nouvelle page peut chasser celle-ci */
    jm_push(M_JM_PAGE, jq_child(m->arg), it.id, m->arg == JQ_NV_GENRES ? it.name : it.sid, it.name);      /* un genre est designe par son nom */
}
static void jm_track_sheet(const lib_t *l, int i)
{
    const track_t *t = &l->tr[i];
    int *a = malloc(sizeof(int));
    if (!a) return;
    *a = i;
    cx_set((lib_t *)l, a, 1, LS(l, t->title));
    int have = dl_state(l, i);
    gc_t it[5] = {{IC_PLAY, tr("Lire"), S_PLAY, 0, 0}, {IC_NEXT, tr("Lire ensuite"), S_NEXT, 0, 0}, {IC_END, tr("En dernier"), S_END, 0, 0},
                  {have == 2 ? LV_SYMBOL_OK : LV_SYMBOL_DOWNLOAD, have == 2 ? tr("Sur la carte") : have ? tr("En cours") : tr("Télécharger"),
                   S_JM_DL, 0, !(t->pad & TRF_DL) || have}};
    int nit = 4;
    const char *path = LS(l, t->path);
    if (path[0] == 'n') it[nit++] = (gc_t){IC_ADD, tr("Playlist…"), S_TOPL, 0, 0};
    char sub[128];
    snprintf(sub, sizeof sub, "%s · %s%s", nm(LS(l, t->artist)), trk_src(path), t->pad & TRF_DL ? "" : tr(" · écoute seulement"));
    sheet_open(LS(l, t->title), sub, it, nit);
}
static void jm_album_sheet(uint32_t id, const char *tag, const char *name, const char *sub)       /* album ou playlist : kind de jm_sel a regler apres */
{
    jm_sel.kind = tag[0] ? JQ_NV_ALBUM : JQ_ALBUM;
    jm_sel.id = id;
    snprintf(jm_sel.tag, sizeof jm_sel.tag, "%s", tag);
    snprintf(jm_sel.name, sizeof jm_sel.name, "%s", name);
    gc_t it[5] = {{IC_PLAY, tr("Lire"), S_JA_PLAY, 0, 0}, {IC_NEXT, tr("Lire ensuite"), S_JA_NEXT, 0, 0}, {IC_END, tr("En dernier"), S_JA_END, 0, 0},
                  {LV_SYMBOL_DOWNLOAD, tr("Télécharger"), S_JA_DL, 0, 0}, {IC_ADD, tr("Playlist…"), S_JA_PL, 0, 0}};
    sheet_open(name, sub, it, tag[0] ? 5 : 4);          /* tag : Navidrome */
}
static void jm_item_sheet(const model_t *m, jpage_t *p, int i)
{
    jm_album_sheet(p->it[i].id, p->it[i].sid, p->it[i].name, p->it[i].sub);
    jm_sel.kind = jq_child(m->arg);
}
static void jm_act(int i, int which)
{
    if (nw_view(stk[depth].kind)) { nw_act(i, which); return; }
    const model_t *m = &stk[depth];
    jpage_t *p = jm_cur();
    if (!p || i >= p->n) return;
    if (jq_is_tracks(m->arg)) {
        if (!p->lib) return;
        if (which == RA_HOLD || which == RA_DOTS) jm_track_sheet(p->lib, i);
        else if (which == RA_PLAY) { jm_hint_page(m, p); audio_play_queue(p->lib, p->idx, p->n, i); }
        else { audio_queue_add(p->lib, &i, 1, 0); toast_n(TN_END, 1); }
        return;
    }
    if (jq_is_artists(m->arg) || m->arg == JQ_NV_GENRES) return;
    if (which == RA_HOLD || which == RA_DOTS) { jm_item_sheet(m, p, i); return; }
    char sid[48];
    snprintf(sid, sizeof sid, "%s", p->it[i].sid);                     /* la nouvelle page peut chasser celle-ci */
    jm_with_tracks(which == RA_PLAY ? JA_PLAY : JA_END, jq_child(m->arg), p->it[i].id, sid);
}
static void jm_sheet_act(int id)
{
    if (id == S_JM_DL) {
        if (cx.lib && cx.n) dl_request(cx.lib, cx.idx, cx.n);
        cx_clear();
    } else
        jm_with_tracks(id == S_JA_PLAY ? JA_PLAY : id == S_JA_NEXT ? JA_NEXT : id == S_JA_END ? JA_END : id == S_JA_PL ? JA_PL : JA_DL, jm_sel.kind, jm_sel.id, jm_sel.tag);
}
static void jm_play_all(void)
{
    if (nw_view(stk[depth].kind)) { nw_play_all(); return; }
    jpage_t *p = jm_cur();
    if (p && p->lib && p->n) { jm_hint_page(&stk[depth], p); audio_play_queue(p->lib, p->idx, p->n, 0); toast_n(TN_PLAY, p->n); }
}
static void jm_dl_page(void)
{
    jpage_t *p = jm_cur();
    if (p && p->lib && p->n) dl_request(p->lib, p->idx, p->n);
}

/* ---- ecran de lecture d'un titre Jamendo : pochette, bouton de telechargement */
static const track_t *np_online(void)
{
    if (cur.radio || !lib_is_online(cur.path)) return NULL;
    queue_sync(0);
    if (!q_lib || cur.qpos < 0 || cur.qpos >= q_n) return NULL;
    const track_t *t = &q_lib->tr[q_idx[cur.qpos]];
    return strcmp(LS(q_lib, t->path), cur.path) ? NULL : t;
}
static void nv_fav_set(const char *id, int on)
{
    nv_star(id, on);
    ui_toast(on ? tr("Ajouté aux favoris") : tr("Retiré des favoris"));
}
static void np_dl_refresh(void)
{
    const track_t *t = np_online();
    int show = t && trk_can_dl(cur.path, t->pad);
    vis(n_dl, show);
    if (!show) return;
    int s = dl_state(q_lib, q_idx[cur.qpos]);
    set_txt(n_dl_t, s == 2 ? LV_SYMBOL_OK : s ? LV_SYMBOL_REFRESH : LV_SYMBOL_DOWNLOAD);
}
static void np_dl(void)
{
    if (!np_online()) return;
    dl_request(q_lib, &q_idx[cur.qpos], 1);
    np_dl_refresh();
}
static int jm_art_shown;
static void jm_cover_show(void)
{
    int ok = 0;
    if (cur.art[0]) {
        if (jm_art_ready(cur.art)) ok = rgb_read(jm_art_file(), (uint16_t *)cover_buf, COVER_PX);
        else if (app_screen_on()) jm_art_request(cur.art);
    }
    jm_art_shown = ok || !cur.art[0];
    if (ok) {
        box_scale((const uint16_t *)cover_buf, COVER_PX, (uint16_t *)head_buf, HEAD_PX);
        box_scale((const uint16_t *)cover_buf, COVER_PX, (uint16_t *)mini_buf, MINI_PX);
        lv_image_set_src(n_img, &cover_dsc); lv_obj_invalidate(n_img);
        lv_image_set_src(h_img, &head_dsc); lv_obj_invalidate(h_img);
        lv_image_set_src(l_mini_img, &mini_dsc); lv_obj_invalidate(l_mini_img);
    }
    vis(n_img, ok); vis(h_img, ok); vis(l_mini_img, ok);
    unsigned hue = 0;
    for (const char *p = cur.album; *p; p++) hue = hue * 31 + (unsigned char)*p;
    lv_color_t c = lv_color_hsv_to_rgb(hue % 360, 55, 60);
    lv_obj_set_style_bg_color(n_ph, c, 0); lv_obj_set_style_bg_color(h_ph, c, 0); lv_obj_set_style_bg_color(l_mini_ph, c, 0);
}

/* ---- suivi du telechargement : une pastille au bas de la bibliotheque */
static void dl_pill_cb(lv_event_t *e)
{
    (void)e;
    dlstat_t s;
    dl_status(&s);
    if (!s.active) return;
    gc_t it[1] = {{IC_RM, tr("Arrêter"), S_JM_DLSTOP, 1, 0}};
    char sub[128];
    snprintf(sub, sizeof sub, tr("%d sur %d · %s"), s.done + 1, s.total, s.title);
    sheet_open(tr("Téléchargement"), sub, it, 1);
}
static void dl_pill_refresh(void)
{
    dlstat_t s;
    dl_status(&s);
    vis(l_dlp, s.active);
    if (s.active) {
        char b[64];
        snprintf(b, sizeof b, LV_SYMBOL_DOWNLOAD "  %d/%d · %d %%", s.done + 1, s.total, s.pct);
        set_txt(l_dlp_t, b);
    }
}

static void jm_build(void)
{
    l_load = loader_build(scr_lib, LIB_TOP1 + 108);
    lv_obj_add_flag(l_empty, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_ext_click_area(l_empty, 30);
    lv_obj_add_event_cb(l_empty, jm_retry_cb, LV_EVENT_CLICKED, NULL);
    lv_obj_t *pb = ring_btn(scr_lib, SW - 12 - 104 - 8 - 48, 84, LV_SYMBOL_DOWNLOAD, f20, act_cb, (void *)(intptr_t)A_JM_DL);
    l_dl_btn = lv_obj_get_parent(pb);
    lv_obj_add_flag(l_dl_btn, LV_OBJ_FLAG_HIDDEN);
    /* pastille « Semaine v » : le tri courant, a gauche de « Tout lire » ; position et largeur fixees par top_refresh */
    l_sort_chip = tap(scr_lib, SW - 12 - 104 - 8 - 100, 92, 100, 32, F_SF, 16, A_JM_SORT);
    l_sort_lb = ico(l_sort_chip, "", f13, T_TX, 0, 0, 80, 32);
    l_sort_ar = ico(l_sort_chip, LV_SYMBOL_DOWN, S14, T_TX2, 80, 0, 28, 32);
    lv_obj_add_flag(l_sort_chip, LV_OBJ_FLAG_HIDDEN);
    l_dlp = fbox(scr_lib, SW / 2 - 90, NAV_Y - 40, 180, 34, F_SFHI, 17);
    lv_obj_add_flag(l_dlp, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_HIDDEN);
    lv_obj_add_event_cb(l_dlp, dl_pill_cb, LV_EVENT_CLICKED, NULL);
    l_dlp_t = lbt(l_dlp, f13, T_TX, 0, 9, 180, CENTER, "");
}

/* a chaque tic de l'interface */
static void jm_tick(void)
{
    lv_obj_t *act = lv_screen_active();
    model_t *m = &stk[depth];
    if (jm_poll()) {
        if (m->kind == M_JM_PAGE) { m->scroll = lv_obj_get_scroll_y(vl.obj); model_show(); }
    }
    if (dn_poll() && nw_view(m->kind)) { m->scroll = lv_obj_get_scroll_y(vl.obj); model_show(); }
    if (jm_pend.act) {
        jpage_t *p = jm_peek(jm_pend.kind, jm_pend.id, jm_pend.tag);
        if (!p || p->state != JS_LOADING) {
            int a = jm_pend.act;
            jm_pend.act = JA_NONE;
            if (p && p->state == JS_OK) jm_do(a, p);
            else ui_toast(p && p->state == JS_OFFLINE ? tr("Hors ligne") : jq_is_nv(jm_pend.kind) ? tr("Navidrome ne répond pas") : tr("Jamendo ne répond pas"));
        }
    }
    if (m->kind == M_JM_PAGE || nw_view(m->kind)) jm_message();
    else loader_show(l_load, 0);
    if (jm_img_rev() != jm_img_seen) {                        /* une image vient d'arriver */
        jm_img_seen = jm_img_rev();
        if (act == scr_lib && m->kind == M_JM_PAGE) vl_update(&vl, 1);
        else if (act == scr_home && !cur.radio) vl_update(&vq, 1);
        if (!cur.radio && lib_is_online(cur.path)) jm_cover_show();
    } else if (!jm_art_shown && app_screen_on() && !cur.radio && lib_is_online(cur.path)) {
        if (jm_art_ready(cur.art)) jm_cover_show();               /* sans quoi rien n'est redessine */
        else jm_art_request(cur.art);
    }
    const char *err = dl_error();
    if (err) ui_toast(err);
    int added = dl_take_finished();
    if (added) {
        char b[64];
        snprintf(b, sizeof b, "%s", trc(added, "%d titre sur la carte", "%d titres sur la carte"));
        ui_toast(b);
        jm_rescan_due = 1;
    }
    /* la nouvelle analyse remet la bibliotheque a son menu : on attend de ne pas etre au milieu d'un parcours local */
    if (jm_rescan_due && !scan_busy() && !sheet_up() && (depth == 0 || jm_view(m->kind) || act != scr_lib)) {      /* elle fermerait la feuille ouverte */
        jm_rescan_due = 0;
        app_rescan_quiet();
    }
    if (act == scr_lib) dl_pill_refresh();
    if (act == scr_src) src_tick();
    fav_leave(act);
    static unsigned reach_seen;
    if (reach_rev() != reach_seen) {                          /* un serveur a repondu (ou non) : lignes grisees a jour */
        reach_seen = reach_rev();
        if (act == scr_lib && stk[depth].kind == M_PLAYLIST) vl_update(&vl, 1);
    }
    if (nv_star_failed()) ui_toast(tr("Favori non enregistré sur le serveur"));
    if (act == scr_np) np_dl_refresh();
}
