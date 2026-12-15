/* web.h: minimal HTTP client (HTTP/1.0, TLS through Mbed TLS). Blocking: to be called only outside the interface and audio threads. */
#ifndef WEB_H
#define WEB_H
#include <stddef.h>

#define WEB_UA "MUSE-R3/0.1"              /* identifiable, without personal data */

typedef struct web web_t;
typedef struct {
    int status, metaint;                /* metaint: ICY metadata every n bytes (0: none) */
    long long length;                   /* -1 if unknown (live) */
    char type[48];
} webresp_t;

/* cancellation from another thread: web_abort() closes the current connection of a token, the blocking calls fail */
typedef struct { volatile int stop; int fd; } webcancel_t;
void   web_cancel_init(webcancel_t *c);
void   web_abort(webcancel_t *c);

/* optional routing of the connections (WireGuard tunnel): descriptor, -1 failure, WEB_DIRECT for an ordinary connection */
#define WEB_DIRECT (-2)
extern int (*web_route)(const char *host, const char *port, int timeout_ms, const volatile int *stop);

web_t *web_open(const char *url, long long from, int icy, webresp_t *r, webcancel_t *c);   /* follows the redirects; NULL on failure */
const char *web_url(const web_t *w);                        /* final address, after redirects (may be "") */
int    web_read(web_t *w, void *buf, int n);                /* >0 bytes, 0 end, <0 error or timeout */
void   web_close(web_t *w);
/* reserve before a radio starts and buffer size of an online track, in seconds ("Network buffer" setting, 1 to 30) */
void net_buffer_set(int secs);
int  net_buffer_get(void);
/* listening has priority over file downloads (without a lock: may be called from the audio thread) */
void web_hold(int ms);                  /* playback is short of data: the downloads wait */
void web_live(int ms);                  /* a live listening is in progress: their rate is limited */
int  web_held(void);
int  web_is_live(void);
/* downloads a whole document (malloc, ended by a zero); NULL on failure or if larger than max */
unsigned char *web_get(const char *url, size_t max, size_t *len, webcancel_t *c);
/* SOAP request (UPnP): POST of an XML body, whole answer (same rules as web_get); no TLS needed on the local network */
unsigned char *web_post(const char *url, const char *soap_action, const char *body, size_t max, size_t *len, webcancel_t *c);
int web_last_status(void);          /* last HTTP answer read by this thread: 0 if none (connection failed) */
#endif
