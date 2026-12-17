#include "ui.h"
#include "config.h"

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <termios.h>
#include <unistd.h>

void ui_print_usage(const char *prog_name) {
    printf("========================================================================\n");
    printf("  CNC PEN PLOTTER CONTROLLER (v2.3)\n");
    printf("========================================================================\n\n");
    printf("Guided Mode (recommended for beginners):\n");
    printf("  %s   (run without arguments, or with -i / --interactive)\n\n", prog_name);
    printf("Live Plot Usage (command-line):\n");
    printf("  %s <serial_port> <image_file> <z_offset> [color_mode] [options]\n\n", prog_name);
    printf("Resume Multi-Stage Job Usage:\n");
    printf("  %s --resume <job_file.plotjob> [options]\n\n", prog_name);
    printf("Dry-Run / Preview Usage (no printer required):\n");
    printf("  %s --dry-run <image_file> [color_mode] [--preview <output.png|bmp>]\n\n", prog_name);
    printf("Arguments:\n");
    printf("  <serial_port>   USB serial port (e.g., /dev/ttyUSB0 or /dev/ttyACM0)\n");
    printf("  <image_file>    Input image (PNG, JPG, BMP, etc.)\n");
    printf("  <z_offset>      Fine drawing pressure offset in mm (-%.1f to +%.1f)\n",
           MAX_Z_OFFSET, MAX_Z_OFFSET);
    printf("                    0.0  = light touch at calibrated paper surface\n");
    printf("                   -0.1  = slightly firmer dot pressure (recommended)\n");
    printf("                   +0.1  = slightly lighter touch for soft felt tips\n");
    printf("  [color_mode]    Optional color mode (default: mono):\n");
    printf("                    mono  - Single-pass black & white\n");
    printf("                    rgb   - 3 passes (RED -> GREEN -> BLUE)\n");
    printf("                    rgbk  - 4 passes (RED -> GREEN -> BLUE -> BLACK)\n");
    printf("                    cmyk  - 4 passes (YELLOW -> MAGENTA -> CYAN -> BLACK)\n\n");
    printf("Options:\n");
    printf("  -i, --interactive, --wizard\n");
    printf("                           Start the guided step-by-step assistant\n");
    printf("  --dry-run                Analyze image, print ETA, and save preview without printer\n");
    printf("  --preview <file.png|bmp> Save simulated pointillism preview image (default: %s)\n",
           DEFAULT_PREVIEW_PATH);
    printf("  --job <file.plotjob>     Save multi-stage progress to a .plotjob checkpoint file\n");
    printf("  --resume <file.plotjob>  Resume a saved multi-stage job on a later session/day\n");
    printf("  --pass <all|next|1-4|color>\n");
    printf("                           Select which pass(es) to plot (default: all, or next on resume)\n");
    printf("  --port <serial_port>     Override saved serial port (for --resume)\n");
    printf("  --z-offset <mm>          Override saved Z pressure offset (for --resume)\n");
    printf("  --align / --no-align     Enable or skip 2-point paper XY alignment check (on by default on resume)\n");
    printf("  --relevel                Force full 5-point paper leveling (default on resume)\n");
    printf("  --center-touch           Quick 1-point center touch-off using saved 5-point bed shape\n");
    printf("  --no-leveling            Skip interactive 5-point paper leveling (flat Z=%.1f mm)\n",
           VIRTUAL_ZERO_PLANE_Z);
    printf("  -h, --help               Show this help message\n\n");
    printf("Examples:\n");
    printf("  %s\n", prog_name);
    printf("  %s --dry-run artwork.png rgbk --preview check.png\n", prog_name);
    printf("  %s /dev/ttyUSB0 poster.png -0.10 cmyk --job poster.plotjob --pass 1\n", prog_name);
    printf("  %s --resume poster.plotjob\n", prog_name);
    printf("  %s --resume poster.plotjob --pass magenta --center-touch --no-align\n", prog_name);
}

