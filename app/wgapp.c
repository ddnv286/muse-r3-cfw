/* wgapp.c : le reglage « WireGuard » de l'application. Seule l'adresse du serveur Navidrome passe par le tunnel ;
 * quand le reglage est actif, elle ne part JAMAIS en direct (le mot de passe signerait des demandes hors tunnel). */
#include <pthread.h>
#include <stdio.h>
#include <string.h>
#include <strings.h>
#include "app.h"
#include "subsonic.h"
#include "web.h"
#include "wg.h"
#include "wgapp.h"

#define WG_CONF "/mnt/sd_0/wireguard.conf"
#define WG_STAMP DATA_DIR "/wg.tai"
#define WG_TIMEOUT_MS 12000                 /* premiere connexion : la negociation du tunnel en fait partie */

static pthread_mutex_t mx = PTHREAD_MUTEX_INITIALIZER;
static int enabled, last_err;

static int start(void)                      /* mx tenu */
{
    last_err = wg_start(WG_CONF, WG_STAMP);
    L("wireguard : %s", !last_err ? "actif" : last_err == -1 ? "pas de fichier sur la carte" : "fichier illisible");
    return last_err;
}
static int is_navidrome(const char *host, const char *port)
{
    char u[256], h[128], p[8] = "";
    if (nv_base(u, sizeof u)) return 0;
    const char *s = strstr(u, "://");
    int tls = !strncasecmp(u, "https:", 6);
    s = s ? s + 3 : u;
    size_t l = strcspn(s, "/?");
    const char *c = memchr(s, ':', l);
    snprintf(h, sizeof h, "%.*s", (int)(c ? (size_t)(c - s) : l), s);
    if (c) snprintf(p, sizeof p, "%.*s", (int)(s + l - c - 1), c + 1);
    else snprintf(p, sizeof p, "%s", tls ? "443" : "80");
    return !strcasecmp(h, host) && !strcmp(p, port);
}
static int route(const char *host, const char *port, int timeout_ms, const volatile int *stop)
{
    pthread_mutex_lock(&mx);
    int on = enabled;
    pthread_mutex_unlock(&mx);
    if (!on || !is_navidrome(host, port)) return WEB_DIRECT;
    pthread_mutex_lock(&mx);
    if (wg_state() == WG_OFF) start();      /* carte remise depuis */
    pthread_mutex_unlock(&mx);
    int fd = wg_connect(host, port, timeout_ms > WG_TIMEOUT_MS ? timeout_ms : WG_TIMEOUT_MS, stop);
    if (fd < 0) {                           /* des comptes seulement : ni adresse ni cle */
        wg_count_t c;
        wg_count(&c);
        L("wireguard : echec (etat %d, demandes %d, reponses %d, donnees %d, erreur %d)", wg_state(), c.sent, c.answers, c.data, c.send_err);
    }
    return fd;
}
void wgapp_init(int on)
{
    web_route = route;
    pthread_mutex_lock(&mx);
    enabled = on;
    if (on) start();
    pthread_mutex_unlock(&mx);
}
int wgapp_set(int on)
{
    pthread_mutex_lock(&mx);
    int r = 0;
    if (on) { r = start(); enabled = !r; }
    else { enabled = 0; wg_stop(); last_err = 0; L("wireguard : arrete"); }
    pthread_mutex_unlock(&mx);
    return r;
}
int wgapp_on(void)
{
    pthread_mutex_lock(&mx);
    int r = enabled;
    pthread_mutex_unlock(&mx);
    return r;
}
int wgapp_error(void) { return last_err; }
