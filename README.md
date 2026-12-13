<p align="center"><img src="docs/banner.png" alt="Tierce, a note above" width="800"></p>

<p align="center"><b>Tierce CF</b> is a custom firmware for the <b>first-generation HiBy R3</b>:<br>
a new interface and audio player, written in C, on top of the original kernel and drivers.</p>

<p align="center"><b>⚡ Blazing fast.</b> Menus, lists and screens respond noticeably quicker than in the stock HiBy interface.</p>

<p align="center">🤖 <b>All of the code was written by Claude Sonnet 5.5</b> (Anthropic), under human direction. <a href="#how-it-was-made">How it was made</a>.</p>

<p align="center"><img src="docs/photo.jpg" width="360" alt="A HiBy R3 running Tierce CF, streaming from Navidrome"></p>

<p align="center">
<img src="docs/screenshots/np.png" width="210" alt="Now playing">
<img src="docs/screenshots/radio.png" width="210" alt="Internet radio">
<img src="docs/screenshots/home_dark.png" width="210" alt="Home and queue, Dark Tierce theme">
<img src="docs/screenshots/lib.png" width="210" alt="Library">
</p>

> **Unofficial project.** Not affiliated with, or endorsed by, HiBy. Flashing a firmware can leave your device unusable.
> You do it **at your own risk**. This repository does **not** contain any HiBy firmware: you build the image yourself from the official one.
>
> **Only for the "Bar" version** of the first-generation R3. [Check yours first](#check-your-version-first).

## Why

The R3 is a lovely little player: small, solid, with a good DAC. Tierce CF gives it a second life:

- **Blazing fast to navigate**: in daily use, browsing, scrolling and switching screens feel clearly snappier than in the stock interface. Large libraries are no problem: a 6,000-track test library is scanned in under 5 seconds and reopens in under 1 second.
- **A UI made for its screen**: 360×480, large touch targets, themes, no clutter.
- **More music sources**: internet radio, free music catalogues, your own server, your network.
- **Light on a tiny machine**: the device has 57 MB of RAM. In our measurements the stock player left about 5 MB free; Tierce leaves roughly 27 to 37 MB.
- **Always reversible**: the original HiBy interface stays on the device, one menu entry away.

*Tierce* is the French word for a musical third.

## How it was made

**Claude Sonnet 5.5**, Anthropic's AI model, wrote all of Tierce CF's own code in Claude Code: the interface, the audio engine, the build scripts, the translations, the themes, the logo and this README.

It did so **under the direction of the R3's owner**, who decided what to build, judged the design, tried it on the real device and sent it back until it was right. It took long conversations and a lot of testing.

From the project's own logs, 6 to 11 December 2026:

| What | How much |
|---|---|
| Messages from the human director | more than 200 |
| Actions by Claude (commands, file reads and edits, checks) | more than 5,000 |
| Text produced by Claude (code, reasoning, notes, replies) | more than 5 million tokens |
| Commits during development | more than 150 |
| Tierce CF's own code | about 24,000 lines of C and shell |

## Features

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
- 22 themes plus your own custom themes
- **8 languages**: English, Français, Deutsch, Español, Italiano, Nederlands, 中文, 日本語, with matching keyboards
- Firmware update from the menu, with checks before anything is written

## Screenshots

| | | |
|:-:|:-:|:-:|
| <img src="docs/screenshots/home.png" width="240"><br>Home and queue | <img src="docs/screenshots/albums.png" width="240"><br>Album | <img src="docs/screenshots/search.png" width="240"><br>Search |
| <img src="docs/screenshots/np_dark.png" width="240"><br>Dark Tierce | <img src="docs/screenshots/thm.png" width="240"><br>Themes | <img src="docs/screenshots/eq.png" width="240"><br>Equalizer |
| <img src="docs/screenshots/radio_stations.png" width="240"><br>Radio stations | <img src="docs/screenshots/out.png" width="240"><br>Audio output | <img src="docs/screenshots/lang.png" width="240"><br>Languages |

*Albums and artists in the library screenshots are fictional. Station names, artwork and logos belong to their owners.*

## Limitations

Please read these before flashing.

- **One device only**: HiBy R3, first generation, **Bar version**, built on top of official firmware **3.7**. The *Slash version* uses a different kernel: **do not flash it**. Do not flash it on an R3 Pro, R3 II or any other model either.
- Tested on a **single unit**.
- Translations were written by the AI and have not been reviewed by native speakers.
- Wired remote: volume + and − do not work (disabled in the stock kernel).
- Bluetooth: aptX HD and aptX Low Latency are not available (the stock Bluetooth stack cannot send them). The codec menu has been verified with two headsets.
- Wi-Fi: 2.4 GHz only; no WPA3, no hidden networks, no channels 12 or 13.
- WireGuard is **not a system-wide VPN** (the stock kernel cannot do that): only the connection to your Navidrome server goes through the tunnel; radios and everything else go out directly. IPv4, one peer. Tested with one server (wg-easy).
- Not verified yet: Bluetooth with a car, headset reconnection after deep sleep, DLNA with a real server, native DSD with real-world files (test signals only).
- The boot fallbacks (holding **Previous**, `hiby_stock` file, three crashes) are tested with a simulation script, not on a real boot.
- DSD512 shows a slight noise at high volume.
- Battery life has not been measured against the stock firmware.
- Line out and coaxial play at full level: **never** use line out with headphones.
- Most source comments and development scripts are in French.

## Build and install

### Check your version first

HiBy made two variants of the first R3. In the **original HiBy interface**, open the **About** screen and look at the character between the two numbers on the *Capacity* line:

| Capacity line | Your device | |
|---|---|---|
| `16.4 GB \| 29.7 GB` (vertical bar) | **Bar version** | supported |
| `16.4 GB / 29.7 GB` (slash) | **Slash version** | **not supported, do not flash** |

If you are not sure, do not flash.

### Build your image: one command

One script does everything: it installs the build tools, downloads the **official firmware from HiBy**, checks it, and makes your `r3.upt`. The first run takes a while (libraries are compiled).

#### On Windows 10 or 11

No Linux knowledge needed. Windows can run a small Debian inside itself (this is called *WSL*).

1. Open the Start menu, type **PowerShell**, right-click it and choose **Run as administrator**.
2. Paste this line, press Enter, then restart the computer if asked:
   ```
   wsl --install -d Debian
   ```
3. Open **Debian** from the Start menu. The first time, choose a user name and a password. Nothing shows while you type the password: that is normal.
4. In that window, paste this line (a right-click pastes) and press Enter:
   ```
   sudo apt update && sudo apt install -y git && git clone https://github.com/kjostuff/tierce-cf ~/tierce-cf && ~/tierce-cf/scripts/build.sh
   ```
5. Answer `yes` to the question about your R3, and type your password if asked.
6. When it says *Done*, open your Windows **Downloads** folder, then **TierceCF**:
   - `r3.upt` is Tierce CF;
   - `original-HiBy\r3.upt` is HiBy's firmware: keep it, it lets you go back.

If WSL refuses to install, virtualisation is probably disabled in your computer's BIOS settings.

#### On Linux (Debian)

```sh
sudo apt install -y git
git clone https://github.com/kjostuff/tierce-cf && cd tierce-cf && ./scripts/build.sh
```

The image is `out/r3.upt`.

> Tested on Debian 13 and on **Windows 10** with WSL.

### Put it on your player

1. Keep a copy of the official `r3.upt` somewhere safe.
2. Copy the Tierce `r3.upt` to the **root** of the SD card (not inside a folder).
3. Charge the battery (50 % or more) and take your headphones off.
4. In the HiBy menu, start the firmware update. Do not touch anything until the player reboots.

### The official firmware

The script downloads it for you. It is no longer linked from HiBy's website, but it is still on [HiBy's Google Drive (V3.7 folder)](https://drive.google.com/drive/folders/1og_LFbAfs0Xk2latWTlWytrUib3XKZ1L). If the automatic download fails, get `r3.upt` from the **`Bar version`** folder and pass it to the script: `./scripts/build.sh /path/to/r3.upt`.

Its SHA-256 is below. Any other file is refused.

```
38f646749055c640f65c959770dbf8b0244623a9d5f677cf3b552e20fae46dd1
```

## Going back

- **Without flashing**: Settings → *Original HiBy interface*, or hold **Previous** while booting. A file named `hiby_stock` on the SD card keeps the HiBy interface.
- **Automatic**: if Tierce crashes three times in two minutes, the device falls back to the HiBy interface.
- **Completely**: flash the official `r3.upt`.
- **Recovery mode**: device off, hold **Volume +** and press **Power**. It installs the `r3.upt` found on the SD card. (The key combination is verified; installing from that screen has not been tried yet.)

## Settings you may want

- **Station logos**: Radio France, KEXP and NTS logos are not included. Put your own images in `radio_logos/<id>.png` (or `.jpg`) on the SD card; the ids are in [`app/radio.c`](app/radio.c).
- **Jamendo** needs a free `client_id` from [devportal.jamendo.com](https://devportal.jamendo.com): Settings → Online.
- **Navidrome**: enter your server address and account in Settings → Online. They are stored in clear text on the device.
- **WireGuard** (to reach Navidrome away from home):
  1. On your WireGuard server, create a profile **for the player only** and download its `.conf` file.
  2. Copy it to the **root** of the SD card, named `wireguard.conf`.
  3. Keep the server address in Tierce CF's Navidrome settings as it is on your home network (for example `http://192.168.1.10:4533`): the tunnel takes you there.
  4. Turn on **WireGuard** in the Wi-Fi screen. The line under it says whether the server answers.

  The profile holds a private key and is stored in clear text on the card: if you lose the card, revoke that profile. If your home has no fixed public address, use a dynamic DNS name as the `Endpoint`, or the profile stops working the day the address changes.

## For developers

Once `./scripts/build.sh` has run, the libraries are in `deps/` and you can work on the code:

```sh
make -C app -j4                               # build the app only
HIBY_HOST=root@<device> app/tools/deploy.sh   # run a test build without installing it
```

For a root shell over Wi-Fi (key authentication only), pass your public SSH key instead of `-`:

```sh
./tools/build_upt.sh out/official-r3.upt ~/.ssh/id_ed25519.pub out/r3.upt "$(mktemp -d)"
```

Without a key, **no remote access is started**. With one, be aware that the SSH host keys come from the HiBy firmware and are therefore not unique to your device.
The image script only **adds** files to the official root filesystem and fails if anything else differs.

The app is a single static MIPS32 binary (LVGL 9.2, tinyalsa, FFmpeg, Mbed TLS). Boot logic is in [`boot/player`](boot/player).

## Thanks

- **[FW-tool](https://github.com/snoopy112/FW-tool) by snoopy112**: it is how this project started. We used it to unpack the R3 firmware and understand how it is put together, and the build script uses the same filesystem parameters. FW-tool is not included in this repository.
- The Head-Fi community, where the recovery key combination was reported.
- The authors of [LVGL](https://lvgl.io/), [FFmpeg](https://ffmpeg.org/), [Mbed TLS](https://github.com/Mbed-TLS/mbedtls), [tinyalsa](https://github.com/tinyalsa/tinyalsa), [dr_libs](https://github.com/mackron/dr_libs), [stb](https://github.com/nothings/stb) and [TJpgDec](http://elm-chan.org/fsw/tjpgd/), and the people behind [Radio Browser](https://www.radio-browser.info/).

## License

Tierce CF's own code is released under the [MIT License](LICENSE). Third-party components keep their own licenses, see [THIRD_PARTY.md](THIRD_PARTY.md).
HiBy, R3 and other product names belong to their owners.
