/* wg.c : WireGuard (wireguard-lwip) sur la pile lwIP, dans un seul fil. Chaque connexion demandee est une paire de
 * prises locales : l'application garde un bout, le fil relie l'autre a une connexion TCP dans le tunnel.
 * Le fichier de configuration contient des cles : rien n'en est ecrit dans le journal. */
#include <errno.h>
#include <fcntl.h>
#include <netdb.h>
#include <netinet/in.h>
#include <poll.h>
#include <pthread.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <time.h>
#include <unistd.h>
#include "lwip/init.h"
#include "lwip/netif.h"
#include "lwip/tcp.h"
#include "lwip/udp.h"
#include "lwip/pbuf.h"
#include "lwip/ip.h"
#include "lwip/timeouts.h"
#include "wireguardif.h"
#include "wireguard.h"
#include "wireguard-platform.h"
#include "wg.h"

#define NCONN 8
#define IDLE_OFF_MS 120000          /* sans connexion depuis ce delai : plus de negociation (batterie) */

typedef struct {
    char key[64], pub[64], psk[64], host[128];
    int port, keepalive;
    ip4_addr_t addr, mask;
} conf_t;

typedef struct {
    int used, fd;                   /* fd : bout tenu par le fil */
    ip4_addr_t ip;
    int port, connected, eof;       /* eof : le serveur a fini d'envoyer */
    struct tcp_pcb *pcb;
    struct pbuf *rx;                /* recu, pas encore transmis a l'application */
    u16_t rxoff;
} conn_t;

typedef struct { int fd, port; ip4_addr_t ip; } ask_t;

static pthread_mutex_t mx = PTHREAD_MUTEX_INITIALIZER;
static pthread_t th;
static int running, quit, wake[2] = {-1, -1}, state = WG_OFF;
static conf_t cf;
static char state_path[128];
static ask_t ask[NCONN];
static int nask;
static conn_t cn[NCONN];
/* propres au fil */
static struct netif nif;
static int nif_up, udp_fd = -1;
static u8_t peer = WIREGUARDIF_INVALID_INDEX;
static udp_recv_fn udp_cb;
static void *udp_cb_arg;
static struct udp_pcb udp_dummy;
static volatile int n_sent, n_answers, n_data, send_err, why;       /* diagnostic */

/* ---- ce que la bibliotheque attend de la plateforme ---------------------------------------------- */
static uint32_t mono_ms(void)
{
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (uint32_t)(t.tv_sec * 1000u + t.tv_nsec / 1000000u);
}
u32_t sys_now(void) { return mono_ms(); }
uint32_t wireguard_sys_now(void) { return mono_ms(); }
void wireguard_random_bytes(void *b, size_t n)
{
    static int fd = -1;
    if (fd < 0) fd = open("/dev/urandom", O_RDONLY | O_CLOEXEC);
    uint8_t *p = b;
    while (n) {
        ssize_t r = fd < 0 ? -1 : read(fd, p, n);
        if (r <= 0) { if (r < 0 && errno == EINTR) continue; abort(); }     /* sans hasard, pas de cles */
        p += r; n -= (size_t)r;
    }
}
unsigned wg_rand(void) { unsigned v; wireguard_random_bytes(&v, sizeof v); return v; }
bool wireguard_is_under_load(void) { return false; }
/* le serveur refuse un horodatage plus ancien que le dernier vu : on le garde, pour une horloge remise a zero */
void wireguard_tai64n_now(uint8_t *o)
{
    static uint64_t last;
    static int read_done;
    if (!read_done && state_path[0]) {
        FILE *f = fopen(state_path, "r");
        unsigned long long v = 0;
        if (f) { if (fscanf(f, "%llu", &v) == 1) last = v; fclose(f); }
        read_done = 1;
    }
    struct timeval tv;
    gettimeofday(&tv, NULL);
    uint64_t s = (uint64_t)tv.tv_sec;
    if (s <= last) s = last + 1;
    last = s;
    if (state_path[0]) {
        FILE *f = fopen(state_path, "w");
        if (f) { fprintf(f, "%llu\n", (unsigned long long)s); fclose(f); }
    }
    uint64_t sec = 0x400000000000000aULL + s;
    uint32_t ns = (uint32_t)tv.tv_usec * 1000u;
    for (int i = 0; i < 8; i++) o[i] = (uint8_t)(sec >> (56 - 8 * i));
    for (int i = 0; i < 4; i++) o[8 + i] = (uint8_t)(ns >> (24 - 8 * i));
}

