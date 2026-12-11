/* btbus.h : etat reel du flux audio Bluetooth, lu sur le bus D-Bus systeme (BlueZ 4, org.bluez.AudioSink).
 * La propriete Connected d'un appareil ne dit que le lien radio, qui peut exister sans aucun flux audio (cle refusee). */
#ifndef BTBUS_H
#define BTBUS_H

enum { SINK_UNKNOWN = -1, SINK_NONE, SINK_PENDING, SINK_UP };

int  btbus_sink(const char *mac);       /* question ponctuelle (300 ms au plus par echange) ; SINK_* */
void btbus_watch_start(void);           /* s'abonne aux changements d'etat des flux audio */
int  btbus_watch_fd(void);              /* a surveiller avec poll ; -1 si pas d'abonnement */
int  btbus_watch_poll(void);            /* lit ce qui attend ; 1 si un flux audio a change d'etat */
#endif