static int parse_z_offset_arg(const char *str, float *out_z) {
    char *endptr = NULL;
    float val = strtof(str, &endptr);
    if (endptr == str || *endptr != '\0') {
        printf("Error: The Z-offset '%s' is not a valid floating-point number.\n", str);
        return -1;
    }
    if (val < -MAX_Z_OFFSET || val > MAX_Z_OFFSET) {
        printf("Safety violation: Z-offset (%.2f) must be between -%.1f and %.1f mm.\n",
               val, MAX_Z_OFFSET, MAX_Z_OFFSET);
        return -1;
    }
    *out_z = val;
    return 0;
}

int ui_parse_args(int argc, char *argv[], cli_args_t *out_args) {
    if (out_args == NULL) {
        return -1;
    }

    memset(out_args, 0, sizeof(*out_args));
    out_args->color_mode = COLOR_MODE_MONO;
    out_args->pass_select = PASS_SELECT_ALL;
    out_args->target_pass_index = -1;
    out_args->leveling_mode = LEVELING_MODE_FULL_5POINT;

    const char *pos[4] = {NULL, NULL, NULL, NULL};
    int pos_count = 0;

    for (int i = 1; i < argc; i++) {
        if (strcmp(argv[i], "-h") == 0 || strcmp(argv[i], "--help") == 0) {
            ui_print_usage(argv[0]);
            return 1;
        } else if (strcmp(argv[i], "--dry-run") == 0) {
            out_args->dry_run = 1;
        } else if (strcmp(argv[i], "--no-leveling") == 0) {
            out_args->skip_leveling = 1;
            out_args->leveling_mode = LEVELING_MODE_SKIP;
            out_args->leveling_explicit = 1;
        } else if (strcmp(argv[i], "--relevel") == 0) {
            out_args->skip_leveling = 0;
            out_args->leveling_mode = LEVELING_MODE_FULL_5POINT;
            out_args->leveling_explicit = 1;
        } else if (strcmp(argv[i], "--center-touch") == 0) {
            out_args->skip_leveling = 0;
            out_args->leveling_mode = LEVELING_MODE_CENTER_ONLY;
            out_args->leveling_explicit = 1;
        } else if (strcmp(argv[i], "--align") == 0) {
            out_args->run_alignment_check = 1;
            out_args->alignment_explicit = 1;
        } else if (strcmp(argv[i], "--no-align") == 0) {
            out_args->run_alignment_check = 0;
            out_args->alignment_explicit = 1;
        } else if (strcmp(argv[i], "--preview") == 0) {
            if (i + 1 >= argc) {
                printf("Error: --preview requires an output file path (e.g., preview.png).\n");
                return -1;
            }
            out_args->preview_path = argv[++i];
        } else if (strcmp(argv[i], "--job") == 0) {
            if (i + 1 >= argc) {
                printf("Error: --job requires a file path (e.g., artwork.plotjob).\n");
                return -1;
            }
            out_args->job_file = argv[++i];
        } else if (strcmp(argv[i], "--resume") == 0) {
            if (i + 1 >= argc) {
                printf("Error: --resume requires a saved .plotjob file path.\n");
                return -1;
            }
            out_args->resume_job = 1;
            out_args->job_file = argv[++i];
        } else if (strcmp(argv[i], "--pass") == 0) {
            if (i + 1 >= argc) {
                printf("Error: --pass requires a selector (all, next, 1-4, or pen color).\n");
                return -1;
            }
            const char *spec = argv[++i];
            if (strcasecmp(spec, "all") == 0) {
                out_args->pass_select = PASS_SELECT_ALL;
                out_args->pass_spec = NULL;
            } else if (strcasecmp(spec, "next") == 0) {
                out_args->pass_select = PASS_SELECT_NEXT;
                out_args->pass_spec = NULL;
            } else {
                out_args->pass_select = PASS_SELECT_SPECIFIC;
                out_args->pass_spec = spec;
            }
        } else if (strcmp(argv[i], "--port") == 0) {
            if (i + 1 >= argc) {
                printf("Error: --port requires a serial device path (e.g., /dev/ttyUSB0).\n");
                return -1;
            }
            out_args->serial_port = argv[++i];
            out_args->has_port_override = 1;
        } else if (strcmp(argv[i], "--z-offset") == 0) {
            if (i + 1 >= argc) {
                printf("Error: --z-offset requires a number in mm (e.g., -0.10).\n");
                return -1;
            }
            if (parse_z_offset_arg(argv[++i], &out_args->z_offset) != 0) {
                return -1;
            }
            out_args->has_z_offset_override = 1;
        } else if (argv[i][0] == '-' && (argv[i][1] < '0' || argv[i][1] > '9') && argv[i][1] != '.') {
            printf("Error: Unknown option '%s'. Run '%s --help' for usage.\n", argv[i], argv[0]);
            printf("Tip: run '%s' without arguments for the guided setup.\n", argv[0]);
            return -1;
        } else {
            if (pos_count >= 4) {
                printf("Error: Too many positional arguments.\n");
                ui_print_usage(argv[0]);
                return -1;
            }
            pos[pos_count++] = argv[i];
        }
    }

    if (out_args->resume_job) {
        if (pos_count > 0) {
            printf("Error: Do not pass positional arguments with --resume. Use --port or --z-offset to override saved settings.\n");
            return -1;
        }
        if (out_args->pass_select == PASS_SELECT_ALL && out_args->pass_spec == NULL) {
            int saw_pass_all = 0;
            for (int i = 1; i + 1 < argc; i++) {
                if (strcmp(argv[i], "--pass") == 0 && strcasecmp(argv[i + 1], "all") == 0) {
                    saw_pass_all = 1;
                    break;
                }
            }
            if (!saw_pass_all) {
                out_args->pass_select = PASS_SELECT_NEXT;
            }
        }
        if (!out_args->alignment_explicit) {
            out_args->run_alignment_check = 1;
        }
        return 0;
    }

    if (out_args->preview_path != NULL && pos_count <= 2) {
        out_args->dry_run = 1;
    }

    if (out_args->dry_run) {
        if (out_args->preview_path == NULL) {
            out_args->preview_path = DEFAULT_PREVIEW_PATH;
        }
        if (pos_count == 1) {
            out_args->image_filename = pos[0];
            return 0;
        } else if (pos_count == 2) {
            out_args->image_filename = pos[0];
            if (color_parse_mode(pos[1], &out_args->color_mode) != 0) {
                printf("Error: Unknown color mode '%s'. Supported modes: mono, rgb, rgbk, cmyk.\n", pos[1]);
                return -1;
            }
            return 0;
        } else if (pos_count == 3 || pos_count == 4) {
            out_args->serial_port = pos[0];
            out_args->image_filename = pos[1];
            if (parse_z_offset_arg(pos[2], &out_args->z_offset) != 0) {
                return -1;
            }
            if (pos_count == 4 && color_parse_mode(pos[3], &out_args->color_mode) != 0) {
                printf("Error: Unknown color mode '%s'. Supported modes: mono, rgb, rgbk, cmyk.\n", pos[3]);
                return -1;
            }
            return 0;
        }

        ui_print_usage(argv[0]);
        return -1;
    }

    if (pos_count != 3 && pos_count != 4) {
        ui_print_usage(argv[0]);
        return -1;
    }

    out_args->serial_port = pos[0];
    out_args->image_filename = pos[1];
    if (parse_z_offset_arg(pos[2], &out_args->z_offset) != 0) {
        return -1;
    }
    if (pos_count == 4 && color_parse_mode(pos[3], &out_args->color_mode) != 0) {
        printf("Error: Unknown color mode '%s'. Supported modes: mono, rgb, rgbk, cmyk.\n", pos[3]);
        return -1;
    }

    return 0;
}

