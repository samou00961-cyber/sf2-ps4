# Shadow Fight 2 for PS4

This is an **experimental** native PlayStation 4 port of Shadow Fight 2, based on the Switch static recompilation project [sf2recomp](https://github.com/bipinkrish/sf2recomp) and built with [ps4-kit](https://github.com/iHaiDeeZ/ps4-kit).

The goal of this project is to make Shadow Fight 2 playable natively on a jailbroken PS4 with full DualShock 4 support, 60 FPS gameplay, and a simple setup process.

> **Heads up (Experimental build):** This port is still experimental, so expect rough edges. In particular, **the initial boot time when launching the game is very long (around 1 minute 30 to 2 minutes)**. The screen may stay black during startup while everything initializes — this is normal, just give it a couple of minutes.

## What's included

- Native PS4 executable running directly on the console (not an emulator)
- DualShock 4 controller support (single player and two-controller local sparring)
- Original Switch button prompts replaced with custom PS4 DualShock 4 icons matching the game's art style
- 60 FPS target with configurable video and gameplay options via `sf2recomp.ini`
- A single build script that takes your own Switch dump and outputs an installable `.pkg`

## Supported game version and format

This repository does not include any game files, keys, or a prebuilt `.pkg`. You must provide your own legally dumped Nintendo Switch copy of Shadow Fight 2.

- **Required version:** Shadow Fight 2 for Nintendo Switch **v1.1.0 (update v131072)**. Other versions (such as base v1.0.0 without the update), separate base + update NSPs, and `.nsz` files are not supported.
- **Supported formats for building:**
  - **Extracted updated game files (easiest, no keys required):** your extracted v1.1.0 folder containing `exefs/main`, `exefs/sdk`, and `romfs.img`.
  - **Combined `.nsp` (base + v1.1.0 / v131072) + `prod.keys`:** extract the updated game files first (for example using [sf2recomp](https://github.com/bipinkrish/sf2recomp) or `hactool`), then use the extracted `exefs/` folder with `./build.sh`.
  - **Already generated `game/gen/` folder:** if you already converted the game with `sf2recomp` on PC, you can copy `game/gen/` directly into this repo and `./build.sh` will skip straight to building the PS4 `.pkg`.

## What you need

- A jailbroken PS4 (GoldHEN)
- A Linux machine or Windows with WSL (Ubuntu)
- Your Shadow Fight 2 Switch v1.1.0 (update v131072) files
- Basic packages installed on Linux/WSL:

```bash
sudo apt update && sudo apt install -y clang lld python3-venv curl
```

## How to build the PKG

1. Clone this repository:

```bash
git clone https://github.com/samou00961-cyber/sf2-ps4.git
cd sf2-ps4
```

2. Place your extracted Switch v1.1.0 `exefs` files (`main` and `sdk`) into `dump/exefs/`:

```text
sf2-ps4/
└── dump/
    └── exefs/
        ├── main
        └── sdk
```

*(Alternatively, pass the path to your extracted folder or `game/gen/` directly to `./build.sh /path/to/folder`.)*

3. Run the build script:

```bash
./build.sh
```

The script downloads the prebuilt PS4 runtime from the releases page, converts your game files, and packages everything for you. When it finishes, your package will be ready at:

```text
out/IV0000-SFTW00001_00-SF2RECOMPS400000.pkg
```

## Installing on your PS4

You need both the `.pkg` and the game's data files on your console.

The easiest way is to enable the GoldHEN FTP server on your PS4 and run the included upload script:

```bash
python3 tools/deploy_ps4.py --host <YOUR_PS4_IP> --extracted /path/to/extracted/update
```

This uploads:
- The `.pkg` to `/data/pkg/` (install it from GoldHEN's Package Installer)
- The config file `sf2recomp.ini` to `/data/sf2/`
- Your extracted `exefs` files and `romfs.img` to `/data/sf2/extracted/`

If you prefer doing it manually over FTP or USB, just install the `.pkg` as usual and place `sf2recomp.ini` and the `extracted/` folder inside `/data/sf2/` on the PS4 internal drive.

## Configuration

You can tweak language, framerate, resolution, and sparring options by editing `ps4/sf2recomp_ps4.ini` before uploading (or directly editing `/data/sf2/sf2recomp.ini` on your PS4).

## Credits

- [bipinkrish/sf2recomp](https://github.com/bipinkrish/sf2recomp) for the Shadow Fight 2 static recompilation and runtime
- [iHaiDeeZ/ps4-kit](https://github.com/iHaiDeeZ/ps4-kit) for the PS4 Vulkan/runtime foundation
- OpenOrbis team for the open-source PS4 toolchain
