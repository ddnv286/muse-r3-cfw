/* reach.c : voir reach.h */
#include "app.h"
#include "reach.h"
#include "web.h"
#include "subsonic.h"
#include "net.h"
#include <stdio.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <fcntl.h>
#include <errno.h>
#include <netdb.h>
#include <poll.h>
#include <pthread.h>
#include <sys/socket.h>

#define SLOTS 8
#define TTL_S 60.0
#define CONNECT_MS 5000                  /* Wi-Fi faible : laisse le temps a deux retransmissions */
#define BOOT_GRACE_S 45.0                /* au demarrage le Wi-Fi met une vingtaine de secondes a monter */
static double born;                      /* premiere demande */

typedef struct { char host[128], port[8]; int state, busy; double at; } slot_t;
static slot_t sl[SLOTS];
static pthread_mutex_t mx = PTHREAD_MUTEX_INITIALIZER;
static unsigned rev;

/* « dl:x:http://hote:port/... » ou « nv:... » (adresse du compte) -> hote et port */
static int host_of(const char *path, char *host, size_t hn, char *port, size_t pn)
{
    char u[600];
    if (!strncmp(path, "nv:", 3)) { if (nv_base(u, sizeof u)) return -1; }
    else if (!strncmp(path, "dl:", 3) && strlen(path) > 5) snprintf(u, sizeof u, "%s", path + 5);
    else return -1;
    const char *s;
    int tls = !strncmp(u, "https://", 8);
    if (tls) s = u + 8; else if (!strncmp(u, "http://", 7)) s = u + 7; else return -1;
    size_t l = strcspn(s, "/?");
    const char *at = memchr(s, '@', l);
    if (at) { l -= (size_t)(at + 1 - s); s = at + 1; }
    const char *c = NULL, *h = s;
    size_t hl = l;
    if (*s == '[') {                                    /* adresse IPv6 */
        const char *e = memchr(s, ']', l);
        if (!e) return -1;
        h = s + 1; hl = (size_t)(e - h);
        if (e + 1 < s + l && e[1] == ':') c = e + 1;
    } else if ((c = memchr(s, ':', l))) hl = (size_t)(c - s);
    if (!hl || hl >= hn) return -1;
    snprintf(host, hn, "%.*s", (int)hl, h);
    if (c) snprintf(port, pn, "%.*s", (int)(s + l - c - 1), c + 1);
    else snprintf(port, pn, "%s", tls ? "443" : "80");
    return 0;
}
static int connects(const char *host, const char *port)
{
    struct addrinfo hint = {0}, *res = NULL;
    hint.ai_socktype = SOCK_STREAM;
    if (web_route) {
        int w = web_route(host, port, CONNECT_MS, NULL);
        if (w >= 0) { close(w); return 1; }
        if (w != WEB_DIRECT) return 0;
    }
    if (getaddrinfo(host, port, &hint, &res)) return 0;
    int ok = 0;
    for (struct addrinfo *a = res; a && !ok; a = a->ai_next) {
        int fd = socket(a->ai_family, a->ai_socktype, a->ai_protocol);
        if (fd < 0) continue;
        fcntl(fd, F_SETFL, fcntl(fd, F_GETFL) | O_NONBLOCK);
        if (!connect(fd, a->ai_addr, a->ai_addrlen)) ok = 1;
        else if (errno == EINPROGRESS) {
            struct pollfd p = {fd, POLLOUT, 0};
            int err = 0;
            socklen_t el = sizeof err;
            ok = poll(&p, 1, CONNECT_MS) == 1 && !getsockopt(fd, SOL_SOCKET, SO_ERROR, &err, &el) && !err;
        }
        close(fd);
    }
    freeaddrinfo(res);
    return ok;
}
static void *probe(void *arg)
{
    slot_t *s = arg;                                    /* hote et port ne changent pas tant que busy */
    web_hold(CONNECT_MS + 1000);
    int up = net_wifi()->state == WF_ON;                /* releve AVANT : un essai lance trop tot peut finir apres */
    int ok = connects(s->host, s->port);
    int early = !ok && !up && mono() - born < BOOT_GRACE_S;                     /* Wi-Fi pas monte : ne rien conclure */
    pthread_mutex_lock(&mx);
    s->busy = 0;
    if (!early) { s->state = ok; s->at = mono(); rev++; }
    pthread_mutex_unlock(&mx);
    if (!ok && !early) L("serveur de titres injoignable");
    return NULL;
}
static slot_t *find(const char *host, const char *port)
{
    for (int i = 0; i < SLOTS; i++) if (!strcmp(sl[i].host, host) && !strcmp(sl[i].port, port)) return &sl[i];
    return NULL;
}
void reach_ask(const char *path)
{
    char host[128], port[8];
    if (host_of(path, host, sizeof host, port, sizeof port)) return;
    pthread_mutex_lock(&mx);
    if (!born) born = mono();
    slot_t *s = find(host, port);
    if (!s) {                                           /* place libre, sinon la plus ancienne */
        for (int i = 0; i < SLOTS; i++) if (!sl[i].busy && (!s || sl[i].at < s->at)) s = &sl[i];
        if (s) { snprintf(s->host, sizeof s->host, "%s", host); snprintf(s->port, sizeof s->port, "%s", port); s->at = 0; }
    }
    if (s && !s->busy && (!s->at || mono() - s->at > TTL_S)) {
        s->busy = 1;
        pthread_t t;
        pthread_attr_t at;
        pthread_attr_init(&at);
        pthread_attr_setdetachstate(&at, PTHREAD_CREATE_DETACHED);
        pthread_attr_setstacksize(&at, 96 * 1024);
        if (pthread_create(&t, &at, probe, s)) s->busy = 0;
        pthread_attr_destroy(&at);
    }
    pthread_mutex_unlock(&mx);
}
void reach_reset(void)
{
    pthread_mutex_lock(&mx);
    for (int i = 0; i < SLOTS; i++) sl[i].at = 0;
    rev++;
    pthread_mutex_unlock(&mx);
}
int reach_state(const char *path)
{
    char host[128], port[8];
    if (host_of(path, host, sizeof host, port, sizeof port)) return -1;
    pthread_mutex_lock(&mx);
    slot_t *s = find(host, port);
    int r = s && s->at && mono() - s->at <= TTL_S ? s->state : -1;
    pthread_mutex_unlock(&mx);
    return r;
}
unsigned reach_rev(void)
{
    pthread_mutex_lock(&mx);
    unsigned r = rev;
    pthread_mutex_unlock(&mx);
    return r;
}