void ui_print_color_plan(const color_plan_t *plan) {
    if (plan == NULL) {
        return;
    }

    printf("\n--- COLOR CHANNEL ANALYSIS (Mode: %s) ---\n", color_mode_name(plan->mode));
    for (int i = 0; i < plan->pass_count; i++) {
        const char *pen_name = color_pen_name(plan->pass_order[i]);
        int dots = plan->pass_dots[i];
        const char *status = (dots > 0) ? "active" : "empty - will skip";
        printf("  Pass %d | %-8s : %6d dots (%s)\n", i + 1, pen_name, dots, status);
    }
    printf("  Total  | %6d printable dots across %d active pen pass(es).\n",
           plan->total_dots, plan->active_passes);
}

void ui_print_dry_run_summary(const color_plan_t *plan, const char *preview_path) {
    if (plan == NULL) {
        return;
    }

    float width_mm = (float)plan->dim.target_width * DOT_PITCH_MM;
    float height_mm = (float)plan->dim.target_height * DOT_PITCH_MM;

    // Approximate per-dot cycle: Z plunge/retract + dwell + short XY travel
    double lift_roundtrip_sec = (2.0 * (double)TOOL_LIFT_HEIGHT) / ((double)FEEDRATE_Z_PLOT / 60.0);
    double dwell_sec = (double)DOT_DWELL_MS / 1000.0;
    double est_sec_per_dot = lift_roundtrip_sec + dwell_sec + 0.15;
    int est_total_sec = (int)((double)plan->total_dots * est_sec_per_dot);

    printf("\n========================================================================\n");
    printf("  DRY-RUN SUMMARY (No Printer Connected)\n");
    printf("========================================================================\n");
    printf("  Physical Print Area : %.1f x %.1f mm (%d x %d dots at %.1f mm pitch)\n",
           width_mm, height_mm, plan->dim.target_width, plan->dim.target_height, DOT_PITCH_MM);
    printf("  Active Color Passes : %d\n", plan->active_passes);
    printf("  Total Plotted Dots  : %d\n", plan->total_dots);
    printf("  Estimated Plot Time : ~%02d:%02d min (excluding manual pen swaps)\n",
           est_total_sec / 60, est_total_sec % 60);
    if (preview_path != NULL) {
        printf("  Preview Image Saved : %s\n", preview_path);
    }
    printf("========================================================================\n");
}

