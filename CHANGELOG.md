# Changelog

M.U.S.E. has its own version number and a sequential build number. Builds 001 to 005 were made before the project had a name and were labelled "Tierce CF 3.9.0". The source revision is shown in Settings → System.

"Run on the device" means the build was flashed and used on one HiBy R3 Gen 1 (Bar). It does not mean every function was tested.

## 0.2.0, build 020 (2026-12-19)

*The green light has not been confirmed on the device yet.*

- **Green light when the battery is full**, steady, in charge mode, until the cable is pulled out. It comes about a minute after the charger has stopped. If the charger tops the battery up later, the light is red again meanwhile

## 0.2.0, build 019 (2026-12-19)

*Run on the device: charge mode after a power off from the menu, its red light, and the return to the player with Power. Not tested yet: automatic power off with the cable in, and the disabled volume buttons.*

- **Red light while charging with the player off**, rising and falling, the pattern of the original firmware. M.U.S.E. did not drive the light before. While the player is on, the light is left as it was
- **Turning off with the cable in**, from the menu or automatically, now goes to the charge mode of build 016. Really off, the battery charged but no program was left to drive the light. After an automatic power off the screen stays dark
- **Headset volume buttons disabled when the device ignores them**: one tested speaker accepts a level, then goes back to its own at once. − and + turn grey, and the row still shows the level told by the device. This is remembered after two connections, and cleared when the device is forgotten
- Power log: state of the light

## 0.2.0, build 018 (2026-12-19)

*Run on the device: the command is sent and accepted, but the speaker it was made for goes back to its own level, see build 019.*

- **Headset volume by level**: some devices accept the volume keys and do nothing. If the level has not moved 600 ms after a key, the level itself is sent (AVRCP "set absolute volume"), one step per press, and only when the present level is known. Devices that obey the keys never get it
- For that, two more corrections of the running `bluetoothd`, in memory only, like those of builds 009 and 015
- Bluetooth log: fewer lines per button press, and fewer lost

## 0.2.0, build 017 (2026-12-19)

*Run on the device. The gain of the DAC power off has not been measured yet.*

- **DAC and amplifier powered off when the jacks are not in use**. Until now they stayed on after wired playback, until the next deep sleep or restart: about 50 mA more in the log, 118 instead of 69 mA over Bluetooth with the screen off. They go off 5 seconds after the output closes, or at once when going to Bluetooth
- **Battery level recalibrated** on a full discharge of the test unit, which gave 1020 mAh. Replayed on that same discharge, the mean error goes from 2.6 to 0.5 points
- Headset volume: the last level told is always shown, also when it is changed on the headset itself
- Bluetooth log: buttons in both directions and the answers, as codes only

## 0.2.0, build 016 (2026-12-17)

*Run on the device, through a full discharge. Charge mode was started by a computer cable; a wall charger has not been tested.*

- **Charge mode**: plugging the cable in while the player is off shows a charging screen instead of starting the player. Holding Power starts it, pulling the cable out turns it off. Bluetooth and Wi-Fi stay off
- **Computer detected when plugged in while off**: the storage question now comes without plugging the cable again. If nothing answers on the port, it is reconnected once
- **Auto power off also works while charging**, except in storage or USB DAC mode
- Storage and USB DAC modes end only after 2 seconds without a cable: a short cut no longer ends them
- **Remaining time** in Settings → Battery, after 5 minutes on battery, from the current drawn over about the last 10 minutes
- Power log: cable, port, storage and charge mode events

## 0.2.0, build 015 (2026-12-17)

*Run on the device. In the log, 32 presses: the 28 that could change the level all showed it, the 4 others were at the maximum (127) or the minimum (0). It also works after Bluetooth is turned off and on again.*

- **Headset volume level shown every time.** With build 014 the level appeared for the first 7 presses after a start, then once per connection, and the old "+" / "−" message came back. The cause is in the official `bluetoothd`: it numbers its commands with a counter that runs to 255, while the packet only has room for 16 values, so it stopped recognizing the answers of the headset. Corrected in memory, like the rates of build 009: no system file is modified
- "Maximum" and "minimum" are also shown with a headset whose scale stops before the last value

## 0.2.0, build 014 (2026-12-16)

*Run on the device over Bluetooth, in two sessions: no send error, and the test headset tells its volume, in steps of 8 out of 127. The level stops being shown after a few presses, see build 015.*

