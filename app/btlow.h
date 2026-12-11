/* btlow.h : copie du module Bluetooth d'origine avec un debit AAC reduit (option experimentale). */
#ifndef BTLOW_H
#define BTLOW_H
#include <stddef.h>

#define BTLOW_SRC "/usr/lib/alsa-lib/libasound_module_pcm_bluetooth.so"
#define BTMOD_CONF_ORIG "/etc/bluetooth/audio.conf"
#define BTMOD_CONF "/tmp/hibyui_home/bt.conf"

int btlow_available(const char *src);              /* 1 : le module est celui qu'on sait modifier */
void btmod_path(int low, int conf, char *out, size_t n);   /* chemin de la copie pour low (debit reduit) et conf (fichier de configuration a nous) */
int btmod_make(const char *src, const char *dst, int low, int conf);   /* 0 : copie modifiee prete */

#endif
