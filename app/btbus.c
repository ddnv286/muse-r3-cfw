/* btbus.c : client D-Bus minimal, sans libdbus (le binaire est statique) : juste ce qu'il faut pour AudioSink.
 * Messages petit-boutistes comme le processeur ; appels sans argument ou avec une seule chaine. */
#include <poll.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <sys/un.h>
#include <unistd.h>
#include "btbus.h"

#ifndef BUS_PATH
#define BUS_PATH "/var/run/dbus/system_bus_socket"
#endif
#define MSG_CALL   1
#define MSG_REPLY  2
#define MSG_ERROR  3
#define MSG_SIGNAL 4

static int wfd = -1;

static int pad(uint8_t *b, int o, int a) { while (o % a) b[o++] = 0; return o; }
static int put_u32(uint8_t *b, int o, uint32_t v) { o = pad(b, o, 4); memcpy(b + o, &v, 4); return o + 4; }
static int put_str(uint8_t *b, int o, const char *s)
{
    uint32_t n = (uint32_t)strlen(s);
    o = put_u32(b, o, n);
    memcpy(b + o, s, n + 1);
    return o + (int)n + 1;
}
static int put_field(uint8_t *b, int o, int code, char type, const char *v)
{
    o = pad(b, o, 8);
    b[o++] = (uint8_t)code; b[o++] = 1; b[o++] = (uint8_t)type; b[o++] = 0;
    return put_str(b, o, v);
}
static int send_call(int fd, uint32_t serial, const char *dest, const char *path, const char *iface, const char *member, const char *arg)
{
    uint8_t m[640], body[200];
    if (strlen(path) > 100 || (arg && strlen(arg) > 150)) return -1;
    int bl = arg ? put_str(body, 0, arg) : 0;
    m[0] = 'l'; m[1] = MSG_CALL; m[2] = 0; m[3] = 1;
    int o = put_u32(m, 4, (uint32_t)bl);
    o = put_u32(m, o, serial);
    int len_at = o;
    o += 4;
    int start = o;
    o = put_field(m, o, 1, 'o', path);
    o = put_field(m, o, 6, 's', dest);
    o = put_field(m, o, 2, 's', iface);
    o = put_field(m, o, 3, 's', member);
    if (arg) { o = pad(m, o, 8); memcpy(m + o, "\x08\x01g\0\x01s\0", 7); o += 7; }
    uint32_t al = (uint32_t)(o - start);
    memcpy(m + len_at, &al, 4);
    o = pad(m, o, 8);
    memcpy(m + o, body, (size_t)bl);
    o += bl;
    return send(fd, m, (size_t)o, MSG_NOSIGNAL) == o ? 0 : -1;
}
static int read_all(int fd, uint8_t *p, size_t n)                 /* p NULL : jeter */
{
    uint8_t junk[256];
    while (n) {
        size_t k = p ? n : n < sizeof junk ? n : sizeof junk;
        ssize_t r = recv(fd, p ? p : junk, k, 0);
        if (r <= 0) return -1;
        if (p) p += r;
        n -= (size_t)r;
    }
    return 0;
}
/* lit un message entier : renvoie son type, le debut de son corps dans body (longueur dans *len) ; -1 : connexion perdue */
static int recv_msg(int fd, uint8_t *body, int cap, int *len)
{
    uint8_t h[16];
    uint32_t bl, fl;
    if (read_all(fd, h, sizeof h) || h[0] != 'l') return -1;
    memcpy(&bl, h + 4, 4);
    memcpy(&fl, h + 12, 4);
    if (fl > 8192 || bl > 65536) return -1;
    uint32_t n = bl < (uint32_t)cap ? bl : (uint32_t)cap;
    if (read_all(fd, NULL, (fl + 7) & ~7u) || read_all(fd, body, n) || read_all(fd, NULL, bl - n)) return -1;
    *len = (int)n;
    return h[1];
}
/* appel et attente de la reponse : 0 reponse, 1 erreur renvoyee par le service, -1 bus injoignable */
static int call(int fd, uint32_t serial, const char *dest, const char *path, const char *iface, const char *member, const char *arg,
                uint8_t *body, int cap, int *len)
{
    if (send_call(fd, serial, dest, path, iface, member, arg)) return -1;
    for (int k = 0; k < 16; k++) {
        int t = recv_msg(fd, body, cap, len);
        if (t < 0) return -1;
        if (t == MSG_REPLY) return 0;
        if (t == MSG_ERROR) return 1;
    }
    return -1;
}
static int bus_open(void)
{
    int fd = socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0);
    if (fd < 0) return -1;
    struct timeval tv = {0, 300000};
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof tv);
    setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof tv);
    struct sockaddr_un a = {.sun_family = AF_UNIX};
    snprintf(a.sun_path, sizeof a.sun_path, "%s", BUS_PATH);
    if (connect(fd, (struct sockaddr *)&a, sizeof a)) goto bad;
    char uid[12], hello[64], line[128];
    snprintf(uid, sizeof uid, "%u", (unsigned)getuid());
    int n = snprintf(hello, sizeof hello, "%cAUTH EXTERNAL ", 0);
    for (char *u = uid; *u; u++) n += snprintf(hello + n, sizeof hello - (size_t)n, "%02x", (unsigned char)*u);
    n += snprintf(hello + n, sizeof hello - (size_t)n, "\r\n");
    if (send(fd, hello, (size_t)n, MSG_NOSIGNAL) != n) goto bad;
    size_t got = 0;
    while (got < sizeof line - 1) {
        if (recv(fd, line + got, 1, 0) != 1) goto bad;
        if (line[got++] == '\n') break;
    }
    if (got < 2 || memcmp(line, "OK", 2)) goto bad;
    if (send(fd, "BEGIN\r\n", 7, MSG_NOSIGNAL) != 7) goto bad;
    uint8_t body[128];
    int len;
    if (call(fd, 1, "org.freedesktop.DBus", "/org/freedesktop/DBus", "org.freedesktop.DBus", "Hello", NULL, body, sizeof body, &len)) goto bad;
    return fd;
