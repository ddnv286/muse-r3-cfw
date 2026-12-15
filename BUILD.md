# Build and install

## Check your version first

HiBy made two variants of the first R3. In the **original HiBy interface**, open the **About** screen and look at the character between the two numbers on the *Capacity* line:

| Capacity line | Your device | |
|---|---|---|
| `16.4 GB \| 29.7 GB` (vertical bar) | **Bar version** | supported |
| `16.4 GB / 29.7 GB` (slash) | **Slash version** | **not supported, do not flash** |

If you are not sure, do not flash.

## Build your image: one command

One script does everything: it installs the build tools, downloads the **official firmware from HiBy**, checks it, and makes your `r3.upt`. The first run takes a while (libraries are compiled).

### On Windows 10 or 11

No Linux knowledge needed. Windows can run a small Debian inside itself (this is called *WSL*).

1. Open the Start menu, type **PowerShell**, right-click it and choose **Run as administrator**.
2. Paste this line, press Enter, then restart the computer if asked:
   ```
   wsl --install -d Debian
   ```
3. Open **Debian** from the Start menu. The first time, choose a user name and a password. Nothing shows while you type the password: that is normal.
4. In that window, paste this line (a right-click pastes) and press Enter:
   ```
   sudo apt update && sudo apt install -y git && git clone https://github.com/ddnv286/muse-r3-cfw ~/muse-r3-cfw && ~/muse-r3-cfw/scripts/build.sh
   ```
5. Answer `yes` to the question about your R3, and type your password if asked.
6. When it says *Done*, open your Windows **Downloads** folder, then **MUSE**:
   - `r3.upt` is M.U.S.E.;
   - `build-manifest.txt` says exactly what it contains;
   - `original-HiBy\r3.upt` is HiBy's firmware: keep it, it lets you go back.

If WSL refuses to install, virtualisation is probably disabled in your computer's BIOS settings.

### On Linux (Debian)

```sh
sudo apt install -y git
git clone https://github.com/ddnv286/muse-r3-cfw && cd muse-r3-cfw && ./scripts/build.sh
```

The image is `out/r3.upt`.

> Tierce CF's author tested the script on Debian 13 and on Windows 10 with WSL. M.U.S.E. is built on Windows 11 with WSL.

## Put it on your player

1. Keep a copy of the official `r3.upt` somewhere safe.
2. Copy the M.U.S.E. `r3.upt` to the **root** of the SD card (not inside a folder).
3. Charge the battery (50 % or more) and take your headphones off.
4. In the HiBy menu, start the firmware update. Do not touch anything until the player reboots.

## The official firmware

The script downloads it for you. It is no longer linked from HiBy's website, but it is still on [HiBy's Google Drive (V3.7 folder)](https://drive.google.com/drive/folders/1og_LFbAfs0Xk2latWTlWytrUib3XKZ1L). If the automatic download fails, get `r3.upt` from the **`Bar version`** folder and pass it to the script: `./scripts/build.sh /path/to/r3.upt`.

Its SHA-256 is below. Any other file is refused.

```
38f646749055c640f65c959770dbf8b0244623a9d5f677cf3b552e20fae46dd1
```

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
