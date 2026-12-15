/* btlow.h: copy of the original Bluetooth module with a lower AAC bitrate (experimental option). */
#ifndef BTLOW_H
#define BTLOW_H
#include <stddef.h>

#define BTLOW_SRC "/usr/lib/alsa-lib/libasound_module_pcm_bluetooth.so"
#define BTMOD_CONF_ORIG "/etc/bluetooth/audio.conf"
#define BTMOD_CONF "/tmp/hibyui_home/bt.conf"

int btlow_available(const char *src);              /* 1: the module is the one we know how to modify */
void btmod_path(int low, int conf, char *out, size_t n);   /* path of the copy for low (lower bitrate) and conf (our own configuration file) */
int btmod_make(const char *src, const char *dst, int low, int conf);   /* 0: modified copy ready */

#endif
