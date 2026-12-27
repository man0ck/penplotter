<p align="center">
  <table border="0" cellpadding="10" cellspacing="0" style="border: none; margin-left: auto; margin-right: auto;">
    <tr>
      <td valign="bottom" width="50%" style="border: none; text-align: center;">
        <img src="https://github.com/user-attachments/assets/986eb6a7-c4bb-481a-ae74-7be6e8de2fb5" width="400" alt="Close-up of the pen plotter assembly" style="border-radius: 8px;">
        <br>
         </br>
        <em>Figure 1: The modified tool head and pen holder.</em>
      </td>
      <td valign="bottom" width="50%" style="border: none; text-align: center;">
        <img src="https://github.com/user-attachments/assets/373d6648-7dd4-4f04-af48-820adbe727ee" width="400" alt="Final printed pointillism artwork" style="border-radius: 8px;">
        <br>
        <em>Figure 2: Final pointillism output on paper.</em>
      </td>
    </tr>
  </table>
</p>

# CNC Pen Plotter Controller (v2.3)

A lightweight, modular, POSIX-compliant C application that converts images into pointillism G-code and streams it directly to a 3D printer (e.g., Creality Ender 3) via USB serial communication. It repurposes a standard FDM 3D printer into a high-precision single- or multi-color 2D pen plotter.

## Key Features
* **Live Multi-Stage ETA Dashboard:** Continuously shows elapsed, remaining, and estimated total duration for the **current stage**, **all stages combined**, and **every individual stage**—blending theoretical kinematics with live measured plotting speed (and recording actual durations for completed stages in `.plotjob`).
* **Multi-Stage / Multi-Day Color Plotting & Paper Re-Alignment:** Print one color pass at a time, save progress to a `.plotjob` checkpoint file, power off the printer overnight, and resume the next color on another day—complete with a safe **2-point hover XY paper alignment check** (`[L]` lift toggle to `25 mm`, `[R]` repeat) and flexible Z re-calibration (full 5-point re-leveling or quick 1-point center touch-off).
* **Guided Interactive Mode (No Arguments Needed):** Simply run `./plotter` and follow a beginner-friendly REPL loop with plain-language explanations, auto-detected USB serial ports, an image file picker, suggested defaults, and remembered answers across repeat jobs.
* **Preview Image & Printer-Free Dry-Run (`Preview only` / `--dry-run`):** Simulate the exact pointillism dot matrix and color separation into a crisp PNG or BMP preview image—plus physical size, dot count, and time estimate—without connecting a printer.
* **DIN A5 Paper Layout (`5 mm` Margin & Auto-Centering):** Configured for portrait **DIN A5 (`148 × 210 mm`)** sheets aligned at `(X=62, Y=30 mm)` with a `5 mm` safety margin around the edges (`138 × 185 mm` printable area spanning `X=67..204 mm`, `Y=35..219 mm`, safely inside `220 × 220 mm` Marlin soft endstops). Images are automatically downscaled with preserved aspect ratio and centered symmetrically inside the printable area (including 5-point leveling and 2-point XY alignment bounds).
* **5-Point Interactive Paper Leveling:** Interactively calibrate the 4 image corners plus the center via keyboard (`0.50`, `0.10`, `0.05`, and `0.02 mm` precision steps). Builds a 4-triangle piecewise-linear surface mesh that dynamically compensates bed tilt and paper sag for every single dot. On Pass 2+, only a quick 1-point center touch-off is needed to match the new pen length while keeping the saved bed shape.
* **Safe `1.0 mm` Z-Lift & Anti-Drift Z Control:** Uses a reliable `1.0 mm` inter-dot retraction height above the local leveled paper surface, applies conservative Z-axis acceleration (`M201 Z40`) and jerk (`M205 Z0.20`) limits on startup to prevent cumulative Z step loss under gravity, and suppresses redundant sub-`0.05 mm` uphill micro-pre-lifts.
* **Beginner-Friendly Step-by-Step Guidance:** Clear numbered terminal checklists walk first-time users through pre-flight checks, clamping the pen, interactive leveling, and multi-color pen swaps.
* **Multi-Color Channel Separation:** Supports `mono`, `rgb`, `rgbk`, and `cmyk` with 4x4 Bayer pointillist color mixing and lightest-to-darkest pass ordering so at most one pen touches each coordinate.
* **Direct Serial Streaming & Boustrophedon Pathing:** Streams G-code over 115200 baud UART with synchronous `ok` flow control, TX/RX logging, and zigzag row traversal.

---

## Project Architecture

