/* wg.h: WireGuard tunnel reserved for the connections of the application (RAPPORT §91). No network interface: the
 * TCP/IP stack is in the program (lwIP), nothing changes for the rest of the device and no port is opened. */
#ifndef WG_H
#define WG_H

enum { WG_OFF, WG_IDLE, WG_WAIT, WG_UP };       /* off, ready, waiting for the server, tunnel established */

/* reads the configuration file (wg-quick format); state: memory of the last timestamp sent. 0, -1 no file, -2 unreadable */
int wg_start(const char *conf, const char *state);
void wg_stop(void);
int wg_state(void);
/* why the last connection failed (reset by a success) */
enum { WG_NO_WHY, WG_SILENT, WG_REFUSED, WG_UP_MUTE };
typedef struct { int sent, answers, data, send_err; } wg_count_t;   /* since the start of the current handshake */
int wg_why(void);
void wg_count(wg_count_t *c);
/* opens a TCP connection to host:port through the tunnel: descriptor usable like a socket, or -1.
 * stop (optional): abort requested by the caller */
int wg_connect(const char *host, const char *port, int timeout_ms, const volatile int *stop);

#endif
