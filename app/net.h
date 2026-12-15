/* net.h : horloge (fuseau, NTP, reglage manuel) et Wi-Fi (socket de controle de wpa_supplicant) */
#ifndef NET_H
#define NET_H
#include <time.h>

/* ----------------------------------------------------------------- horloge */
typedef struct { const char *name; const char *tz; } tz_t;      /* tz : chaine POSIX (pas de zoneinfo sur l'appareil) */
extern const tz_t TZ_LIST[];
extern const int TZ_N;
#define TZ_MAX 20                            /* place reservee dans les identifiants d'action (ui.c) */
void   clk_init(int tz_idx, time_t known);   /* fixe TZ ; si l'horloge est en retard sur `known` (derniere heure connue), la remet a `known` */
void   clk_set_tz(int idx);
int    clk_get_tz(void);
int    clk_valid(void);                       /* l'heure semble plausible (annee >= 2025) */
int    clk_set_manual(int y, int mo, int d, int h, int mi);   /* heure LOCALE ; 0 ok */
time_t clk_synced(void);                      /* heure de la derniere synchro/reglage depuis le lancement, 0 sinon */
enum { NTP_IDLE, NTP_RUN, NTP_OK, NTP_FAIL };
int    ntp_start(void);                       /* lance `ntpd -q -n -p pool.ntp.org` en arriere-plan ; 0 ok */
int    ntp_state(void);

/* ----------------------------------------------------------------- Wi-Fi */
enum { WF_OFF, WF_DISC, WF_CONN, WF_ON, WF_BUSY };           /* interface eteinte / non connecte / connexion / connecte / marche-arret en cours */
typedef struct { int state; char ssid[40]; char ip[20]; int rssi; } wstat_t;
typedef struct { char ssid[40]; int rssi; int secure; int netid; int cur; int unsup; } wnet_t;   /* unsup : 1 = WPA3 seul, 2 = entreprise (EAP) : non pris en charge */   /* netid -1 = non enregistre ; rssi 0 = hors de portee */
void wifi_status(wstat_t *s);
int  wifi_set(int on);                        /* execute /sbin/wifi_on.sh ou wifi_off.sh en arriere-plan ; 0 ok */
void wifi_dhcp_forget(void);                  /* essai : redemande l'adresse a la prochaine lecture de l'etat */
int  wifi_scan(void);                         /* demande un balayage ; 0 ok */
int  wifi_list(wnet_t *v, int max);           /* resultats du balayage + reseaux enregistres, tries ; renvoie le nombre */
int  wifi_connect_known(int netid);           /* priorite maximale + activation + reconnexion ; 0 ok */
int  wifi_add(const char *ssid, const char *psk);   /* psk NULL = reseau ouvert ; enregistre (SAVE_CONFIG) et rend prioritaire ; 0 ok */
int  wifi_forget(int netid);                  /* REMOVE_NETWORK + SAVE_CONFIG ; 0 ok */

/* appele a chaque tour de la boucle principale : recolte les processus fils, rafraichit l'etat Wi-Fi (2 s ecran allume, 10 s
 * eteint) et lance la synchro NTP a la connexion ; renvoie 1 si l'etat du Wi-Fi ou de l'horloge a change */
int  net_tick(int screen_on);
const wstat_t *net_wifi(void);                /* dernier etat releve */
void net_refresh(void);                       /* force un releve au prochain net_tick */
/* reglage « couper le Wi-Fi en veille profonde » (desactive par defaut) */
void net_set_sleep_off(int on);
int  net_get_sleep_off(void);
int  net_sleep_ready(void);                   /* avant `echo mem` : coupe le Wi-Fi si demande ; 1 quand on peut dormir */
void net_wake_restore(void);                  /* au reveil (ou ecran rallume) : rallume le Wi-Fi s'il a ete coupe par la veille */
void net_sleep_dry_run(void);                 /* banc d'essai : deroule la sequence sans toucher au Wi-Fi (journal seulement) */
void net_set_auto_ntp(int on);
int  net_get_auto_ntp(void);
#endif
