/* app.h : interfaces communes de l'application V1 (HiBy R3) */
#ifndef APP_H
#define APP_H
#include <stdint.h>
#include <time.h>
#include <stddef.h>

#define DATA_DIR  "/data/hibyui"        /* index, pochettes, reglages : seul endroit d'ecriture (avec /tmp) */
#define INDEX_FILE DATA_DIR "/index.bin"
#define BAT_FILE   DATA_DIR "/battery.pct"
#define COVER_DIR  DATA_DIR "/cov"
#define THUMB_DIR  DATA_DIR "/th"
#define TH_PX      52                    /* miniature de liste : 52x52 RGB565 (5,4 Ko), reduite a 40 a l'affichage si besoin */
#define MAX_THUMBS 400
/* identite : M.U.S.E. est un derive personnel de Tierce CF (kjostuff). Trois numeros distincts : version de M.U.S.E.
 * (MAJEUR.MINEUR.CORRECTIF), numero de construction (suite des images essayees sur l'appareil) et version de Tierce CF
 * dont le code est issu. Les chemins (/data/hibyui, /usr/bin/hibyui) et l'etiquette « #TIERCE: » des playlists gardent
 * leur nom : les changer perdrait les reglages et les playlists existantes. */
#define HIBYUI_NAME    "M.U.S.E."
#define HIBYUI_VERSION "0.2.0"
#define HIBYUI_BUILD_NO "007"
#define HIBYUI_UPSTREAM "Tierce CF 3.9.0"
#define COVER_PX   248                   /* pochette en cache : 248x248 RGB565 (123 Ko) */

void L(const char *fmt, ...) __attribute__((format(printf, 1, 2)));
double mono(void);

/* ================================================================ bibliotheque */
enum { FMT_NONE = 0, FMT_FLAC = 1, FMT_MP3 = 2, FMT_WAV = 3,
       FMT_ALAC = 4, FMT_AAC = 5, FMT_VORBIS = 6, FMT_OPUS = 7, FMT_WMA = 8, FMT_APE = 9, FMT_AIFF = 10, FMT_DSD = 11 };   /* 4..11 : FFmpeg (ffdec.c) */
int fmt_by_ext(const char *name);          /* FMT_* d'apres l'extension (FMT_AAC = « a decider par la sonde » pour m4a/mp4) ; 0 si inconnue */
int fmt_is_ff(int fmt);                    /* 1 : decode par FFmpeg */

typedef struct {
    uint32_t path, title, artist, album, aartist, genre; /* offsets dans pool (0 = chaine vide) */
    uint32_t dir, dur_ms, rate, mtime, size;
    uint16_t trackno, disc, year;
    uint8_t fmt, bits, ch, pad;
} track_t;

typedef struct { uint32_t path, name; int32_t parent; } dir_t;
typedef struct { uint32_t name; int a0, na, ntr; } art_t;               /* a0,na : plage dans albs */
typedef struct { uint32_t name, artist; int t0, nt, multi; } alb_t;      /* t0,nt : plage dans alb_tracks ; multi : plusieurs disques */
typedef struct { uint32_t name; int ga0, nga, ntr; } gen_t;               /* ga0,nga : plage dans galbs */
typedef struct { uint32_t name, artist; int t0, nt, multi; } galb_t;      /* t0,nt : plage dans gen_tracks */
typedef struct { int d0, nd, t0, nt, ntotal; } dv_t;                     /* plages dans dv_dirs / dv_trks */

