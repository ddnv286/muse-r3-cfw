/* radio.h : stations (integrees et venues de l'annuaire), favoris, logos, pochettes et titres. Les adresses ont ete verifiees le 2026-12-08 (RAPPORT §36). */
#ifndef RADIO_H
#define RADIO_H
#include <stddef.h>
#include "stream.h"

enum { RGRP_PARADISE, RGRP_FRANCE, RGRP_OTHER, RGRP_KEXP, RGRP_NTS, RGRP_N };      /* RGRP_OTHER : annuaire (jamais une tuile) */
#define RADIO_EXT_MAX 24                         /* stations de l'annuaire gardees en memoire (favoris compris) */
#define RADIO_FAV_MAX 12
#define RADIO_LOGO_PX 248                        /* meme taille que les pochettes */

typedef struct {
    const char *id, *name;
    int group, rpchan;                           /* rpchan : numero de chaine Radio Paradise, -1 sinon */
    const char *url[STREAM_QUALS];               /* de la meilleure a la plus legere ; NULL : pas d'autre */
    const char *qual[STREAM_QUALS];              /* libelle : « FLAC », « AAC 192 » */
} station_t;

void radio_init(void);                           /* charge les favoris (DATA_DIR/radio_fav) */
int  radio_n(void);                              /* nombre de stations integrees */
const station_t *radio_station(int i);
int  radio_find(const char *id);                 /* -1 si inconnue */
/* station de l'annuaire (identifiant « rb-<uuid> ») : son numero, -1 si impossible. playing : station a ne pas ecraser */
int  radio_add_external(const char *uuid, const char *name, const char *url, const char *codec, int bitrate, int playing);
void radio_last_set(int i);                      /* derniere station ecoutee (-1 : la source est la musique locale) */
int  radio_last_get(void);                       /* -1 si aucune */
const char *radio_group_name(int group);

/* Sources masquees (affichage seul, rien n'est supprime) : bit 1 << groupe ; le bit RGRP_OTHER ne cache que la barre « Explorer ». */
void radio_hidden_set(unsigned mask);
unsigned radio_hidden(void);
int  radio_favs(int *out, int max);              /* indices des favoris AFFICHES, dans l'ordre */
int  radio_is_fav(int i);
int  radio_fav_add(int i);                       /* 0 ok, -1 liste pleine */
void radio_fav_remove(int i);
void radio_fav_move(int i, int delta);
int  radio_step(int cur, int delta);             /* favori suivant / precedent (sans danger depuis le fil audio) */

void radio_logo_file(int i, char *out, size_t n);        /* image 248x248 RGB565 en cache (peut ne pas exister) */
void radio_logo_request(int i);                  /* prepare l'image en tache de fond (carte SD, sinon Radio Paradise) */
void radio_logo_clear(void);                      /* vide le cache des logos telecharges */
unsigned radio_logo_rev(void);                   /* augmente quand une image ou un titre devient disponible */

void radio_art_request(const char *url);         /* pochette du titre en cours (Radio Paradise seulement), dans /tmp */
const char *radio_art_file(void);
int  radio_art_ready(const char *url);           /* 1 si le fichier contient l'image de cette adresse */

/* Titre en cours des stations qui n'envoient rien dans le flux (KEXP : le morceau ; NTS : l'emission), lu toutes les 20 s
 * tant qu'une de ces stations est en lecture. radio_meta_want(-1) : plus rien a suivre. rev augmente a chaque changement. */
void radio_meta_want(int i);
int  radio_meta_get(int i, char *title, size_t n, char *art, size_t an, unsigned *rev);     /* 1 si la station est suivie */

void radio_np_refresh(int i);                    /* titre en cours d'une chaine Radio Paradise, si le dernier est perime */
int  radio_np_text(int i, char *out, size_t n);  /* « Artiste - Titre », 0 si inconnu */

typedef struct { long at; char sid[44], station[64], artist[96], title[128]; } rtitle_t;
void radio_hist_add(int station, const char *artist, const char *title);      /* titres entendus depuis l'allumage */
int  radio_hist(int station, rtitle_t *out, int max);                         /* les plus recents d'abord */
/* « Reperes » : DATA_DIR/radio_liked */
int  radio_is_liked(const char *artist, const char *title);
int  radio_like_toggle(int station, const char *artist, const char *title);   /* 1 ajoute, 0 retire, -1 echec */
int  radio_liked_n(void);
int  radio_liked_get(int k, rtitle_t *out);      /* 0 = le plus recent ; 1 si k existe */
void radio_liked_remove(int k);
#endif