void ui_wait_for_enter(void) {
    int ch = 0;
    while ((ch = getchar()) != '\n' && ch != EOF) {
    }
}

static jog_key_t map_char_to_jog_key(int ch) {
    switch (ch) {
        case 'w':
        case 'W':
        case '+':
        case '=':
            return JOG_KEY_UP;
        case 's':
        case 'S':
        case '-':
            return JOG_KEY_DOWN;
        case '1':
            return JOG_KEY_STEP_COARSE;
        case '2':
            return JOG_KEY_STEP_MEDIUM;
        case '3':
            return JOG_KEY_STEP_FINE;
        case '4':
            return JOG_KEY_STEP_ULTRAFINE;
        case '\n':
        case '\r':
        case ' ':
        case 'c':
        case 'C':
            return JOG_KEY_CONFIRM;
        case 'q':
        case 'Q':
        case EOF:
            return JOG_KEY_ABORT;
        case 'l':
        case 'L':
            return JOG_KEY_LIFT_TOGGLE;
        case 'r':
        case 'R':
            return JOG_KEY_REPEAT;
        default:
            return JOG_KEY_NONE;
    }
}

jog_key_t ui_read_jog_key(void) {
    if (!isatty(STDIN_FILENO)) {
        int ch = getchar();
        if (ch == '\033') {
            int c1 = getchar();
            int c2 = getchar();
            if (c1 == '[' && c2 == 'A') {
                return JOG_KEY_UP;
            }
            if (c1 == '[' && c2 == 'B') {
                return JOG_KEY_DOWN;
            }
            return JOG_KEY_NONE;
        }
        return map_char_to_jog_key(ch);
    }

    struct termios old_tty;
    if (tcgetattr(STDIN_FILENO, &old_tty) != 0) {
        return map_char_to_jog_key(getchar());
    }

    struct termios raw_tty = old_tty;
    raw_tty.c_lflag &= ~(ICANON | ECHO);
    raw_tty.c_cc[VMIN] = 1;
    raw_tty.c_cc[VTIME] = 0;
    tcsetattr(STDIN_FILENO, TCSANOW, &raw_tty);

    jog_key_t result = JOG_KEY_NONE;
    unsigned char ch = 0;
    ssize_t n = read(STDIN_FILENO, &ch, 1);

    if (n <= 0) {
        result = JOG_KEY_ABORT;
    } else if (ch == '\033') {
        unsigned char seq[2] = {0, 0};
        if (read(STDIN_FILENO, &seq[0], 1) == 1 && read(STDIN_FILENO, &seq[1], 1) == 1) {
            if (seq[0] == '[' && seq[1] == 'A') {
                result = JOG_KEY_UP;
            } else if (seq[0] == '[' && seq[1] == 'B') {
                result = JOG_KEY_DOWN;
            }
        }
    } else {
        result = map_char_to_jog_key((int)ch);
    }

    tcsetattr(STDIN_FILENO, TCSANOW, &old_tty);
    return result;
}