```text
├── include/
│   ├── config.h      # Bed geometry, Z safety planes, leveling steps, and preview settings
│   ├── serial.h      # POSIX UART connection & G-code TX/RX interface
│   ├── image.h       # Image loading, bed aspect-ratio scaling, RGBA block sampling
│   ├── color.h       # Channel analysis (MONO/RGB/RGBK/CMYK) & multi-pass planning
│   ├── job_state.h   # Multi-stage .plotjob checkpoint persistence & pass selection
│   ├── preview.h     # Pointillism PNG / BMP preview renderer (zero external encoder deps)
│   ├── leveling.h    # 5-point piecewise-linear paper surface mesh & Z interpolation
│   ├── plotter.h     # CNC homing, interactive leveling, pen swaps, and plotting loop
│   ├── ui.h          # CLI flag parsing, raw keyboard jogging, onboarding prompts & ETA
│   ├── wizard.h      # Guided interactive REPL session state & prompt interface
│   └── stb_image.h   # Single-header image decoder library
├── src/
│   ├── main.c        # Entry point: guided mode loop or CLI arguments, job orchestration
│   ├── serial.c      # UART termios configuration and synchronous command streaming
│   ├── image.c       # Downsampling and alpha-over-white compositing
│   ├── color.c       # Chromatic separation and 4x4 Bayer pointillist assignment
│   ├── job_state.c   # .plotjob serialization, plan validation, and pass resolution
│   ├── preview.c     # Anti-aliased dot rendering and spec-compliant PNG / BMP writer
│   ├── leveling.c    # 4-triangle corner/center interpolation and pen reference tracking
│   ├── plotter.c     # Hardware motion, 5-point keyboard probe, and dynamic Z plotting
│   ├── ui.c          # Terminal UI, raw TTY key handling, and step-by-step guidance
│   └── wizard.c      # Guided interactive setup: main menu, step-by-step prompts, port detection & file picker
├── tests/
│   ├── test_framework.h # Lightweight dependency-free C unit test harness
│   ├── test_unit.c      # Unit tests for image, color, leveling, preview, CLI, and wizard
│   └── test_cli.sh      # End-to-end CLI and guided REPL integration tests
└── Makefile          # Out-of-source build into build/ producing ./plotter
```

---

## Requirements
* **Hardware:** 3D Printer running Marlin firmware (or compatible), a custom pen mount, and a USB connection to the host. *(Not required for the "Preview only" menu option or `--dry-run` / `--preview` mode.)*
* **Software:** A POSIX-compliant OS (Linux, macOS), GCC, and `make`.
* **Dependencies:** Bundled `include/stb_image.h` (public domain image loader); preview PNG/BMP export is implemented directly in pure C with no extra libraries.

## Compilation

Open your terminal in the repository root and run:

```bash
make
```
This compiles all modules in `src/` with `-O3` optimizations into `build/` and links the `plotter` executable. Run `make clean` to remove build artifacts.

## Running Tests

Run the C unit tests and CLI/guided-mode integration tests with:

```bash
make test
```
This builds `build/test_unit` (testing `image`, `color`, `leveling`, `preview`, `ui`, and `wizard`) and executes `tests/test_cli.sh` against `./plotter`.

---

## Quick Start: Guided Mode (Recommended)

After compiling (`make`), launch the guided assistant without any arguments (or with `-i` / `--interactive`):

```bash
./plotter
```

You are greeted by a main menu (`1) Plot an image with the printer`, `2) Resume a saved multi-stage job`, `3) Preview only`, `4) Help`, `5) Quit`) and guided step by step through each setting. After a job finishes (or if you press `q` to cancel), you return to the main menu with your previous answers saved as defaults.

| Step | What is asked | Suggestion / Default |
| :--- | :--- | :--- |
| **1. Input Image** | Pick an image from the current folder or enter a file/folder path | Previous image (if any) |
| **2. Color Mode** | Choose `mono`, `rgb`, `rgbk`, or `cmyk` with pen list shown | `mono` (or previous choice) |
| **3. Schedule** *(Multi-color plot only)* | Print all colors in one session or **Multi-stage** (`.plotjob` checkpoint) | All at once |
| **4. USB Serial Port** *(Plot only)* | Pick an auto-detected USB port or type a device path (`r` rescans) | First detected port (or previous) |
| **5. Pen Pressure (`Z` offset)** *(Plot only)* | Fine pressure adjustment (`-2.0` to `+2.0 mm`) | `-0.10 mm` (recommended) |
| **6. Paper Leveling** *(Plot only)* | Enable or skip 5-point interactive paper calibration | Yes (recommended) |
| **7. Preview Image** | Output filename (`.png` / `.bmp`); optional when plotting | `preview.png` (Preview only) / No (Plot) |

```text
========================================================================
  CNC PEN PLOTTER CONTROLLER (v2.3) - GUIDED MODE
========================================================================
  This assistant guides you step by step through every setting.
  - Press ENTER to accept suggested defaults.
  - Type 'q' at any prompt to go back to the main menu.
  Tip: Try 'Preview only' first to check your image without a printer.

========================================================================
  MAIN MENU
========================================================================
  1) Plot an image with the printer
  2) Resume a saved multi-stage job (continue next color)
  3) Preview only - simulate the result, no printer needed (recommended first)
  4) Help - what do I need?
  5) Quit

  Choose an option [1-5]: 3
```

