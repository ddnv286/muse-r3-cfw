/* btdiag.h: Bluetooth log on the card: R3_RESCUE/Diagnostics/bluetooth.log, only if the folder exists.
 * The normal log is in RAM and is lost at power off. While a headset is the output, one line every 10 s tells how far the sound goes:
 * level sent to aplay, messages of aplay, state of the stream, data sent by the radio. Device addresses are masked. */
#ifndef BTDIAG_H
#define BTDIAG_H
#include <stddef.h>
#include <time.h>

typedef struct {
    unsigned acl_tx, acl_rx, sco_tx, sco_rx, err_tx, byte_tx;      /* counters of the Bluetooth adapter since it was started */
} bthci_t;

void btdiag_mask(char *s);                         /* AA:BB:CC:DD:EE:FF or AA_BB_... -> xx (in place) */
int  btdiag_wants(const char *fmt);                /* 1: this message of the normal log is about Bluetooth */
void btdiag_add(const char *msg);                  /* any thread: queued in memory, never touches the card */
void btdiag_flush(const char *dir, time_t now);    /* main thread: writes the queue to the card */
int  btdiag_hci(bthci_t *o);                       /* 0 if the counters were read */
int  btdiag_db(int peak);                          /* peak of 16-bit samples -> dBFS, -99 for silence */
#endif
