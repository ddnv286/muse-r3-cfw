/* netcache.h : un fichier distant (HTTP) lu en acces aleatoire par un decodeur (FFmpeg) pendant qu'il arrive.
 * Les octets recus vont dans un fichier temporaire (carte SD, ou /data, ou /tmp si petit), efface des l'ouverture :
 * rien ne reste apres l'arret. Un fil telecharge a partir de la position demandee (« Range ») puis comble les trous.
 * nc_read et nc_seek bloquent jusqu'a ce que les octets soient la (ou echec) : a n'appeler que d'un fil de decodage. */
#ifndef NETCACHE_H
#define NETCACHE_H
#include <stdint.h>
#include "web.h"

typedef struct nc nc_t;
nc_t   *nc_open(const char *url, webcancel_t *c);        /* NULL : pas de reponse, taille inconnue, ou pas de place */
int     nc_read(void *nc, uint8_t *buf, int n);          /* octets lus, 0 en fin de fichier, <0 si echec */
int64_t nc_seek(void *nc, int64_t off, int whence);      /* whence : 0 SET, 1 CUR, 2 END, 0x10000 : renvoie la taille */
void    nc_playing(nc_t *c);                             /* ouverture finie : une panne seche en lecture attend un peu d'avance */
int     nc_failed(nc_t *c);                              /* le reseau a lache : plus rien ne viendra */
int     nc_done(nc_t *c);                                /* tout est recu */
long long nc_size(nc_t *c);
void    nc_close(nc_t *c);
#endif