/* ---- « UDP lwIP » de wireguardif, sur une prise Linux (noms rediriges a la compilation) ----------- */
struct udp_pcb *wgs_udp_new(void) { return &udp_dummy; }
err_t wgs_udp_bind(struct udp_pcb *p, const ip_addr_t *a, u16_t port) { (void)p; (void)a; (void)port; return ERR_OK; }
void wgs_udp_bind_netif(struct udp_pcb *p, const struct netif *n) { (void)p; (void)n; }
void wgs_udp_remove(struct udp_pcb *p) { (void)p; }
void wgs_udp_recv(struct udp_pcb *p, udp_recv_fn fn, void *arg) { (void)p; udp_cb = fn; udp_cb_arg = arg; }
err_t wgs_udp_sendto(struct udp_pcb *p, struct pbuf *q, const ip_addr_t *ip, u16_t port)
{
    (void)p;
    uint8_t b[2048];
    if (udp_fd < 0 || q->tot_len > sizeof b) return ERR_IF;
    pbuf_copy_partial(q, b, q->tot_len, 0);
    struct sockaddr_in a = {.sin_family = AF_INET, .sin_port = htons(port), .sin_addr.s_addr = ip4_addr_get_u32(ip)};
    if (b[0] == 1) n_sent++;                        /* demande de negociation */
    if (sendto(udp_fd, b, q->tot_len, MSG_NOSIGNAL, (struct sockaddr *)&a, sizeof a) == q->tot_len) return ERR_OK;
    send_err = errno;
    return ERR_IF;
}
static void udp_input_all(void)
{
    for (int k = 0; k < 64; k++) {
        uint8_t b[2048];
        struct sockaddr_in a;
        socklen_t al = sizeof a;
        ssize_t n = recvfrom(udp_fd, b, sizeof b, MSG_DONTWAIT, (struct sockaddr *)&a, &al);
        if (n <= 0) return;
        if (b[0] == 2 || b[0] == 3) n_answers++; else if (b[0] == 4) n_data++;
        struct pbuf *p = pbuf_alloc(PBUF_TRANSPORT, (u16_t)n, PBUF_RAM);
        if (!p) return;
        pbuf_take(p, b, (u16_t)n);
        ip_addr_t ip;
        ip4_addr_set_u32(&ip, a.sin_addr.s_addr);
        if (udp_cb) udp_cb(udp_cb_arg, &udp_dummy, p, &ip, ntohs(a.sin_port));    /* libere p */
        else pbuf_free(p);
    }
}

