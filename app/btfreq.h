/* btfreq.h: sample rate agreed with the headphones.
 * The HiBy audio driver only encodes SBC and AAC at 44.1 kHz, but bluetoothd tells the headphones that the player accepts every rate.
 * Headphones that connect by themselves may then choose 48 kHz, and bluetoothd keeps that choice when the driver asks for 44.1 kHz:
 * the music is heard 8.8 % too fast, with a gap every few seconds.
 * The running bluetoothd is corrected in memory before the adapter is turned on; no file is modified. */
#ifndef BTFREQ_H
#define BTFREQ_H
#include <stddef.h>
#include <stdint.h>

enum { BTF_NONE = -1, BTF_OTHER = -2, BTF_FAIL = -3 };   /* bluetoothd not running / not the expected version / memory not writable */
int  btfreq_fix(void);                                   /* 0: announces 44.1 kHz only (also if already done), else BTF_* */
int  btfreq_apply(int fd, uint64_t base);                /* same on an open /proc/<pid>/mem (separate for the tests) */
int  btfreq_base(const char *maps, uint64_t *base);      /* text of /proc/<pid>/maps -> address of the start of the program; 0 ok */

/* codec and rate really agreed at the connection, for the Bluetooth log */
int  btfreq_parse(const uint8_t *p, size_t n, char *out, size_t cap);   /* HCI packet -> text if it sets the configuration of a stream; 0 otherwise */
int  btfreq_level(const uint8_t *p, size_t n);           /* HCI packet -> volume told or just set by the headset (0 to 127), -1 otherwise */
int  btfreq_avrcp(const uint8_t *p, size_t n, int in, char *out, size_t cap);    /* HCI packet (in: from the headset) -> text of a button or of its answer, of an event asked for, of the answer to a volume that was set; 0 otherwise */
int  btfreq_filter(int fd);                              /* lets through only the packets that the functions above can read */
int  btfreq_volume(void);                                /* last volume told by the headset, -1 if it never did */
int  btfreq_volume_end(int v, int up, int last_v, int last_up, unsigned ms);      /* 1: already at the maximum (up) or minimum; last_*: level and direction at the key before, ms earlier */
int  btfreq_volume_new(void);                            /* 1 once after a change */
void btfreq_volume_forget(void);                         /* headset gone */
void btfreq_watch(int on);
void btfreq_poll(void);
#endif
