/* reach.h : le serveur d'un titre Navidrome ou DLNA repond-il ? Essai de connexion court (5 s au plus) dans un fil a part,
 * reponse gardee une minute. Sert a sauter ou griser les titres injoignables sans attendre l'abandon de la lecture. */
#ifndef REACH_H
#define REACH_H
void     reach_ask(const char *trkpath);          /* « nv:… » ou « dl:… » ; ne bloque pas */
int      reach_state(const char *trkpath);        /* 1 repond, 0 ne repond pas, -1 pas (encore) su */
unsigned reach_rev(void);                         /* change a chaque reponse recue */
void reach_reset(void);                  /* le chemin vers les serveurs a change (WireGuard) */
#endif
