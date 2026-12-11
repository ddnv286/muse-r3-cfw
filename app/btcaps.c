/* btcaps.c : voir btcaps.h */
#include "btcaps.h"
#include "app.h"
#include <pthread.h>
#include <stdio.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <sys/un.h>
#include <unistd.h>

struct __attribute__((packed)) hdr { uint8_t type, name; uint16_t length; };
struct __attribute__((packed)) req { struct hdr h; char source[18], destination[18], object[128]; uint8_t transport, flags, seid; };
struct __attribute__((packed)) cap { uint8_t seid, transport, type, length, configured, lock; };

/* codec_capabilities_t de BlueZ : type = type de codec A2DP : 0 SBC, 2 MPEG-2,4 AAC, 0xff specifique (identifiant fabricant 32 bits, puis codec 16 bits, petit-boutiste) */
unsigned btcaps_parse(const uint8_t *b, long n, char *dbg, size_t dn)
{
    unsigned mask = 0;
    int ent = 0;
    size_t used = 0;
    if (dbg && dn) dbg[0] = 0;
    if (n < (long)sizeof(struct hdr)) return 0;
    struct hdr h;
    memcpy(&h, b, sizeof h);
    if (h.type != 1) { if (dbg) snprintf(dbg, dn, "type de message %u", h.type); return 0; }    /* reponse attendue ; 3 = erreur */
    size_t off = sizeof(struct hdr) + 18 + 18 + 128, end = h.length < (size_t)n ? h.length : (size_t)n;
    while (off + sizeof(struct cap) <= end) {
        struct cap c;
        memcpy(&c, b + off, sizeof c);
        if (c.length < sizeof c || off + c.length > end) break;
        const uint8_t *d = b + off + sizeof c;
        size_t dl = c.length - sizeof c;
        const char *nm = "?";
        if (c.type == 0x00) { mask |= 1u << BTC_SBC; nm = "SBC"; }
        else if (c.type == 0x02) { mask |= 1u << BTC_AAC; nm = "AAC"; }
        else if (c.type == 0xff && dl >= 6) {
            uint32_t vid = d[0] | d[1] << 8 | d[2] << 16 | (uint32_t)d[3] << 24;
            unsigned cid = d[4] | d[5] << 8;
            if (vid == 0x4f && cid == 0x01) { mask |= 1u << BTC_APTX; nm = "aptX"; }
            else if (vid == 0x12d && cid == 0xaa) { mask |= 1u << BTC_LDAC; nm = "LDAC"; }
            else nm = "autre";
        }
        if (dbg && dn > used + 40) {
            used += snprintf(dbg + used, dn - used, "%s%s:type=%02x:", ent ? " " : "", nm, c.type);
            for (size_t i = 0; i < dl && i < 8; i++) used += snprintf(dbg + used, dn - used, "%02x", d[i]);
        }
        ent++;
        off += c.length;
    }
    return ent ? mask : 0;
}

/* ---- lecture dans un fil : jusqu'a 3 essais espaces de 3 s (la liaison A2DP n'est pas toujours prete a la connexion) */
static pthread_mutex_t mx = PTHREAD_MUTEX_INITIALIZER;
static char want[18], have_mac[18];
static unsigned have_mask;
static int running, have, runs;                /* runs : lectures lancees pour l'appareil actuel (3 au plus) */

static int query(const char *mac, unsigned *mask)
{
    int fd = socket(AF_UNIX, SOCK_STREAM, 0);
    if (fd < 0) return -1;
    struct sockaddr_un a;
    memset(&a, 0, sizeof a);
    a.sun_family = AF_UNIX;
    memcpy(a.sun_path, "\0/org/bluez/audio", sizeof "\0/org/bluez/audio");
    struct timeval tv = {8, 0};
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof tv);
    struct req q;
    memset(&q, 0, sizeof q);
    q.h.type = 0; q.h.name = 0; q.h.length = sizeof q;           /* requete BT_GET_CAPABILITIES */
    memcpy(q.destination, mac, 17);
    q.transport = 0; q.flags = 0;                                /* A2DP, pas de connexion automatique */
    uint8_t buf[2048];
    ssize_t r = -1;
    if (!connect(fd, (struct sockaddr *)&a, sizeof a) && send(fd, &q, sizeof q, 0) == sizeof q) r = recv(fd, buf, sizeof buf, 0);
    close(fd);
    if (r < 4) return -1;
    char dbg[200];
    *mask = btcaps_parse(buf, r, dbg, sizeof dbg);
    L("bt : capacites du casque : masque %02x %s", *mask, dbg);
    return *mask ? 0 : -1;
}
static void *worker(void *arg)
{
    (void)arg;
    for (int t = 0; t < 3; t++) {
        char mac[18];
        pthread_mutex_lock(&mx);
        snprintf(mac, sizeof mac, "%s", want);
        pthread_mutex_unlock(&mx);
        if (!mac[0]) break;
        unsigned m = 0;
        if (query(mac, &m) == 0) {
            pthread_mutex_lock(&mx);
            if (!strcmp(mac, want)) { snprintf(have_mac, sizeof have_mac, "%s", mac); have_mask = m; have = 1; }
            pthread_mutex_unlock(&mx);
            break;
        }
        sleep(3);
    }
    pthread_mutex_lock(&mx);
    running = 0;
    pthread_mutex_unlock(&mx);
    return NULL;
}
void btcaps_want(const char *mac)
{
    pthread_mutex_lock(&mx);
    if (strcmp(want, mac)) { snprintf(want, sizeof want, "%s", mac); have = 0; runs = 0; }
    int go = want[0] && !have && !running && runs < 3 && strcmp(want, "TEST");
    if (go) { running = 1; runs++; }
    pthread_mutex_unlock(&mx);
    if (!go) return;
    pthread_t t;
    pthread_attr_t at;
    pthread_attr_init(&at);
    pthread_attr_setdetachstate(&at, PTHREAD_CREATE_DETACHED);
    pthread_attr_setstacksize(&at, 64 * 1024);
    if (pthread_create(&t, &at, worker, NULL)) { pthread_mutex_lock(&mx); running = 0; pthread_mutex_unlock(&mx); }
    pthread_attr_destroy(&at);
}
int btcaps_get(const char *mac, unsigned *mask)
{
    pthread_mutex_lock(&mx);
    int ok = have && !strcmp(have_mac, mac);
    if (ok) *mask = have_mask;
    pthread_mutex_unlock(&mx);
    return ok;
}
void btcaps_fake(unsigned mask)                  /* banc d'essai : pour l'appareil voulu */
{
    pthread_mutex_lock(&mx);
    snprintf(have_mac, sizeof have_mac, "%s", want);
    have_mask = mask;
    have = mask != 0;
    runs = 3;
    pthread_mutex_unlock(&mx);
}
