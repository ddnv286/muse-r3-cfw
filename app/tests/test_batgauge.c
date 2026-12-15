/* test_batgauge.c: host test of batgauge.c (make test-host) */
#include "batgauge.h"
#include "battery_log.h"
#include <stdio.h>
#include <stdlib.h>

static int fails;
#define CHECK(c, m) do { if (!(c)) { fails++; printf("FAILED l.%d: %s\n", __LINE__, m); } } while (0)
#define N ((int)(sizeof LOG / sizeof *LOG))

int main(void)
{
    /* tables: no step back */
    for (int c = 0; c < 2; c++)
        for (int mv = 3000; mv < 4400; mv++) CHECK(batgauge_level(mv, c) <= batgauge_level(mv + 1, c), "table goes up with the voltage");
    CHECK(batgauge_level(3300, 0) == 0 && batgauge_level(4200, 0) == 100, "ends of the table");

    /* replay of the log */
    batgauge_init(-1);
    int p = -1, was = -1, full = -1, unplug = -1, end = -1, at50 = -1, jump = 0;
    for (int i = 0; i < N; i++) {
        p = batgauge_update(LOG[i].t, LOG[i].mv, LOG[i].state, LOG[i].screen);
        if (getenv("SHOW") && i % 10 == 0) printf("%5d s  %d mV  state %d  kernel %3d %%  ours %3d %%\n", LOG[i].t, LOG[i].mv, LOG[i].state, LOG[i].kernel, p);
        if (was >= 0) {
            if (LOG[i].state == BG_DISCHARGING && LOG[i - 1].state == BG_DISCHARGING) CHECK(p <= was, "never goes up in use");
            if (LOG[i].state == BG_CHARGING) CHECK(p >= was, "never goes down while charging");
            if (abs(p - was) > jump && LOG[i].t - LOG[i - 1].t < 120) jump = abs(p - was);
        }
        if (LOG[i].state == BG_FULL) full = p;
        if (full > 0 && unplug < 0 && LOG[i].state == BG_DISCHARGING) unplug = p;
        if (unplug > 0 && at50 < 0 && p <= 50) at50 = LOG[i].t;
        was = p;
    }
    end = p;
    printf("full %d %%, unplugged %d %%, end %d %%, 50 %% after %d min, largest step %d\n", full, unplug, end, (at50 - 8400) / 60, jump);
    CHECK(full == 100 && unplug >= 99, "full charge");
    CHECK(end >= 8 && end <= 13, "3.63 V is nearly empty, the kernel said 48 %");
    CHECK(jump <= 2, "no jump from one minute to the next");

    /* restart: the level shown before comes back; charged or emptied meanwhile: the voltage wins */
    batgauge_init(40); CHECK(batgauge_update(10, 3730, BG_DISCHARGING, 1) == 40, "restart: same level");
    batgauge_init(40); CHECK(batgauge_update(10, 4050, BG_DISCHARGING, 0) > 80, "charged while off");
    batgauge_init(90); CHECK(batgauge_update(10, 3640, BG_DISCHARGING, 0) < 20, "emptied while off");
    batgauge_init(-1); CHECK(batgauge_update(10, 0, BG_DISCHARGING, 0) == -1, "no voltage yet");
    batgauge_init(-1); CHECK(batgauge_update(10, 4190, BG_FULL, 0) == 100, "started full on the charger");
    /* failed reading and cable without charge: nothing moves */
    batgauge_init(50); batgauge_update(10, 3776, BG_DISCHARGING, 0);
    CHECK(batgauge_update(40, 0, BG_DISCHARGING, 0) == 50 && batgauge_update(70, 3850, BG_HOLD, 0) == 50, "held");
    /* a short load peak does not eat the level */
    batgauge_init(50); double t = 10; batgauge_update(t, 3788, BG_DISCHARGING, 0);
    p = batgauge_update(t += 30, 3700, BG_DISCHARGING, 0); for (int i = 0; i < 20; i++) p = batgauge_update(t += 30, 3788, BG_DISCHARGING, 0);
    CHECK(p >= 48, "short load peak");
    /* heavy drain down to the shutdown voltage */
    for (int mv = 3776; mv > 3340; mv -= 4) p = batgauge_update(t += 30, mv, BG_DISCHARGING, 0);
    for (int i = 0; i < 20; i++) p = batgauge_update(t += 30, 3345, BG_DISCHARGING, 0);
    CHECK(p == 0, "empty at the shutdown voltage");
    printf("test_batgauge: %d failure(s)\n", fails);
    return fails != 0;
}
