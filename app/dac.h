/* dac.h: USB DAC mode (the R3 plays what the computer sends through /dev/uac_sa). RAPPORT §39. */
#ifndef DAC_H
#define DAC_H
typedef struct { int running, streaming, rate, bits, fmt, xruns; } dacst_t;
int  dac_start(void);                  /* switches the port to uac_sa and starts the thread; 0 ok */
void dac_stop(void);                   /* stops, cuts the sound, puts the port back to storage */
void dac_status(dacst_t *s);
#endif
