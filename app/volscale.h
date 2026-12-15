/* volscale.h : echelle de volume 0..100 du lecteur HiBy d'origine (table « VOLUMES » de /usr/resource/ot_devices.json, R3 3.7).
 * Attenuation du DAC : 0 = maximum, 255 = silence, pas de 0,5 dB. */
#ifndef VOLSCALE_H
#define VOLSCALE_H
enum { VG_LOW, VG_MID, VG_HIGH, VG_N };          /* gain du lecteur HiBy : LDB, MDB, HDB */
int vs_att(int gain, int pct);                   /* % -> attenuation, sans plafond */
int vs_floor(int gain, int cap);                 /* attenuation la plus faible permise par l'echelle et le plafond */
int vs_max(int gain, int cap);                   /* plus haut % utile sous le plafond (0 si le plafond est le silence) */
int vs_att_cap(int gain, int pct, int cap);      /* % -> attenuation, plafond applique */
int vs_pct(int gain, int att, int cap);          /* attenuation -> % le plus proche, 0..vs_max() */
int vs_step(int gain, int att, int cap, int n);  /* n crans de 1 % (positif : plus fort) */
#endif