void ui_prompt_preflight_check(void) {
    printf("\n========================================================================\n");
    printf("  STEP 1: PRE-FLIGHT SAFETY CHECK (Before Moving the Printer)\n");
    printf("========================================================================\n");
    printf("  Please check these 3 points before the printer starts moving:\n");
    printf("    1. PAPER FLAT  : Tape or clip your paper firmly onto the print bed.\n");
    printf("    2. NO PEN YET  : Make sure NO pen is clamped in the holder right now!\n");
    printf("                     (The printer will home first so nothing collides.)\n");
    printf("    3. CLEAR PATH  : Keep hands, loose cables, and tall clips out of reach.\n\n");
    printf("  >>> Press [ENTER] when ready to home the printer... ");
    fflush(stdout);

    ui_wait_for_enter();
}

void ui_prompt_pen_insert(pen_color_t pen, int active_pass_index, int active_passes) {
    const char *pen_name = color_pen_name(pen);

    printf("\n========================================================================\n");
    printf("  STEP 2: INSERT & CLAMP PEN [Pass %d/%d -> %s PEN]\n",
           active_pass_index, active_passes, pen_name);
    printf("========================================================================\n");
    printf("  The print head is now parked safely above your paper at Z = %.2f mm.\n\n",
           VIRTUAL_ZERO_PLANE_Z);
    printf("  Follow these steps carefully:\n");
    printf("    1. Take your [%s] pen and remove its cap.\n", pen_name);
    printf("    2. Loosen the pen holder screws and slide the pen straight down\n");
    printf("       until the tip GENTLY touches the paper (do not press/bend tip!).\n");
    printf("    3. Tighten the holder screws firmly while keeping the pen vertical.\n\n");
    printf("  >>> Press [ENTER] once the [%s] pen is clamped in place... ", pen_name);
    fflush(stdout);

    ui_wait_for_enter();
}

void ui_print_leveling_intro(int is_full_5point, pen_color_t pen) {
    const char *pen_name = color_pen_name(pen);

    printf("\n========================================================================\n");
    if (is_full_5point) {
        printf("  STEP 3: 5-POINT PAPER SURFACE CALIBRATION [%s PEN]\n", pen_name);
        printf("========================================================================\n");
        printf("  Why? 3D-printer beds and paper are never 100%% flat. Calibrating\n");
        printf("  the 4 corners + center allows the plotter to automatically adjust\n");
        printf("  pen height across the whole page and safely use a fast 1.0 mm lift.\n\n");
    } else {
        printf("  STEP 3: QUICK 1-POINT PEN HEIGHT CHECK [%s PEN]\n", pen_name);
        printf("========================================================================\n");
        printf("  Your 5-point bed shape is already saved! We only need to match\n");
        printf("  the exact length of your newly inserted [%s] pen at the center.\n\n", pen_name);
    }

    printf("  How to judge height:\n");
    printf("    - Lower the pen until the tip BARELY kisses the paper (or lightly\n");
    printf("      touches a thin test strip placed under the tip).\n\n");
    printf("  Keyboard Controls:\n");
    printf("    [W] or [Up Arrow]   : Raise pen UP (away from paper)\n");
    printf("    [S] or [Down Arrow] : Lower pen DOWN (toward paper)\n");
    printf("    [1] [2] [3] [4]     : Step size -> 1: %.2f | 2: %.2f | 3: %.2f | 4: %.2f mm\n",
           LEVELING_STEP_COARSE, LEVELING_STEP_MEDIUM,
           LEVELING_STEP_FINE, LEVELING_STEP_ULTRAFINE);
    printf("    [ENTER] or [SPACE]  : Save this point & move to the next point\n");
    printf("    [Q]                 : Abort safely (lifts pen to Z=%.1f mm)\n", SAFE_TRAVEL_Z);
    printf("========================================================================\n");
}

