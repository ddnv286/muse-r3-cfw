/* web.h : client HTTP minimal (HTTP/1.0, TLS par Mbed TLS). Bloquant : a n'appeler que hors des fils interface et audio. */
#ifndef WEB_H
#define WEB_H
#include <stddef.h>

#define WEB_UA "TierceCF-R3/0.1"          /* identifiable, sans donnee personnelle */

typedef struct web web_t;
typedef struct {
    int status, metaint;                /* metaint : metadonnees ICY toutes les n octets (0 : aucune) */
    long long length;                   /* -1 si inconnue (direct) */
    char type[48];
} webresp_t;

/* annulation depuis un autre fil : web_abort() ferme la connexion en cours d'un jeton, les appels bloquants echouent */
typedef struct { volatile int stop; int fd; } webcancel_t;
void   web_cancel_init(webcancel_t *c);
void   web_abort(webcancel_t *c);

/* aiguillage facultatif des connexions (tunnel WireGuard) : descripteur, -1 echec, WEB_DIRECT pour une connexion ordinaire */
#define WEB_DIRECT (-2)
extern int (*web_route)(const char *host, const char *port, int timeout_ms, const volatile int *stop);

web_t *web_open(const char *url, long long from, int icy, webresp_t *r, webcancel_t *c);   /* suit les redirections ; NULL si echec */
const char *web_url(const web_t *w);                        /* adresse finale, apres redirections (peut etre "") */
int    web_read(web_t *w, void *buf, int n);                /* >0 octets, 0 fin, <0 erreur ou delai depasse */
void   web_close(web_t *w);
/* reserve avant le depart d'une radio et taille du tampon d'un titre en ligne, en secondes (reglage « Tampon reseau », 1 a 30) */
void net_buffer_set(int secs);
int  net_buffer_get(void);
/* priorite a l'ecoute sur les telechargements de fichiers (sans verrou : appelable du fil audio) */
void web_hold(int ms);                  /* la lecture manque d'avance : les telechargements attendent */
void web_live(int ms);                  /* une ecoute en direct est en cours : leur debit est limite */
int  web_held(void);
int  web_is_live(void);
/* telecharge un document entier (malloc, termine par un zero) ; NULL si echec ou plus grand que max */
unsigned char *web_get(const char *url, size_t max, size_t *len, webcancel_t *c);
/* requete SOAP (UPnP) : POST d'un corps XML, reponse entiere (meme regles que web_get) ; pas de TLS necessaire sur le reseau local */
unsigned char *web_post(const char *url, const char *soap_action, const char *body, size_t max, size_t *len, webcancel_t *c);
int web_last_status(void);          /* derniere reponse HTTP lue par ce fil : 0 si aucune (connexion ratee) */
#endif
