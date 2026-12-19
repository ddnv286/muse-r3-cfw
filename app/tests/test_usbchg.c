/* test_usbchg.c: USB cable, charge-only mode, remaining time (make test-host) */
#include <stdio.h>
#include "batgauge.h"
#include "usbchg.h"

static int checks, fails;
#define CHECK(c) do { checks++; if (!(c)) { fails++; printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); } } while (0)

static void feed(batleft_t *b, double *t, double secs, int ma, int cable)
{
    for (double e = 0; e < secs; e += 30) { *t += 30; batleft_feed(b, *t, ma, cable); }
}
int main(void)
{
    /* the cable is there: charger, or a computer that enumerated the port (the charger may say otherwise for a moment) */
    CHECK(usbchg_cable(1, 0, "DISCONNECTED") && usbchg_cable(0, 1, "") && usbchg_cable(0, 0, "CONFIGURED"));
    CHECK(!usbchg_cable(0, 0, "DISCONNECTED") && !usbchg_cable(0, 0, "CONNECTED") && !usbchg_cable(0, 0, NULL));

    /* charge-only mode: only when the cable itself turned the device on */
    CHECK(usbchg_charge_start(1, 0, "user_power_off", 1) && usbchg_charge_start(1, 0, "auto_off", 1));
    CHECK(usbchg_charge_start(1, 0, NULL, 1) && usbchg_charge_start(1, 0, "", 1));   /* nothing saved, or HiBy ran in between */
    CHECK(!usbchg_charge_start(1, 0, "auto_off", 0));                               /* cable already gone */
    CHECK(!usbchg_charge_start(0, 0, "auto_off", 1));                               /* turned on by the button */
    CHECK(!usbchg_charge_start(1, 1, "auto_off", 1));                               /* same boot: the interface restarted */
    CHECK(!usbchg_charge_start(1, 0, "reboot", 1) && !usbchg_charge_start(1, 0, "firmware_update", 1) && !usbchg_charge_start(1, 0, "switch_to_hiby", 1));

    /* charge mode, cable pulled out: off after 2 s, not on a flicker */
    CHECK(!usbchg_unplug_off(0, 100) && !usbchg_unplug_off(100, 101.5) && usbchg_unplug_off(100, 102));

    /* turned off with the cable in: charge mode rather than off, or nothing could light the charge light. Not from charge mode itself */
    CHECK(usbchg_off_to_charge(1, 0, 1) && !usbchg_off_to_charge(1, 0, 0) && !usbchg_off_to_charge(1, 1, 1) && !usbchg_off_to_charge(0, 0, 1));

    /* charge light: red while it charges, green once full; the pause of the charger before "full" changes nothing */
    CHECK(usbchg_light(BG_CHARGING, -1) == LIGHT_RED && usbchg_light(BG_CHARGING, LIGHT_OFF) == LIGHT_RED);
    CHECK(usbchg_light(BG_HOLD, LIGHT_RED) == LIGHT_RED && usbchg_light(BG_HOLD, -1) == LIGHT_OFF && usbchg_light(BG_HOLD, LIGHT_OFF) == LIGHT_OFF);
    CHECK(usbchg_light(BG_FULL, LIGHT_RED) == LIGHT_GREEN && usbchg_light(BG_FULL, LIGHT_OFF) == LIGHT_GREEN && usbchg_light(BG_FULL, LIGHT_GREEN) == LIGHT_GREEN);
    CHECK(usbchg_light(BG_CHARGING, LIGHT_GREEN) == LIGHT_RED);                                                   /* the charger tops it up */
    CHECK(usbchg_light(BG_DISCHARGING, LIGHT_RED) == LIGHT_OFF && usbchg_light(BG_DISCHARGING, LIGHT_GREEN) == LIGHT_OFF);   /* cable out */
    CHECK(LIGHT_RED == 6 && LIGHT_GREEN == 3);                                                                    /* numbers of the original kernel */

    /* remaining time */
    batleft_t b = {0};
    double t = 1000;
    CHECK(batleft_min(&b, 60) < 0);
    feed(&b, &t, 240, -75, 0);
    CHECK(batleft_min(&b, 60) < 0);                                                /* less than 5 min of measures: nothing shown */
    feed(&b, &t, 600, -75, 0);
    int m = batleft_min(&b, 60);
    CHECK(m >= 470 && m <= 490);                                                   /* 600 mAh at 75 mA: 8 h */
    CHECK(batleft_min(&b, 0) == 0 && batleft_min(&b, -1) < 0);
    t += 3600; batleft_feed(&b, t, -75, 0);                                        /* deep sleep: the gap is not a measure */
    CHECK(batleft_min(&b, 60) == m);
    feed(&b, &t, 1200, -150, 0);                                                   /* wired output instead of Bluetooth */
    int m2 = batleft_min(&b, 60);
    CHECK(m2 < m && m2 >= 240 && m2 <= 300);
    feed(&b, &t, 60, 180, 1);                                                      /* plugged in: everything starts again */
    CHECK(batleft_min(&b, 60) < 0);
    feed(&b, &t, 60, 0, 0);                                                        /* nothing read: no measure */
    CHECK(batleft_min(&b, 60) < 0);
    feed(&b, &t, 600, -2, 0);                                                      /* almost nothing drawn: no absurd figure */
    CHECK(batleft_min(&b, 100) < 0);
    batleft_t c = {0}; double tc = 0;
    feed(&c, &tc, 900, -10, 0);
    CHECK(batleft_min(&c, 100) == 99 * 60);                                        /* at most 99 h */
    printf("test_usbchg : %d checks, %d failures\n", checks, fails);
    return fails != 0;
}