typedef struct lib {
    int refs;
    char *pool; size_t pool_n;
    track_t *tr; int ntr;
    dir_t *dirs; int ndirs;
    /* vues derivees */
    int *by_title;
    art_t *arts; int narts;
    alb_t *albs; int nalbs;
    int *alb_tracks;
    dv_t *dv; int *dv_dirs, *dv_trks;
    int nroots;
    int *alb_sorted;                               /* albums tries par titre (vue « Albums ») */
    gen_t *gens; int ngens;                        /* genres (vue « Genres ») */
    galb_t *galbs; int ngalbs;
    int *gen_tracks;                               /* pistes triees genre / artiste / album */
    int *recent_add; int nrecent;                  /* derniers ajouts (mtime decroissant, <= 200) */
    int *by_path;                                  /* pistes triees par chemin (recherche d'un chemin) */
} lib_t;

#define LS(l, off) ((l)->pool + (off))

lib_t *lib_load_index(const char *file);
void   lib_ref(lib_t *l);
void   lib_unref(lib_t *l);
const char *lib_basename(const char *p);

/* analyse en arriere-plan (fil basse priorite) ; le resultat est publie si la bibliotheque a change */
void   scan_start(const char **roots, int nroots, lib_t *old);
int    scan_progress(int *done);                /* nb de fichiers examines ; *done=1 si termine */
lib_t *scan_take_result(void);                   /* NULL si rien de nouveau ; l'appelant possede une ref */
int    scan_event_fd(void);
double scan_last_duration(void);

uint32_t lib_sig(const lib_t *l);                /* empreinte (pool + nb de pistes) : valide un index de file sauvegarde */
void   scan_abort(void);                         /* demande l'arret de l'analyse en cours (aucun resultat publie) */
int    scan_busy(void);
int  fold_cmp(const char *a, const char *b);     /* comparaison insensible a la casse/accents */
void lib_set_skip_the(int on);                   /* ignorer « The » en tete des noms pour le tri (artistes, albums, titres) */
int  lib_get_skip_the(void);
void lib_rebuild_views(lib_t *l);                /* apres changement de l'option : thread UI seulement */
int  lib_find_path(const lib_t *l, const char *path);   /* indice de piste ou -1 */

/* Pistes en ligne (Jamendo). Elles vivent dans de petites bibliotheques « partielles » (ni vues ni dossiers), si bien que la
 * file d'attente les traite comme les autres. path = « jm:<numero> », genre = adresse de la pochette, aartist = adresse de la
 * page du titre (attribution), pad = drapeaux, mtime = numero d'album. */
#define TRF_DL 1                                 /* l'artiste autorise le telechargement */
#define TRF_STAR 2                               /* favori sur le serveur Navidrome */
static inline int lib_is_online(const char *path) { return path[2] == ':' && ((path[0] == 'j' && path[1] == 'm') || (path[0] == 'a' && path[1] == 'u') || (path[0] == 'd' && path[1] == 'l') || (path[0] == 'n' && path[1] == 'v')); }   /* « jm: » Jamendo, « au: » Audius, « dl: » DLNA, « nv: » Navidrome */
typedef struct { const char *path, *title, *artist, *album, *cover, *page; uint32_t dur_ms, album_id; int trackno, year, flags; } otrack_t;
lib_t *lib_online(const otrack_t *v, int n);
/* telechargeable : Jamendo si l'artiste l'autorise ; un titre d'un serveur du reseau local toujours */
static inline int trk_can_dl(const char *path, int flags) { return lib_is_online(path) && ((flags & TRF_DL) || path[0] == 'd'); }
/* bibliotheque partielle : les pistes ia[] de a, puis les pistes ib[] de b, copiees dans cet ordre (indices 0..na+nb-1) */
lib_t *lib_compose(const lib_t *a, const int *ia, int na, const lib_t *b, const int *ib, int nb);
/* File de lecture en texte (chemins, et fiches des titres en ligne) : elle survit a un changement d'index et au Jamendo.
 * qtext_load rend la bibliotheque a employer (une reference a rendre), les indices et rangs, et la nouvelle place de
 * *qpos ; NULL si le titre en cours (cur) n'y est pas. */
