/* btbus.c: minimal D-Bus client, without libdbus (the binary is static): just what AudioSink needs.
 * Little-endian messages like the processor; calls without argument or with a single string. */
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
/* dest NULL: none (signal); sig: types of the body, NULL without a body */
static int send_msg(int fd, int type, uint32_t serial, const char *dest, const char *path, const char *iface, const char *member, const char *sig, const uint8_t *body, int bl)
{
    uint8_t m[900];
    if (strlen(path) > 100 || bl > 300) return -1;
    m[0] = 'l'; m[1] = (uint8_t)type; m[2] = 0; m[3] = 1;
    int o = put_u32(m, 4, (uint32_t)bl);
    o = put_u32(m, o, serial);
    int len_at = o;
    o += 4;
    int start = o;
    o = put_field(m, o, 1, 'o', path);
    if (dest) o = put_field(m, o, 6, 's', dest);
    o = put_field(m, o, 2, 's', iface);
    o = put_field(m, o, 3, 's', member);
    if (sig) {
        int n = (int)strlen(sig);
        o = pad(m, o, 8);
        memcpy(m + o, "\x08\x01g\0", 4); o += 4;
        m[o++] = (uint8_t)n;
        memcpy(m + o, sig, (size_t)n + 1); o += n + 1;
    }
    uint32_t al = (uint32_t)(o - start);
    memcpy(m + len_at, &al, 4);
    o = pad(m, o, 8);
    if (bl) memcpy(m + o, body, (size_t)bl);
    o += bl;
    return send(fd, m, (size_t)o, MSG_NOSIGNAL) == o ? 0 : -1;
}
static int send_call(int fd, uint32_t serial, const char *dest, const char *path, const char *iface, const char *member, const char *arg)
{
    uint8_t body[200];
    if (arg && strlen(arg) > 150) return -1;
    int bl = arg ? put_str(body, 0, arg) : 0;
    return send_msg(fd, MSG_CALL, serial, dest, path, iface, member, arg ? "s" : NULL, body, bl);
}
static int read_all(int fd, uint8_t *p, size_t n)                 /* p NULL: discard */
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
/* reads a whole message: returns its type, the start of its body in body (length in *len); -1: connection lost */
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
static int answer(int fd, uint8_t *body, int cap, int *len)
{
    for (int k = 0; k < 16; k++) {
        int t = recv_msg(fd, body, cap, len);
        if (t < 0) return -1;
        if (t == MSG_REPLY) return 0;
        if (t == MSG_ERROR) return 1;
    }
    return -1;
}
/* call and wait for the answer: 0 answer, 1 error returned by the service, -1 bus unreachable */
static int call(int fd, uint32_t serial, const char *dest, const char *path, const char *iface, const char *member, const char *arg,
                uint8_t *body, int cap, int *len)
{
    if (send_call(fd, serial, dest, path, iface, member, arg)) return -1;
    return answer(fd, body, cap, len);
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
/* value of the "State" property (string variant) in a message body; NULL if missing */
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

/* D-Bus path of the default adapter; 0 ok */
static int adapter_path(int fd, char *path, size_t cap)
{
    uint8_t body[256];
    int len;
    uint32_t n;
    if (call(fd, 2, "org.bluez", "/", "org.bluez.Manager", "DefaultAdapter", NULL, body, sizeof body, &len) || len < 5) return -1;
    memcpy(&n, body, 4);
    if (n > 60 || (int)n + 5 > len) return -1;
    int o = snprintf(path, cap, "%.*s", (int)n, (const char *)body + 4);
    return o < 0 || (size_t)o >= cap ? -1 : 0;
}
/* same for a device on it */
static int dev_path(int fd, const char *mac, char *path, size_t cap)
{
    if (adapter_path(fd, path, cap)) return -1;
    size_t l = strlen(path);
    int o = snprintf(path + l, cap - l, "/dev_%s", mac);
    if (o < 0 || (size_t)o >= cap - l) return -1;
    o += (int)l;
    for (int i = o - (int)strlen(mac); i < o; i++) if (path[i] == ':') path[i] = '_';
    return 0;
}
int btbus_sink_text(const char *mac, char *out, size_t cap)
{
    int fd = bus_open(), res = SINK_UNKNOWN;
    snprintf(out, cap, "?");
    if (fd < 0) return res;
    uint8_t body[1024];
    int len, r;
    char path[96];
    if (dev_path(fd, mac, path, sizeof path)) goto out;
    r = call(fd, 3, "org.bluez", path, "org.bluez.AudioSink", "GetProperties", NULL, body, sizeof body, &len);
    if (r < 0) goto out;
    res = SINK_NONE;                                  /* error from the service: no audio output on this device */
    const char *s = r ? NULL : state_value(body, len);
    if (s) {
        snprintf(out, cap, "%s", s);
        res = !strcmp(s, "connected") || !strcmp(s, "playing") ? SINK_UP : !strcmp(s, "connecting") ? SINK_PENDING : SINK_NONE;
    } else snprintf(out, cap, "none");
out:
    close(fd);
    return res;
}
int btbus_sink(const char *mac) { char t[16]; return btbus_sink_text(mac, t, sizeof t); }

/* Volume of the headset itself: the "volume up / down" keys of AVRCP, as in the HiBy player. Some speakers accept them and
 * do nothing: for those, the absolute volume (Control.SetProperties, AbsVolume). The stock bluetoothd refuses that call: its table declares a{sv},
 * its function reads s + v; btfreq.c corrects the table. */
int btbus_volume(const char *mac, int up)
{
    int fd = bus_open(), r = -1, len;
    if (fd < 0) return -1;
    uint8_t body[256];
    char path[96];
    if (!dev_path(fd, mac, path, sizeof path)) r = call(fd, 3, "org.bluez", path, "org.bluez.Control", up ? "VolumeUp" : "VolumeDown", NULL, body, sizeof body, &len);
    close(fd);
    return r;
}

int btbus_volume_set(const char *mac, int v)
{
    int fd = bus_open(), r = -1, len;
    if (fd < 0) return -1;
    uint8_t body[256];
    char path[96];
    if (!dev_path(fd, mac, path, sizeof path)) {
        int o = put_str(body, 0, "AbsVolume");
        memcpy(body + o, "\x01u", 3);
        o = put_u32(body, o + 3, (uint32_t)v);
        r = send_msg(fd, MSG_CALL, 3, "org.bluez", path, "org.bluez.Control", "SetProperties", "sv", body, o) ? -1 : answer(fd, body, sizeof body, &len);
    }
    close(fd);
    return r;
}

/* ---- this player, declared to bluetoothd (Media.RegisterPlayer), as long as the connection wfd lives. Without a declared player,
 * bluetoothd never asks the headset to tell its own volume. The answers are read by btfreq.c, bluetoothd does not pass them on. */
#define PLAYER "/org/muse/player"
static int pl_ok, pl_said, pl_missed;
static const char *pl_word(int playing) { return playing ? "playing" : "paused"; }
static int put_var(uint8_t *b, int o, const char *s) { memcpy(b + o, "\x01s\0", 3); return put_str(b, o + 3, s); }
static int player_register(int fd, const char *adapter, int playing)
{
    uint8_t b[300];
    int len, o = put_str(b, 0, PLAYER), at;
    at = o = pad(b, o, 4);                            /* a{sv}: the state */
    o = pad(b, o + 4, 8);
    int start = o;
    o = put_var(b, put_str(b, o, "Status"), pl_word(playing));
    put_u32(b, at, (uint32_t)(o - start));
    o = pad(b, put_u32(b, o, 0), 8);                  /* a{sv}: no track details */
    if (send_msg(fd, MSG_CALL, 3, "org.bluez", adapter, "org.bluez.Media", "RegisterPlayer", "oa{sv}a{sv}", b, o)) return -1;
    return answer(fd, b, sizeof b, &len);
}
static void player_start(void)
{
    char path[96];
    if (wfd < 0 || pl_ok) return;
    if (adapter_path(wfd, path, sizeof path) || player_register(wfd, path, pl_said)) return;      /* too early: tried again later */
    pl_ok = pl_missed = 1;                            /* a change of stream may have been skipped while waiting for the answer */
}
int btbus_player(void) { return pl_ok; }
/* the headset follows it: without it, a pause when an earbud is taken out could be lost */
void btbus_player_state(int playing)
{
    if (playing == pl_said) return;
    pl_said = playing;
    if (wfd < 0 || !pl_ok) return;
    uint8_t b[64];
    int o = put_var(b, put_str(b, 0, "Status"), pl_word(playing));
    send_msg(wfd, MSG_SIGNAL, 4, NULL, PLAYER, "org.bluez.MediaPlayer", "PropertyChanged", "sv", b, o);
}

void btbus_watch_start(void)
{
    if (wfd >= 0) { player_start(); return; }
    int fd = bus_open();
    if (fd < 0) return;
    uint8_t body[128];
    int len;
    if (call(fd, 2, "org.freedesktop.DBus", "/org/freedesktop/DBus", "org.freedesktop.DBus", "AddMatch",
             "type='signal',interface='org.bluez.AudioSink',member='PropertyChanged'", body, sizeof body, &len)) { close(fd); return; }
    wfd = fd;
    pl_ok = 0;
    player_start();
}
int btbus_watch_fd(void) { return wfd; }
int btbus_watch_poll(void)
{
    int changed = pl_missed;
    pl_missed = 0;
    while (wfd >= 0) {
        struct pollfd p = {wfd, POLLIN, 0};
        if (poll(&p, 1, 0) <= 0) break;
        uint8_t body[256];
        int len, t = recv_msg(wfd, body, sizeof body, &len);
        if (t < 0) { close(wfd); wfd = -1; pl_ok = 0; break; }
        if (t == MSG_SIGNAL && state_value(body, len)) changed = 1;
    }
    return changed;
}