**Tips for Guided Mode:**
* Press **ENTER** alone at any prompt to accept the suggested default.
* Type **`q`** at any prompt to cancel and return to the main menu.
* Type a **number** to select from lists, or type a **folder path** (e.g., `~/Pictures`) in the image step to browse another directory.
* You can **drag and drop** an image file directly into the terminal; surrounding quotes are stripped automatically.
* Both dot (`.`) and comma (`,`) decimals are accepted for the Z pressure offset (e.g., `-0,1`).
* If a serial port shows `[no permission]`, run `sudo usermod -aG dialout $USER` and log out and back in once.

---

## Multi-Stage / Multi-Day Color Plotting

Large multi-color artworks (such as `cmyk` or `rgbk`) do not have to be finished in a single day. You can split a job across multiple sessions while keeping both XY registration and Z pen pressure accurate:

1. **Start a Multi-Stage Job:** Choose **Multi-stage** in Guided Mode (or pass `--job poster.plotjob --pass 1`). After each color pass completes, the `.plotjob` checkpoint records which passes are `[DONE]`, total dots/time, and the calibrated 5-point surface mesh.
2. **Pause Overnight:** When prompted after a pass (or after a single-pass run), choose **stop & save**, unclamp and cap your pen so it stays fresh, and leave the paper taped flat on the bed if possible (or mark a corner before removing it).
3. **Resume the Next Day (`2) Resume a saved multi-stage job` or `--resume poster.plotjob`):**
   * **Homing Without Pen (`G28`):** The printer homes safely before you clamp the next pen at `(X=45.0, Y=35.0, Z=10.0 mm)`.
   * **2-Point Paper XY Alignment Check:** The head lifts to `Z=25.0 mm` before every XY travel and lowers to hover safely (`Z=11.0 mm`) over 2 maximally separated already-printed dots (checking both position and rotation without touching ink). Use `L` to lift to `Z=25.0 mm` whenever you need to shift or rotate the paper, `L` again to lower and inspect, and `R` to re-check from Point 1.
   * **Z Depth Re-Calibration:** Choose **Full 5-point paper leveling** (recommended if the paper was moved or the printer was powered off) or **Quick 1-point center touch-off** (if the paper stayed taped and only the new pen length needs matching).

---

## Advanced: Command-Line Arguments (Scripting)

If you already know your parameters or want to run from a script without interactive setup prompts, you can pass everything directly on the command line:

### Live Plotting
```bash
./plotter <serial_port> <image_file> <z_offset> [color_mode] [options]
```

### Resume Multi-Stage Job
```bash
./plotter --resume <job_file.plotjob> [--pass <all|next|1-4|color>] [options]
```

### Dry-Run & Preview (No Printer Required)
```bash
./plotter --dry-run <image_file> [color_mode] [--preview <output.png|output.bmp>]
```