int    qtext_save(const char *file, const lib_t *l, const int *idx, const int *rank, int n);
lib_t *qtext_load(const char *file, lib_t *main, const char *cur, int *qpos, int **idx, int **rank, int *n);
int  lib_az_rank(const char *name);              /* 0 = chiffres, 1..26 = A..Z, 27 = autres ecritures */
char lib_initial(const char *name);              /* 'A'..'Z' ou '#', selon la cle de tri */

/* recherche : mots separes par des espaces, tous requis ; casse et accents ignores ; debuts de mot d'abord */
#define SEARCH_MAX_ART 30
#define SEARCH_MAX_ALB 50
#define SEARCH_MAX_TRK 200
typedef struct { int *art, *alb, *trk; int nart, nalb, ntrk, ntrk_total; } search_t;
void lib_search(const lib_t *l, const char *query, search_t *r);
int  lib_match(const char *query, const char *a, const char *b);   /* 1 : tous les mots de la requete se trouvent dans a (et b) ; casse et accents ignores */
void search_free(search_t *r);

/* playlists M3U/M3U8 (lecture) et historique des titres joues */
typedef struct { char name[96], path[320]; int n; } pl_info_t;
int  pl_list(const lib_t *l, const char *dir, pl_info_t **out);          /* malloc ; renvoie le nombre, tri par nom */
/* Une playlist peut aussi garder des titres de serveurs (Navidrome « nv: », DLNA « dl: ») : une ligne « #TIERCE: » porte leurs
 * informations, la ligne suivante leur chemin ; un autre lecteur ignore ces entrees. `card` donne la copie telechargee d'un titre. */
typedef int (*pl_card_t)(const otrack_t *o, char *out, size_t n);
/* contenu d'une playlist : bibliotheque a employer (une reference a rendre ; `main` si tout est sur la carte), indices (malloc), *n */
lib_t *pl_load_lib(lib_t *main, const char *plpath, pl_card_t card, int **idx, int *n);
int  pl_find(const lib_t *main, const char *plpath, const char *trkpath, pl_card_t card);   /* position affichee du titre, ou -1 */
int  pl_net_of(const lib_t *main, const char *plpath, int k, char *out, size_t n);   /* chemin « nv: »/« dl: » de l'entree k : 0 si c'en est une */
int  pl_missing(const lib_t *main, const char *plpath, const lib_t *l, const int *idx, int n, pl_card_t card, int *out);
int  pl_eligible(const lib_t *l, const int *idx, int n);                  /* titres qui peuvent aller dans une playlist */
int  pl_create(const char *dir, const char *name, char *outpath, size_t n);   /* cree <dir>/<nom>.m3u8 vide (dossier cree au besoin) ; 0 ok */
int  pl_append(const lib_t *l, const char *plpath, const int *idx, int n);    /* ajoute des pistes (chemin relatif si possible + #EXTINF) */
int  pl_remove(const lib_t *l, const char *plpath, int k);                    /* k = position dans la liste affichee (pistes resolues) */
int  pl_move(const lib_t *l, const char *plpath, int from, int to);
int  pl_rename(const char *plpath, const char *newname, char *outpath, size_t n);   /* 0 ok, -2 nom deja pris */
int  pl_delete(const char *plpath);
void rec_load(void);
void rec_push(const char *path);                /* titre en cours de lecture : tete de liste (50 max), ecrit DATA_DIR/history */
int  rec_resolve(const lib_t *l, int **idx);    /* indices de pistes connues, du plus recent au plus ancien (malloc) */

