# M.U.S.E. --- GitHub Project Handoff

**Document:** Project identity & repository setup\
**Status:** Initial handoff\
**Project:** M.U.S.E.\
**Device target:** HiBy R3 Gen 1 (Bar)\
**Firmware base:** Original HiBy firmware 3.7 (Bar)\
**Upstream foundation:** Tierce CF 3.9.0\
**Upstream repository:** https://github.com/kjostuff/tierce-cf

------------------------------------------------------------------------

## 1. Project identity

### Name

**M.U.S.E.**

Use the exact dotted spelling in the project name and wordmark.
Suggested repository slug: `muse-r3-cfw` (GitHub repository slugs do not
need to preserve punctuation).

### Positioning

M.U.S.E. is an independently maintained, personal custom-firmware
derivative for the HiBy R3 Gen 1 (Bar). It builds on Tierce CF and adds
practical usability, playback, library, and device-management
refinements based on real-world use.

This is a personal device project first. Public hosting documents the
work and preserves source history; it does not imply every firmware
image or bundled component is cleared for redistribution.

### Brand story

The visual identity borrows its palette from a black Honda Winner X
livery and the owner's everyday style:

-   **Obsidian black** --- primary environment and dark surfaces.
-   **Metallic silver / white** --- structure, clarity, and secondary
    accent.
-   **Champagne gold** --- restrained highlight, chosen both for the
    visual connection to the bike and for personal symbolism.

The palette is personal rather than a technical requirement. Gold should
remain an accent, not become dominant.

## 2. Logo direction

Selected concept: **Concept 02 --- Symmetrical Waveform M**.

-   A balanced, symmetrical waveform that reads as an abstract letter
    **M**.
-   Metallic silver carries the main silhouette.
-   Champagne gold is reserved for selected waveform accents and fine
    details.
-   Wordmark: `M.U.S.E` only. No subtitle or tagline.
-   Preferred presentation: transparent SVG on dark surfaces; use a dark
    background for social previews or repository artwork.

Primary asset: `assets/muse-logo.svg`

The SVG is an editable vector starting asset. It can be refined later
without changing the project name or chosen direction.

## 3. Suggested repository setup

**Repository name:** `muse-r3-cfw`\
**Short description:**
`Personal HiBy R3 Gen 1 (Bar) custom firmware derivative based on Tierce CF.`

Suggested GitHub topics:

`hiby-r3` · `hiby-r3-gen1` · `custom-firmware` · `tierce-cf` ·
`embedded-linux` · `audio-player`

Suggested initial structure:

``` text
muse-r3-cfw/
├── README.md
├── CHANGELOG.md
├── BUILD.md
├── THIRD_PARTY.md
├── COPYRIGHTS.md
├── LICENSE
├── assets/
│   └── muse-logo.svg
├── docs/
│   ├── project-handoff.md
│   ├── recovery-and-safety.md
│   └── device-notes/
├── scripts/
├── src/
└── vendor/
```

Keep the actual source layout aligned with Tierce CF's build system. Do
not move or rename upstream-required paths until the build scripts and
packaging process have been audited.

## 4. README opening section

Use this as the initial repository README introduction:

``` markdown
<p align="center">
  <img src="assets/muse-logo.svg" alt="M.U.S.E. logo" width="520">
</p>

# M.U.S.E.

An independently maintained personal custom firmware derivative
for the **HiBy R3 Gen 1 (Bar)**.

M.U.S.E. is based on [Tierce CF](https://github.com/kjostuff/tierce-cf)
and the original HiBy firmware 3.7 (Bar). It focuses on practical
usability refinements and a personalized listening experience.

> Personal project. Device-specific. Use at your own risk.
```

## 5. Attribution and independence

Recommended attribution block:

``` markdown
## Credits & Attribution

M.U.S.E. is an independently maintained personal derivative of
[Tierce CF](https://github.com/kjostuff/tierce-cf), created by
**kjostuff**.

Tierce CF 3.9.0 provides the upstream custom-firmware foundation.
M.U.S.E. adds personal modifications, usability refinements, and
device-specific changes for the HiBy R3 Gen 1 (Bar).

Original Tierce CF copyright and license notices are retained.
M.U.S.E. is not affiliated with, endorsed by, or an official project
of kjostuff or HiBy.
```

Keep upstream copyright notices and applicable license texts with copied
or modified upstream material. Do not imply that M.U.S.E. is an official
Tierce CF or HiBy release.

## 6. Licensing and redistribution guardrails

