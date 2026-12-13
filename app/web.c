/* web.c : HTTP/1.0 sur TCP ou TLS. Choix mesures a l'etape 1 (RAPPORT §36) :
 *  - TLS 1.2 seulement : 3 des 4 serveurs de fichiers Jamendo signent en RSA-PSS, refuse par Mbed TLS quand TLS 1.3 est propose ;
 *  - ChaCha20 d'abord : environ 4 fois moins de CPU que l'AES-GCM sur ce processeur ;
 *  - certificats racine dans le binaire (le firmware n'en a aucun), lus sans copie.
 * L'heure de l'appareil doit etre juste pour la verification des certificats. */
#define _GNU_SOURCE
#include "app.h"
#include "web.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <unistd.h>
#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <netdb.h>
#include <pthread.h>
#include <sys/socket.h>
#include <sys/time.h>
#include "mbedtls/ssl.h"
#include "mbedtls/entropy.h"
#include "mbedtls/ctr_drbg.h"
#include "mbedtls/x509_crt.h"
#include "mbedtls/ssl_ciphersuites.h"
#include "psa/crypto.h"
#include "ca_der.h"                      /* genere par tools/gen_ca.py : ca_der[], ca_off[], CA_N */

#define IO_TIMEOUT_S 10

struct web {
    int fd, tls;
    webcancel_t *cancel;
    mbedtls_ssl_context ssl;
    int have, pos;                       /* tampon de lecture des en-tetes */
    unsigned char buf[1024];
    char *url;                           /* adresse finale, apres redirections */
};

static __thread int last_status;                /* derniere reponse HTTP lue par ce fil (0 : pas de reponse) */
int web_last_status(void) { return last_status; }
static pthread_mutex_t tls_mx = PTHREAD_MUTEX_INITIALIZER, cancel_mx = PTHREAD_MUTEX_INITIALIZER, rng_mx = PTHREAD_MUTEX_INITIALIZER;
static int tls_state;                    /* 0 : pas encore, 1 : pret, -1 : echec */
static mbedtls_entropy_context ent;
static mbedtls_ctr_drbg_context drbg;
static mbedtls_x509_crt ca;
static mbedtls_ssl_config conf;
static const int SUITES[] = {
    MBEDTLS_TLS_ECDHE_ECDSA_WITH_CHACHA20_POLY1305_SHA256, MBEDTLS_TLS_ECDHE_RSA_WITH_CHACHA20_POLY1305_SHA256,
    MBEDTLS_TLS_ECDHE_ECDSA_WITH_AES_128_GCM_SHA256, MBEDTLS_TLS_ECDHE_RSA_WITH_AES_128_GCM_SHA256,
    MBEDTLS_TLS_ECDHE_ECDSA_WITH_AES_256_GCM_SHA384, MBEDTLS_TLS_ECDHE_RSA_WITH_AES_256_GCM_SHA384, 0
};

static int rng(void *p, unsigned char *out, size_t n)     /* le generateur est partage entre les fils reseau */
{
    pthread_mutex_lock(&rng_mx);
    int r = mbedtls_ctr_drbg_random(p, out, n);
    pthread_mutex_unlock(&rng_mx);
    return r;
}

static int tls_init(void)
{
    pthread_mutex_lock(&tls_mx);
    if (!tls_state) {
        tls_state = -1;
        mbedtls_entropy_init(&ent);
        mbedtls_ctr_drbg_init(&drbg);
        mbedtls_x509_crt_init(&ca);
        mbedtls_ssl_config_init(&conf);
        int ok = 0;
        for (int i = 0; i < CA_N; i++)
            if (!mbedtls_x509_crt_parse_der_nocopy(&ca, ca_der + ca_off[i], ca_off[i + 1] - ca_off[i])) ok++;
        if (psa_crypto_init() == PSA_SUCCESS && ok &&
            !mbedtls_ctr_drbg_seed(&drbg, mbedtls_entropy_func, &ent, (const unsigned char *)"hibyui", 6) &&
            !mbedtls_ssl_config_defaults(&conf, MBEDTLS_SSL_IS_CLIENT, MBEDTLS_SSL_TRANSPORT_STREAM, MBEDTLS_SSL_PRESET_DEFAULT)) {
            mbedtls_ssl_conf_authmode(&conf, MBEDTLS_SSL_VERIFY_REQUIRED);
            mbedtls_ssl_conf_ca_chain(&conf, &ca, NULL);
            mbedtls_ssl_conf_rng(&conf, rng, &drbg);
            mbedtls_ssl_conf_max_tls_version(&conf, MBEDTLS_SSL_VERSION_TLS1_2);
            mbedtls_ssl_conf_ciphersuites(&conf, SUITES);
            tls_state = 1;
        } else
            L("web : initialisation TLS impossible");
    }
    int r = tls_state;
    pthread_mutex_unlock(&tls_mx);
    return r == 1 ? 0 : -1;
}

