# Shadow Fight 2 for PS4

A **native PlayStation 4 port** of *Shadow Fight 2*, based on the Nintendo Switch static recompilation project [sf2recomp](https://github.com/bipinkrish/sf2recomp) and built with [ps4-kit](https://github.com/iHaiDeeZ/ps4-kit), [OpenOrbis](https://github.com/OpenOrbis/OpenOrbis-PS4-Toolchain), and Mesa RADV.

The game runs directly on a jailbroken PS4 at a **locked 60 FPS** with full **DualShock 4 UI & controller support**, a **native animated boot loading screen**, an **expanded local 1v1 Sparring mode**, and a **one-click BYOD `.pkg` builder**.

---

## Screenshots

### Native Boot Loading Screen & Full DualShock 4 UI Overhaul

| Native Animated Boot Loading Screen | Full DualShock 4 Diagrams & Button Prompts |
|---|---|
| ![Native Boot Loading Screen](assets/boot_splash.jpg) | ![DualShock 4 UI Overhaul](assets/dualshock4_ui.jpg) |

### Expanded Local 1v1 Sparring Mode

| 106-Weapon 5×4 Icon Grid & Enchantment Icons | Per-Player HP Multiplier (`×1` – `×4`) |
|---|---|
| ![1v1 Sparring 106-Weapon Grid](assets/sparring_weapons_grid.jpg) | ![1v1 Sparring HP Multiplier](assets/sparring_hp_multiplier.jpg) |

| 42 Arenas + Match Format Selector (`BO1` – `BO9`) |
|---|
| ![1v1 Sparring 42 Arenas & Match Rounds](assets/sparring_arenas_rounds.jpg) |

---

## What's Included

- **Native PS4 executable** running directly on OrbisOS hardware (not an emulator)
- **Locked 60 FPS combat** on base PS4 with Jaguar-tuned `-O2` codegen, zero-copy Vulkan heap, and persistent RADV shader cache
- **Native animated boot loading screen** (~35–40 s startup with live progress bar, spinner, and percentage instead of a black screen)
- **Full DualShock 4 integration** (single player and two-controller local sparring, custom PS4 face/shoulder prompts, DualShock 4 controller diagrams, monochrome pad icon, and `"Joy-Con"` → `"PS4 Pad"` runtime text patching)
- **Expanded Local 1v1 Sparring mode** (106 balanced weapons in a 5×4 icon grid, 42 arenas, per-player `×1`–`×4` HP multiplier, and `BO1`–`BO9` match format selector — Campaign/Dojo untouched)
- **One-click BYOD build script** (`./build.sh`) that compiles your own Switch dump into an installable `.pkg`

---

## Changelog / Updates

### v0.2.0 — 60 FPS Overhaul, Expanded 1v1 Sparring, Boot Splash & Full DualShock 4 UI

#### Local 1v1 Sparring Expansion *(PvP-only, Campaign untouched)*
- **106 Balanced Weapons (`+66` campaign weapons):** added 66 playable campaign weapons into local 1v1 Sparring, tuned to match Nekki's vanilla `pvpSettings.xml` balance (no overpowered campaign lifesteal/stun values).
- **5×4 Scrollable Weapon Grid (`sparring_weapon_grid`):** replaced the slow single-row weapon carousel with an independent per-player (P1 blue / P2 orange) semi-transparent 5×4 icon grid using native SF2 atlases, game font (`majallab`), weapon counter (`N / 106`), and official enchantment icon next to each weapon name.
- **42 Arenas (`+22` campaign arenas):** expanded the 1v1 arena selector from 20 to 42 arenas in a scrollable grid, including full Random Arena support.
- **Per-Player HP Multiplier (`×1` / `×2` / `×3` / `×4`):** added a 4th heart tab inside `PhaseBox` with clean 1-by-1 `△` cycling, a closed reminder badge under the fighter name (hidden at default `×1`), and native `×1`-unit scaling for all enchantments and perks (Regeneration, Rejuvenation, Bleeding, Poison, Lifesteal, Time Bomb, Bloodrage, Damage Return, etc.).
- **Match Format Selector (`BO1` / `BO3` / `BO5` / `BO7` / `BO9`):** cycle match length directly on the Arena Selection screen with **`L1` / `R1`** (defaults to `BO3`, preserved across Rematch), with automatic anti-overlap round pip positioning in the fight HUD for `BO5`–`BO9`.

#### Native Boot Loading Screen *(BYOD)*
- Replaced the blank black screen at launch with a **960×540 @ 10 Hz animated loading screen** featuring a rotating spinner, monotonic progress bar driven by real boot stages + RomFS I/O, and live percentage (`0%–100%`), freeing all buffers automatically once Unity renders live frames.
- **100% BYOD-clean:** `tools/gen_boot_splash.py` (invoked automatically by `tools/deploy_ps4.py` and optionally by `./build.sh`) extracts the official SF2 splash artwork and `majallab.ttf` directly from your own `romfs.img` into `out/boot_splash.bin`. If omitted on PS4, a clean built-in procedural loading screen is rendered automatically.

#### Full DualShock 4 UI Overhaul
- Updated `ps4/SwitchControls_ps4.bc3` button prompt atlas (`×`, `○`, `□`, `△`, `L1/R1/L2/R2`, D-Pad arrows) matching the game's ink & parchment art style.
- Added `ps4/SwitchControllers_ps4.bc3` (2048×2048 real DualShock 4 front & shoulder diagrams) and `ps4/switch_joycons_icon_ps4.bc3` (monochrome DualShock 4 HUD icon), loaded at runtime via O(1) fast-probe texture overrides.
- Added on-the-fly `"Joy-Con"` → `"PS4 Pad"` text patching across cached RomFS blocks.
- Fixed Touchpad click to map cleanly to `BACK` without duplicate events.

#### Performance Optimizations *(Locked 60 FPS on Base PS4)*
- **Jaguar CPU & Codegen:**
  - Replaced **62,065** software `fmaf()`/`fma()` libm calls with single-cycle hardware `mul + add` (`SF2_FMA`), enabled `SF2_FAST_FP_ORBIS`, `-fno-math-errno -fno-trapping-math`, and stripped **189,338** `FN_ENTER` profiling calls.
  - Upgraded generated game code compilation from `-O1` to **`-O2`** on 97%+ of chunks with automatic `-O2 → -O1 → -O0` fallback (`tools/sf2_cc_opt.sh` & `build.sh`).
  - Expanded indirect-call `dcache` to 8,192 slots (heap-backed), vectorized `memset`, reduced texture hash cache misses 8×, and throttled `sceUserServiceGetLoginUserIdList` polling from 250 Hz to 1 Hz.
- **Vulkan / Mesa RADV & I/O:**
  - Enabled `VK_EXT_map_memory_placed` zero-copy GPU-managed guest heap (`2304 MiB`), single-submit command lists (`SF2RECOMP_CHUNK_PASSES=0`), persistent RADV GCN ISA disk shader cache (`/data/sf2/cache/mesa`), eager thread-safe flat-table Vulkan dispatch (`vk_ps4_dispatch.cpp`), and zero-allocation stack fast path in `ps4_vk_wsi` `QueueSubmit2`.
  - Added a **32 MiB O(1)-hashed LRU + 2-block sequential read-ahead cache** for `romfs.img` in `fs.c`, cutting boot time from ~1m30–2m down to **~35–40 s** and slashing fight load times.

#### Stability & Crash Fixes
- Fixed OrbisOS `PT_TLS` 16-byte offset shift (`ALIGN(0x40)` start & end in `ps4-link.x`) and folded custom HLE sections (`resets`, `hle_impls`, `services`) into `.data` so `create-fself` never truncates `.bss`.
- Fixed `SDL_WaitEventTimeout` deadlock under OrbisOS (`pthread_cond_timedwait(CLOCK_REALTIME)` preventing DualShock 4 detection on startup).
- Fixed FreeBSD 9 / OrbisOS `struct stat` (120 B vs 128 B) mismatch in `ps4_fileat.cpp` and switched RomFS/file sizes to `lseek(SEEK_END)`.
- Hardened save/cache directory writability across UID/PAID transitions (automatic fallback save root + `0777`/`0666` permissions) and added bounds checks to `time.c` calendar IPC commands.
- Updated default `ps4/sf2recomp_ps4.ini` (`upscaler = bilinear`, `antialiasing = off`, `prompts = playstation`, `show_intro = false`).

### v0.1.0 — Initial Experimental Release
- Initial native PS4 port based on `sf2recomp` + `ps4-kit` + Mesa RADV.
- DualShock 4 controller support (1P & 2P local sparring), initial PS4 button prompt atlas, and one-click BYOD `./build.sh` PKG builder.

---

## Supported Game Version & Format (BYOD)

> **Important:** This repository and its GitHub Releases contain **zero copyrighted game files, game artwork, game fonts, keys, or prebuilt `.pkg` files**. You must provide your own legally dumped Nintendo Switch copy of *Shadow Fight 2*.

- **Required version:** *Shadow Fight 2* for Nintendo Switch **v1.1.0 (update v131072)**. Other versions (base v1.0.0 without the update, separate base + update NSPs, or `.nsz` files) are not supported.
- **Supported formats for building:**
  - **Extracted updated game files (easiest, no keys required):** your extracted v1.1.0 folder containing `exefs/main`, `exefs/sdk`, and `romfs.img`.
  - **Combined `.nsp` (base + v1.1.0 / v131072) + `prod.keys`:** extract the updated game files first (e.g. using [sf2recomp](https://github.com/bipinkrish/sf2recomp) or `hactool`), then pass the extracted folder to `./build.sh`.
  - **Already generated `game/gen/` folder:** if you already converted the game with `sf2recomp` on PC, copy `game/gen/` into this repo and `./build.sh` will skip straight to compiling and packing the PS4 `.pkg`.

---

## What You Need

- A jailbroken PS4 (GoldHEN)
- A Linux machine or Windows with WSL (Ubuntu)
- Your *Shadow Fight 2* Switch v1.1.0 (update v131072) dump
- Basic packages installed on Linux / WSL:

```bash
sudo apt update && sudo apt install -y clang lld python3-venv curl
```

*(Optional, for extracting the official SF2 boot splash artwork from your own `romfs.img`: `pip install UnityPy Pillow` — otherwise the built-in clean loading bar is used automatically.)*

---

## How to Build the PKG

1. Clone this repository *(or run `git pull` if upgrading from v0.1.0 — `build.sh` automatically refreshes the cached PS4 runtime and recompiles with v0.2.0 `-O2` optimizations)*:

```bash
git clone https://github.com/samou00961-cyber/sf2-ps4.git
cd sf2-ps4
```

2. Place your extracted Switch v1.1.0 `exefs` files (`main` and `sdk`) into `dump/exefs/` *(optionally include `romfs.img` in `dump/` to also generate the native SF2 boot splash pack)*:

```text
sf2-ps4/
└── dump/
    ├── romfs.img          # optional during build (used for boot splash pack)
    └── exefs/
        ├── main
        └── sdk
```

*(Alternatively, pass the path to your extracted update folder or `game/gen/` directly to `./build.sh /path/to/folder`.)*

3. Run the build script:

```bash
./build.sh
```

The script downloads the prebuilt open-source PS4 runtime (`v0.2.0`) from the Releases page, converts your game files, compiles them with Clang `-O2`, and packages everything for you. When it finishes, your package is ready at:

```text
out/IV0000-SFTW00001_00-SF2RECOMPS400000.pkg
```

---

## Installing on Your PS4

You need both the generated `.pkg` and your game's data files on your console.

### Option 1 — Automatic FTP Upload (Recommended)

Enable the GoldHEN FTP server on your PS4 and run the included deploy script:

```bash
python3 tools/deploy_ps4.py --host <YOUR_PS4_IP> --extracted /path/to/extracted/update
```

This automatically uploads:
- The `.pkg` to `/data/pkg/` *(install it via GoldHEN → Package Installer)*
- The config file `sf2recomp.ini` to `/data/sf2/`
- All 3 DualShock 4 UI atlases (`SwitchControls_ps4.bc3`, `SwitchControllers_ps4.bc3`, `switch_joycons_icon_ps4.bc3`) to `/data/sf2/ps4_icons/`
- Your user-generated native SF2 boot splash (`splash.bin`, auto-built from your `romfs.img` if `UnityPy` + `Pillow` are installed) to `/data/sf2/boot_splash/`
- Your extracted `exefs` files and `romfs.img` to `/data/sf2/extracted/`

### Option 2 — Manual FTP / USB

1. Install `out/IV0000-SFTW00001_00-SF2RECOMPS400000.pkg` via **GoldHEN → Package Installer**.
2. On your PS4 internal drive under `/data/sf2/`, copy:
   - `ps4/sf2recomp_ps4.ini` → `/data/sf2/sf2recomp.ini`
   - `ps4/*.bc3` → `/data/sf2/ps4_icons/`
   - Your extracted `exefs/` folder and `romfs.img` → `/data/sf2/extracted/`
   - *(Optional)* Generate `out/boot_splash.bin` with `python3 tools/gen_boot_splash.py --extracted /path/to/extracted/update` and copy it to `/data/sf2/boot_splash/splash.bin`.

---

## Configuration

Edit `ps4/sf2recomp_ps4.ini` before deploying (or `/data/sf2/sf2recomp.ini` directly on your PS4) to change language (`en`, `fr`, `de`, `es`, `it`, `pt`, `ru`), framerate, resolution, intro movie, or sparring options.

---

## Credits

- [bipinkrish/sf2recomp](https://github.com/bipinkrish/sf2recomp) — Shadow Fight 2 static recompilation and runtime
- [iHaiDeeZ/ps4-kit](https://github.com/iHaiDeeZ/ps4-kit) — PS4 homebrew toolchain, runtime & Mesa RADV Vulkan integration
- [OpenOrbis](https://github.com/OpenOrbis/OpenOrbis-PS4-Toolchain) — open-source PS4 toolchain
- [Wikimedia Commons](https://commons.wikimedia.org/wiki/File:Dualshock_4_Layout.svg) — DualShock 4 front & top layout vector references (`Dualshock 4 Layout.svg` & `Dualshock 4 Layout 2.svg`)
- **Nekki** — *Shadow Fight 2*