/* ================================================================== pochettes */
/* demande asynchrone : decode/reduit puis ecrit COVER_DIR/<cle>.rgb ; notifie cover_event_fd() */
void cover_request(const char *track_path, const char *album, const char *artist);
void cover_cache_name(const char *track_path, const char *album, const char *artist, char *out, size_t n);
void cover_used(const char *cache, time_t mtime); /* pochette en cache affichee : elle sera effacee apres les autres */
void cover_set_max(int mb);                      /* taille maximale du cache de pochettes (Mo) */
void cover_clear(void);                          /* vide le cache de pochettes et de miniatures */
void cover_quiesce(int on);                      /* on=1 : refuse les demandes et attend la fin du decodage en cours */
int  cover_event_fd(void);
/* cover_drain_events : bit 0 = pochette courante prete, bit 1 = miniature de liste prete, bit 2 = grande image finie */
int  cover_drain_events(void);
int  cover_thumb(const char *track_path, const char *album, const char *artist, uint16_t *dst);   /* 1 : dst rempli ; 0 : en cours ; -1 : sans pochette */
/* grande image (economiseur d'ecran), RGB565 : art=0 : fichier JPG / PNG mis a la taille de l'ecran (BIG_W x BIG_H) ; art=1 : pochette du
 * titre local `path`, BIG_W x BIG_W. Une seule a la fois : une nouvelle demande remplace la precedente. */
#define BIG_W 360
#define BIG_H 480
unsigned big_request(int art, const char *path);
int  big_take(unsigned id, uint16_t *dst, size_t bytes);      /* 1 : copiee ; 0 : en cours ; -1 : illisible ou remplacee */
void big_cancel(void);
uint16_t *cover_decode(const uint8_t *img, size_t len, int px);     /* JPEG/PNG -> carre px x px RGB565 (malloc) ou NULL */

/* ===================================================================== audio */
enum { AS_IDLE = 0, AS_PLAYING = 1, AS_PAUSED = 2 };
typedef struct {
    int state, qpos, qlen;
    uint32_t pos_ms, dur_ms;
    int att, att_cap;               /* attenuation 255 = silence ; plafond = valeur minimale autorisee */
    uint32_t rate; int bits;
    int fmt;                        /* FMT_* de la piste en cours */
    float rg_db;                    /* gain ReplayGain applique (dB), 0 si neutre */
    unsigned xruns, rev;            /* rev augmente a chaque changement structurel */
    int shuffle, repeat;            /* repeat : 0 non, 1 tout, 2 piste */
    int locked;                     /* 1 = lecture interdite (mode stockage USB) */
    int bt;                         /* 1 = sortie Bluetooth */
    int outm;                       /* AOUT_* : casque, ligne, coaxial */
    int radio;                      /* station en cours + 1 (0 : musique locale) ; radio.h */
    int rstate, rqual;              /* SS_* (stream.h) et niveau de qualite en service */
    int rsong;                      /* radio : 0 pas de titre, 1 « artiste » et « titre », 2 titre seul */
    char art[160];                  /* radio : adresse de la pochette du titre */
    double sleep_at;                /* minuterie de sommeil : echeance (horloge de mono()), 0 si aucune */
    char title[160], artist[160], album[160], path[400];
    char err[96];
} astatus_t;

