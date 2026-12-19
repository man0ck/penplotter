#ifndef PENPLOTTER_CONFIG_H
#define PENPLOTTER_CONFIG_H

/**
 * @file config.h
 * @brief Hardware geometry, kinematic feedrates, leveling, preview, and plotting constants.
 */

// --- PHYSICAL BED & TOOLHEAD GEOMETRY (mm) ---

/** Printer firmware maximum X bed coordinate (standard Ender 3 Marlin soft-endstop limit, mm). */
#define PRINTER_BED_MAX_X        220.0f

/** Printer firmware maximum Y bed coordinate (standard Ender 3 Marlin soft-endstop limit, mm). */
#define PRINTER_BED_MAX_Y        220.0f

/** X-offset from printer home (0,0) to the usable paper area (compensates side-mounted pen holder). */
#define PHYSICAL_OFFSET_X        62.0f

/** Y-offset from printer home (0,0) to the usable paper area. */
#define PHYSICAL_OFFSET_Y        30.0f

/** Maximum printable width on paper in millimeters (62.0 + 157.0 = 219.0 <= 220.0 mm). */
#define MAX_PRINT_WIDTH_MM       158

/** Maximum printable height on paper in millimeters (30.0 + 189.0 = 219.0 <= 220.0 mm). */
#define MAX_PRINT_HEIGHT_MM      190

/** X coordinate over the paper used for manual pen insertion and calibration. */
#define TOOL_CHANGE_X            45.0f

/** Y coordinate over the paper used for manual pen insertion and calibration. */
#define TOOL_CHANGE_Y            35.0f

/** Y coordinate used at the end of a job to present the print bed forward for paper removal. */
#define PARK_POSITION_Y          190.0f

// --- Z-AXIS PLANES & SAFETY LIMITS (mm) ---

/** Virtual paper surface height above nozzle Z=0 where the pen tip is calibrated. */
#define VIRTUAL_ZERO_PLANE_Z     10.0f

/** High-clearance travel height used during homing/tool-change/parking to clear bed clips. */
#define SAFE_TRAVEL_Z            25.0f

/** Retraction height above the local paper surface between individual dots (optimized 0.5 mm lift). */
#define TOOL_LIFT_HEIGHT         0.5f

/** Strict safety limit (+/- mm) for user-supplied Z-offset and leveling range to protect rigid pen nibs. */
#define MAX_Z_OFFSET             2.0f

// --- 5-POINT PAPER LEVELING PARAMETERS (mm) ---

/** Safe Z lift above the current height before traveling to the next leveling probe point. */
#define LEVELING_TRAVEL_LIFT     3.0f

/** Approach clearance above the previous calibrated Z when lowering at the next probe point. */
#define LEVELING_APPROACH_OFFSET 1.0f

/** Coarse keyboard Z jog increment in millimeters. */
#define LEVELING_STEP_COARSE     0.50f

/** Medium keyboard Z jog increment in millimeters. */
#define LEVELING_STEP_MEDIUM     0.10f

/** Fine keyboard Z jog increment in millimeters. */
#define LEVELING_STEP_FINE       0.05f

/** Ultra-fine keyboard Z jog increment in millimeters. */
#define LEVELING_STEP_ULTRAFINE  0.02f

// --- KINEMATIC FEEDRATES (mm/min) ---

/** XY rapid travel feedrate during positioning and plotting. */
#define FEEDRATE_XY_TRAVEL       3000

/** Z-axis feedrate during setup, calibration, and parking moves. */
#define FEEDRATE_Z_SETUP         300

/** Conservative Z-axis feedrate during dot plunges/retracts to prevent leadscrew backlash & lost steps. */
#define FEEDRATE_Z_PLOT          150

// --- PLOTTING, COLOR SEPARATION, PREVIEW & SERIAL PARAMETERS ---

/** Center-to-center spacing between adjacent dots in millimeters (1.0 = 1 dot/mm). */
#define DOT_PITCH_MM             1.0f

/** Luminance threshold (0-255) below which neutral/monochrome pixels produce a dot. */
#define GRAYSCALE_THRESHOLD      128

/** Minimum RGB channel floor (0-255) above which a pixel is treated as white paper background. */
#define COLOR_WHITE_FLOOR        210

/** Minimum RGB chroma (max - min) required to classify a pixel as chromatic rather than neutral gray. */
#define COLOR_CHROMA_MIN         35

/** Dwell duration in milliseconds at the bottom of each plunge for uniform ink transfer. */
#define DOT_DWELL_MS             100

/** Pixel scale factor per 1 mm dot cell in rendered preview images. */
#define PREVIEW_CELL_PX          8

/** Default filename written when --dry-run is used without --preview. */
#define DEFAULT_PREVIEW_PATH     "preview.png"

/** Hover clearance (mm) above VIRTUAL_ZERO_PLANE_Z during 2-point paper XY alignment checks. */
#define ALIGNMENT_HOVER_OFFSET   1.0f

/** Default file extension for saved multi-stage plotting jobs. */
#define DEFAULT_JOB_EXT          ".plotjob"

/** Path to the TX/RX serial communication log file. */
#define PLOTTER_LOG_FILENAME     "plotter_log.txt"

/** Startup delay in seconds after opening UART to allow Marlin reset stabilization. */
#define SERIAL_BOOT_DELAY_SEC    2

#endif // PENPLOTTER_CONFIG_H
