/* btcaps.h: A2DP codecs accepted by the connected headphones, asked to bluetoothd (BlueZ 4 audio socket, read only).
 * Same request as the one of the ALSA module when the stream opens (BT_GET_CAPABILITIES, without automatic connection).
 * RAPPORT §37 and §83. Format of audio/ipc.h of BlueZ 4.101, read with a real device: type = 2 x A2DP codec + 1 (receiver
 * side): 0x01 SBC, 0x03 MPEG-1/2, 0x05 AAC; the HiBy module adds 0x09 (other vendor codecs), 0x0b aptX and
 * 0x0d LDAC; "configured" marks the codec of the link. */
#ifndef BTCAPS_H
#define BTCAPS_H
#include <stddef.h>
#include <stdint.h>

/* returned bits: 1 << BTC_x (app.h). SBC is mandatory for all A2DP headphones. */
#define BTCAPS_OTHER (1u << 8)              /* an unrecognized codec is announced: do not grey out aptX or LDAC */
/* 0: unreadable answer; act: codec configured on the link (BTC_x, 0 = unknown); dbg: one line of details (without address) */
unsigned btcaps_parse(const uint8_t *b, long n, int *act, char *dbg, size_t dn);
void btcaps_want(const char *mac);          /* the connected device changed (empty mac: none any more); starts the read if needed */
int  btcaps_get(const char *mac, unsigned *mask, int *act);   /* 1: read done for this device; 0: in progress, failed or another device */
void btcaps_refresh(void);                  /* reads again (the configured codec may change during the link) */
int  btcaps_changed(void);                  /* 1 once if a read gave a different result */
void btcaps_fake(unsigned v);               /* test bench: mask + (active codec << 16) for the current device */
#endif