void ui_print_leveling_point_header(int point_index,
                                    int total_points,
                                    const char *label,
                                    float phys_x,
                                    float phys_y) {
    printf("\n  [Point %d/%d] Moving to %s (X=%.1f mm, Y=%.1f mm)...\n",
           point_index, total_points, label, phys_x, phys_y);
}

void ui_print_leveling_status(float current_z, float step_mm, int hit_limit) {
    const char *limit_msg = hit_limit ? " [SAFETY LIMIT REACHED]" : "";
    printf("\r    Z = %5.2f mm | Step = %.2f mm | Adjust (W/S/1-4), [ENTER]=Save%s   ",
           current_z, step_mm, limit_msg);
    fflush(stdout);
}

void ui_print_leveling_summary(const bed_mesh_t *mesh) {
    if (mesh == NULL) {
        return;
    }

    float spread = mesh->max_delta - mesh->min_delta;
    printf("\n\n  --- PAPER LEVELING COMPLETE ---\n");
    printf("    Front-Left  : %6.2f mm (%+.2f mm vs center)\n",
           mesh->z_pen_ref + mesh->delta_fl, mesh->delta_fl);
    printf("    Front-Right : %6.2f mm (%+.2f mm vs center)\n",
           mesh->z_pen_ref + mesh->delta_fr, mesh->delta_fr);
    printf("    Back-Right  : %6.2f mm (%+.2f mm vs center)\n",
           mesh->z_pen_ref + mesh->delta_br, mesh->delta_br);
    printf("    Back-Left   : %6.2f mm (%+.2f mm vs center)\n",
           mesh->z_pen_ref + mesh->delta_bl, mesh->delta_bl);
    printf("    Center Ref  : %6.2f mm ( 0.00 mm)\n", mesh->z_pen_ref);
    printf("    Bed Unevenness Compensated: %.2f mm total spread.\n", spread);
}

void ui_prompt_pen_removal(pen_color_t finished_pen, pen_color_t next_pen) {
    printf("\n\n========================================================================\n");
    printf("  COLOR CHANGE: [%s] FINISHED -> NEXT [%s]\n",
           color_pen_name(finished_pen), color_pen_name(next_pen));
    printf("========================================================================\n");
    printf("  The print head has moved to safe clearance height (Z = %.2f mm).\n\n",
           SAFE_TRAVEL_Z);
    printf("  Follow these steps:\n");
    printf("    1. Loosen the screws and REMOVE the [%s] pen (put its cap back on).\n",
           color_pen_name(finished_pen));
    printf("    2. Leave the holder EMPTY for a moment! The printer will re-home\n");
    printf("       before you insert the [%s] pen so colors align perfectly.\n\n",
           color_pen_name(next_pen));
    printf("  >>> Press [ENTER] once the holder is empty... ");
    fflush(stdout);

    ui_wait_for_enter();
}

void ui_print_progress(const progress_state_t *state) {
    if (state == NULL) {
        return;
    }

    int percent = (state->pass_pixel_total > 0)
                  ? ((state->pass_pixel_done * 100) / state->pass_pixel_total)
                  : 100;

    int pass_eta_sec = 0;
    int total_eta_sec = 0;
    int global_dots_done = state->completed_dots + state->pass_dots_done;
    double total_elapsed = state->completed_seconds + state->current_pass_elapsed;

    if (total_elapsed > 0.0 && global_dots_done > 0) {
        double sec_per_dot = total_elapsed / (double)global_dots_done;
        int rem_pass_dots = state->pass_dots_total - state->pass_dots_done;
        int rem_total_dots = state->job_total_dots - global_dots_done;

        if (rem_pass_dots > 0) {
            pass_eta_sec = (int)(rem_pass_dots * sec_per_dot);
        }
        if (rem_total_dots > 0) {
            total_eta_sec = (int)(rem_total_dots * sec_per_dot);
        }
    }

    if (state->total_active_passes <= 1) {
        printf("\r[%s] Progress: %3d%% | ETA: %02d:%02d min   ",
               color_pen_name(state->current_pen),
               percent,
               pass_eta_sec / 60,
               pass_eta_sec % 60);
    } else {
        printf("\r[Pass %d/%d %s] %3d%% | Layer ETA: %02d:%02d | Total ETA: %02d:%02d   ",
               state->active_pass_index,
               state->total_active_passes,
               color_pen_name(state->current_pen),
               percent,
               pass_eta_sec / 60,
               pass_eta_sec % 60,
               total_eta_sec / 60,
               total_eta_sec % 60);
    }
    fflush(stdout);
}