### Arguments & Options
1. **`<serial_port>`**: Path to your printer's USB serial interface (e.g., `/dev/ttyUSB0` or `/dev/ttyACM0` on Linux; `/dev/cu.usbserial-...` on macOS). *(Ensure your Linux user is in the `dialout` group: `sudo usermod -aG dialout $USER`).*
2. **`<image_file>`**: Input image path (`PNG`, `JPG`, `BMP`, etc.). Scaled automatically to fit within the **DIN A5 printable area (`138 × 185 mm`)**—derived from a `148 × 210 mm` sheet placed at `(X=62, Y=30 mm)` with a `5 mm` safety margin (`X=67..204 mm`, `Y=35..219 mm`, safely inside Marlin's `220 × 220 mm` soft-endstop limits)—and centered automatically while preserving aspect ratio; transparent areas are composited onto white paper.
3. **`<z_offset>`**: Fine pressure adjustment relative to the calibrated paper surface (`-2.0` to `+2.0 mm`):
   * `0.0`: Light kiss at the calibrated paper plane.
   * `-0.1` / `-0.2`: Slightly firmer dot pressure (recommended for crisp dots).
   * `+0.1`: Slightly lighter touch for soft felt tips.
4. **`[color_mode]`** *(optional, default `mono`)*: `mono`, `rgb` (`RED → GREEN → BLUE`), `rgbk` (`RED → GREEN → BLUE → BLACK`), or `cmyk` (`YELLOW → MAGENTA → CYAN → BLACK`).
5. **`-i`, `--interactive`, `--wizard`**: Explicitly launches the guided interactive setup.
6. **`--dry-run`**: Analyzes the image, prints physical dimensions, dot counts, and estimated plot duration, and exports a preview image (default: `preview.png`) without opening any serial port.
7. **`--preview <file.png|file.bmp>`**: Saves a simulated pointillism preview image showing every dot in its assigned pen color (works both standalone and alongside a live plot).
8. **`--job <file.plotjob>`**: Saves multi-stage progress and the 5-point bed mesh to a checkpoint file.
9. **`--resume <file.plotjob>`**: Resumes a saved multi-stage job (`--pass next`, `--align`, and `--relevel` enabled by default).
10. **`--pass <all|next|1-4|color>`**: Chooses which pass(es) to plot (e.g., `--pass 1`, `--pass next`, `--pass magenta`).
11. **`--port <serial_port>` / `--z-offset <mm>`**: Overrides the serial port or Z pressure saved in a `.plotjob` file.
12. **`--align` / `--no-align`**: Enables or skips the 2-point paper XY hover alignment check.
13. **`--relevel` / `--center-touch` / `--no-leveling`**: Selects full 5-point leveling, quick 1-point center touch-off (reusing the saved 5-point bed shape), or flat `Z=10.0 mm` without leveling.

**Example executions:**
```bash
# Start the guided assistant (recommended)
./plotter

# Preview a 4-color RGBK job without connecting the printer
./plotter --dry-run illustration.png rgbk --preview preview_rgbk.png

# Live monochrome plot with interactive 5-point paper leveling
./plotter /dev/ttyUSB0 my_artwork.png -0.10

# Day 1: Start a 4-color CMYK plot, print Pass 1 (YELLOW), and save progress
./plotter /dev/ttyUSB0 poster.png -0.10 cmyk --job poster.plotjob --pass 1

# Day 2: Resume next unfinished pass with 2-point XY alignment & full 5-point re-leveling
./plotter --resume poster.plotjob

# Day 2 (paper stayed taped): Resume MAGENTA pass with quick 1-point center touch-off
./plotter --resume poster.plotjob --pass magenta --center-touch --no-align
```

---

## Step-by-Step Interactive Workflow

0. **Guided Setup (or Command-Line Arguments):** If launched without arguments, the assistant prompts you for the mode, image, color mode, serial port, Z pressure, leveling preference, and optional preview.

1. **Pre-Scan & Optional Preview:** Scales the image, builds the color dot matrix, prints the dot count per channel, and writes the preview image if requested.
2. **Step 1 — Firmware Bed Check (`M211`) & Pre-Flight Safety Check:** Queries Marlin's soft-endstop limits (aborting cleanly before any motion if a job would exceed `Max X/Y`), then confirms the **DIN A5 paper** is taped flat (front-left corner at `(X=62, Y=30 mm)`) and **no pen is inserted yet** before homing.
3. **Connection & Homing (`G28`):** Opens UART, homes X/Y/Z, disables stepper idle timeout (`M84 S0`), applies conservative Z-axis motion limits (`M201 Z40`, `M205 Z0.20`) to protect against cumulative Z step loss, moves to `(X=45.0, Y=35.0)`, and lowers to `Z=10.0 mm`.
4. **Step 2 — Insert & Clamp Pen:** Guides you through loosening the holder screws, sliding the requested pen color down until it lightly touches the paper, and tightening the screws.
5. **Step 3 — 5-Point Precision Paper Leveling:** Moves across the 4 image corners (**Front-Left**, **Front-Right**, **Back-Right**, **Back-Left**) and the **Image Center**. At each point, use the keyboard to dial in exact paper contact:
   * `W` / `Up Arrow` = Move UP | `S` / `Down Arrow` = Move DOWN
   * `1` = `0.50 mm` | `2` = `0.10 mm` | `3` = `0.05 mm` | `4` = `0.02 mm`
   * `ENTER` / `SPACE` = Save point & continue | `Q` = Safe abort (`Z=25.0 mm`)
6. **Dynamic Z Plotting (`1.0 mm` Lift) & Live ETA Dashboard:** Executes the Boustrophedon dot path while dynamically interpolating the local paper height across the 4-triangle mesh, retracting `1.0 mm` above the local surface between dots, and pre-lifting uphill only for height increases `>= 0.05 mm` (avoiding redundant micro-lifts). An in-place multi-line dashboard continuously updates elapsed, remaining, and estimated total time for the current stage, all stages combined, and each individual stage.
7. **Multi-Color Pen Swaps *(when multiple passes are active)*:** Lifts to `Z=25.0 mm`, prompts removal of the finished pen, re-homes `G28`, guides clamping of the next pen, and runs a quick **1-point center touch-off** to match the new pen length while preserving the 5-point bed geometry.
8. **Completion:** Lifts to `Z=25.0 mm`, pushes the bed forward (`Y=190.0 mm`) for easy paper removal, drains the motion buffer (`M400`), and closes the serial connection.
