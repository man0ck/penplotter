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

# CNC Pen Plotter Controller (v2.1)

A lightweight, modular, POSIX-compliant C application that converts images into pointillism G-code and streams it directly to a 3D printer (e.g., Creality Ender 3) via USB serial communication. It repurposes a standard FDM 3D printer into a high-precision single- or multi-color 2D pen plotter.

## Key Features
* **Preview Image & Printer-Free Dry-Run (`--dry-run` / `--preview`):** Simulate the exact pointillism dot matrix and color separation into a crisp PNG or BMP preview image—plus physical size, dot count, and time estimate—without connecting a printer.
* **5-Point Interactive Paper Leveling:** Interactively calibrate the 4 image corners plus the center via keyboard (`0.50`, `0.10`, `0.05`, and `0.02 mm` precision steps). Builds a 4-triangle piecewise-linear surface mesh that dynamically compensates bed tilt and paper sag for every single dot. On Pass 2+, only a quick 1-point center touch-off is needed to match the new pen length while keeping the saved bed shape.
* **Optimized `1.0 mm` Z-Lift (Hub):** Reduced inter-dot Z retraction from `1.5 mm` to `1.0 mm`—safely enabled by dynamic surface leveling—for faster print times and reduced Z-axis leadscrew wear.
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
│   ├── preview.h     # Pointillism PNG / BMP preview renderer (zero external encoder deps)
│   ├── leveling.h    # 5-point piecewise-linear paper surface mesh & Z interpolation
│   ├── plotter.h     # CNC homing, interactive leveling, pen swaps, and plotting loop
│   ├── ui.h          # CLI flag parsing, raw keyboard jogging, onboarding prompts & ETA
│   └── stb_image.h   # Single-header image decoder library
├── src/
│   ├── main.c        # Application lifecycle, dry-run/preview orchestration & plotting
│   ├── serial.c      # UART termios configuration and synchronous command streaming
│   ├── image.c       # Downsampling and alpha-over-white compositing
│   ├── color.c       # Chromatic separation and 4x4 Bayer pointillist assignment
│   ├── preview.c     # Anti-aliased dot rendering and spec-compliant PNG / BMP writer
│   ├── leveling.c    # 4-triangle corner/center interpolation and pen reference tracking
│   ├── plotter.c     # Hardware motion, 5-point keyboard probe, and dynamic Z plotting
│   └── ui.c          # Terminal UI, raw TTY key handling, and step-by-step guidance
└── Makefile          # Out-of-source build into build/ producing ./plotter
```

---

## Requirements
* **Hardware:** 3D Printer running Marlin firmware (or compatible), a custom pen mount, and a USB connection to the host. *(Not required for `--dry-run` / `--preview` mode.)*
* **Software:** A POSIX-compliant OS (Linux, macOS), GCC, and `make`.
* **Dependencies:** Bundled `include/stb_image.h` (public domain image loader); preview PNG/BMP export is implemented directly in pure C with no extra libraries.

## Compilation

Open your terminal in the repository root and run:

```bash
make
```
This compiles all modules in `src/` with `-O3` optimizations into `build/` and links the `plotter` executable. Run `make clean` to remove build artifacts.

---

## Usage & Command Line Arguments

### Live Plotting
```bash
./plotter <serial_port> <image_file> <z_offset> [color_mode] [--preview <file>] [--no-leveling]
```

### Dry-Run & Preview (No Printer Required)
```bash
./plotter --dry-run <image_file> [color_mode] [--preview <output.png|output.bmp>]
```

### Arguments & Options
1. **`<serial_port>`**: Path to your printer's USB serial interface (e.g., `/dev/ttyUSB0` or `/dev/ttyACM0` on Linux; `/dev/cu.usbserial-...` on macOS). *(Ensure your Linux user is in the `dialout` group: `sudo usermod -aG dialout $USER`).*
2. **`<image_file>`**: Input image path (`PNG`, `JPG`, `BMP`, etc.). Scaled automatically to fit within `173 x 195 mm` while preserving aspect ratio; transparent areas are composited onto white paper.
3. **`<z_offset>`**: Fine pressure adjustment relative to the calibrated paper surface (`-2.0` to `+2.0 mm`):
   * `0.0`: Light kiss at the calibrated paper plane.
   * `-0.1` / `-0.2`: Slightly firmer dot pressure (recommended for crisp dots).
   * `+0.1`: Slightly lighter touch for soft felt tips.
4. **`[color_mode]`** *(optional, default `mono`)*: `mono`, `rgb` (`RED → GREEN → BLUE`), `rgbk` (`RED → GREEN → BLUE → BLACK`), or `cmyk` (`YELLOW → MAGENTA → CYAN → BLACK`).
5. **`--dry-run`**: Analyzes the image, prints physical dimensions, dot counts, and estimated plot duration, and exports a preview image (default: `preview.png`) without opening any serial port.
6. **`--preview <file.png|file.bmp>`**: Saves a simulated pointillism preview image showing every dot in its assigned pen color (works both standalone and alongside a live plot).
7. **`--no-leveling`**: Skips the interactive 5-point paper leveling sequence and plots at the flat `VIRTUAL_ZERO_PLANE_Z` (`10.0 mm`).

**Example executions:**
```bash
# Preview a 4-color RGBK job without connecting the printer
./plotter --dry-run illustration.png rgbk --preview preview_rgbk.png

# Live monochrome plot with interactive 5-point paper leveling
./plotter /dev/ttyUSB0 my_artwork.png -0.10

# Live 4-color CMYK plot + save preview image beforehand
./plotter /dev/ttyUSB0 poster.png -0.10 cmyk --preview poster_check.png
```

---

## Step-by-Step Interactive Workflow

1. **Pre-Scan & Optional Preview:** Scales the image, builds the color dot matrix, prints the dot count per channel, and writes the preview image if requested.
2. **Step 1 — Pre-Flight Safety Check:** Confirms the paper is taped flat and **no pen is inserted yet** before the printer homes.
3. **Connection & Homing (`G28`):** Opens UART, homes X/Y/Z, disables stepper idle timeout (`M84 S0`), moves to `(X=45.0, Y=35.0)`, and lowers to `Z=10.0 mm`.
4. **Step 2 — Insert & Clamp Pen:** Guides you through loosening the holder screws, sliding the requested pen color down until it lightly touches the paper, and tightening the screws.
5. **Step 3 — 5-Point Precision Paper Leveling:** Moves across the 4 image corners (**Front-Left**, **Front-Right**, **Back-Right**, **Back-Left**) and the **Image Center**. At each point, use the keyboard to dial in exact paper contact:
   * `W` / `Up Arrow` = Move UP | `S` / `Down Arrow` = Move DOWN
   * `1` = `0.50 mm` | `2` = `0.10 mm` | `3` = `0.05 mm` | `4` = `0.02 mm`
   * `ENTER` / `SPACE` = Save point & continue | `Q` = Safe abort (`Z=25.0 mm`)
6. **Dynamic Z Plotting (`1.0 mm` Lift):** Executes the Boustrophedon dot path while dynamically interpolating the local paper height across the 4-triangle mesh and retracting `1.0 mm` above the local surface between dots.
7. **Multi-Color Pen Swaps *(when multiple passes are active)*:** Lifts to `Z=25.0 mm`, prompts removal of the finished pen, re-homes `G28`, guides clamping of the next pen, and runs a quick **1-point center touch-off** to match the new pen length while preserving the 5-point bed geometry.
8. **Completion:** Lifts to `Z=25.0 mm`, pushes the bed forward (`Y=190.0 mm`) for easy paper removal, drains the motion buffer (`M400`), and closes the serial connection.