/* sorties filaires (jamais memorisees : retour au casque a chaque demarrage) */
enum { AOUT_PHONES, AOUT_LINE, AOUT_COAX };
void audio_set_out(int m);
int  audio_line_ready(void);         /* un cable est dans la prise 3,5 mm */
int  audio_out_msg(void);            /* 1 ligne quittee (cable retire), 2 coaxial quitte (casque), 3 ligne quittee (Vol-) ; une fois */
void audio_set_filter(int f);        /* 0 net, 1 doux, 2 phase minimale */
int  audio_get_filter(void);
int  audio_init(int start_att, int att_cap, int use_rt);
void audio_shutdown(void);
void audio_play_queue(lib_t *l, const int *idx, int n, int start);   /* copie idx, prend une ref sur l */
void audio_set_rq(int mode);                  /* qualite des radios : 0 Max, 1 Haute, 2 Economie (a la prochaine mise en route d'une station) */
void audio_play_station(int station);          /* radio en direct ; la file locale est conservee */
void audio_radio_leave(void);                  /* retour a la file locale, en pause */
void audio_set_timer(int seconds);             /* arret en fondu dans n secondes ; 0 : annule */
void audio_queue_add(lib_t *l, const int *idx, int n, int next);   /* next=1 : apres la piste en cours, sinon en fin de file */
void audio_queue_remove(int qpos);               /* seules les positions apres la piste en cours (et celle deja ouverte) */
void audio_queue_move(int from, int to);
void audio_queue_clear_next(void);               /* retire tout ce qui suit la piste en cours */
void audio_toggle(void);
void audio_pause(void);
void audio_resume(void);
void audio_stop(void);
void audio_next(void);
void audio_prev(void);
void audio_jump(int qpos);                       /* joue la piste qpos de la file courante */
void audio_seek_ms(uint32_t ms);
void audio_vol_step(int steps);     /* +1 = plus fort (-2 d'attenuation) */
void audio_set_gain(int g);          /* echelle de volume : VG_* (volscale.h) */
int  audio_get_gain(void);
void audio_vol_set(int att);        /* attenuation absolue (bornee par le plafond et 255) */
void audio_get_status(astatus_t *s);
void audio_set_shuffle(int on);
void audio_set_repeat(int mode);
void audio_set_cap(int cap);                     /* reglage explicite du plafond (attenuation minimale) */
void audio_set_bt_low(int on);                   /* experimental : debit AAC reduit en Bluetooth */
int  audio_get_bt_low(void);
/* codec Bluetooth impose au module (copie de celui du firmware lisant /tmp/hibyui_home/bt.conf, RAPPORT §37) */
enum { BTC_AUTO, BTC_SBC, BTC_AAC, BTC_APTX, BTC_LDAC, BTC_LDACHQ, BTC_N };    /* LDACHQ : LDAC bloque au debit maximal */
void audio_set_bt_codec(int c);
int  audio_get_bt_codec(void);
int  audio_out_port(void);                    /* « Output Port Switch » voulu d'apres la prise branchee : 2 (3,5 mm) ou 3 (2,5 mm) */
int  audio_bt_codec_fell(void);                 /* 1 une fois si le casque a refuse le codec impose (revenu en automatique) */
const char *audio_bt_codec_name(int c);         /* « SBC », « AAC », « APTX », « LDAC_ABR » ; NULL pour automatique */
void audio_set_bt(const char *mac);              /* NULL ou "" : sortie locale (DAC) ; sinon adresse AA:BB:.. de l'appareil connecte */
void audio_lock(int on);                         /* on=1 : arrete la lecture, ferme les fichiers, refuse tout ordre (attend) */
/* restaure une file en pause (sans ouvrir le PCM) ; prend une ref sur l ; idx/rank copies */
void audio_restore(lib_t *l, const int *idx, const int *rank, int n, int qpos, uint32_t pos_ms);
/* copie de la file courante (idx,rank malloc'es par l'appelant a liberer) ; renvoie n, *rev = compteur de modifications */
int  audio_get_queue(int **idx, int **rank, unsigned *rev, lib_t **l);   /* *l : ref prise (a liberer avec lib_unref) */
unsigned audio_queue_rev(void);                  /* change a chaque modification structurelle de la file */
int  audio_event_fd(void);
void audio_drain_events(void);