The upstream Tierce CF `LICENSE` file identifies the project as
MIT-licensed and names `kjostuff` as the 2026 copyright holder. Preserve
the full upstream notice and permission text wherever required.

**Do not assume that the upstream MIT license covers every file in a
firmware image.** The stock HiBy firmware may contain proprietary
components, and Tierce CF's third-party dependencies may carry separate
terms.

Before making the repository public:

1.  Retain the original Tierce CF license and copyright notices.
2.  Audit `THIRD_PARTY.md`, vendored code, fonts, assets, and binary
    dependencies.
3.  Record the license and required notices for each component.
4.  Do not commit the original HiBy `r3.upt`, extracted proprietary
    firmware files, or a packaged M.U.S.E. `.upt` image until
    redistribution rights for every included component are understood.
5.  Prefer publishing original source changes, build instructions, and
    patches that users can apply to firmware they obtain themselves.
6.  Review LGPL and other third-party obligations against the actual
    build/linking configuration before distributing binaries.

GitHub repository licensing guidance:
https://docs.github.com/en/repositories/managing-your-repositorys-settings-and-features/customizing-your-repository/licensing-a-repository

This section is a practical checklist, not legal advice.

## 7. Versioning policy

Keep the M.U.S.E. project version separate from the upstream Tierce CF
version and the device firmware base.

Recommended labels:

  Field             Example             Meaning
  ----------------- ------------------- ----------------------------------
  Project           M.U.S.E.            Derivative project name
  Project version   `0.1.0`             M.U.S.E. release version
  Build ID          `006`               Sequential personal device build
  Upstream base     `Tierce CF 3.9.0`   Upstream foundation
  Stock base        `HiBy 3.7 (Bar)`    Original device firmware
  Source revision   Git commit SHA      Exact source snapshot

Suggested convention:

-   `0.x.y` while the project is experimental and device-specific.
-   Increment `y` for small fixes, `x` for feature-level changes, and
    the leading number only when the project reaches a deliberate stable
    milestone.
-   Keep a sequential build ID for firmware packages and test records.
-   Never use the upstream version string as the sole identifier for a
    M.U.S.E. build.

A build manifest should record project version, build ID, source commit,
upstream base, stock base, build date, image SHA-256, and device test
status.

## 8. Initial GitHub publishing checklist

### Before creating the repository

-   [ ] Create a clean working copy of the Tierce CF source.
-   [ ] Preserve upstream history where practical, or document the
    source snapshot if starting a fresh repository.
-   [ ] Add `assets/muse-logo.svg`.
-   [ ] Add the project README opening section.
-   [ ] Add the attribution block.
-   [ ] Add `CHANGELOG.md`, `BUILD.md`, `THIRD_PARTY.md`, and
    `COPYRIGHTS.md`.
-   [ ] Audit `.gitignore` for firmware images, secrets, local paths,
    personal logs, and build outputs.
-   [ ] Confirm no proprietary HiBy firmware payloads are staged.

### First commit suggestion

`chore: establish M.U.S.E. project identity`

Include only identity/documentation assets and safe source scaffolding.
Keep firmware binaries out of this first commit.

### Repository settings

-   Choose **Public** only after the redistribution audit; otherwise
    begin as **Private**.
-   Set the description and topics listed above.
-   Use `README.md` as the landing page.
-   Add a release only after a build has a recorded checksum and
    device-test status.
-   Enable issue tracking only if you intend to maintain public support.

## 9. Device safety and release discipline

M.U.S.E. targets the HiBy R3 Gen 1 (Bar). Do not generalize instructions
to other R3 variants or later HiBy players without separate
verification.

-   Keep the original HiBy 3.7 Bar firmware archive untouched.
-   Keep independent backups of the original firmware and important
    SD-card data.
-   Record SHA-256 hashes for firmware images.
-   Separate "copied to SD", "booted", "tested", and "released" states.
-   Never describe recovery as verified unless the complete recovery
    procedure has been tested on the target device.
-   Avoid bootloader, kernel, or recovery modifications unless a
    specific change is necessary and has a documented rollback plan.

## 10. Immediate next steps

1.  Create the GitHub repository as `muse-r3-cfw`.
2.  Add the logo and README identity section.
3.  Add the attribution and license audit documents.
4.  Import the source while preserving a clear record of the Tierce CF
    3.9.0 base.
5.  Reconcile the current personal build history into `CHANGELOG.md`.
6.  Publish source/documentation first. Decide separately whether any
    firmware package can legally and safely be distributed.

------------------------------------------------------------------------

**Project identity decision:** M.U.S.E. · Concept 02 · Obsidian /
Metallic Silver / Champagne Gold
