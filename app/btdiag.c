/* btdiag.c: see btdiag.h */
#define _GNU_SOURCE
#include "btdiag.h"
#include <ctype.h>
#include <math.h>
#include <pthread.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <unistd.h>

#define NQ 96
#define LINE 420
#define SIZE_MAX_B 262144
static char q[NQ][LINE];
static unsigned qh, qn, lost;
static pthread_mutex_t mx = PTHREAD_MUTEX_INITIALIZER;

void btdiag_mask(char *s)
{
    for (size_t n = strlen(s); n >= 17; s++, n--) {
        char sep = s[2];
        if (sep != ':' && sep != '_') continue;
        int ok = 1;
        for (int i = 0; i < 17 && ok; i++) ok = i % 3 == 2 ? s[i] == sep : isxdigit((unsigned char)s[i]) != 0;
        if (ok) for (int i = 0; i < 17; i++) if (i % 3 != 2) s[i] = 'x';
    }
}
int btdiag_wants(const char *f)
{
    static const char *const P[] = {"bt ", "btcaps", "sortie audio", "sortie Bluetooth", "telecommande Bluetooth", "%s : touche", "avrcp", "veille"};
    for (unsigned i = 0; i < sizeof P / sizeof *P; i++) if (!strncmp(f, P[i], strlen(P[i]))) return 1;
    return 0;
}
void btdiag_add(const char *m)
{
    pthread_mutex_lock(&mx);
    if (qn == NQ) lost++;
    else {
        char *d = q[(qh + qn++) % NQ];
        snprintf(d, LINE, "%s", m);
        btdiag_mask(d);
        for (; *d; d++) if ((unsigned char)*d < ' ') *d = ' ';
    }
    pthread_mutex_unlock(&mx);
}
void btdiag_flush(const char *dir, time_t now)
{
    static char w[NQ][LINE];
    unsigned n, l;
    pthread_mutex_lock(&mx);
    n = qn; l = lost;
    for (unsigned i = 0; i < n; i++) memcpy(w[i], q[(qh + i) % NQ], LINE);
    qh = qn = lost = 0;
    pthread_mutex_unlock(&mx);
    struct stat st;
    if (!n || stat(dir, &st) || !S_ISDIR(st.st_mode)) return;          /* card missing or lent to the PC: nothing is written */
    char p[200], o[208], d[32] = "";
    snprintf(p, sizeof p, "%s/bluetooth.log", dir);
    snprintf(o, sizeof o, "%s.1", p);
    if (!stat(p, &st) && st.st_size > SIZE_MAX_B) rename(p, o);
    FILE *f = fopen(p, "ae");
    if (!f) return;
    struct tm tm;
    if (localtime_r(&now, &tm)) strftime(d, sizeof d, "%Y-%m-%d %H:%M:%S", &tm);
    for (unsigned i = 0; i < n; i++) fprintf(f, "%s | %s\n", d, w[i]);
    if (l) fprintf(f, "%s | %u lines lost\n", d, l);
    fclose(f);
}

/* HCIGETDEVINFO of the kernel (include/net/bluetooth/hci_sock.h), read only */
struct hci_info {
    uint16_t dev_id; char name[8]; uint8_t addr[6]; uint32_t flags; uint8_t type, features[8];
    uint32_t pkt_type, link_policy, link_mode;
    uint16_t acl_mtu, acl_pkts, sco_mtu, sco_pkts;
    uint32_t err_rx, err_tx, cmd_tx, evt_rx, acl_tx, acl_rx, sco_tx, sco_rx, byte_rx, byte_tx;
};
int btdiag_hci(bthci_t *o)
{
    struct hci_info i;
    memset(&i, 0, sizeof i);
    int fd = socket(31 /* AF_BLUETOOTH */, SOCK_RAW | SOCK_CLOEXEC, 1 /* BTPROTO_HCI */);
    if (fd < 0) return -1;
    int r = ioctl(fd, _IOR('H', 211, int), &i);
    close(fd);
    if (r < 0) return -1;
    *o = (bthci_t){i.acl_tx, i.acl_rx, i.sco_tx, i.sco_rx, i.err_tx, i.byte_tx};
    return 0;
}
int btdiag_db(int p) { return p <= 0 ? -99 : (int)lround(20.0 * log10(p / 32768.0)); }