/* ===================================================================== systeme */
typedef struct {
    int valid, cap, mv, ma;              /* cap: % from batgauge.c; ma: frozen most of the time, do not use it */
    int raw;                             /* % from the kernel, wrong with a replaced battery; for the log only */
    int usb_online, ac_online;
    char status[24];                     /* texte du pilote (Charging/Discharging/...) */
    char usb_state[16];                  /* android_usb : DISCONNECTED/CONNECTED/CONFIGURED */
} bat_t;
#define EVT_POWER 1
#define EVT_USB 2
#define EVT_SD_ADD 4
#define EVT_SD_REMOVE 8
#define EVT_INPUT 16                     /* un peripherique d'entree est apparu */
typedef struct { long total, free, cached, avail; } mem_t;       /* Ko ; avail = libre + tampons + cache - memoire partagee (le noyau 3.10 n'a pas MemAvailable) */
void     sys_mem(mem_t *m);
int      sys_drop_caches(void);          /* sync + drop_caches=1 : vide le cache de pages (propre) ; 0 ok */
void     sys_battery(bat_t *b);
int      sys_poweron_src(void);          /* PB_* (pwrlog.h) */
int      sys_rtc_alarm(int s);           /* reveil de la veille dans s secondes ; 0 : annule. 0 ok */
int      sys_uevent_open(void);
unsigned sys_uevent_read(int fd);        /* vide la socket ; renvoie un masque EVT_* */
int      sd_present(void);               /* carte detectee par le noyau */
int      sd_mounted(void);
int      sd_mount(void);                 /* 0 ok */
int      sd_umount(int lazy);            /* 0 ok */
int      usb_storage_on(void);           /* expose /dev/mmcblk0 a l'hote (la SD doit etre demontee) ; 0 ok */
int      usb_storage_off(void);
int      usb_dac_on(void);               /* fonctions USB = uac_sa (mode DAC) */
int      usb_dac_off(void);              /* fonctions USB = mass_storage */
void     usb_gadget_init(void);          /* configure le port en stockage si personne ne l'a fait */
int      sys_suspend(double *dur);       /* echo mem > /sys/power/state ; dur = secondes passees en veille */

typedef struct {
    int valid, qpos, att, cap, tab, shuffle, repeat, sleep_min, qn, theme, skip_the;
    int tz, ntp_auto, bl;                           /* fuseau (index), synchro NTP auto, retroeclairage (-1 = defaut) */
    int wf_slp;                                     /* couper le Wi-Fi en veille profonde */
    int bt_low;                                     /* debit Bluetooth reduit (experimental) */
    int wg;                                         /* tunnel WireGuard vers Navidrome */
    int btcodec;                                    /* codec Bluetooth impose (BTC_*) */
    int resume;                                     /* relancer la derniere source au demarrage */
    int rq, nbuf, covmax;                           /* radio : qualite (0 Max, 1 Haute, 2 Economie), tampon (s), cache de pochettes (Mo) */
    int dfilter;                                    /* filtre du DAC (0 net, 1 doux, 2 phase minimale) */
    int aoff;                                       /* extinction automatique (minutes, 0 = jamais ; -1 : jamais regle) */
    int gain;                                       /* echelle de volume : VG_* (volscale.h) */
    int rhide;                                      /* sources radio masquees (radio.h) */
    int lang;                                       /* langue de l'interface (i18n.h) */
    int sv_mode, sv_min;                            /* economiseur d'ecran : SV_* (ui.h) et duree en minutes */
    char sv_file[160];                              /* image choisie, vide : toutes a tour de role */
    char dldir[64];                                 /* dossier de telechargement Jamendo, relatif a la carte */
    long t_known;                                  /* derniere heure connue (arrondie a l'heure) : evite les dates anterieures apres un demarrage */
    int eq_magic, eqm_on, eqm_pre;                  /* egaliseur magique (marche) et reglage manuel a restaurer a l'arret */
    int rg_mode, eq_on, eq_pre, eq_c[6];             /* ReplayGain (0/1/2), egaliseur (marche, presentation, curseurs « Perso ») */
    uint32_t pos_ms, sig;
    char cur[400];
} pstate_t;
long dir_bytes(const char *dir);                  /* taille des fichiers d'un dossier (sans les sous-dossiers) */
int  state_save(const pstate_t *s);
int  state_load(pstate_t *s);
int  queue_save(const int *idx, const int *rank, int n, uint32_t sig);
int  queue_load(int **idx, int **rank, uint32_t *sig);   /* malloc ; renvoie n ou -1 */

#endif
