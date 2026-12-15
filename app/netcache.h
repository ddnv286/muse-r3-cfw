/* netcache.h: a remote file (HTTP) read in random access by a decoder (FFmpeg) while it arrives.
 * The received bytes go into a temporary file (SD card, or /data, or /tmp if small), deleted as soon as it is opened:
 * nothing is left after the stop. A thread downloads from the requested position ("Range") then fills the gaps.
 * nc_read and nc_seek block until the bytes are there (or failure): to be called only from a decoding thread. */
#ifndef NETCACHE_H
#define NETCACHE_H
#include <stdint.h>
#include "web.h"

typedef struct nc nc_t;
nc_t   *nc_open(const char *url, webcancel_t *c);        /* NULL: no answer, unknown size, or no room */
int     nc_read(void *nc, uint8_t *buf, int n);          /* bytes read, 0 at the end of the file, <0 on failure */
int64_t nc_seek(void *nc, int64_t off, int whence);      /* whence: 0 SET, 1 CUR, 2 END, 0x10000: returns the size */
void    nc_playing(nc_t *c);                             /* opening finished: running dry while reading waits for a little lead */
int     nc_failed(nc_t *c);                              /* the network let go: nothing more will come */
int     nc_done(nc_t *c);                                /* everything is received */
long long nc_size(nc_t *c);
void    nc_close(nc_t *c);
#endif
