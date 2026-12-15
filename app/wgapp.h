/* wgapp.h: "WireGuard" setting (tunnel reserved for Navidrome), file wireguard.conf on the SD card */
#ifndef WGAPP_H
#define WGAPP_H
void wgapp_init(int on);        /* at launch, with the saved setting */
int  wgapp_set(int on);         /* 0 ok, -1 no file, -2 unreadable */
int  wgapp_on(void);
int  wgapp_error(void);         /* last startup failure (0: none) */
#endif
