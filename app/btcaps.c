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

/* codec_capabilities_t de BlueZ 4 : type = 2 x codec + 1 pour un recepteur. Releves du 2026-12-13 (RAPPORT §87), chaque
 * correspondance verifiee en imposant le codec : 0x01 SBC, 0x05 AAC, 0x0b aptX, 0x0d LDAC. 0x09 : autre codec de fabricant
 * (un octet, identifiant fabricant 32 bits, codec 16 bits, petit-boutiste) : aptX HD, aptX LL, absents du menu. */
unsigned btcaps_parse(const uint8_t *b, long n, int *act, char *dbg, size_t dn)
{
    unsigned mask = 0;
    int ent = 0;
    size_t used = 0;
    if (act) *act = 0;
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
        int k = 0;
        if (c.type == 0x01) { k = BTC_SBC; nm = "SBC"; }
        else if (c.type == 0x05) { k = BTC_AAC; nm = "AAC"; }
        else if (c.type == 0x0b) { k = BTC_APTX; nm = "aptX"; }
        else if (c.type == 0x0d) { k = BTC_LDAC; nm = "LDAC"; }
        else if (c.type == 0x03) nm = "MP3";
        else if (c.type == 0x09 && dl >= 7) {
            uint32_t vid = d[1] | d[2] << 8 | d[3] << 16 | (uint32_t)d[4] << 24;
            unsigned cid = d[5] | d[6] << 8;
            nm = vid == 0xd7 && cid == 0x24 ? "aptX-HD" : (vid == 0xd7 || vid == 0x0a) && cid == 0x02 ? "aptX-LL" : "autre";
        } else mask |= BTCAPS_OTHER;
        if (k) mask |= 1u << k;
        if (k && c.configured && act) *act = k;
        if (dbg && dn > used + 40) {
            used += snprintf(dbg + used, dn - used, "%s%s%s:type=%02x:", ent ? " " : "", nm, c.configured ? "*" : "", c.type);
            for (size_t i = 0; i < dl && i < 10; i++) used += snprintf(dbg + used, dn - used, "%02x", d[i]);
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
static int have_act, changed;
static int running, have, runs;                /* runs : lectures lancees pour l'appareil actuel (3 au plus tant qu'aucune n'aboutit) */

static int query(const char *mac, unsigned *mask, int *act, char *dbg, size_t dn)
{
    int fd = socket(AF_UNIX, SOCK_STREAM, 0);
    if (fd < 0) { snprintf(dbg, dn, "pas de socket"); return -1; }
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
    if (r < 4) { snprintf(dbg, dn, "pas de reponse de bluetoothd"); return -1; }
    *mask = btcaps_parse(buf, r, act, dbg, dn);
    return *mask ? 0 : -1;
}
static void store(const char *mac, unsigned mask, int act, const char *dbg)      /* mx tenu */
{
    if (have && !strcmp(have_mac, mac) && have_mask == mask && have_act == act) return;
    snprintf(have_mac, sizeof have_mac, "%s", mac);
    have_mask = mask; have_act = act; have = 1; changed = 1;
    L("bt : capacites du casque : masque %02x %s", mask, dbg);
}
static void *worker(void *arg)
{
    (void)arg;
    for (int t = 0; t < 3; t++) {
        char mac[18], dbg[320] = "";
        pthread_mutex_lock(&mx);
        snprintf(mac, sizeof mac, "%s", want);
        int known = have;
        pthread_mutex_unlock(&mx);
        if (!mac[0]) break;
        unsigned m = 0;
        int act = 0;
        if (query(mac, &m, &act, dbg, sizeof dbg) == 0) {
            pthread_mutex_lock(&mx);
            if (!strcmp(mac, want)) store(mac, m, act, dbg);
            pthread_mutex_unlock(&mx);
            break;
        }
        if (known) break;                                        /* simple relecture : garder le resultat precedent */
        if (t == 2) L("bt : capacites du casque illisibles (%s)", dbg);
        sleep(3);
    }
    pthread_mutex_lock(&mx);
    running = 0;
    pthread_mutex_unlock(&mx);
    return NULL;
}
static void start(void)                        /* running deja pose a 1 */
{
    pthread_t t;
    pthread_attr_t at;
    pthread_attr_init(&at);
    pthread_attr_setdetachstate(&at, PTHREAD_CREATE_DETACHED);
    pthread_attr_setstacksize(&at, 64 * 1024);
    if (pthread_create(&t, &at, worker, NULL)) { pthread_mutex_lock(&mx); running = 0; pthread_mutex_unlock(&mx); }
    pthread_attr_destroy(&at);
}
void btcaps_want(const char *mac)
{
    pthread_mutex_lock(&mx);
    if (strcmp(want, mac)) { snprintf(want, sizeof want, "%s", mac); have = 0; runs = 0; }
    int go = want[0] && !have && !running && runs < 3 && strcmp(want, "TEST");
    if (go) { running = 1; runs++; }
    pthread_mutex_unlock(&mx);
    if (go) start();
}
void btcaps_refresh(void)
{
    pthread_mutex_lock(&mx);
    int go = want[0] && have && !running && strcmp(want, "TEST");
    if (go) running = 1;
    pthread_mutex_unlock(&mx);
    if (go) start();
}
int btcaps_changed(void)
{
    pthread_mutex_lock(&mx);
    int c = changed;
    changed = 0;
    pthread_mutex_unlock(&mx);
    return c;
}
int btcaps_get(const char *mac, unsigned *mask, int *act)
{
    pthread_mutex_lock(&mx);
    int ok = have && !strcmp(have_mac, mac);
    if (ok) { *mask = have_mask; *act = have_act; }
    pthread_mutex_unlock(&mx);
    return ok;
}
void btcaps_fake(unsigned v)                     /* banc d'essai : pour l'appareil voulu */
{
    pthread_mutex_lock(&mx);
    snprintf(have_mac, sizeof have_mac, "%s", want);
    have_mask = v & 0xffff;
    have_act = v >> 16;
    have = have_mask != 0;
    changed = 1;
    runs = 3;
    pthread_mutex_unlock(&mx);
}
