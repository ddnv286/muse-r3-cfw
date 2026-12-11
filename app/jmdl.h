/* jmdl.h : telechargement vers la carte de titres Jamendo (Jamendo/Artiste/Album/NN - Titre.flac, avec etiquettes et
 * pochette ; seuls ceux dont l'artiste l'autorise, TRF_DL) et de titres d'un serveur DLNA (Réseau/Artiste/Album/..., le
 * fichier tel quel). Un fil travaille ; rien ici ne bloque l'appelant. */
#ifndef JMDL_H
#define JMDL_H
#include "app.h"

#define DL_ROOT "/mnt/sd_0/Jamendo"
#ifndef NET_ROOT
#define NET_ROOT "/mnt/sd_0/Réseau"
#endif

void dl_set_dir(const char *rel);                         /* dossier relatif a la carte (Jamendo par defaut) ; trois niveaux au plus */
void dl_get_dir(char *out, size_t n);
typedef struct { int active, done, total, failed, pct; char title[96]; } dlstat_t;

int  dl_add(const lib_t *l, const int *idx, int n);       /* renvoie le nombre de titres mis en attente */
void dl_status(dlstat_t *s);
void dl_cancel(void);                                     /* abandonne la file ; le fichier en cours est efface */
void dl_stop_wait(void);                                  /* avant de demonter la carte : annule et attend */
int  dl_take_finished(void);                              /* une fois la file videe : nombre de fichiers ajoutes */
const char *dl_error(void);                               /* dernier echec, a montrer une fois, ou NULL */
/* 0 : pas sur la carte ; 1 : en attente ou en cours ; 2 : deja sur la carte */
int  dl_state(const lib_t *l, int i);
/* copie telechargee d'un titre Navidrome ou DLNA : 1 et son chemin si elle est sur la carte */
int  dl_card_path(const otrack_t *o, char *out, size_t n);
#endif
