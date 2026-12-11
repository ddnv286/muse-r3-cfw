/* bt.h : Bluetooth (jalon 6) : commande de la pile BlueZ 4.101 d'origine par ses outils (bluez-tools modifies HiBy).
 * La pile (dbus, bluetoothd, bt-agent, brcm_patchram_plus) est lancee au demarrage par les scripts HiBy ; ici on ne fait que
 * l'allumer / l'eteindre (bt-adapter --set Powered), chercher, associer, connecter. Aucun acces a la flash. */
#ifndef BT_H
#define BT_H

typedef struct {
    char mac[18];
    char name[40];
    int paired, connected;
    int rssi;               /* 0 = non vu lors de la derniere recherche */
} bdev_t;

enum { BTS_NA, BTS_OFF, BTS_ON };                      /* pile absente / adaptateur eteint / allume */
enum { BTJ_NONE, BTJ_REFRESH, BTJ_POWER, BTJ_SCAN, BTJ_CONNECT, BTJ_DISCONNECT, BTJ_FORGET, BTJ_RECALL };
typedef struct {
    int state;
    int job;                /* tache en cours (BTJ_*) */
    int last_job;           /* derniere tache terminee et son resultat (ok = 1) pour le message a l'utilisateur */
    int last_ok;
    unsigned seq;           /* incremente a chaque tache terminee */
    char cur_mac[18];       /* appareil audio connecte, "" si aucun */
    char cur_name[40];
} bstat_t;

void bt_init(void);                                     /* lance un premier releve */
const bstat_t *bt_status(void);
int  bt_power(int on);                                  /* 0 ok, -1 occupe / pile absente */
void bt_remember(int on);                       /* choix de l'utilisateur, repris au demarrage */
int  bt_scan(void);                                     /* recherche ~9 s ; 0 ok */
int  bt_connect(const char *mac, int need_pair);        /* associe si besoin, approuve, connecte ; 0 = lance */
int  bt_disconnect(const char *mac);
int  bt_forget(const char *mac);
void bt_wake(void);                                     /* reveil : rallume si l'utilisateur l'avait laisse allume */
void bt_refresh(void);                                  /* releve l'etat (appareils connus, alimentation) */
int  bt_list(bdev_t *v, int max);                       /* connus (audio) puis vus a la recherche, tries ; renvoie le nombre */
int  bt_scanning(void);
int  bt_event_fd(void);                                 /* changements d'etat des flux audio (poll) ; -1 si indisponible */
int  bt_tick(void);                                     /* recolte la tache en cours ; 1 si l'etat a change */
int  bt_sleep_ready(void);                              /* veille profonde : coupe l'adaptateur (reprise a la main) ; 1 quand c'est fait */
void bt_debug_fake(const char *mac, const char *name);   /* banc d'essai : simule un appareil connecte (mac vide : retire) */
int  bt_mac_ok(const char *m);                          /* AA:BB:CC:DD:EE:FF strict */
#endif