- **Headset volume**: the message now gives the level reached, and says when it is at maximum or minimum, instead of only "+" or "−". This needs a headset that tells its volume (AVRCP 1.4 or later); with the others, the old message stays
- For that, the player declares itself to `bluetoothd`, which then asks the headset for its volume, and tells the headset whether music is playing or paused. Nothing is modified in the system
- Bluetooth log: volume told by the headset

## 0.2.0, build 013 (2026-12-16)

*Run on the device for 40 minutes. The log of build 012 shows the fault: Bluetooth turned off 1.3 s after the pause button of the headphones. Confirmed with build 014: after more than two minutes with the screen off, pause, next and play from the headphones keep the connection; the player slept two minutes after the last button, and the headphones were connected again about 3 s after waking.*

- **Pausing from the headphones cut Bluetooth at once**: the deep sleep delay ran from the moment the screen went off, even while music was playing. After two minutes of listening with the screen off, the first instant without playback turned Bluetooth off and put the player to sleep. The delay now runs from the last thing that happened: music, screen, cable, download, or a button, those of the headphones included. A button also starts the auto power off delay again
- **Headphones called back sooner after deep sleep**: the player waited 5 seconds for them to come back by themselves, although it had cut the link itself. It now calls them half a second after Bluetooth is on
- Sleep given up at the last moment (screen back on, music started) while Bluetooth was turning off: Bluetooth stayed off. It now comes back
- Bluetooth log: buttons of the headphones and deep sleep, missing until now
- New host test: sleep delay, and the real Bluetooth module with a simulated adapter

## 0.2.0, build 012 (2026-12-16)

*Run on the device. Pausing from the headphones after two minutes with the screen off cut Bluetooth, see build 013.*

- **Output picked from the jack**: the last cable plugged in is used; before, the 3.5 mm jack always won. Balanced headphones plugged in during line output take over at their own volume, without stopping the music
- **Question for each 3.5 mm cable**: the hardware only says "plugged", so a new cable plays as headphones and a sheet offers the line output. Without an answer, it stays on headphones. Touches are ignored for the first 0.6 second, and nothing is asked during Bluetooth playback
- The line output is left after deep sleep, and the question comes back: the cable may have been swapped meanwhile. Before, the full level was still there on waking
- New host test: the real audio engine with simulated jacks

## 0.2.0, build 011 (2026-12-16)

*Run on the device. Over Bluetooth, one earbud now and then goes silent for about a quarter of a second, with Wi-Fi on or off; the log shows nothing wrong and the cause is not established.*

- **Library menu in a new order**: Songs, Playlists, Albums, Artists, Genres, Recently played, Folders, Recently added. The online sources that are shown stay above them

## 0.2.0, build 010 (2026-12-16)

*Run on the device: 20 minutes over Bluetooth with Wi-Fi off, steady and without send errors. Slight stutter was heard in an earlier session with Wi-Fi on; the cause is not established. Only the low gain was used. The update from the M.U.S.E. menu was also used for real.*

- **Gain now acts on Bluetooth**: the setting was ignored. 100 % stays the full digital level, which nothing can exceed without clipping; medium and high gain make every level below it louder (50 % = -25, -19 or -12.5 dB). As with the jacks, changing the gain keeps the current loudness and moves the percentage
- Bluetooth log: gain setting and ReplayGain applied to the track

## 0.2.0, build 009 (2026-12-16)

*Run on the device: the log shows the headset now agreeing on 44.1 kHz. The Gain setting had no effect on Bluetooth.*

- **Bluetooth played too fast, with a gap every few seconds**: the HiBy audio driver only encodes SBC and AAC at 44.1 kHz, but `bluetoothd` tells the headphones that every rate is accepted, and keeps their choice even when the driver asks for another one. Headphones that chose 48 kHz played the music 8.8 % too fast. The player now corrects the running `bluetoothd` in memory before turning Bluetooth on, so that only 44.1 kHz is announced; no system file is modified, and nothing is done if `bluetoothd` is not the expected version
- **Bluetooth volume**: the scale went down by 127 dB, so everything below about 60 % was close to silence. It now follows the scale of the headphone output (60 % = -20 dB, 30 % = -42 dB)
- Bluetooth and the jacks each keep their own volume. Before, a Bluetooth volume of 100 % was also applied to wired headphones after a disconnection
- Lock screen: with the volume panel open, sliding a finger changes the volume instead of unlocking
- Bluetooth log: codec and rate really agreed with the headphones, and who chose them