/* ---- configuration ------------------------------------------------------------------------------ */
static int resolve(const char *host, ip4_addr_t *out)
{
    struct addrinfo h = {.ai_family = AF_INET, .ai_socktype = SOCK_STREAM}, *ai = NULL;
    if (getaddrinfo(host, NULL, &h, &ai) || !ai) return -1;
    ip4_addr_set_u32(out, ((struct sockaddr_in *)ai->ai_addr)->sin_addr.s_addr);
    freeaddrinfo(ai);
    return 0;
}
static int parse(const char *path, conf_t *c)
{
    FILE *f = fopen(path, "r");
    if (!f) return -1;
    memset(c, 0, sizeof *c);
    int inpeer = 0, npeer = 0, have_addr = 0;
    char l[512];
    while (fgets(l, sizeof l, f)) {
        char *s = l + strspn(l, " \t\xEF\xBB\xBF");
        s[strcspn(s, "\r\n#")] = 0;
        if (*s == '[') { inpeer = !strncasecmp(s, "[peer]", 6); if (inpeer) npeer++; continue; }
        char *eq = strchr(s, '=');
        if (!eq || npeer > 1) continue;                     /* un seul correspondant */
        char *k = s, *v = eq + 1, *e = eq;
        while (e > k && (e[-1] == ' ' || e[-1] == '\t')) e--;
        *e = 0;
        v += strspn(v, " \t");
        for (e = v + strlen(v); e > v && (e[-1] == ' ' || e[-1] == '\t'); ) *--e = 0;
        if (!inpeer && !strcasecmp(k, "PrivateKey")) snprintf(c->key, sizeof c->key, "%s", v);
        else if (inpeer && !strcasecmp(k, "PublicKey")) snprintf(c->pub, sizeof c->pub, "%s", v);
        else if (inpeer && !strcasecmp(k, "PresharedKey")) snprintf(c->psk, sizeof c->psk, "%s", v);
        else if (inpeer && !strcasecmp(k, "PersistentKeepalive")) c->keepalive = atoi(v);
        else if (!inpeer && !strcasecmp(k, "Address")) {    /* premiere adresse IPv4 de la liste */
            char *save = NULL;
            for (char *t = strtok_r(v, ", ", &save); t && !have_addr; t = strtok_r(NULL, ", ", &save)) {
                t[strcspn(t, "/")] = 0;
                if (ip4addr_aton(t, &c->addr)) have_addr = 1;
            }
        } else if (inpeer && !strcasecmp(k, "Endpoint")) {
            char *colon = strrchr(v, ':');
            if (colon) { *colon = 0; c->port = atoi(colon + 1); snprintf(c->host, sizeof c->host, "%s", v); }
        }
    }
    fclose(f);
    IP4_ADDR(&c->mask, 255, 255, 255, 255);
    return c->key[0] && c->pub[0] && c->host[0] && c->port > 0 && c->port < 65536 && have_addr ? 0 : -2;
}

/* ---- connexions --------------------------------------------------------------------------------- */
static void conn_free(conn_t *c, int abort_it)
{
    if (c->pcb) {
        tcp_arg(c->pcb, NULL); tcp_recv(c->pcb, NULL); tcp_sent(c->pcb, NULL); tcp_err(c->pcb, NULL);
        if (abort_it || !c->connected || tcp_close(c->pcb) != ERR_OK) tcp_abort(c->pcb);
    }
    if (c->rx) pbuf_free(c->rx);
    if (c->fd >= 0) close(c->fd);
    memset(c, 0, sizeof *c);
    c->fd = -1;
}
/* vide ce qui est recu vers l'application ; la fenetre TCP ne se rouvre qu'a mesure */
static void conn_flush(conn_t *c)
{
    while (c->rx) {
        struct pbuf *p = c->rx;
        ssize_t n = send(c->fd, (char *)p->payload + c->rxoff, p->len - c->rxoff, MSG_DONTWAIT | MSG_NOSIGNAL);
        if (n < 0) {
            if (errno != EAGAIN && errno != EWOULDBLOCK && errno != EINTR) conn_free(c, 1);   /* application partie */
            return;
        }
        if (c->pcb) tcp_recved(c->pcb, (u16_t)n);
        c->rxoff += (u16_t)n;
        if (c->rxoff >= p->len) {
            c->rx = p->next;
            if (c->rx) pbuf_ref(c->rx);
            pbuf_free(p);
            c->rxoff = 0;
        }
    }
    if (c->eof == 1) { shutdown(c->fd, SHUT_WR); c->eof = 2; }
}
static err_t on_recv(void *arg, struct tcp_pcb *pcb, struct pbuf *p, err_t err)
{
    conn_t *c = arg;
    (void)pcb; (void)err;
    if (!c) { if (p) pbuf_free(p); return ERR_OK; }
    if (!p) c->eof = c->eof ? c->eof : 1;
    else if (!c->rx) { c->rx = p; c->rxoff = 0; }
    else pbuf_cat(c->rx, p);
    return ERR_OK;                              /* transmis par la boucle */
}
static void on_err(void *arg, err_t err)
{
    conn_t *c = arg;
    (void)err;
    if (!c) return;
    c->pcb = NULL;                              /* deja libere par lwIP */
    if (!c->connected || !c->rx) conn_free(c, 0);
    else c->eof = c->eof ? c->eof : 1;
}
static err_t on_connected(void *arg, struct tcp_pcb *pcb, err_t err)
{
    conn_t *c = arg;
    (void)pcb;
    if (!c || err != ERR_OK) return ERR_OK;
    c->connected = 1;
    if (send(c->fd, "k", 1, MSG_DONTWAIT | MSG_NOSIGNAL) != 1) c->eof = 1;    /* l'appelant attend cet octet */
    return ERR_OK;
}
static void conn_open(conn_t *c)
{
    c->pcb = tcp_new();
    if (!c->pcb) { conn_free(c, 1); return; }
    tcp_arg(c->pcb, c); tcp_recv(c->pcb, on_recv); tcp_err(c->pcb, on_err);
    tcp_nagle_disable(c->pcb);
    if (tcp_connect(c->pcb, &c->ip, (u16_t)c->port, on_connected) != ERR_OK) conn_free(c, 1);
}
static void conn_upload(conn_t *c)
{
    char b[1400];
    size_t room = c->pcb ? tcp_sndbuf(c->pcb) : 0;
    if (!room) return;
    ssize_t n = recv(c->fd, b, room < sizeof b ? room : sizeof b, MSG_DONTWAIT);
    if (n == 0 || (n < 0 && errno != EAGAIN && errno != EWOULDBLOCK && errno != EINTR)) { conn_free(c, 0); return; }
    if (n < 0) return;
    if (tcp_write(c->pcb, b, (u16_t)n, TCP_WRITE_FLAG_COPY) != ERR_OK) { conn_free(c, 1); return; }
    tcp_output(c->pcb);
}

