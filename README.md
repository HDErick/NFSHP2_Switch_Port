# Need for Speed: Hot Pursuit 2 — Switch Port 2.0

Native Nintendo Switch and Nintendo Switch 2 ports of the PlayStation 2 game engine.

| Console | Version 2.0 renderer | Release NRO | Handheld / docked resolution | Default gameplay cap |
| --- | --- | --- | --- | --- |
| Nintendo Switch | **Deko3D**, with **PGO optimization** | `NFSHP2-Switch.nro` | 1280×720 | 30 FPS |
| Nintendo Switch 2 | **Drako3D** | `NFSHP2-Switch2.nro` | 1920×1080 | 60 FPS |

Version 2.0 uses the native GPU backends in the regular release builds. The
Switch 1 release includes profile-guided optimization (PGO) from gameplay
training with the native renderer. Both builds include renderer stability,
scene submission and road-highlight fixes. Detailed diagnostic logging and
PGO training are disabled in the downloadable builds.

**Required game: PlayStation 2 PAL version 1.00 (SLES-50731).** Supply the original
`ZDIR.BIN` and `ZZDATA.BIN` from the disc's `NFSHP2` directory. Game data is not
included in this repository, the NROs, or the release downloads.

## Web installer and downloads

Use the [web installer](https://HDErick.github.io/NFSHP2_Switch_Port/) with your
unmodified **PAL 1.00 ISO**. Switch 1 is selected by default; choose Switch 2
when needed. The installer verifies the revision, extracts the two archives,
and adds the matching NRO to a **ZIP**. Extract the ZIP onto your SD card root.
The ISO stays on your device, and the installation ZIP does not replace saves
or settings.

Both console NROs are also available as loose files in the
[version 2.0 release](https://github.com/HDErick/NFSHP2_Switch_Port/releases/tag/v2.0).
For manual installation, follow the console folder layouts below. When updating
the original Switch port, rename the old `switch/NFSHP2/` folder to
`switch/NFSHP2-Switch/` to retain saves, then replace its NRO.

## Nintendo Switch

The regular Switch 1 release uses **native Deko3D** and **PGO optimization**.
It renders at **720p in handheld and docked modes**, with a default **30 FPS**
gameplay cap. PGO is already applied: players do not need to collect profiles,
and this NRO does not save PGO checkpoints to the SD card.

Main-view scenery distance is fixed at **0.3×** and mirror distance at **0.5×**.
Vehicle LOD uses **1.75×**, with the **35/50** scenery near-detail range and the
reduced scene profile. Solo play uses the slower reflection refresh schedule,
updating one camera face per source refresh. Vehicle visibility is kept
independent of the reduced scenery distance. FPS does not dynamically change
these settings.

Handheld mode requests the **460.8 MHz GPU** APM profile; docked mode uses the
system profile. The port does not change the CPU clock.

### Build requirements and command

- devkitPro with devkitA64, libnx, Switch tools (`elf2nro`, `nacptool`),
  **Deko3D** and the **`uam` shader compiler**.
- CMake **3.24+**, GNU Make, and Switch portlibs for **libpng and zlib**.
- Host Python 3 with Pillow for the project-root `icon.png`. Set
  `HP2_ICON_PYTHON` if the default Python does not have Pillow.
- On Windows, run the script from the devkitPro MSYS2 shell.

From the repository root:

```sh
export DEVKITPRO=/opt/devkitpro
# Optional: export HP2_ICON_PYTHON=/path/to/python-with-pillow
JOBS=6 bash tools/nx/build-native-switch1.sh
```

Output: `build-nx/native-deko3d/NFSHP2-Switch.nro`, with its matching `.elf` for
crash symbolization. This builds the Deko3D renderer with LTO, diagnostics off,
and the normal shadow path. The project-root `icon.png` and `buttons.png` are
embedded; NRO author is **HDErick**, version **2.0**.

The source build defaults to **PGO off** because compatible training profiles
are local build inputs and are not distributed with the source. Reproducing a
PGO build requires matching native-renderer profiles and the same compiler.
See [native renderer and PGO notes](docs/Native-GPU.md#fresh-switch-1-pgo-training).
The released `NFSHP2-Switch.nro` is the optimized build, not the training NRO.

### Install and run

Copy the release NRO (or your source build) and the two PAL 1.00 archives to:

```text
sdmc:/switch/NFSHP2-Switch/
  NFSHP2-Switch.nro
  ZDIR.BIN
  ZZDATA.BIN
  config.txt          (created on first boot)
  Saves/              (created automatically)
```

Launch through the Homebrew Menu in **full application mode**. Keep the matching
`.elf` locally when testing your own builds; it is not needed on the SD card.

### Frame rate, FPS counter and language

On first boot the port creates `config.txt` beside the running NRO:

```ini
frame_limit=30
show_fps=0
```

`frame_limit=0` means uncapped; manual values **1–60** are accepted on Switch 1.
The menu offers 20, 24, 25, 30, 40, 45, 50, 60 and Uncapped. The cap controls
gameplay presentation, including the pause scene; simulation and audio retain
their existing update rates. Frontend menus use synchronized pacing.

**Frame Rate** and **Show FPS** are the first two rows in **Display Options**
and **Pause > Options > Display**. Change them with left/right; leaving Display
saves them to `config.txt`. Show FPS defaults to Off. Config file edits take
effect on the next launch, and existing settings override first-boot defaults.

Choose the language on the PAL selector at each boot. That session choice,
including changes in Options, is preserved when loading a profile. Language is
not stored in `config.txt`; legacy `language=` entries are ignored. Legacy
`adaptive_draw_distance` and `test_low_quality` entries are also ignored.

### Controllers

Menus and single-player races accept input from any connected controller slot,
including handheld controls. Controllers share player one until a two-player
Challenge session is confirmed. Single Joy-Con input is mapped for horizontal
use; the Minus button on a single left Joy-Con acts as Start.

Confirming a two-player Challenge before car selection opens the libnx controller
connection screen for two players. Controller order there assigns P1 and P2.
Cancelling keeps you in race setup. Inputs remain separate through two-player
car selection and gameplay; returning to Challenge setup or the main menu
restores shared controls. Buttons held while closing the connection screen are
ignored until released.

### Custom controller artwork

Place your own **8-bit RGBA PNGs** with transparent backgrounds in
`sdmc:/switch/NFSHP2-Switch/Glyphs/`. Restart the game after changing them.

| File | Size | Replaces |
| --- | --- | --- |
| `buttons.png` | 128Ã—256 | The complete `BUTTONSOUT` atlas used for menu and help prompts |
| `controller.png` | 256Ã—152 | The controller picture for all four Switch gamepad layouts |
| `controller30.png` through `controller33.png` | 256Ã—152 each | Optional per-layout pictures that take precedence over `controller.png` |

The Switch uses B to back out of menus and maps the original Square driving action (reverse in the default layout) to B in a race. The game remaps the face-button prompts for each context.

The atlas uses 26Ã—28 cells with no spacing. Coordinates start at the
top-left. Keep each icon inside its cell and leave unused pixels transparent.
The NRO includes the project-root `buttons.png` by default. A valid SD
card `buttons.png` takes precedence over the embedded atlas.

| Top Y | X = 0 | X = 26 | X = 52 | X = 78 |
| --- | --- | --- | --- | --- |
| 0 | + | X | Right stick down | D-pad variant |
| 28 | âˆ’ | B | Right stick up | Left stick click |
| 56 | Right stick left/right | ZL | Left stick down | |
| 84 | D-pad down | ZR | Left stick up | |
| 112 | D-pad up | L | Right stick click | |
| 140 | D-pad right | R | D-pad variant | |
| 168 | D-pad left | Left stick up/down | Steering wheel | |
| 196 | Y | Left stick left/right | Pedal | |
| 224 | A | Right stick up/down | Pedal | |

## Nintendo Switch 2

The Switch 2 release uses **native Drako3D with libounce**. It renders at
**1920×1080 in handheld and docked modes**, fitting the full display even when
a saved game profile contains another resolution. The default gameplay cap is
**60 FPS**, with Show FPS off. The Switch 1 GPU clock profile is not applied.

At 60, 75 and 90 FPS, the scene uses the higher-detail profile: main and mirror
distance **1.0×**, scenery LOD **3.0×**, vehicle LOD **2.5×**, and the **125/165**
scenery near-detail range.

**120 FPS and Uncapped use the Switch 1 scene-detail constraints**: scenery LOD
1.0×, vehicle LOD 1.75×, the 35/50 near-detail range, reduced opponent detail
and secondary effects, a slower reflection refresh, and 0.5× mirror distance.
Main draw distance stays **1.0×** and rendering stays **1080p**. Changes apply
live at a frame boundary. A 120 FPS cap does not guarantee 120 FPS on every track.

### Build requirements and command

- devkitPro/devkitA64, CMake **3.24+**, GNU Make, Switch tools, and host Python 3
  with Pillow, as for Switch 1.
- [ounce-devkit](https://github.com/ouncebrew/ounce-devkit), including libounce
  and `$DEVKITPRO/libounce/cmake/Switch2.cmake`.
- An external **Drako3D** SDK with matching `drako3d.h` and `libdrako3d.a`.
- An external **uam2rt** SDK prefix containing `include/` and `lib/libuam2rt.a`,
  plus Switch 2 portlibs for **libpng, zlib and zstd**.

From the repository root in the devkitPro shell:

```sh
export DEVKITPRO=/opt/devkitpro
export HP2_DRAKO3D_INCLUDE=/path/to/drako3d/include
export HP2_DRAKO3D_LIBRARY=/path/to/drako3d/lib/libdrako3d.a
export HP2_UAM2RT_SDK=/path/to/sdk/opt/devkitpro/portlibs/switch2
# Optional: export HP2_ICON_PYTHON=/path/to/python-with-pillow
JOBS=6 bash tools/nx/build-native-switch2.sh
```

Output: `build-nx/native-drako3d/NFSHP2-Switch2.nro`, with its matching `.elf`.
This is a Release/LTO build with diagnostics and PGO training off. Switch 1
profiles are not used for Switch 2. The project-root `icon.png` and `buttons.png`
are embedded; NRO author is **HDErick**, version **2.0**.

The native release builds do not link the Vulkan loader or NVK driver. Drako3D,
uam2rt and graphics SDK files remain external and must not be committed to
this repository.

### Install and display settings

Use the same **PAL 1.00 (SLES-50731)** game archives as Switch 1:

```text
sdmc:/switch/NFSHP2-Switch2/
  NFSHP2-Switch2.nro
  ZDIR.BIN
  ZZDATA.BIN
  config.txt          (created on first boot)
  Saves/              (created automatically)
```

Launch with the Switch 2 homebrew environment in **full application mode**.
Saves, config and optional `Glyphs/` overrides are separate from the Switch 1
installation. The same controller, artwork and session-language behavior applies.

Default config:

```ini
frame_limit=60
show_fps=0
```

Choose **120 FPS** or **Uncapped** in Display Options, or edit `frame_limit`.
Switch 2 accepts **1–120**, or **0** for uncapped, and adds 75, 90 and 120 FPS
to the menu choices. Above 60 FPS or uncapped, the window requests **120 Hz with
VRR** through libounce, subject to display and system support. Render resolution
stays 1080p, and the original PAL simulation/audio timing is retained.

## Native shaders and diagnostics

Deko3D embeds offline-compiled GPU programs generated by `uam`. Drako3D embeds
the shader sources and compiles the fixed program set with **uam2rt at device
startup**. There is no per-draw Vulkan pipeline compilation in these native
builds. **`VulkanPipelineCache.bin` is not needed or used by the native releases**;
the earlier Vulkan cache and asynchronous-pipeline instructions apply only to
the optional legacy Vulkan renderer.

Normal releases disable detailed diagnostic logging and GPU validation while
keeping the optional FPS display. Native GPU errors can write
`NFSHP2_native_error.txt` beside the NRO. Developer diagnostics, training builds,
and rendering details are documented in [Native GPU notes](docs/Native-GPU.md)
and the [Switch 2 diagnostics guide](docs/Switch2-Performance-Diagnostics.md).

Porting references: [OpenBLOPS-NX](https://github.com/HDErick/OpenBLOPS-NX),
[BO2 native backends](https://github.com/Wiiucoop/bo2-switch-port/tree/NX), and
[SafeHouse Switch 2 PR #65](https://github.com/FridiNaTor1/SafeHouse/pull/65).

Third-party notices: [SDL2](third_party/SDL2/LICENSE.txt) ·
[Vulkan headers](third_party/vulkan/LICENSE.md) ·
[Vulkan loader](third_party/vulkan/LICENSE-Loader.txt).
