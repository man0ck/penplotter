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

# CNC Pen Plotter Controller (v2.0)

A lightweight, modular, POSIX-compliant C application that converts images into pointillism G-code and streams it directly to a 3D printer (e.g., Creality Ender 3) via USB serial communication. It repurposes a standard FDM 3D printer into a high-precision single- or multi-color 2D pen plotter.

## Key Features
* **Multi-Color Channel Separation:** Supports monochrome (`mono`) as well as multi-pass color plotting (`rgb`, `rgbk`, `cmyk`). Uses chroma/luminance analysis and deterministic 4x4 Bayer pointillist mixing so at most one pen touches any coordinate—preventing paper over-saturation and nib contamination.
* **Hardware-Safe Multi-Pass Pen Swaps:** Automatically orders passes from lightest to darkest ink, skips empty color channels (`0` dots), and re-homes axes (`G28`) between pen changes to eliminate accumulated Z-leadscrew backlash or accidental belt shifts during manual handling.
* **Direct Serial Streaming:** Streams G-code directly to Marlin firmware over 115200 baud UART with synchronous `ok` flow control and full TX/RX logging.
* **Boustrophedon Toolpath:** Minimizes travel overhead via row-by-row zigzag pathing (left-to-right, then right-to-left).
* **Pause-Isolated Multi-Pass ETA:** Pre-scans all color layers up front and excludes manual calibration/pen-change pauses from runtime timing for accurate per-layer and total ETAs.
* **Virtual Zero Plane:** Abstracts physical nozzle height (`Z=10.0 mm`) so pens are calibrated directly against the paper surface while drawing pressure is tuned via `<z_offset>`.

---

## Project Architecture

```text
├── include/
│   ├── config.h      # Bed geometry, Z safety planes, feedrates, and thresholds
│   ├── serial.h      # POSIX UART connection & G-code TX/RX interface
│   ├── image.h       # Image loading, bed aspect-ratio scaling, RGBA block sampling
│   ├── color.h       # Channel analysis (MONO/RGB/RGBK/CMYK) & multi-pass planning
│   ├── plotter.h     # CNC homing, pen-swap calibration, and Boustrophedon execution
│   ├── ui.h          # CLI argument parsing, operator prompts, and live ETA display
│   └── stb_image.h   # Single-header image decoder library
├── src/
│   ├── main.c        # Application lifecycle & orchestration
│   ├── serial.c      # UART termios configuration and synchronous command streaming
│   ├── image.c       # Downsampling and alpha-over-white compositing
│   ├── color.c       # Chromatic separation and 4x4 Bayer pointillist assignment
│   ├── plotter.c     # Hardware motion sequences and per-color plotting loops
│   └── ui.c          # Terminal UI and input validation
└── Makefile          # Out-of-source build into build/ producing ./plotter
```

---

## Requirements
* **Hardware:** 3D Printer running Marlin firmware (or compatible), a custom pen mount, and a USB connection to the host.
* **Software:** A POSIX-compliant OS (Linux, macOS), GCC, and `make`.
* **Dependencies:** Bundled `include/stb_image.h` (public domain image loader).

## Compilation

Open your terminal in the repository root and run:

```bash
make
```
This compiles all modules in `src/` with `-O3` optimizations into `build/` and links the `plotter` executable. Run `make clean` to remove build artifacts.

---

## Usage & Command Line Arguments

```bash
./plotter <serial_port> <image_file> <z_offset> [color_mode]
```

### 1. `<serial_port>`
The path to your printer's USB serial interface.
* **Linux:** Usually `/dev/ttyUSB0` or `/dev/ttyACM0`. *(Note: Ensure your user is in the `dialout` group: `sudo usermod -aG dialout $USER`)*.
* **macOS:** Usually `/dev/cu.usbserial-...` or `/dev/cu.usbmodem...`.

### 2. `<image_file>`
The path to the image you want to plot (e.g., `design.png`, `logo.jpg`). Images exceeding the usable print area (`173 x 195 mm`) are automatically scaled down while preserving aspect ratio. Transparent PNG regions are composited onto white paper.

### 3. `<z_offset>`
The relative vertical offset from the calibrated paper surface in millimeters:
* **`0.0`**: The pen lightly touches the paper without extra pressure.
* **Negative values (e.g., `-0.1`, `-0.2`)**: Presses the pen deeper into the paper to compensate for slight bed unevenness or increase dot weight.
* **Positive values (e.g., `0.1`)**: Lifts the pen slightly above the zero plane for delicate fineliners.
* *Safety Limit:* Strictly clamped between `-2.0` and `2.0` mm to protect rigid toolheads.

### 4. `[color_mode]` *(optional, default: `mono`)*
Selects how image channels are analyzed and separated into pen passes:
* **`mono`**: Single-pass grayscale threshold using a **BLACK** pen (classic behavior).
* **`rgb`**: 3-pass additive primary separation (**RED** → **GREEN** → **BLUE**).
* **`rgbk`**: 4-pass separation (**RED** → **GREEN** → **BLUE** → **BLACK**) adding a dedicated black pass for crisp outlines, dark shadows, and neutral tones.
* **`cmyk`**: 4-pass subtractive separation (**YELLOW** → **MAGENTA** → **CYAN** → **BLACK**) with under-color removal for standard process-color pens.

**Example executions:**
```bash
# Classic single-color black & white plot (defaults to mono)
./plotter /dev/ttyUSB0 my_artwork.png -0.15

# 4-color RGB + Black plot
./plotter /dev/ttyUSB0 color_illustration.png -0.10 rgbk

# 4-color subtractive CMYK plot
./plotter /dev/ttyUSB0 poster.png -0.10 cmyk
```

---

## Startup & Multi-Color Workflow (Step-by-Step)

1. **Pre-Scan & Channel Summary:** Before touching hardware, the program scales the image, classifies every grid cell, and prints the exact dot count for each color pass. Empty channels (`0` dots) are automatically marked to be skipped.
2. **Connection & Homing:** Opens the serial port, sends `G28` to home X, Y, and Z, and disables the Marlin stepper idle timeout (`M84 S0`) so motors hold position during calibration. *(Ensure no pen is clamped before initial homing).*
3. **Safe Travel & Zero-Plane Positioning:** Lifts to `Z=25.0 mm` to clear bed clips, moves to `(X=45.0, Y=35.0)`, lowers to the Virtual Zero Plane (`Z=10.0 mm`), and waits for physical motion completion (`M400`).
4. **Pen Calibration (`>>> ACTION REQUIRED <<<`):** Insert the requested pen color so the tip lightly touches the paper, tighten the mount screws, and press `[ENTER]`.
5. **Pass Execution:** The pen retracts by `1.5 mm`, plots all dots for the active color channel along a Boustrophedon path, and displays live pass and total ETAs.
6. **Multi-Color Tool Change *(when multiple channels are active)*:**
   * The carriage lifts to `Z=25.0 mm` at `(X=45.0, Y=35.0)` and prompts you to **remove the finished pen** first.
   * Once confirmed with `[ENTER]`, the printer runs `G28` again to zero out any Z-leadscrew backlash or hand nudges on the belts, returns to `Z=10.0 mm`, and prompts you to insert the next pen color.
7. **Completion:** After the final active pass finishes, the head lifts to `Z=25.0 mm`, pushes the print bed forward (`Y=190.0 mm`) for easy paper removal, drains the motion buffer (`M400`), and closes the serial connection.
