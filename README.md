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

# CNC Pen Plotter Controller (v1.0)

A lightweight, POSIX-compliant C program that converts standard images into G-code and streams it directly to a 3D printer (e.g., Creality Ender 3) via USB serial communication. It repurposes a standard 3D printer into a high-precision 2D pen plotter.

## Key Features
* **Direct Serial Streaming:** No need to save G-code to an SD card. The program handles asynchronous, blocking serial communication directly with the Marlin firmware.
* **Boustrophedon Toolpath:** Optimizes printing time by using a zigzag path (left-to-right, then right-to-left), eliminating wasteful return travels.
* **Two-Pass ETA Calculation:** Performs a memory-level pre-scan to count actual printable dots, ensuring a highly accurate Estimated Time of Arrival (ETA) that ignores empty white space.
* **Virtual Zero Plane:** Abstracts the physical printer height. You clamp the pen at `Z=0.0` (paper surface) and adjust the drawing pressure dynamically via the command line.

## Requirements
* **Hardware:** 3D Printer running Marlin firmware (or compatible), a custom pen mount, and a USB connection to the host.
* **Software:** A POSIX-compliant OS (Linux, macOS), GCC, and `make`.
* **Dependencies:** `stb_image.h` (single-file public domain image loader for C/C++).

## Compilation

Ensure `stb_image.h`, `plotter.c`, and the `Makefile` are in the same directory. Open your terminal and run:

```bash
make
```
This will compile the project with `-O3` optimizations and create the `plotter` executable.

---

## Usage & Command Line Arguments

The program requires exactly three arguments to run:

```bash
./plotter <serial_port> <image_file> <z_offset>
```

### 1. `<serial_port>`
The absolute path to your printer's USB serial interface.
* **Linux:** Usually `/dev/ttyUSB0` or `/dev/ttyACM0`. *(Note: Ensure your user is in the `dialout` group: `sudo usermod -aG dialout $USER`)*.
* **macOS:** Usually `/dev/cu.usbserial-...` or `/dev/cu.usbmodem...`.
* **Windows (WSL/MinGW):** `COM3`, `COM4`, etc.

### 2. `<image_file>`
The path to the image you want to plot (e.g., `design.png`, `logo.jpg`). The program automatically scales images down to fit the printable area (173x195 mm) while maintaining the aspect ratio.

### 3. `<z_offset>`
The relative vertical offset from the paper surface in millimeters. The program uses a hardcoded safe height (Virtual Zero Plane) to calibrate the pen. 
* **`0.0`**: The pen perfectly touches the paper without extra pressure.
* **Negative values (e.g., `-0.1`, `-0.2`)**: Pushes the pen deeper into the paper. Use this to increase line thickness or ensure contact on slightly uneven print beds.
* **Positive values (e.g., `0.1`)**: Lifts the pen slightly above the zero plane (e.g., for extremely sensitive fineliners).
* *Safety Limit:* The offset is hard-capped between `-2.0` and `2.0` mm to prevent hardware damage.

**Example execution:**
```bash
./plotter /dev/ttyUSB0 my_artwork.png -0.15
```

---

## The Startup Process (Step-by-Step)

Because the program interacts with physical mechanics, the initialization sequence requires brief manual intervention. Here is exactly what happens when you press Enter:

1. **Connection & Homing:** The program opens the serial port, connects to the printer, and sends a `G28` command. The printer homes its X, Y, and Z axes.
2. **Safe Travel:** The print head lifts to a safe height (Z=25.0) to avoid crashing into any bed clips.
3. **Positioning:** The head moves to the designated tool-change coordinates (X=45.0, Y=35.0).
4. **Lowering to Zero Plane:** The Z-axis lowers precisely to the Virtual Zero Plane (physically Z=10.0mm). 
5. **Manual Intervention:** The terminal will pause and display an `>>> ACTION REQUIRED <<<` prompt.
    * **Action:** Insert your pen into the 3D printer's mount. Let it slide down until the tip gently touches the paper. Tighten the mount screws.
    * The printer is now perfectly calibrated to your paper height.
6. **Execution:** Press `[ENTER]` in the terminal. The pen lifts slightly, travels to the first pixel coordinate, applies your defined `<z_offset>`, and begins plotting.
7. **Completion:** Once finished, the pen is lifted to a safe parking height, the print bed is pushed forward (Y=190.0) for easy paper removal, and the serial connection is closed.
