/* usbchg.h: USB cable, charge-only mode and remaining battery time. Rules without the system: tested by tests/test_usbchg.c (make test-host) */
#ifndef USBCHG_H
#define USBCHG_H
#include <string.h>
#include "batgauge.h"

#define BAT_MAH 1020                     /* measured on the full discharge of 2026-12-19, with the current sensor of the power chip */
#define BATLEFT_TAU 600.0                /* seconds: the mean current follows a change of use (screen, output) in about 10 minutes */

/* a computer that enumerated the port proves that the cable is there, even if the charger says otherwise for a moment */
static inline int usbchg_cable(int usb_online, int ac_online, const char *usb_state)
{
    return usb_online || ac_online || (usb_state && !strcmp(usb_state, "CONFIGURED"));
}
/* charge-only mode, like the original firmware: the power chip says the cable turned the device on, it is a new boot
 * (not the interface restarted), the previous run did not end with a reboot or an update (the chip keeps its source
 * through those), and the cable is still there. prev: how the previous run stopped, NULL if unknown */
static inline int usbchg_charge_start(int src_usb, int same_boot, const char *prev, int cable)
{
    if (!src_usb || same_boot || !cable) return 0;
    return !prev || (strcmp(prev, "reboot") && strcmp(prev, "firmware_update") && strcmp(prev, "switch_to_hiby"));
}
/* turned off (menu or automatic) with the cable in: the interface goes to charge-only mode instead. Really off, the chip still charges, but
 * the light has nobody left to drive it. Not from charge-only mode itself, which only turns off without a cable */
static inline int usbchg_off_to_charge(int off, int in_charge, int cable) { return off && !in_charge && cable; }
/* patterns of the light (LP5562, table of the original kernel): 1 dim blue-green, set by the kernel at startup; 6 red, rising and falling,
 * the one of the original firmware while charging; 3 steady green */
enum { LIGHT_OFF = 0, LIGHT_GREEN = 3, LIGHT_RED = 6 };
/* light in charge-only mode. state: BG_* (batgauge.h); now: pattern set before, -1 none */
static inline int usbchg_light(int state, int now)
{
    return state == BG_CHARGING ? LIGHT_RED : state == BG_FULL ? LIGHT_GREEN : state == BG_HOLD && now >= 0 ? now : LIGHT_OFF;
}
/* charge-only mode: off once the cable has been gone for 2 s (a flicker of the charger does not count) */
static inline int usbchg_unplug_off(double gone_since, double now)
{
    return gone_since > 0 && now - gone_since >= 2.0;
}

/* remaining time: mean current drawn on battery, from the measures of the power chip */
typedef struct { double avg, t, run; } batleft_t;           /* avg: mA drawn; t: last measure; run: seconds measured without cable */
static inline void batleft_feed(batleft_t *b, double t, int ma, int cable)
{
    double dt = b->t > 0 ? t - b->t : 0;
    b->t = t;
    if (cable) { b->avg = 0; b->run = 0; return; }
    if (ma >= 0 || dt <= 0 || dt > 300) return;             /* nothing drawn, or a gap (deep sleep, device off): not a measure */
    if (b->run <= 0) b->avg = -ma;
    else b->avg += dt / (BATLEFT_TAU + dt) * (-ma - b->avg);
    b->run += dt;
}
/* minutes left at this use, -1 if not known yet (less than 5 minutes of measures, or almost nothing drawn) */
static inline int batleft_min(const batleft_t *b, int pct)
{
    if (pct < 0 || b->run < 300 || b->avg < 5) return -1;
    double m = pct * (BAT_MAH / 100.0) / b->avg * 60;
    return m > 99 * 60 ? 99 * 60 : (int)(m + 0.5);
}
#endif
