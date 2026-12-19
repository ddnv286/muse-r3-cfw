/* btbus.h: real state of the Bluetooth audio stream, read on the system D-Bus (BlueZ 4, org.bluez.AudioSink).
 * The Connected property of a device only tells about the radio link, which can exist without any audio stream (refused key). */
#ifndef BTBUS_H
#define BTBUS_H
#include <stddef.h>

enum { SINK_UNKNOWN = -1, SINK_NONE, SINK_PENDING, SINK_UP };

int  btbus_sink(const char *mac);       /* one-off question (300 ms at most per exchange); SINK_* */
int  btbus_sink_text(const char *mac, char *out, size_t cap);      /* same, with the word of the service ("connected", "playing"...) */
int  btbus_volume(const char *mac, int up);                          /* one step on the headset itself; 0 sent, 1 refused, -1 no service */
int  btbus_volume_set(const char *mac, int v);                       /* same, level 0 to 127; refused if bluetoothd was not corrected (btfreq.c) */
void btbus_watch_start(void);           /* subscribes to the state changes of the audio streams */
int  btbus_player(void);                /* 1: this player is declared to bluetoothd (done by btbus_watch_start) */
void btbus_player_state(int playing);   /* to call often: tells the headset when it changes */
int  btbus_watch_fd(void);              /* to watch with poll; -1 if not subscribed */
int  btbus_watch_poll(void);            /* reads what is waiting; 1 if an audio stream changed state */
#endif
