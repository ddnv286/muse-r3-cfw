<p align="center">
  <img src="assets/muse-logo.png" alt="M.U.S.E. logo" width="520">
</p>

# M.U.S.E.

An independently maintained personal custom firmware derivative for the **HiBy R3 Gen 1 (Bar)**.

M.U.S.E. is based on [Tierce CF](https://github.com/kjostuff/tierce-cf) and the original HiBy firmware 3.7 (Bar). It focuses on practical usability refinements and a personalized listening experience.

> Personal project. Device-specific. Use at your own risk.
>
> Flashing a firmware can leave your device unusable. This repository does **not** contain any HiBy firmware: you build the image yourself from the official one.
> It is **only for the "Bar" version** of the first-generation R3. [Check yours first](BUILD.md#check-your-version-first).

| | |
|---|---|
| Version | 0.2.0, build 020 |
| Upstream base | Tierce CF 3.9.0 |
| Stock base | HiBy 3.7 (Bar) |
| Status | experimental; see the [changelog](CHANGELOG.md) for what was tested on the device |

## What M.U.S.E. adds to Tierce CF 3.9.0

**Listening**
- **Output picked from the jack**: the last cable plugged in is used. The 2.5 mm balanced jack is automatic, also when it takes over from the line output. A cable in the 3.5 mm jack plays as headphones, at your volume, and a question offers the line output: the hardware cannot tell headphones from a line cable
- **Lyrics** on the Now Playing screen: synced (LRC) and plain, read from the tags of MP3, FLAC, WAV, M4A, OGG, APE, WMA and DSF files
- **The stock volume scale**, with Low / Medium / High gain, on the jacks and over Bluetooth

**Bluetooth**
- Music plays at the right speed with headsets that chose 48 kHz (it was 8.8 % too fast, with gaps)
- A usable volume scale, kept apart from the volume of the jacks
- **Headset volume**: − and + in the Bluetooth screen change the headset's own volume and show the level reached, maximum and minimum included, if the headset tells it. With a device that ignores them, they turn grey and only the level is shown
- Pausing from the headphones no longer puts the player to sleep at once, and they are called back sooner after deep sleep

**Library and display**
- Library menu in this order: Songs, Playlists, Albums, Artists, Genres, Recently played, Folders, Recently added
- **A–Z index** to scroll long lists quickly, with Vietnamese names sorted by their base letter
- **Korean text**, using the Hangul font already present in the official firmware
- **Screensaver and lock screen** with clock and battery: cover, title and artist of the current track, or your own pictures. Swipe up to open
- **M.U.S.E. theme** and boot logo; large PNG covers and pictures (up to 40 megapixels)

**Power**
- **Battery level** worked out from the voltage, and "full" taken from the charger instead of the kernel's percentage, with the **remaining time** at the present use
- **Charge mode**: with the cable in and the player off, a charging screen, then a light: red while charging, green once full (the green one is not confirmed on the device yet). Holding Power starts the player
- The DAC and the amplifier are powered off when the jacks are not in use
- **Auto power off**, also while charging, deep sleep by default, and a clean shutdown on a nearly empty battery
- **Power and Bluetooth logs** on the SD card, only if the folder `R3_RESCUE/Diagnostics` exists

**Fixes**
- exFAT cards are mounted again after USB storage mode, and playlists made by the stock player open
- MP3 seeking no longer decodes from the start of the file, and the seek bar no longer jumps back
- The swipe-back gesture fires once

Firmware images are not published here until source, dependency and redistribution requirements have been reviewed.

## Features inherited from Tierce CF

### Playback
- FLAC, MP3, WAV, AIFF, M4A (AAC, ALAC), AAC, OGG Vorbis, Opus, WMA, APE, DSD (DSF, DFF)
- Gapless between tracks that share the same sample rate
- **Native DSD** on the wired outputs (DSD64 to DSD512); converted to PCM over Bluetooth and coaxial (DSD64 only)
- ReplayGain, 6-band equalizer with presets, and an optional "magic" mode that picks a preset from the genre
- Outputs: headphones (3.5 mm and 2.5 mm balanced), line out, coaxial (S/PDIF), Bluetooth
- DAC digital filter choice, and an adjustable **volume limit** to protect your ears
- **Bluetooth codec menu** (SBC, AAC, aptX, LDAC, and LDAC at its maximum bitrate): shows what your headset supports and which codec is in use with its approximate bitrate, or lets you force one
- **USB DAC** mode (tested with Windows 10, 44.1 to 384 kHz) and USB mass storage

### Library
- Fast indexing of the SD card: artists, albums, genres, years, folders
- Queue, `.m3u` / `.m3u8` playlists, favourites, history, sleep timer, resume on boot
- Unified search across your library, radios and online catalogues

### Online
- **Internet radio**: Radio Paradise (FLAC), Radio France, KEXP, NTS, and the worldwide [Radio Browser](https://www.radio-browser.info/) directory
- **[Navidrome](https://www.navidrome.org/) / Subsonic** server: browse (artists, albums, genres), stream, download, playlists
- **[Jamendo](https://www.jamendo.com/)**: stream and download (where the artist allows it), with your own free API key
- **[Audius](https://audius.co/)**: streaming
- **DLNA** servers on your Wi-Fi *(only tested against a simulated server so far)*
- **WireGuard** to reach your Navidrome server from any Wi-Fi: your own profile on the SD card, one switch in the Wi-Fi screen

### Device
- Wi-Fi and Bluetooth setup on the device, automatic headset reconnection
- Headset buttons: wired remote (centre button) and Bluetooth play, pause, next, previous
- 22 themes, plus your own custom themes
- **8 languages**: English, Français, Deutsch, Español, Italiano, Nederlands, 中文, 日本語, with matching keyboards
- Firmware update from the menu, with checks before anything is written

## Screenshots

### M.U.S.E.

| | | | |
|:-:|:-:|:-:|:-:|
| <img src="docs/screenshots/muse_library.png" width="180"><br>Library menu | <img src="docs/screenshots/muse_output_question.png" width="180"><br>3.5 mm cable plugged in | <img src="docs/screenshots/muse_saver_cover.png" width="180"><br>Lock screen, cover | <img src="docs/screenshots/muse_saver_picture.png" width="180"><br>Lock screen, your picture |

*Drawn on a PC by the M.U.S.E. interface code, with made-up tracks and pictures: these are not captures of a player.*

### Tierce CF

The screens below come from Tierce CF. M.U.S.E. keeps their layout; small details differ, such as the M.U.S.E. theme at the top of the theme list.

| | | |
|:-:|:-:|:-:|
| <img src="docs/screenshots/home.png" width="240"><br>Home and queue | <img src="docs/screenshots/albums.png" width="240"><br>Album | <img src="docs/screenshots/search.png" width="240"><br>Search |
| <img src="docs/screenshots/np_dark.png" width="240"><br>Dark theme | <img src="docs/screenshots/thm.png" width="240"><br>Themes | <img src="docs/screenshots/eq.png" width="240"><br>Equalizer |
| <img src="docs/screenshots/radio_stations.png" width="240"><br>Radio stations | <img src="docs/screenshots/out.png" width="240"><br>Audio output | <img src="docs/screenshots/lang.png" width="240"><br>Languages |

*Albums and artists in the library screenshots are fictional. Station names, artwork and logos belong to their owners.*

## Limitations

Please read these before flashing.

- **One device only**: HiBy R3, first generation, **Bar version**, built on top of official firmware **3.7**. The *Slash version* uses a different kernel: **do not flash it**. Do not flash it on an R3 Pro, R3 II or any other model either.
- Tested on a **single unit**. Items below that mention headsets, servers or Windows versions were checked by Tierce CF's author, not again for M.U.S.E.
- Translations were written by the AI and have not been reviewed by native speakers.
- Wired remote: volume + and − do not work (disabled in the stock kernel).
- Bluetooth: aptX HD and aptX Low Latency are not available (the stock Bluetooth stack cannot send them). The codec menu has been verified with two headsets.
- Bluetooth: one earbud now and then went silent for about a quarter of a second on the test unit, with Wi-Fi on or off. The cause is not established. The same headset and file had no dropout on a PC. *Lower Bluetooth bitrate*, and a high volume on the player with a low one on the headset, made it clearly rarer.
- Bluetooth: some devices only obey their own volume buttons (seen with one speaker).
- With the cable in, the player does not turn off completely: it stays in charge mode, so that the light works.
- Wi-Fi: 2.4 GHz only; no WPA3, no hidden networks, no channels 12 or 13.
- WireGuard is **not a system-wide VPN** (the stock kernel cannot do that): only the connection to your Navidrome server goes through the tunnel; radios and everything else go out directly. IPv4, one peer. Tested with one server (wg-easy).
- Not verified yet: Bluetooth with a car, DLNA with a real server, native DSD with real-world files (test signals only).
- Boot fallbacks: see [recovery and safety](docs/recovery-and-safety.md) for what was checked on a real device.
- DSD512 shows a slight noise at high volume.
- Battery life has not been measured against the stock firmware. The battery percentage is an estimate from the voltage, tuned on a single unit with a replaced battery; the remaining time assumes the 1020 mAh measured on it, and cannot foresee a change of output; the original HiBy interface still shows its own value.
- Line out and coaxial play at full level: **never** use line out with headphones. Volume − leaves it; unplugging the cable does too, and pauses.
- No audio output to a USB DAC and no MQA decoding (MQA files play as ordinary FLAC). The original HiBy interface can send audio to a USB DAC.
- The interface texts in the code and the messages of some development scripts are in French: the French text is the translation key (see `app/i18n/strings.txt`).

## Settings you may want

- **Output**: Settings → Output changes the answer given when the 3.5 mm cable was plugged in. The line output is never remembered: you are asked again for each new cable, after a restart with a cable already in, and after a deep sleep during which the cable may have been swapped.
- **Station logos**: Radio France, KEXP and NTS logos are not included. Put your own images in `radio_logos/<id>.png` (or `.jpg`) on the SD card; the ids are in [`app/radio.c`](app/radio.c).
- **Screensaver** (off by default): Settings → Display. For your own pictures, create a `screensavers` folder at the root of the SD card and put JPG or PNG files in it (360 × 480 fits the screen exactly). It starts after 30 seconds without a touch and turns the screen off after the time you choose. It is also shown when Power wakes the screen; swipe up to open. The screen stays lit meanwhile, so it uses more battery.
- **Jamendo** needs a free `client_id` from [devportal.jamendo.com](https://devportal.jamendo.com): Settings → Online.
- **Navidrome**: enter your server address and account in Settings → Online. They are stored in clear text on the device.
- **WireGuard** (to reach Navidrome away from home):
  1. On your WireGuard server, create a profile **for the player only** and download its `.conf` file.
  2. Copy it to the **root** of the SD card, named `wireguard.conf`.
  3. Keep the server address in the Navidrome settings as it is on your home network (for example `http://192.168.1.10:4533`): the tunnel takes you there.
  4. Turn on **WireGuard** in the Wi-Fi screen. The line under it says whether the server answers.

  The profile holds a private key and is stored in clear text on the card: if you lose the card, revoke that profile. If your home has no fixed public address, use a dynamic DNS name as the `Endpoint`, or the profile stops working the day the address changes.

## Build the firmware image

This repository contains source code only. One script turns it into the file you flash, `r3.upt`: it installs the build tools, downloads the official HiBy 3.7 firmware and checks its SHA-256, compiles the libraries and the app, then adds M.U.S.E. to the official image.

**Before you start**

- Your R3 must be the first-generation **Bar version**: [how to check](BUILD.md#check-your-version-first). If you are not sure, do not flash.
- You need Windows 10 or 11 with WSL, or Debian Linux, an internet connection and about 2 GB of free disk space.

### Windows 10 or 11

1. Open **PowerShell** as administrator, run this line, then restart the computer if asked:
   ```powershell
   wsl --install -d Debian
   ```
2. Open **Debian** from the Start menu and choose a user name and a password (nothing shows while you type the password).
3. In the Debian window, get the source code:
   ```sh
   sudo apt update && sudo apt install -y git
   git clone https://github.com/ddnv286/muse-r3-cfw ~/muse-r3-cfw
   ```
4. Build the image. Type `yes` when the script asks about your R3, and your password if it asks for it:
   ```sh
   ~/muse-r3-cfw/scripts/build.sh
   ```
5. When it says *Done*, open **Downloads → MUSE** in Windows.

Keep the source inside Debian (`~/`), not on a Windows drive such as `/mnt/c`: the script refuses to build there.

### Debian Linux

```sh
sudo apt update && sudo apt install -y git
git clone https://github.com/ddnv286/muse-r3-cfw
cd muse-r3-cfw
./scripts/build.sh
```

### What you get

| File | In the source folder | In Windows, `Downloads\MUSE` |
|---|---|---|
| The M.U.S.E. image to flash | `out/r3.upt` | `r3.upt` |
| What the image contains: version, source commit, SHA-256 | `out/build-manifest.txt` | `build-manifest.txt` |
| The official HiBy firmware: **keep it**, you need it to go back to stock | `out/official-r3.upt` | `original-HiBy\r3.upt` |

The first build compiles the libraries. With the build tools already installed, it took one minute on a fast 20-core PC; expect longer on yours. Later builds skip that step. The script stops with an error if any original HiBy file was changed or removed, or if the finished image fails the check the player itself makes before an update.

The SHA-256 is different for every build, even from the same source. To check a copy, for example on the SD card, compare it with the one in your own `build-manifest.txt`.

### Build again after an update

```sh
cd ~/muse-r3-cfw
git pull
./scripts/build.sh
```

This replaces the previous image.

### If something goes wrong

| Problem | What to do |
|---|---|
| WSL does not install | Virtualisation is probably disabled in the computer's BIOS settings |
| The firmware download fails | Get `r3.upt` from the **`Bar version`** folder of [HiBy's Google Drive](https://drive.google.com/drive/folders/1og_LFbAfs0Xk2latWTlWytrUib3XKZ1L), then run `./scripts/build.sh /path/to/r3.upt`. A file in your Windows Downloads folder is at `/mnt/c/Users/<your name>/Downloads/r3.upt` |
| *"is not the official 3.7 'Bar version' r3.upt"* | It is another version or an incomplete download. Do not work around this check |
| A library download stops | Run the script again; finished downloads are kept |

### Install it on the player

Read [recovery and safety](docs/recovery-and-safety.md) first, then follow [Put it on your player](BUILD.md#put-it-on-your-player). Do not share your `r3.upt`: it contains HiBy's proprietary files.

[BUILD.md](BUILD.md) also covers building the app alone, test runs and remote access for developers.

## Credits & Attribution

M.U.S.E. is an independently maintained personal derivative of [Tierce CF](https://github.com/kjostuff/tierce-cf), created by **kjostuff**.

Tierce CF 3.9.0 provides the upstream custom-firmware foundation. M.U.S.E. adds personal modifications, usability refinements, and device-specific changes for the HiBy R3 Gen 1 (Bar).

Original Tierce CF copyright and license notices are retained. M.U.S.E. is not affiliated with, endorsed by, or an official project of kjostuff or HiBy.

Tierce CF's README states that its code was written by Claude Sonnet 5.5 under its author's direction. The M.U.S.E. changes were also written with Claude, under the direction of the device's owner.

Thanks, as in Tierce CF, to **[FW-tool](https://github.com/snoopy112/FW-tool) by snoopy112**, to the Head-Fi community, to the people behind [Radio Browser](https://www.radio-browser.info/), and to the authors of the libraries listed in [THIRD_PARTY.md](THIRD_PARTY.md).

## License

The source code is released under the [MIT License](LICENSE). Third-party components keep their own licenses: see [THIRD_PARTY.md](THIRD_PARTY.md) and [COPYRIGHTS.md](COPYRIGHTS.md).
HiBy, R3 and other product names belong to their owners.
