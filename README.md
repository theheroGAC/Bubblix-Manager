# Bubblix Manager

**Bubblix Manager** (`BBLX00000`, v01.03) by **theheroGAC** is a native C/C++17 LiveArea bubble manager for PlayStation Vita built with **VitaSDK**, **Dear ImGui**, and **vitaGL**. It scans, creates, customizes, backs up, and manages standalone LiveArea bubbles for PSP, PS1/PSX, and PSP Homebrew titles with support for **Adrenaline v7.0** (TheOfficialFloW) and **isage Adrenaline v8.x**. The embedded ABM v8 module pack is based on Adrenaline v8.0.2. The embedded ABM v8.1 module pack is based on isage Adrenaline v8.1.0 with AdrBubbleBooter and is installed automatically on Adrenaline v8.1.0.

---

## Key Features

### Multi-Partition Scanner & Format Support
- **Partitions scanned**: `ux0:`, `uma0:`, `imc0:`, `xmc0:` inside `pspemu/ISO` and `pspemu/PSP/GAME`.
- **Supported formats**:
  - PSP ISO (`.iso`)
  - PSP CSO v1 / v2 (`.cso`)
  - PSP DAX (`.dax`)
  - PSP ZSO (`.zso`)
  - PSP PSN (`EBOOT.PBP`)
  - PS1 / PSX Classics (`.pbp` / `EBOOT.PBP`, single & multi-disc)
  - PSP Homebrew (`.pbp` / `EBOOT.PBP`)
- **Persistent binary cache** (`ux0:data/Bubblix/library_cache.bin`) for fast startup on large libraries, plus virtualized smooth list scrolling.
- **On-demand asset extraction**: extracts `ICON0.PNG` and `PIC1.PNG` with automatic 8-bit indexed PNG conversion (`128x128` icon, `840x500` background, `280x158` startup, `480x272` boot logo) and procedural LiveArea artwork fallback when internal assets are missing.

### Adrenaline Compatibility & Native ABM Engine
- **Universal Adrenaline support**: compatible with official **Adrenaline v7.0** and **isage Adrenaline v8.x**. **Adrenaline v8.1.0** modules are detected by CRC32 and never overwritten with the v8.0.2 ABM pack; bubble configs handle both the v7 (`64`-byte) and v8/v8.1 (`36`-byte) `adrenaline.bin` / `config.bin` layouts automatically across `ux0:data/PSPEMUCFW/adrenaline.bin` and `ux0:app/PSPEMUCFW/adrenaline.bin`.
- **Automatic taiHEN & module check**: verifies `ux0:app/PSPEMUCFW`, manages `*KERNEL` entry in `ur0:tai/config.txt` (or `ux0:tai/config.txt`) with `config.txt.bak` backup, and includes embedded ABM v7 / v8 / v8.1 module installation and backup restoration directly from the Tools tab.
- **Direct promotion via `ScePromoterUtil`**: assigns unique sequential Title IDs (`BBLX00001` – `BBLX99999`), builds native `param.sfo` (`\0PSF` v1.1), `template.xml`, and `data/boot.bin` (`0x140` byte BootInfo format) without external tools.
- **Auto-import existing bubbles**: detects previously created ABM bubbles (`ux0:app/*/data/boot.bin` + `sce_sys/param.sfo`) and links them automatically to matching library entries.

### Bubble Customization & Batch Workflow
- **Real-time LiveArea Preview**: interactive rounded icon, background preview, title, metadata, and 1-click Create / Update / Launch controls.
- **Template styles**: `a1 (Standard)`, `a2 (Compact)`, `a3 (Frame)`, `a4 (Minimal)`, `a5 (Grid)`, `psmobile (Title)`, `pspemu (PSP)`, and `ps1emu (PS1)`.
- **Icon Frames & Per-Bubble Adrenaline Video Presets**:
  - Choose **Icon Frames**: `None`, `Cyan Glow`, `Gold Ring`, `PSP Frame`, or `PS1 Classic` rendered onto `icon0.png` with live preview.
  - Per-bubble **Adrenaline Video & PS1 Display** settings: `Graphics Filtering`, `Smooth Graphics`, `PS1 Screen Size` (`Default 1.0x`, `Zoom 1.15x`, `4:3 Fill 1.28x`, `Wide 16:9`), and `Boot Logo` toggle.
- **Advanced BootInfo options per bubble**:
  - UMD Driver (`Default`, `Inferno`, `March33`, `NP9660`)
  - Boot Mode (`EBOOT.BIN`, `EBOOT.OLD`, `BOOT.BIN`)
  - PS Button Mode (`Menu`, `LiveArea`, `Standard`)
  - PSP CPU Clock (`Default`, `20/10` up to `333/166`)
  - Per-game toggles: **PSP Plugins**, **POPS Plugins**, **Suspend Threads**, **High Memory (PSP)**, **NoPDRM Mode**, **Custom Boot Logo**, and **Auto Savestate** (`Slot 0–9`)
- **Custom Artwork & 20 Color Presets**:
  - Choose from `20` procedural LiveArea background palettes (plus `Auto`) with instant preview.
  - Drop custom `.png`, `.jpg`, or `.jpeg` files into `ux0:data/Bubblix/custom/` to select custom **Icon**, **Background**, and **Startup** assets per bubble, or choose **Use Background (BG)** to mirror the bubble's `bg.png` into `startup.png`.
- **RetroFlow / HexFlow HD Covers & Batch Operations**:
  - Built-in **RetroFlow / HexFlow Covers** integration (`Andiweli/HexFlow-Covers`, supporting `Covers/PSP/<GAME_ID>.png` & `Covers/PS1/<GAME_ID>.png`) plus 1-click preset in Setup and custom URL support via `libcurl` (`ux0:data/Bubblix/hd_cache/`).
  - Batch-create bubbles for all selected or missing titles with modal progress bars.
  - Backup and restore existing Bubblix bubbles.
  - Single-title and **Batch Download Missing HD Covers**.

