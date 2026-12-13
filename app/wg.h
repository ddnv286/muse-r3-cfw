/* wg.h : tunnel WireGuard reserve aux connexions de l'application (RAPPORT §91). Pas d'interface reseau : la pile
 * TCP/IP est dans le programme (lwIP), rien ne change pour le reste de l'appareil et aucun port n'est ouvert. */
#ifndef WG_H
#define WG_H

enum { WG_OFF, WG_IDLE, WG_WAIT, WG_UP };       /* eteint, pret, en attente du serveur, tunnel etabli */

/* lit le fichier de configuration (format wg-quick) ; state : memoire du dernier horodatage envoye. 0, -1 pas de fichier, -2 illisible */
int wg_start(const char *conf, const char *state);
void wg_stop(void);
int wg_state(void);
/* pourquoi la derniere connexion a echoue (remis a zero par une reussite) */
enum { WG_NO_WHY, WG_SILENT, WG_REFUSED, WG_UP_MUTE };
typedef struct { int sent, answers, data, send_err; } wg_count_t;   /* depuis le debut de la negociation en cours */
int wg_why(void);
void wg_count(wg_count_t *c);
/* ouvre une connexion TCP vers host:port a travers le tunnel : descripteur utilisable comme une prise, ou -1.
 * stop (facultatif) : abandon demande par l'appelant */
int wg_connect(const char *host, const char *port, int timeout_ms, const volatile int *stop);

#endif
