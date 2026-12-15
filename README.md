<p align="center">
  <img src="assets/muse-logo.svg" alt="M.U.S.E. logo" width="520">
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
| Version | 0.1.0, build 006 |
| Upstream base | Tierce CF 3.9.0 |
| Stock base | HiBy 3.7 (Bar) |
| Status | experimental; see the [changelog](CHANGELOG.md) for what was tested on the device |

## What M.U.S.E. adds to Tierce CF 3.9.0

- **Lyrics** on the Now Playing screen: synced (LRC) and plain, read from the tags of MP3, FLAC, WAV, M4A, OGG, APE, WMA and DSF files
- **A–Z index** to scroll long lists quickly, with Vietnamese names sorted by their base letter
- **Korean text**, using the Hangul font already present in the official firmware
- **The stock volume scale**, with Low / Medium / High gain
- **Auto power off**, deep sleep by default, and a clean shutdown on a nearly empty battery
- **Power log**: power events, 75/50/25/10 % milestones and one battery reading per minute, written to the SD card only if the folder `R3_RESCUE/Diagnostics` exists
- **Fixes**: exFAT cards are mounted again after USB storage mode, playlists made by the stock player open, MP3 seeking no longer decodes from the start of the file, the swipe-back gesture fires once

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
- 23 themes (one is M.U.S.E.'s own) plus your own custom themes
- **Screensaver**: cover, title and artist of the current track, or your own pictures
- **8 languages**: English, Français, Deutsch, Español, Italiano, Nederlands, 中文, 日本語, with matching keyboards
- Firmware update from the menu, with checks before anything is written

## Screenshots

From Tierce CF; the layout is the same.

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
- Wi-Fi: 2.4 GHz only; no WPA3, no hidden networks, no channels 12 or 13.
- WireGuard is **not a system-wide VPN** (the stock kernel cannot do that): only the connection to your Navidrome server goes through the tunnel; radios and everything else go out directly. IPv4, one peer. Tested with one server (wg-easy).
- Not verified yet: Bluetooth with a car, headset reconnection after deep sleep, DLNA with a real server, native DSD with real-world files (test signals only).
- Boot fallbacks: see [recovery and safety](docs/recovery-and-safety.md) for what was checked on a real device.
- DSD512 shows a slight noise at high volume.
- Battery life has not been measured against the stock firmware. The battery percentage is the raw value of the device.
- Line out and coaxial play at full level: **never** use line out with headphones.
- Most source comments and development scripts are in French.

## Settings you may want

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

## Build and install

See [BUILD.md](BUILD.md). Read [recovery and safety](docs/recovery-and-safety.md) before flashing.

## Credits & Attribution

M.U.S.E. is an independently maintained personal derivative of [Tierce CF](https://github.com/kjostuff/tierce-cf), created by **kjostuff**.

Tierce CF 3.9.0 provides the upstream custom-firmware foundation. M.U.S.E. adds personal modifications, usability refinements, and device-specific changes for the HiBy R3 Gen 1 (Bar).

Original Tierce CF copyright and license notices are retained. M.U.S.E. is not affiliated with, endorsed by, or an official project of kjostuff or HiBy.

Tierce CF's README states that its code was written by Claude Sonnet 5.5 under its author's direction. The M.U.S.E. changes were also written with Claude, under the direction of the device's owner.

Thanks, as in Tierce CF, to **[FW-tool](https://github.com/snoopy112/FW-tool) by snoopy112**, to the Head-Fi community, to the people behind [Radio Browser](https://www.radio-browser.info/), and to the authors of the libraries listed in [THIRD_PARTY.md](THIRD_PARTY.md).

## License

The source code is released under the [MIT License](LICENSE). Third-party components keep their own licenses: see [THIRD_PARTY.md](THIRD_PARTY.md) and [COPYRIGHTS.md](COPYRIGHTS.md).
HiBy, R3 and other product names belong to their owners.