void web_cancel_init(webcancel_t *c) { c->stop = 0; c->fd = -1; }
static void cancel_set(webcancel_t *c, int fd)
{
    if (!c) return;
    pthread_mutex_lock(&cancel_mx);
    c->fd = fd;
    if (c->stop && fd >= 0) shutdown(fd, SHUT_RDWR);
    pthread_mutex_unlock(&cancel_mx);
}
void web_abort(webcancel_t *c)
{
    pthread_mutex_lock(&cancel_mx);
    c->stop = 1;
    if (c->fd >= 0) shutdown(c->fd, SHUT_RDWR);
    pthread_mutex_unlock(&cancel_mx);
}

static int bio_send(void *c, const unsigned char *b, size_t n)
{
    ssize_t r = send(*(int *)c, b, n, MSG_NOSIGNAL);
    return r < 0 ? -0x004E : (int)r;
}
static int bio_recv(void *c, unsigned char *b, size_t n)
{
    ssize_t r = recv(*(int *)c, b, n, 0);
    return r < 0 ? -0x004C : (int)r;
}

void web_close(web_t *w)
{
    if (!w) return;
    if (w->tls) { mbedtls_ssl_close_notify(&w->ssl); mbedtls_ssl_free(&w->ssl); }
    cancel_set(w->cancel, -1);
    if (w->fd >= 0) close(w->fd);
    free(w->url);
    free(w);
}

int (*web_route)(const char *host, const char *port, int timeout_ms, const volatile int *stop);

/* connexion avec delai borne (le delai par defaut du noyau depasse la minute) */
static int tcp_connect(const char *host, const char *port, webcancel_t *c)
{
    if (web_route) {
        int w = web_route(host, port, IO_TIMEOUT_S * 1000, c ? &c->stop : NULL);
        if (w >= 0) {
            struct timeval tv = {IO_TIMEOUT_S, 0};
            setsockopt(w, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof tv);
            setsockopt(w, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof tv);
            cancel_set(c, w);
        } else if (w != WEB_DIRECT) L("web : serveur injoignable par le tunnel");
        if (w != WEB_DIRECT) return w;
    }
    struct addrinfo h = {.ai_family = AF_INET, .ai_socktype = SOCK_STREAM}, *ai = NULL;
    int e = getaddrinfo(host, port, &h, &ai);
    if (e) { L("web : %s introuvable (%s)", host, gai_strerror(e)); return -1; }
    int fd = -1;
    for (struct addrinfo *p = ai; p && !(c && c->stop); p = p->ai_next) {
        fd = socket(p->ai_family, p->ai_socktype | SOCK_CLOEXEC, p->ai_protocol);
        if (fd < 0) continue;
        int fl = fcntl(fd, F_GETFL), err = 0;
        fcntl(fd, F_SETFL, fl | O_NONBLOCK);
        cancel_set(c, fd);
        if (connect(fd, p->ai_addr, p->ai_addrlen) && errno != EINPROGRESS) err = errno;
        if (!err) {
            struct pollfd pf = {fd, POLLOUT, 0};
            socklen_t sl = sizeof err;
            if (poll(&pf, 1, IO_TIMEOUT_S * 1000) != 1 || getsockopt(fd, SOL_SOCKET, SO_ERROR, &err, &sl)) err = ETIMEDOUT;
        }
        if (!err) {
            struct timeval tv = {IO_TIMEOUT_S, 0};
            fcntl(fd, F_SETFL, fl);
            setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof tv);
            setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof tv);
            break;
        }
        cancel_set(c, -1);
        close(fd);
        fd = -1;
    }
    freeaddrinfo(ai);
    return fd;
}

