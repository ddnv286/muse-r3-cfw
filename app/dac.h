/* dac.h : mode DAC USB (le R3 joue ce que l'ordinateur lui envoie par /dev/uac_sa). RAPPORT §39. */
#ifndef DAC_H
#define DAC_H
typedef struct { int running, streaming, rate, bits, fmt, xruns; } dacst_t;
int  dac_start(void);                  /* bascule le port en uac_sa et lance le fil ; 0 ok */
void dac_stop(void);                   /* arrete, coupe le son, remet le port en stockage */
void dac_status(dacst_t *s);
#endif
