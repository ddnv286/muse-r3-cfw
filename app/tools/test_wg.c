/* test bench of the tunnel: test_wg <conf> <host> <port> <path> [times] [state]; shows neither key nor address of the WireGuard server */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>
#include <sys/socket.h>
#include "wg.h"
static double now(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return t.tv_sec + t.tv_nsec / 1e9; }
int main(int argc, char **argv)
{
    if (argc < 5) return 2;
    int r = wg_start(argv[1], argc > 6 ? argv[6] : NULL);
    if (r) { printf("wg_start : %d\n", r); return 1; }
    int bad = 0;
    for (int k = 0, n = argc > 5 ? atoi(argv[5]) : 1; k < n; k++) {
        double t0 = now();
        int fd = wg_connect(argv[2], argv[3], 15000, NULL);
        if (fd < 0) { wg_count_t c; wg_count(&c); printf("connexion %d : echec apres %.1f s (etat %d, motif %d, demandes %d, reponses %d)\n", k, now() - t0, wg_state(), wg_why(), c.sent, c.answers); bad++; continue; }
        double t1 = now();
        char q[512], b[8192];
        int l = snprintf(q, sizeof q, "GET %s HTTP/1.1\r\nHost: %s:%s\r\nConnection: close\r\n\r\n", argv[4], argv[2], argv[3]);
        if (send(fd, q, l, MSG_NOSIGNAL) != l) { printf("envoi rate\n"); close(fd); bad++; continue; }
        long total = 0; ssize_t got; char first[64] = "";
        while ((got = recv(fd, b, sizeof b, 0)) > 0) {
            if (!total) { snprintf(first, sizeof first, "%.*s", (int)(got < 40 ? got : 40), b); first[strcspn(first, "\r\n")] = 0; }
            total += got;
        }
        double t2 = now();
        printf("connexion %d : ouverte en %.2f s ; %s ; %ld octets en %.2f s (%.0f ko/s)\n", k, t1 - t0, first, total, t2 - t1,
               total / 1024.0 / (t2 - t1 > 0.001 ? t2 - t1 : 0.001));
        close(fd);
        if (getenv("WG_BASCULE")) {                 /* turns off and on again between two connections, like the setting */
            wg_stop(); sleep(1);
            if (wg_start(argv[1], argc > 6 ? argv[6] : NULL)) { printf("relance ratee\n"); return 1; }
        }
    }
    wg_stop();
    return bad != 0;
}