static int raw_read(web_t *w, void *b, int n)
{
    if (w->cancel && w->cancel->stop) return -1;
    if (!w->tls) return (int)recv(w->fd, b, n, 0);
    int r;
    do r = mbedtls_ssl_read(&w->ssl, b, n);
    while (r == MBEDTLS_ERR_SSL_WANT_WRITE);
    if (r == MBEDTLS_ERR_SSL_PEER_CLOSE_NOTIFY) return 0;
    return r;
}
static int raw_write(web_t *w, const char *b, int n)
{
    while (n > 0) {
        int r = w->tls ? mbedtls_ssl_write(&w->ssl, (const unsigned char *)b, n) : (int)send(w->fd, b, n, MSG_NOSIGNAL);
        if (r <= 0) return -1;
        b += r; n -= r;
    }
    return 0;
}
int web_read(web_t *w, void *buf, int n)
{
    if (w->pos < w->have) {
        int c = w->have - w->pos;
        if (c > n) c = n;
        memcpy(buf, w->buf + w->pos, c);
        w->pos += c;
        return c;
    }
    return raw_read(w, buf, n);
}
static int read_line(web_t *w, char *out, int cap)
{
    int n = 0;
    for (;;) {
        if (w->pos >= w->have) {
            int r = raw_read(w, w->buf, sizeof w->buf);
            if (r <= 0) return -1;
            w->have = r; w->pos = 0;
        }
        char ch = w->buf[w->pos++];
        if (ch == '\n') break;
        if (ch != '\r' && n < cap - 1) out[n++] = ch;
    }
    out[n] = 0;
    return n;
}

static web_t *connect_to(const char *host, const char *port, int tls, webcancel_t *c)
{
    if (tls && tls_init()) return NULL;
    web_t *w = calloc(1, sizeof *w);
    if (!w) return NULL;
    w->cancel = c;
    w->fd = tcp_connect(host, port, c);
    if (w->fd < 0) { free(w); return NULL; }
    if (!tls) return w;
    mbedtls_ssl_init(&w->ssl);
    w->tls = 1;
    int r = mbedtls_ssl_setup(&w->ssl, &conf);
    if (!r) r = mbedtls_ssl_set_hostname(&w->ssl, host);
    mbedtls_ssl_set_bio(&w->ssl, &w->fd, bio_send, bio_recv, NULL);
    if (!r) do r = mbedtls_ssl_handshake(&w->ssl);
    while (r == MBEDTLS_ERR_SSL_WANT_READ || r == MBEDTLS_ERR_SSL_WANT_WRITE);
    if (r) {
        L("web : TLS %s : -0x%04x (certificat 0x%x)", host, -r, (unsigned)mbedtls_ssl_get_verify_result(&w->ssl));
        web_close(w);
        return NULL;
    }
    return w;
}

/* post : corps d'une requete SOAP (UPnP / DLNA), sans redirection ; soap_action : valeur de l'en-tete SOAPACTION */
static web_t *open_req(const char *url0, long long from, int icy, const char *soap_action, const char *post, webresp_t *r, webcancel_t *c)
{
    char url[1024];
    snprintf(url, sizeof url, "%s", url0);
    for (int hop = 0; hop < 6; hop++) {
        int tls = !strncasecmp(url, "https://", 8);
        if (!tls && strncasecmp(url, "http://", 7)) return NULL;
        const char *p = url + (tls ? 8 : 7), *path = p + strcspn(p, "/?#");
        char host[256], port[8];
        snprintf(host, sizeof host, "%.*s", (int)(path - p), p);
        char *col = strchr(host, ':');
        if (col) { *col = 0; snprintf(port, sizeof port, "%s", col + 1); }
        else snprintf(port, sizeof port, "%s", tls ? "443" : "80");
        last_status = 0;
        web_t *w = connect_to(host, port, tls, c);
        if (!w) return NULL;
        char req[3000], range[48] = "";
        if (from > 0) snprintf(range, sizeof range, "Range: bytes=%lld-\r\n", from);
        int n;
        if (post)
            n = snprintf(req, sizeof req, "POST %s%.*s HTTP/1.0\r\nHost: %s\r\nUser-Agent: " WEB_UA "\r\nContent-Type: text/xml; charset=\"utf-8\"\r\n"
                         "SOAPACTION: \"%s\"\r\nContent-Length: %zu\r\nConnection: close\r\n\r\n%s",
                         *path == '/' ? "" : "/", (int)strcspn(path, "#"), path, host, soap_action, strlen(post), post);
        else
            n = snprintf(req, sizeof req, "GET %s%.*s HTTP/1.0\r\nHost: %s\r\nUser-Agent: " WEB_UA "\r\n%s%sConnection: close\r\n\r\n",
                         *path == '/' ? "" : "/", (int)strcspn(path, "#"), path, host, icy ? "Icy-MetaData: 1\r\n" : "", range);
        char line[1100], location[1024] = "";
        if (n >= (int)sizeof req || raw_write(w, req, n) || read_line(w, line, sizeof line) < 0) { web_close(w); return NULL; }
        memset(r, 0, sizeof *r);
        r->length = -1;
        const char *sp = strchr(line, ' ');
        r->status = sp ? atoi(sp + 1) : 0;
        last_status = r->status;
        for (int i = 0;; i++) {
            int k = read_line(w, line, sizeof line);
            if (k < 0 || i > 80) { web_close(w); return NULL; }
            if (!k) break;
            char *v = strchr(line, ':');
            if (!v) continue;
            *v++ = 0;
            while (*v == ' ') v++;
            if (!strcasecmp(line, "content-type")) snprintf(r->type, sizeof r->type, "%s", v);
            else if (!strcasecmp(line, "content-length")) r->length = atoll(v);
            else if (!strcasecmp(line, "location")) snprintf(location, sizeof location, "%s", v);
            else if (!strcasecmp(line, "icy-metaint")) r->metaint = atoi(v);
        }
        if (r->status >= 301 && r->status <= 308 && location[0] && !post) {
            web_close(w);
            if (!strncasecmp(location, "http", 4)) snprintf(url, sizeof url, "%s", location);
            else if (location[0] == '/') snprintf(url, sizeof url, "%s://%s:%s%s", tls ? "https" : "http", host, port, location);
            else return NULL;
            continue;
        }
        if (r->status != 200 && r->status != 206) {
            L("web : %s repond %d", host, r->status);              /* l'adresse complete n'est jamais journalisee */
            web_close(w);
            return NULL;
        }
        w->url = strdup(url);
        return w;
    }
    return NULL;
}
web_t *web_open(const char *url0, long long from, int icy, webresp_t *r, webcancel_t *c) { return open_req(url0, from, icy, NULL, NULL, r, c); }
const char *web_url(const web_t *w) { return w->url ? w->url : ""; }

