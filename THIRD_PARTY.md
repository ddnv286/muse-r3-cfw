# Third-party components

| Component | Version | Used for | License | Where |
|---|---|---|---|---|
| [LVGL](https://lvgl.io/) (with Montserrat and Font Awesome symbols) | 9.2.2, one local patch | user interface | MIT (Montserrat: OFL 1.1) | downloaded |
| [FFmpeg](https://ffmpeg.org/) | 6.1.1, LGPL build | extra audio formats | LGPL 2.1 or later | downloaded |
| [Mbed TLS](https://github.com/Mbed-TLS/mbedtls) | 3.6.6 | HTTPS | Apache 2.0 or GPL 2.0 or later | downloaded |
| [lwIP](https://savannah.nongnu.org/projects/lwip/) | 2.2.0 | TCP/IP stack inside the app, for the VPN | BSD 3-Clause | downloaded |
| [wireguard-lwip](https://github.com/smartalock/wireguard-lwip) | commit cfba916 | WireGuard protocol | BSD 3-Clause | downloaded |
| [tinyalsa](https://github.com/tinyalsa/tinyalsa) | 2.0.0 | audio output | BSD 3-Clause | `third_party/tinyalsa` |
| [dr_libs](https://github.com/mackron/dr_libs) | single headers | FLAC, MP3, WAV | public domain or MIT-0 | `third_party/dr_libs` |
| [stb_image](https://github.com/nothings/stb) | single header | images | public domain or MIT | `third_party/stb` |
| [TJpgDec](http://elm-chan.org/fsw/tjpgd/) | bundled copy | JPEG covers | BSD-style, see file header | `app/tjpgd` |

The binary is statically linked, including glibc (LGPL). The complete source and build scripts are provided here,
so it can be rebuilt and relinked with modified libraries.

Root certificates are taken from the build machine and embedded in the binary.
The boot logo was drawn with [Montserrat](https://github.com/JulietaUla/Montserrat) SemiBold (OFL 1.1); only the resulting picture is included.
Fonts used for text on the device (`msyh.ttf`, `default.otf`) are read from the official firmware and are not distributed here.
