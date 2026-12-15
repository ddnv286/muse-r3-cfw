# Recovery and safety

M.U.S.E. targets the **HiBy R3 Gen 1 (Bar)** only. Nothing here applies to the Slash version, the R3 Pro or the R3 II.

## Before flashing

- Keep the official HiBy 3.7 (Bar) `r3.upt` somewhere safe, and check its SHA-256 (it is in [BUILD.md](../BUILD.md#the-official-firmware)).
- Back up what matters on the SD card.
- Battery at 50 % or more, headphones off your ears, and do not touch anything until the player reboots.
- Delete `r3.upt` from the root of the card after a successful update.

## What the image changes

The build only **adds** files to the official root filesystem and stops if anything else differs. The kernel is the official one. The bootloader and the recovery partition are not touched.

## Going back

| Method | How | Checked on the device |
|---|---|---|
| HiBy interface, no flashing | Settings → *Original HiBy interface* | yes |
| HiBy interface at boot | hold **Previous** while booting | worked in some boots, not in others |
| HiBy interface, kept | a **file** (not a folder) named `hiby_stock` at the root of the card | yes |
| Automatic fallback | three crashes in two minutes | no, simulation only |
| Recovery screen | device off, hold **Volume +** and press **Power** | the screen opens; installing from it was **not** tried |
| Official firmware | flash the official `r3.upt` | no |

Recovery is therefore **not verified** end to end on this device.