static volatile uint32_t hold_until, live_until;
static uint32_t now_ms(void)
{
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (uint32_t)t.tv_sec * 1000u + (uint32_t)(t.tv_nsec / 1000000);
}
void web_hold(int ms) { hold_until = now_ms() + (uint32_t)ms; }
void web_live(int ms) { live_until = now_ms() + (uint32_t)ms; }
int  web_held(void) { return (int32_t)(hold_until - now_ms()) > 0; }
int  web_is_live(void) { return (int32_t)(live_until - now_ms()) > 0; }

static unsigned char *read_all(web_t *w, const webresp_t *rp, size_t max, size_t *len)
{
    const webresp_t r = *rp;
    size_t cap = r.length > 0 && (size_t)r.length <= max ? (size_t)r.length + 1 : 8192, n = 0;
    unsigned char *b = r.length > 0 && (size_t)r.length > max ? NULL : malloc(cap);
    int k = 0;
    while (b) {
        if (n + 1 >= cap) {
            if (cap > max) { free(b); b = NULL; break; }
            cap = cap * 2 > max + 2 ? max + 2 : cap * 2;
            unsigned char *nb = realloc(b, cap);
            if (!nb) { free(b); b = NULL; break; }
            b = nb;
        }
        k = web_read(w, b + n, (int)(cap - 1 - n));
        if (k <= 0) break;
        n += (size_t)k;
        if (n > max) { free(b); b = NULL; }
        if (r.length > 0 && n >= (size_t)r.length) break;
    }
    web_close(w);
    if (b && r.length > 0 && n < (size_t)r.length) { free(b); b = NULL; }      /* tronque */
    if (b) { b[n] = 0; if (len) *len = n; }
    return b;
}
unsigned char *web_get(const char *url, size_t max, size_t *len, webcancel_t *c)
{
    webresp_t r;
    web_t *w = web_open(url, 0, 0, &r, c);
    if (!w) return NULL;
    return read_all(w, &r, max, len);
}
unsigned char *web_post(const char *url, const char *soap_action, const char *body, size_t max, size_t *len, webcancel_t *c)
{
    webresp_t r;
    web_t *w = open_req(url, 0, 0, soap_action, body, &r, c);
    if (!w) return NULL;
    return read_all(w, &r, max, len);
}

static volatile int g_buf_s = 4;
void net_buffer_set(int secs) { g_buf_s = secs < 1 ? 1 : secs > 30 ? 30 : secs; }
int net_buffer_get(void) { return g_buf_s; }