/* ---- le fil ------------------------------------------------------------------------------------- */
static err_t ip_in(struct pbuf *p, struct netif *n) { return ip_input(p, n); }
/* (re)charge cles et correspondant ; l'interface lwIP n'est creee qu'une fois */
static int tunnel_setup(void)
{
    ip4_addr_t ep, gw;
    ip4_addr_set_zero(&gw);
    if (resolve(cf.host, &ep)) return -1;
    if (!nif_up) {
        static struct wireguardif_init_data in;
        in.private_key = cf.key;
        in.listen_port = 0;
        in.bind_netif = NULL;
        lwip_init();
        if (!netif_add(&nif, &cf.addr, &cf.mask, &gw, &in, wireguardif_init, ip_in)) return -2;
        netif_set_default(&nif);
        netif_set_up(&nif);
        nif_up = 1;
    } else {
        uint8_t key[WIREGUARD_PRIVATE_KEY_LEN];
        size_t kl = sizeof key;
        struct wireguard_device *d = nif.state;
        if (peer != WIREGUARDIF_INVALID_INDEX) wireguardif_remove_peer(&nif, peer);
        if (!wireguard_base64_decode(cf.key, key, &kl) || kl != sizeof key || !wireguard_device_init(d, key)) return -2;
        d->netif = &nif;
        netif_set_addr(&nif, &cf.addr, &cf.mask, &gw);
    }
    struct wireguardif_peer p;
    wireguardif_peer_init(&p);
    p.public_key = cf.pub;
    uint8_t psk[WIREGUARD_SESSION_KEY_LEN];
    size_t pl = sizeof psk;
    if (cf.psk[0]) {
        if (!wireguard_base64_decode(cf.psk, psk, &pl) || pl != sizeof psk) return -2;
        p.preshared_key = psk;
    }
    p.endpoint_ip = ep;
    p.endport_port = (u16_t)cf.port;
    p.keep_alive = (u16_t)(cf.keepalive > 0 ? cf.keepalive : 0);
    IP4_ADDR(&p.allowed_ip, 0, 0, 0, 0);
    IP4_ADDR(&p.allowed_mask, 0, 0, 0, 0);
    peer = WIREGUARDIF_INVALID_INDEX;
    return wireguardif_add_peer(&nif, &p, &peer) == ERR_OK && peer != WIREGUARDIF_INVALID_INDEX ? 0 : -2;
}
static void set_state(int s) { pthread_mutex_lock(&mx); state = s; pthread_mutex_unlock(&mx); }
static int waiting_conn(const conn_t *c) { return c->used && !c->pcb && !c->connected; }
static void *run(void *arg)
{
    (void)arg;
    int ready = 0, active = 0;
    uint32_t last_use = 0, resolved_at = 0;
    for (;;) {
        ask_t q[NCONN];
        pthread_mutex_lock(&mx);
        int stop = quit, n = nask;
        memcpy(q, ask, sizeof(q[0]) * (size_t)n);
        nask = 0;
        pthread_mutex_unlock(&mx);
        for (int i = 0; i < n; i++) {
            conn_t *c = NULL;
            for (int k = 0; k < NCONN && !c; k++) if (!cn[k].used) c = &cn[k];
            if (!c) { close(q[i].fd); continue; }
            memset(c, 0, sizeof *c);
            c->used = 1; c->fd = q[i].fd; c->ip = q[i].ip; c->port = q[i].port;
        }
        if (stop) break;
        int busy = 0, waiting = 0;
        for (int k = 0; k < NCONN; k++) if (cn[k].used) { busy = 1; if (waiting_conn(&cn[k])) waiting = 1; }
        if (busy) last_use = mono_ms();
        if (busy && !ready) {                       /* a la premiere demande : resolution du nom puis cles */
            ready = tunnel_setup() == 0;
            resolved_at = mono_ms();
            if (!ready) { for (int k = 0; k < NCONN; k++) if (cn[k].used) conn_free(&cn[k], 1); busy = waiting = 0; }
        }
        if (busy && ready && !active) { n_sent = n_answers = n_data = send_err = 0; wireguardif_connect(&nif, peer); active = 1; resolved_at = mono_ms(); }
        if (active && !busy && mono_ms() - last_use > IDLE_OFF_MS) { wireguardif_disconnect(&nif, peer); netif_set_link_down(&nif); active = 0; }
        int up = active && wireguardif_peer_is_up(&nif, peer, NULL, NULL) == ERR_OK;
        set_state(up ? WG_UP : active ? WG_WAIT : WG_IDLE);
        if (up && waiting) for (int k = 0; k < NCONN; k++) if (waiting_conn(&cn[k])) conn_open(&cn[k]);
        if (waiting && !up && mono_ms() - resolved_at > 30000) {    /* serveur muet : son adresse a pu changer */
            ip4_addr_t ep;
            if (!resolve(cf.host, &ep)) { wireguardif_update_endpoint(&nif, peer, &ep, (u16_t)cf.port); wireguardif_connect(&nif, peer); }
            resolved_at = mono_ms();
        }
        for (int k = 0; k < NCONN; k++) if (cn[k].used) conn_flush(&cn[k]);
        if (ready) sys_check_timeouts();

        struct pollfd pf[NCONN + 2];
        int map[NCONN + 2], np = 0;
        pf[np] = (struct pollfd){wake[0], POLLIN, 0}; map[np++] = -1;
        pf[np] = (struct pollfd){udp_fd, POLLIN, 0}; map[np++] = -1;
        for (int k = 0; k < NCONN; k++) if (cn[k].used) {
            short ev = 0;
            if (cn[k].connected && cn[k].pcb && tcp_sndbuf(cn[k].pcb)) ev |= POLLIN;
            if (cn[k].rx) ev |= POLLOUT;
            if (!cn[k].connected) ev |= POLLIN;     /* abandon de l'appelant */
            pf[np] = (struct pollfd){cn[k].fd, ev, 0}; map[np++] = k;
        }
        if (poll(pf, (nfds_t)np, active || busy ? 100 : -1) < 0 && errno != EINTR) break;
        if (pf[0].revents) { char b[32]; if (read(wake[0], b, sizeof b) < 0) { } }
        if (pf[1].revents & POLLIN) udp_input_all();
        for (int i = 2; i < np; i++) {
            conn_t *c = &cn[map[i]];
            if (!c->used || c->fd != pf[i].fd) continue;
            if (pf[i].revents & (POLLERR | POLLNVAL)) conn_free(c, 1);
            else if (!c->connected && (pf[i].revents & (POLLIN | POLLHUP))) conn_free(c, 1);   /* l'appelant renonce */
            else if (c->connected && (pf[i].revents & (POLLIN | POLLHUP))) {
                if (c->pcb) conn_upload(c);
                else if (pf[i].revents & POLLHUP) conn_free(c, 1);
            }
        }
    }
    for (int k = 0; k < NCONN; k++) if (cn[k].used) conn_free(&cn[k], 1);
    if (ready) { wireguardif_disconnect(&nif, peer); netif_set_link_down(&nif); }
    return NULL;
}

