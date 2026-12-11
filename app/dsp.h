/* dsp.h : ReplayGain + egaliseur 5 bandes (jalon 4). Aucun traitement tant que tout est neutre (chemin bit-perfect). */
#ifndef DSP_H
#define DSP_H
#include <stdint.h>

#define EQ_NB 5                                  /* bandes : 60, 230, 910, 3600, 14000 Hz */
#define EQ_N 6                                   /* curseurs : [0] = preamplificateur, [1..5] = bandes */
#define EQ_MAX_DB 12
enum { RG_OFF = 0, RG_TRACK = 1, RG_ALBUM = 2 };
enum { EQ_FLAT, EQ_POP, EQ_ROCK, EQ_JAZZ, EQ_CLASSIC, EQ_DANCE, EQ_BLUES, EQ_VOICE, EQ_CUSTOM, EQ_NPRESETS };

typedef struct {                                 /* ReplayGain d'une piste (dB et crete lineaire) ; has_* : etiquette presente */
    int has_t, has_a;
    float tgain, again, tpeak, apeak;
} rg_t;

extern const char *const EQ_PRESET_NAME[EQ_NPRESETS];
extern const int EQ_BAND_HZ[EQ_NB];
void dsp_eq_preset_gains(int preset, int g[EQ_N]);          /* valeurs (dB entiers) d'une presentation ; EQ_CUSTOM : les valeurs memorisees */

/* reglages (thread UI, protege par mutex) */
void dsp_set_rg_mode(int mode);
int  dsp_get_rg_mode(void);
void dsp_set_eq(int on, int preset, const int custom[EQ_N]);
void dsp_get_eq(int *on, int *preset, int custom[EQ_N]);
/* egaliseur magique : choisit tout seul la presentation d'apres le genre de la piste (aucun genre connu : egaliseur coupe) */
int  dsp_genre_preset(const char *genre);                    /* presentation associee a un genre, -1 si aucune */
int  dsp_magic_get(void);
void dsp_magic_set(int on);                                  /* marche : memorise le reglage manuel ; arret : le restaure */
void dsp_magic_drop(void);                                   /* reglage manuel : l'egaliseur magique s'arrete, sans rien restaurer */
void dsp_magic_state(int *man_on, int *man_pre);             /* reglage manuel memorise (sauvegarde) */
void dsp_magic_load(int magic, int man_on, int man_pre);     /* restauration au demarrage (apres dsp_set_eq) */
int  dsp_magic_apply(const char *genre);                     /* applique si l'egaliseur magique est actif ; renvoie la presentation, -1 : egaliseur coupe */
/* gain applique a la piste en cours (dB) pour l'affichage ; 0 si neutre */
float dsp_current_gain_db(void);

/* thread audio */
void rg_probe(const char *path, int fmt, rg_t *rg);          /* etiquettes FLAC / MP3 ; rg vide si absentes */
void dsp_track_open(const rg_t *rg);                         /* nouvelle piste : fixe le gain ReplayGain */
int  dsp_active(void);                                       /* 1 si un traitement est actif */
void dsp_process(int *buf, unsigned frames, unsigned rate);  /* S24_LE stereo dans conteneur 32 bits, en place */
void dsp_reset(void);                                        /* remet a zero les etats des filtres (seek, changement de piste) */
#endif
