/* wgapp.h : reglage « WireGuard » (tunnel reserve a Navidrome), fichier wireguard.conf sur la carte SD */
#ifndef WGAPP_H
#define WGAPP_H
void wgapp_init(int on);        /* au lancement, avec le reglage memorise */
int  wgapp_set(int on);         /* 0 ok, -1 pas de fichier, -2 illisible */
int  wgapp_on(void);
int  wgapp_error(void);         /* dernier echec de demarrage (0 : aucun) */
#endif