void ui_print_job_complete(int total_dots, double elapsed_seconds) {
    int total_sec = (elapsed_seconds > 0.0) ? (int)elapsed_seconds : 0;

    printf("\n\n========================================================================\n");
    printf("  PLOT COMPLETE! (%d dots in %02d:%02d min active plotting)\n",
           total_dots, total_sec / 60, total_sec % 60);
    printf("========================================================================\n");
    printf("  The print bed moved forward (Y = %.1f mm) and the pen lifted safely.\n",
           PARK_POSITION_Y);
    printf("  You can now unclamp your last pen and remove your artwork.\n");
    printf("========================================================================\n");
}

void ui_print_job_status(const color_plan_t *plan, const job_state_t *state) {
    if (plan == NULL || state == NULL) {
        return;
    }

    int next_idx = job_state_next_pending_pass(state, plan);
    int remaining = job_state_count_remaining(state, plan);
    int total_sec = (state->completed_seconds > 0.0) ? (int)state->completed_seconds : 0;

    printf("\n--- MULTI-STAGE JOB STATUS (%s, %dx%d dots) ---\n",
           color_mode_name(plan->mode), plan->dim.target_width, plan->dim.target_height);
    for (int i = 0; i < plan->pass_count; i++) {
        const char *pen_name = color_pen_name(plan->pass_order[i]);
        int dots = plan->pass_dots[i];
        const char *badge = "[PENDING]";
        if (dots <= 0 || state->pass_status[i] == PASS_STATUS_EMPTY) {
            badge = "[EMPTY]";
        } else if (state->pass_status[i] == PASS_STATUS_DONE) {
            badge = "[DONE]";
        } else if (i == next_idx) {
            badge = "[NEXT]";
        }
        printf("  Pass %d | %-8s : %6d dots  %s\n", i + 1, pen_name, dots, badge);
    }
    printf("  Progress: %d/%d dots plotted (%02d:%02d min), %d color pass(es) remaining.\n",
           state->completed_dots, plan->total_dots,
           total_sec / 60, total_sec % 60, remaining);
}

void ui_print_alignment_intro(void) {
    printf("\n========================================================================\n");
    printf("  PAPER XY ALIGNMENT CHECK (2 Reference Points)\n");
    printf("========================================================================\n");
    printf("  Why? Before printing the next color after powering off or re-taping,\n");
    printf("  we verify that the paper matches the printer coordinates at 2 far points\n");
    printf("  (checking both position AND rotation) while hovering safely above ink.\n\n");
    printf("  How to check & adjust:\n");
    printf("    1. Look directly over the pen tip at each reference point.\n");
    printf("    2. Press [L] to lift the head high (Z=%.1f mm) so you can shift or\n",
           SAFE_TRAVEL_Z);
    printf("       rotate the paper freely, then press [L] again to lower and inspect.\n");
    printf("    3. After adjusting at Point 2, press [R] to re-check Point 1.\n\n");
    printf("  Keyboard Controls:\n");
    printf("    [W] / [Up] or [S] / [Down] : Adjust hover height (closer/higher)\n");
    printf("    [1] [2] [3] [4]            : Step size -> %.2f | %.2f | %.2f | %.2f mm\n",
           LEVELING_STEP_COARSE, LEVELING_STEP_MEDIUM,
           LEVELING_STEP_FINE, LEVELING_STEP_ULTRAFINE);
    printf("    [L]                        : Lift to Z=%.1f mm / Lower back to hover\n",
           SAFE_TRAVEL_Z);
    printf("    [R]                        : Repeat check starting from Point 1\n");
    printf("    [ENTER] or [SPACE]         : Alignment looks good -> confirm point\n");
    printf("    [Q]                        : Abort safely (lifts to Z=%.1f mm)\n",
           SAFE_TRAVEL_Z);
    printf("========================================================================\n");
}