bad:
    close(fd);
    return -1;
}
/* valeur de la propriete "State" (variante chaine) dans un corps de message ; NULL si absente */
static const char *state_value(const uint8_t *b, int len)
{
    for (int i = 0; i + 9 <= len; i++) {
        if (memcmp(b + i, "State\0\x01s", 9)) continue;
        int o = (i + 9 + 3) & ~3;
        uint32_t n;
        if (o + 4 > len) return NULL;
        memcpy(&n, b + o, 4);
        if (n > 32 || o + 4 + (int)n + 1 > len || b[o + 4 + n]) return NULL;
        return (const char *)b + o + 4;
    }
    return NULL;
}

int btbus_sink(const char *mac)
{
    int fd = bus_open();
    if (fd < 0) return SINK_UNKNOWN;
    uint8_t body[1024];
    int len, res = SINK_UNKNOWN;
    uint32_t n;
    char path[96];
    if (call(fd, 2, "org.bluez", "/", "org.bluez.Manager", "DefaultAdapter", NULL, body, sizeof body, &len) || len < 5) goto out;
    memcpy(&n, body, 4);
    if (n > 60 || (int)n + 5 > len) goto out;
    int o = snprintf(path, sizeof path, "%.*s/dev_%s", (int)n, (const char *)body + 4, mac);
    for (int i = o - (int)strlen(mac); i < o; i++) if (path[i] == ':') path[i] = '_';
    int r = call(fd, 3, "org.bluez", path, "org.bluez.AudioSink", "GetProperties", NULL, body, sizeof body, &len);
    if (r < 0) goto out;
    res = SINK_NONE;                                  /* erreur du service : pas de sortie audio sur cet appareil */
    const char *s = r ? NULL : state_value(body, len);
    if (s) res = !strcmp(s, "connected") || !strcmp(s, "playing") ? SINK_UP : !strcmp(s, "connecting") ? SINK_PENDING : SINK_NONE;
out:
    close(fd);
    return res;
}

void btbus_watch_start(void)
{
    if (wfd >= 0) return;
    int fd = bus_open();
    if (fd < 0) return;
    uint8_t body[128];
    int len;
    if (call(fd, 2, "org.freedesktop.DBus", "/org/freedesktop/DBus", "org.freedesktop.DBus", "AddMatch",
             "type='signal',interface='org.bluez.AudioSink',member='PropertyChanged'", body, sizeof body, &len)) { close(fd); return; }
    wfd = fd;
}
int btbus_watch_fd(void) { return wfd; }
int btbus_watch_poll(void)
{
    int changed = 0;
    while (wfd >= 0) {
        struct pollfd p = {wfd, POLLIN, 0};
        if (poll(&p, 1, 0) <= 0) break;
        uint8_t body[256];
        int len, t = recv_msg(wfd, body, sizeof body, &len);
        if (t < 0) { close(wfd); wfd = -1; break; }
        if (t == MSG_SIGNAL && state_value(body, len)) changed = 1;
    }
    return changed;
}
