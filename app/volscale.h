/* volscale.h: 0..100 volume scale of the original HiBy player ("VOLUMES" table of /usr/resource/ot_devices.json, R3 3.7).
 * DAC attenuation: 0 = maximum, 255 = silence, steps of 0.5 dB. */
#ifndef VOLSCALE_H
#define VOLSCALE_H
enum { VG_LOW, VG_MID, VG_HIGH, VG_N };          /* gain of the HiBy player: LDB, MDB, HDB */
int vs_att(int gain, int pct);                   /* % -> attenuation, without a cap */
int vs_floor(int gain, int cap);                 /* lowest attenuation allowed by the scale and the cap */
int vs_max(int gain, int cap);                   /* highest useful % below the cap (0 if the cap is silence) */
int vs_att_cap(int gain, int pct, int cap);      /* % -> attenuation, cap applied */
int vs_pct(int gain, int att, int cap);          /* attenuation -> nearest %, 0..vs_max() */
int vs_step(int gain, int att, int cap, int n);  /* n steps of 1 % (positive: louder) */
/* Bluetooth: same scale at "high" gain, 100 % = full digital level. att - cap = 0.5 dB steps below full level */
int vs_bt_att(int pct, int cap);
int vs_bt_pct(int att, int cap);
int vs_bt_step(int att, int cap, int n);
#endif
