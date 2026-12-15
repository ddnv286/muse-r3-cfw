/* hang.h: passive watchdog. If the interface or the audio engine stops turning, a record is added to
 * R3_RESCUE/Diagnostics/hang.log on the card (the normal log is in RAM and disappears at restart). It stops nothing. */
#ifndef HANG_H
#define HANG_H
void hang_init(const char *log);                 /* log: log in RAM, its end is copied into the record */
void hang_ui(void);                              /* one turn of the main loop */
void hang_audio(int busy);                       /* one turn of the engine; 0: it is going to sleep until a command comes */
void hang_note(const char *what, const char *path, unsigned ms);   /* last long job of the engine */
#endif
