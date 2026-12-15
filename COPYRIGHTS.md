# Copyrights

| Part | Copyright | License |
|---|---|---|
| Tierce CF 3.9.0, on which most of this source is based | © 2026 kjostuff | MIT, full text in [LICENSE](LICENSE) |
| M.U.S.E. changes and documentation | © 2026 ddnv286 | MIT, same terms |
| M.U.S.E. logo (`assets/`, `design/logo_boot/`) | © 2026 ddnv286 | part of the project identity |
| Third-party libraries | their authors | see [THIRD_PARTY.md](THIRD_PARTY.md) |
| Montserrat (used to draw the boot logo) | The Montserrat Project Authors | SIL OFL 1.1 |

The official HiBy firmware is **not** part of this repository and is not covered by the MIT license. The build script downloads it, checks its SHA-256 and adds files to it on your own computer. The resulting `r3.upt` contains HiBy's proprietary files: do not redistribute it.

## Still to review before any image is published

- redistribution rights for every component of the HiBy firmware
- LGPL obligations (FFmpeg, glibc) for a statically linked binary
- screenshots in `docs/screenshots/`, which come from Tierce CF and show third-party station logos
