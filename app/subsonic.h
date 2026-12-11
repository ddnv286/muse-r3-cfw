/* subsonic.h : serveur Navidrome (API Subsonic) : compte, adresses des demandes, ecoutes et favoris.
 * Les adresses portent le jeton d'acces : elles ne sont ni journalisees ni gardees ; la file garde « nv:<genre>:<id> »
 * (genre : f FLAC, m MP3, o autre format lu tel quel, t a faire transcoder par le serveur) et les pochettes
 * « nv:<id d'image> ». Le compte est dans DATA_DIR/online.conf, avec les autres reglages en ligne. */
#ifndef SUBSONIC_H
#define SUBSONIC_H
#include <stddef.h>
#include <stdint.h>

#define NV_ROOT "/mnt/sd_0/Navidrome"        /* telechargements : Artiste/Album/NN - Titre.ext */
#define NV_URL_MAX  100                      /* « http://hote:port » */
#define NV_USER_MAX 48
#define NV_PASS_MAX 64

/* DATA_DIR/online.conf, lignes « cle=valeur » ; les autres lignes sont gardees telles quelles */
int  onl_get(const char *key, char *out, size_t n);       /* 1 : presente et non vide */
int  onl_set(const char *key, const char *val);           /* val vide : retire la ligne ; 0 ok */
int  onl_flag(const char *key, int def);

int  nv_configured(void);                                 /* adresse, identifiant et mot de passe presents */
void nv_reload(void);                                     /* apres un changement de compte */
int  nv_clean_url(const char *in, char *out, size_t n);   /* saisie -> « http://hote:port[/chemin] » ; 0 ok */
int  nv_url(char *out, size_t n, const char *method, const char *params);   /* 0 ok ; params deja encodes */
int  nv_base(char *out, size_t n);                        /* adresse du serveur, sans signature (donc sans calcul) ; 0 ok */
void nv_encode(char *out, size_t n, const char *s);       /* pour une valeur de params */
int  nv_id_ok(const char *id);                            /* lettres, chiffres, - et _ : sans risque dans une adresse */
int  nv_stream_url(const char *id, int mp3, char *out, size_t n);   /* mp3 : transcodage 320 kbit/s par le serveur */
int  nv_download_url(const char *id, char *out, size_t n);
int  nv_cover_url(const char *cover_id, int px, char *out, size_t n);

/* essai de connexion, dans un fil a part */
void nv_test_start(void);
int  nv_test_state(char *msg, size_t n);                  /* 0 : jamais, 1 : en cours, 2 : fini (msg rempli) */

/* Ecoutes (« scrobble ») : a appeler regulierement avec l'etat de la lecture. Un titre compte une fois entendu a moitie,
 * ou 4 minutes. Favoris (« star ») : la demande part en arriere-plan. Rien ici ne bloque l'appelant. */
void nv_play_tick(const char *path, int playing, uint32_t pos_ms, uint32_t dur_ms);
void nv_star(const char *id, int on);
int  nv_starred(const char *id, int dflt);                /* choix fait ici depuis le demarrage, sinon dflt */
int  nv_star_failed(void);                                /* 1 une fois si le serveur a refuse ou reste injoignable */
#endif