/* ---- appels de l'application -------------------------------------------------------------------- */
static pthread_mutex_t api = PTHREAD_MUTEX_INITIALIZER;
static void kick(void)
{
    pthread_mutex_lock(&mx);
    if (running && write(wake[1], "w", 1) < 0) { }
    pthread_mutex_unlock(&mx);
}
void wg_stop(void)
{
    pthread_mutex_lock(&api);
    pthread_mutex_lock(&mx);
    int was = running;
    quit = 1;
    if (was && write(wake[1], "w", 1) < 0) { }
    pthread_mutex_unlock(&mx);
    if (was) {
        pthread_join(th, NULL);
        pthread_mutex_lock(&mx);
        for (int i = 0; i < nask; i++) close(ask[i].fd);
        nask = 0; running = 0; state = WG_OFF;
        close(udp_fd); close(wake[0]); close(wake[1]);
        udp_fd = wake[0] = wake[1] = -1;
        pthread_mutex_unlock(&mx);
        memset(&cf, 0, sizeof cf);
    }
    pthread_mutex_unlock(&api);
}
int wg_start(const char *conf, const char *st)
{
    wg_stop();
    pthread_mutex_lock(&api);
    int r = parse(conf, &cf);
    if (!r) {
        snprintf(state_path, sizeof state_path, "%s", st ? st : "");
        udp_fd = socket(AF_INET, SOCK_DGRAM | SOCK_CLOEXEC, 0);
        int big = 512 * 1024;
        if (udp_fd >= 0) setsockopt(udp_fd, SOL_SOCKET, SO_RCVBUF, &big, sizeof big);
        if (udp_fd < 0 || pipe(wake)) r = -2;
        else {
            fcntl(wake[0], F_SETFD, FD_CLOEXEC); fcntl(wake[1], F_SETFD, FD_CLOEXEC);
            fcntl(wake[1], F_SETFL, O_NONBLOCK);
            for (int k = 0; k < NCONN; k++) { memset(&cn[k], 0, sizeof cn[k]); cn[k].fd = -1; }
            pthread_mutex_lock(&mx);
            quit = 0;
            if (pthread_create(&th, NULL, run, NULL)) r = -2;
            else { running = 1; state = WG_IDLE; why = WG_NO_WHY; n_sent = n_answers = n_data = send_err = 0; }
            pthread_mutex_unlock(&mx);
        }
    }
    pthread_mutex_unlock(&api);
    return r;
}
int wg_state(void)
{
    pthread_mutex_lock(&mx);
    int s = state;
    pthread_mutex_unlock(&mx);
    return s;
}
int wg_connect(const char *host, const char *port, int timeout_ms, const volatile int *stop)
{
    ip4_addr_t ip;
    int fd[2], p = atoi(port);
    if (p <= 0 || p > 65535 || resolve(host, &ip)) return -1;
    if (socketpair(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0, fd)) return -1;
    int small = 64 * 1024;
    setsockopt(fd[1], SOL_SOCKET, SO_SNDBUF, &small, sizeof small);
    pthread_mutex_lock(&mx);
    int ok = running && !quit && nask < NCONN;
    if (ok) { ask[nask].fd = fd[1]; ask[nask].port = p; ask[nask].ip = ip; nask++; }
    pthread_mutex_unlock(&mx);
    if (!ok) { close(fd[0]); close(fd[1]); return -1; }
    kick();
    uint32_t t0 = mono_ms();
    while (mono_ms() - t0 < (uint32_t)timeout_ms && !(stop && *stop)) {
        struct pollfd pf = {fd[0], POLLIN, 0};
        if (poll(&pf, 1, 100) == 1) {
            char k = 0;
            if (read(fd[0], &k, 1) == 1 && k == 'k') { why = WG_NO_WHY; return fd[0]; }
            break;
        }
    }
    if (mono_ms() - t0 >= 5000 && !(stop && *stop))        /* assez attendu pour conclure */
        why = wg_state() == WG_UP ? WG_UP_MUTE : n_answers ? WG_REFUSED : WG_SILENT;
    close(fd[0]);
    kick();
    return -1;
}
int wg_why(void) { return why; }
void wg_count(wg_count_t *c) { c->sent = n_sent; c->answers = n_answers; c->data = n_data; c->send_err = send_err; }