void ui_print_alignment_point_header(int point_index,
                                     int total_points,
                                     const char *label,
                                     float phys_x,
                                     float phys_y) {
    printf("\n  [Align %d/%d] Hovering over %s (X=%.1f mm, Y=%.1f mm)...\n",
           point_index, total_points, label, phys_x, phys_y);
}

void ui_print_alignment_status(float current_z, float step_mm, int is_lifted, int hit_limit) {
    const char *state_str = is_lifted ? "LIFTED FOR PAPER MOVE" : "HOVERING";
    const char *limit_msg = hit_limit ? " [SAFETY LIMIT]" : "";
    printf("\r    [%s] Z = %5.2f mm | Step = %.2f mm | L=Lift, R=Repeat, ENTER=OK%s   ",
           state_str, current_z, step_mm, limit_msg);
    fflush(stdout);
}

int ui_prompt_stage_continue(pen_color_t finished_pen, pen_color_t next_pen, int remaining_passes) {
    printf("\n\n========================================================================\n");
    printf("  STAGE COMPLETE: [%s] FINISHED & SAVED\n", color_pen_name(finished_pen));
    printf("========================================================================\n");
    printf("  %d color pass(es) still remaining. Next color: [%s].\n",
           remaining_passes, color_pen_name(next_pen));
    printf("  You can continue with [%s] right now, or stop safely and resume\n",
           color_pen_name(next_pen));
    printf("  tomorrow (or anytime later) from your saved job file.\n\n");

    char buf[64];
    for (;;) {
        printf("  Continue with [%s] now, or stop & save for later? [c=continue / s=stop, default s]: ",
               color_pen_name(next_pen));
        fflush(stdout);
        if (fgets(buf, (int)sizeof(buf), stdin) == NULL) {
            return 0;
        }
        size_t len = strlen(buf);
        if (len == 0 || buf[len - 1] != '\n') {
            int ch = 0;
            while ((ch = getchar()) != '\n' && ch != EOF) {
            }
        }
        while (len > 0 && (buf[len - 1] == '\n' || buf[len - 1] == '\r' ||
                           isspace((unsigned char)buf[len - 1]))) {
            buf[--len] = '\0';
        }
        size_t start = 0;
        while (buf[start] != '\0' && isspace((unsigned char)buf[start])) {
            start++;
        }
        const char *ans = buf + start;
        if (ans[0] == '\0' || strcasecmp(ans, "s") == 0 || strcasecmp(ans, "stop") == 0 ||
            strcasecmp(ans, "n") == 0 || strcasecmp(ans, "no") == 0) {
            return 0;
        }
        if (strcasecmp(ans, "c") == 0 || strcasecmp(ans, "continue") == 0 ||
            strcasecmp(ans, "y") == 0 || strcasecmp(ans, "yes") == 0) {
            return 1;
        }
        printf("  Please enter 'c' (continue now) or 's' (stop and save for later).\n");
    }
}

void ui_print_stage_paused(const char *job_file,
                           pen_color_t finished_pen,
                           pen_color_t next_pen,
                           int remaining_passes) {
    printf("\n\n========================================================================\n");
    printf("  MULTI-STAGE JOB PAUSED SAFELY (%d pass(es) remaining)\n", remaining_passes);
    printf("========================================================================\n");
    if (finished_pen != PEN_NONE) {
        printf("  Finished color : [%s]\n", color_pen_name(finished_pen));
    }
    if (next_pen != PEN_NONE) {
        printf("  Next color     : [%s]\n", color_pen_name(next_pen));
    }
    if (job_file != NULL && job_file[0] != '\0') {
        printf("  Saved progress : %s\n", job_file);
    }
    printf("\n  Before turning off the printer:\n");
    printf("    1. Unclamp the [%s] pen and put its cap back on so it does not dry.\n",
           color_pen_name(finished_pen));
    printf("    2. Leave the paper taped flat on the bed if possible (or mark a corner\n");
    printf("       reference before removing it).\n");
    printf("\n  To continue later:\n");
    printf("    - Guided mode : ./plotter  ->  '2) Resume a saved multi-stage job'\n");
    if (job_file != NULL && job_file[0] != '\0') {
        printf("    - Direct CLI  : ./plotter --resume %s\n", job_file);
    }
    printf("========================================================================\n");
}