## 0.2.0, build 008 (2026-12-16)

*Run on the device: its log showed that the player sent the music at the right pace, and led to build 009.*

- **Headset volume** (Bluetooth screen, when a headset is connected): − and + ask the headset to change its own volume, as the HiBy player does. Until now the player could only change the level of the signal it sends
- The Bluetooth audio driver is opened with the profile the HiBy player uses (`a2dp`) instead of `auto`
- **Bluetooth log**: with the folder `R3_RESCUE/Diagnostics` on the SD card, `bluetooth.log` tells every 10 seconds how far the sound goes (level sent, messages of the driver, state of the stream, data sent by the radio). Device addresses are masked
- New host test: the real audio engine connected to a simulated Bluetooth output

## 0.2.0, build 007 (2026-12-15)

*Run on the device; the full battery is detected from the charger.*

- **Battery level** worked out from the voltage. The kernel's percentage was far too high on the test unit, whose battery was replaced: 48 % shown with about 10 % left. The table comes from one logged charge and discharge of that unit; below 3.63 V it is an estimate. The level no longer jumps when the player restarts.
- **Full** now means that the charger has stopped by itself. The kernel says "Full" as soon as its own percentage reaches 100, which can be well before the end of the charge. The level stays at 99 % at most until then.
- **Clock and battery on the screensaver**, at the same places as in the status bar, on both covers and pictures.
- Power log: the kernel's own percentage is kept next to ours. The current, power and mAh figures are gone from the milestones: the driver reports one frozen value for hours. `battery.csv` has new columns (among them the current measured by the power chip, + into the battery, - out of it, and the state of the charger), the previous file is kept as `battery.csv.1`.

## 0.1.0, build 006 (2026-12-15)

*Earlier images of this build (`349ab80`, `bd358e8`) were run on the device. The latest one, with the lock screen, is not tested yet.*

- New identity: M.U.S.E. name, boot logo and About line, with the Tierce CF base shown below it
- M.U.S.E. theme: Obsidian background, silver buttons, champagne gold highlights. It is listed first; the selected theme does not change
- Screensaver (off by default): the cover, title and artist of the current track, or pictures from the `screensavers` folder on the SD card. Settings → Display
- The screensaver is also a lock screen: Power shows it first, swipe up to open. A tap only shows a hint
- The old cover stays until the new one is ready, and the next track's cover is read in advance, so the default picture no longer flashes between tracks
- Large PNG pictures and covers (up to 40 megapixels) are read row by row in about 3 MB of memory; before, they were skipped
- Seek bar: the position no longer jumps back to the old time after a tap, and the current file is no longer reopened for a local seek. Online streams and Bluetooth output still restart the track at the new position
- Separate version, build number and upstream base; the build script writes `build-manifest.txt`
- Network requests identify themselves as `MUSE-R3` (`muse` for Navidrome / Subsonic)
- Unchanged on purpose: settings folder, program path and the `#TIERCE:` playlist tag, so that existing settings and playlists keep working

## Build 005 (2026-12-15), `4b5db2d`

*Device test under way, no results yet.*

- Power log: power on / off events with their cause, sleep, charging, 75/50/25/10 % milestones, one battery reading per minute
- Auto power off (10 to 120 minutes, 30 by default)
- Clean shutdown when the battery voltage stays too low; warnings at 15 % and 5 %
- Deep sleep is turned on once if it was off

## Build 004 (2026-12-15), `c37910e`

*Run on the device.*

- A–Z index, Korean text, stock volume scale with three gain levels, GMT+7 time zone
- MP3 seeking uses a frame index; repeated seeks are merged
- The swipe-back gesture fires once
- Vietnamese names are sorted by their base letter
- `hang.log` is written when the interface or the audio stops for more than 6 seconds

## Build 003 (2026-12-14), `67669a8`

*Run on the device.*

- Lyrics on the Now Playing screen
- Not supported: separate `.lrc` files and ID3 `SYLT` frames

## Build 002 (2026-12-14)

*Run on the device.*

- exFAT cards are mounted again after USB storage mode or reinsertion
- Playlists made by the stock player open (`a:\Music\...` paths, any letter case)
- Boot log kept on the SD card

## Build 001 (2026-12-14), `e210f2e`

*Run on the device.*

- Unmodified Tierce CF 3.9.0