### Library Organization, Persistence & Localization
- **Auto-Update from GitHub**: checks `theheroGAC/Bubblix-Manager` releases at startup (toggle in Setup) or on demand, shows the release notes and downloads the new `.vpk` into `ux0:data/Bubblix/` with a progress bar.
- **PS Vita system keyboard (`SceImeDialog`)** for Search, Bubble Title, and HD Cover URL fields.
- **Orphan Bubbles**: detects installed bubbles whose game file was moved or deleted, with a dedicated filter, one-tap **Repair Game Path** (file browser) and clean uninstall.
- **Built-in file browser** to pick custom Icon / Background / Startup images from any partition, plus a live **Startup** preview next to **BG** in the LiveArea preview.
- **Live search & filters**: search by Title, Game ID, or Bubble Title ID, filter by partition or type (`All`, `PSP`, `PS1`, `Homebrew`, `With Bubble`, `Without Bubble`), and sort by `A-Z`, `Z-A`, `Type`, `Partition`, `Size`, or `Bubble Status`.
- **Favorites**: mark titles as favorites (`ux0:data/Bubblix/favorites.cfg`) to highlight and pin them at the top of the list.
- **Persistent app settings** (`ux0:data/Bubblix/settings.cfg`): remembers language, custom cover repository URL, filters, and sort mode.
- **Storage Monitor**: live free/total space readout in Setup for mounted `ux0:`, `uma0:`, `imc0:`, and `xmc0:` partitions.
- **Multi-language & system button detection**: built-in `EN`, `IT`, `ES`, `FR`, `DE`, `JA` translations and automatic Cross/Circle confirmation detection via `SceRegistryMgr`.

---

## Controls

| Input | Action |
| :--- | :--- |
| **D-Pad Up / Down** | Navigate game list / panel items |
| **D-Pad Left / Right** or **L1 / R1** | Switch active panel / right inspector tab |
| **Cross / Circle** | Confirm / Cancel (auto-matched to PS Vita system setting) |
| **Square** | Toggle selection checkbox for batch creation |
| **Triangle** | Download HD cover assets for the selected title |
| **Start** | Create or update bubble for the selected title |
| **Select** | Rescan all storage partitions |
| **Left Analog Stick** | Toggle virtual pointer mode |
| **Right Analog Stick** | Scroll active panel |
| **Touch Screen** | Tap controls and drag-scroll game list |

---

## Data Paths on PS Vita

- `ux0:data/Bubblix/settings.cfg` — Saved UI preferences, filters, sort mode, and HD cover repository URL.
- `ux0:data/Bubblix/favorites.cfg` — Saved favorite game paths.
- `ux0:data/Bubblix/library_cache.bin` — Persistent game library scan cache.
- `ux0:data/Bubblix/bubbles/<TITLE_ID>.cfg` — Per-bubble configuration files.
- `ux0:data/Bubblix/hd_cache/<GAME_ID>/` — Cached downloaded HD covers (`icon0.png`, `bg.png`).
- `ux0:data/Bubblix/custom/` — User folder for custom `.png` / `.jpg` / `.jpeg` icons, backgrounds, and startup images.

---

## Installation

### Prerequisites on PS Vita
- **Adrenaline** (`ux0:app/PSPEMUCFW`) installed.
- **`libshacccg.suprx`** runtime shader compiler library (required by **vitaGL** / **vitashark**), placed at `ur0:data/libshacccg.suprx` or `ur0:data/external/libshacccg.suprx` (commonly extracted with ShaRKBR33D / PSM Runtime; no `config.txt` plugin line is needed for it).
- *Note*: `vitashark` is statically linked into `eboot.bin` — no external `libshark` or `kubridge` plugin is required.

### Setup Steps
1. Transfer `BubblixManager.vpk` to your PS Vita and install it with VitaShell.
2. Launch **Bubblix Manager** from LiveArea.
3. On first launch, review the automatic taiHEN / ABM check in **Tools** and reboot your PS Vita if `*KERNEL` (`adrenaline_kernel.skprx`) was updated in `config.txt`.

---

## Building from Source

### Requirements
- [VitaSDK](https://vitasdk.org/) with `VITASDK` environment variable configured
- CMake `>= 3.16`
- VitaSDK packages/libraries: `vitaGL`, `imgui`, `vitashark`, `SceShaccCgExt`, `mathneon`, `curl`, `openssl`/`ssl`/`crypto`, `libpng`, `libjpeg-turbo`/`jpeg`, `zlib`, `taihen`

### Build Commands
```bash
mkdir -p build
cd build
cmake ..
cmake --build . -j1
```

The build produces `BubblixManager.vpk` containing `eboot.bin`, `bubble_stub.bin`, `bubblix_booter.suprx`, LiveArea assets, and embedded ABM v7 / v8 compatibility modules.

---

## Credits

- **theheroGAC** — Author & Developer of Bubblix Manager
- **Rinnegatamante** — [vitaGL](https://github.com/Rinnegatamante/vitaGL) & vitaShaRK
- **Team ONElua** — Adrenaline Bubble Manager & compatibility modules
- **shoui520** — AdrBubbleBooter-oss & isage 8.0.2 support
- **TheOfficialFloW** — Adrenaline
- **isage** — Adrenaline 8.x
- **LMAN** — original AdrBubbleBooter
- Built with **VitaSDK**, **Dear ImGui**, **vitaGL**, and **taiHEN**.
