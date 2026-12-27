#include "ui.h"
#include "config.h"

#include <ctype.h>
#include <poll.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <termios.h>
#include <unistd.h>

static struct termios g_saved_tty;
static int g_raw_mode_active = 0;
static int g_dashboard_lines_drawn = 0;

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

double ui_baseline_sec_per_dot(void) {
    // Approximate per-dot cycle: Z plunge/retract + dwell + short XY travel
    double lift_roundtrip_sec = (2.0 * (double)TOOL_LIFT_HEIGHT) / ((double)FEEDRATE_Z_PLOT / 60.0);
    double dwell_sec = (double)DOT_DWELL_MS / 1000.0;
    return lift_roundtrip_sec + dwell_sec + 0.15;
}

double ui_estimate_sec_per_dot(int dots_done, double elapsed_seconds) {
    double baseline = ui_baseline_sec_per_dot();
    if (dots_done <= 0 || elapsed_seconds < 0.5) {
        return baseline;
    }
    double empirical = elapsed_seconds / (double)dots_done;
    double weight = (dots_done >= 10) ? 1.0 : ((double)dots_done / 10.0);
    return (1.0 - weight) * baseline + weight * empirical;
}

void ui_format_duration(int total_seconds, char *out_buf, size_t buf_size) {
    if (out_buf == NULL || buf_size == 0) {
        return;
    }
    if (total_seconds < 0) {
        total_seconds = 0;
    }
    int hours = total_seconds / 3600;
    int mins = (total_seconds % 3600) / 60;
    int secs = total_seconds % 60;
    if (hours > 0) {
        snprintf(out_buf, buf_size, "%02d:%02d:%02d", hours, mins, secs);
    } else {
        snprintf(out_buf, buf_size, "%02d:%02d", mins, secs);
    }
}

void ui_compute_eta_snapshot(const progress_state_t *state, eta_snapshot_t *out_eta) {
    if (state == NULL || out_eta == NULL) {
        return;
    }

    memset(out_eta, 0, sizeof(*out_eta));

    int global_dots_done = state->completed_dots + state->pass_dots_done;
    double total_elapsed = state->completed_seconds + state->current_pass_elapsed;
    double sec_per_dot = ui_estimate_sec_per_dot(global_dots_done, total_elapsed);

    int stage_elapsed_sec = (state->current_pass_elapsed > 0.0)
                            ? (int)(state->current_pass_elapsed + 0.5)
                            : 0;
    int total_elapsed_sec = (total_elapsed > 0.0)
                            ? (int)(total_elapsed + 0.5)
                            : 0;

    out_eta->sec_per_dot = sec_per_dot;
    out_eta->stage_elapsed_sec = stage_elapsed_sec;
    out_eta->total_elapsed_sec = total_elapsed_sec;

    int total_remaining_sec = 0;

    if (state->pass_count > 0 && state->pass_count <= MAX_COLOR_PASSES) {
        int active_found = 0;
        for (int i = 0; i < state->pass_count; i++) {
            if (i == state->current_pass_index) {
                int rem_dots = state->pass_dots_total - state->pass_dots_done;
                if (rem_dots < 0) {
                    rem_dots = 0;
                }
                int rem_sec = (int)((double)rem_dots * sec_per_dot + 0.5);
                out_eta->pass_remaining_sec[i] = rem_sec;
                out_eta->pass_est_sec[i] = stage_elapsed_sec + rem_sec;
                out_eta->stage_remaining_sec = rem_sec;
                out_eta->stage_total_est_sec = stage_elapsed_sec + rem_sec;
                total_remaining_sec += rem_sec;
                active_found = 1;
            } else if (state->pass_status[i] == PASS_STATUS_DONE) {
                out_eta->pass_remaining_sec[i] = 0;
                out_eta->pass_est_sec[i] = (state->pass_seconds[i] > 0.0)
                                           ? (int)(state->pass_seconds[i] + 0.5)
                                           : (int)((double)state->pass_dots[i] * sec_per_dot + 0.5);
            } else if (state->pass_status[i] == PASS_STATUS_EMPTY || state->pass_dots[i] <= 0) {
                out_eta->pass_remaining_sec[i] = 0;
                out_eta->pass_est_sec[i] = 0;
            } else {
                int est_sec = (int)((double)state->pass_dots[i] * sec_per_dot + 0.5);
                out_eta->pass_remaining_sec[i] = est_sec;
                out_eta->pass_est_sec[i] = est_sec;
                total_remaining_sec += est_sec;
            }
        }
        if (!active_found) {
            int rem_pass_dots = state->pass_dots_total - state->pass_dots_done;
            if (rem_pass_dots < 0) {
                rem_pass_dots = 0;
            }
            out_eta->stage_remaining_sec = (int)((double)rem_pass_dots * sec_per_dot + 0.5);
            out_eta->stage_total_est_sec = stage_elapsed_sec + out_eta->stage_remaining_sec;
        }
    } else {
        int rem_pass_dots = state->pass_dots_total - state->pass_dots_done;
        int rem_total_dots = state->job_total_dots - global_dots_done;
        if (rem_pass_dots < 0) {
            rem_pass_dots = 0;
        }
        if (rem_total_dots < 0) {
            rem_total_dots = 0;
        }
        out_eta->stage_remaining_sec = (int)((double)rem_pass_dots * sec_per_dot + 0.5);
        out_eta->stage_total_est_sec = stage_elapsed_sec + out_eta->stage_remaining_sec;
        total_remaining_sec = (int)((double)rem_total_dots * sec_per_dot + 0.5);
    }

    out_eta->total_remaining_sec = total_remaining_sec;
    out_eta->total_est_sec = total_elapsed_sec + total_remaining_sec;
}

void ui_progress_reset(void) {
    g_dashboard_lines_drawn = 0;
}

void ui_print_color_plan(const color_plan_t *plan) {
    if (plan == NULL) {
        return;
    }

    double sec_per_dot = ui_baseline_sec_per_dot();
    int total_est_sec = (int)((double)plan->total_dots * sec_per_dot + 0.5);
    char dur_buf[32];

    printf("\n--- COLOR CHANNEL ANALYSIS (Mode: %s) ---\n", color_mode_name(plan->mode));
    for (int i = 0; i < plan->pass_count; i++) {
        const char *pen_name = color_pen_name(plan->pass_order[i]);
        int dots = plan->pass_dots[i];
        if (dots > 0) {
            int est_sec = (int)((double)dots * sec_per_dot + 0.5);
            ui_format_duration(est_sec, dur_buf, sizeof(dur_buf));
            printf("  Pass %d | %-8s : %6d dots (active, est. ~%s)\n",
                   i + 1, pen_name, dots, dur_buf);
        } else {
            printf("  Pass %d | %-8s : %6d dots (empty - will skip)\n",
                   i + 1, pen_name, dots);
        }
    }
    ui_format_duration(total_est_sec, dur_buf, sizeof(dur_buf));
    printf("  Total  | %6d printable dots across %d active pen pass(es) (est. ~%s).\n",
           plan->total_dots, plan->active_passes, dur_buf);
}

void ui_print_dry_run_summary(const color_plan_t *plan, const char *preview_path) {
    if (plan == NULL) {
        return;
    }

    float width_mm = (float)plan->dim.target_width * DOT_PITCH_MM;
    float height_mm = (float)plan->dim.target_height * DOT_PITCH_MM;
    float origin_x = PHYSICAL_OFFSET_X;
    float origin_y = PHYSICAL_OFFSET_Y;
    image_get_print_origin(plan->dim, &origin_x, &origin_y);
    int w_steps = (plan->dim.target_width > 1) ? (plan->dim.target_width - 1) : 0;
    int h_steps = (plan->dim.target_height > 1) ? (plan->dim.target_height - 1) : 0;
    float max_x = origin_x + ((float)w_steps * DOT_PITCH_MM);
    float max_y = origin_y + ((float)h_steps * DOT_PITCH_MM);

    double est_sec_per_dot = ui_baseline_sec_per_dot();
    int est_total_sec = (int)((double)plan->total_dots * est_sec_per_dot + 0.5);
    char dur_buf[32];
    ui_format_duration(est_total_sec, dur_buf, sizeof(dur_buf));

    printf("\n========================================================================\n");
    printf("  DRY-RUN SUMMARY (No Printer Connected)\n");
    printf("========================================================================\n");
    printf("  Paper Format        : DIN A5 (%d x %d mm, %.0f mm margin -> max %d x %d mm)\n",
           PAPER_WIDTH_MM, PAPER_HEIGHT_MM, PAPER_MARGIN_MM,
           MAX_PRINT_WIDTH_MM, MAX_PRINT_HEIGHT_MM);
    printf("  Physical Print Area : %.1f x %.1f mm (%d x %d dots at %.1f mm pitch)\n",
           width_mm, height_mm, plan->dim.target_width, plan->dim.target_height, DOT_PITCH_MM);
    printf("  Centered Bed Bounds : X=%.1f..%.1f mm, Y=%.1f..%.1f mm\n",
           origin_x, max_x, origin_y, max_y);
    printf("  Active Color Passes : %d\n", plan->active_passes);
    printf("  Total Plotted Dots  : %d\n", plan->total_dots);
    printf("  Estimated Plot Time : ~%s (excluding manual pen swaps)\n", dur_buf);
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

void ui_flush_input(void) {
    if (isatty(STDIN_FILENO)) {
        tcflush(STDIN_FILENO, TCIFLUSH);
    }
}

int ui_jog_mode_begin(void) {
    if (!isatty(STDIN_FILENO) || g_raw_mode_active) {
        return 0;
    }

    if (tcgetattr(STDIN_FILENO, &g_saved_tty) != 0) {
        return -1;
    }

    struct termios raw_tty = g_saved_tty;
    raw_tty.c_lflag &= ~(ICANON | ECHO);
    raw_tty.c_cc[VMIN] = 1;
    raw_tty.c_cc[VTIME] = 0;
    if (tcsetattr(STDIN_FILENO, TCSANOW, &raw_tty) != 0) {
        return -1;
    }

    g_raw_mode_active = 1;
    return 0;
}

void ui_jog_mode_end(void) {
    if (g_raw_mode_active) {
        tcsetattr(STDIN_FILENO, TCSANOW, &g_saved_tty);
        g_raw_mode_active = 0;
    }
}

static int read_tty_byte_timeout(unsigned char *out_byte, int timeout_ms) {
    struct pollfd pfd;
    pfd.fd = STDIN_FILENO;
    pfd.events = POLLIN;
    pfd.revents = 0;

    if (poll(&pfd, 1, timeout_ms) <= 0 || !(pfd.revents & POLLIN)) {
        return 0;
    }
    return (read(STDIN_FILENO, out_byte, 1) == 1) ? 1 : 0;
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
    int restore_after_read = 0;
    if (!g_raw_mode_active) {
        if (tcgetattr(STDIN_FILENO, &old_tty) != 0) {
            return map_char_to_jog_key(getchar());
        }

        struct termios raw_tty = old_tty;
        raw_tty.c_lflag &= ~(ICANON | ECHO);
        raw_tty.c_cc[VMIN] = 1;
        raw_tty.c_cc[VTIME] = 0;
        tcsetattr(STDIN_FILENO, TCSANOW, &raw_tty);
        restore_after_read = 1;
    }

    jog_key_t result = JOG_KEY_NONE;
    unsigned char ch = 0;
    ssize_t n = read(STDIN_FILENO, &ch, 1);

    if (n <= 0) {
        result = JOG_KEY_ABORT;
    } else if (ch == '\033') {
        unsigned char seq1 = 0;
        if (read_tty_byte_timeout(&seq1, 50) && (seq1 == '[' || seq1 == 'O')) {
            unsigned char seq2 = 0;
            if (read_tty_byte_timeout(&seq2, 50)) {
                /* Drain CSI parameter/intermediate bytes (0x20..0x3F) so multi-byte keys stay clean */
                unsigned char final_byte = seq2;
                while (seq1 == '[' && final_byte >= 0x20 && final_byte <= 0x3F) {
                    if (!read_tty_byte_timeout(&final_byte, 50)) {
                        final_byte = 0;
                        break;
                    }
                }
                if (final_byte == 'A') {
                    result = JOG_KEY_UP;
                } else if (final_byte == 'B') {
                    result = JOG_KEY_DOWN;
                }
            }
        }
    } else {
        result = map_char_to_jog_key((int)ch);
    }

    if (restore_after_read) {
        tcsetattr(STDIN_FILENO, TCSANOW, &old_tty);
    }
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
        printf("  pen height across the whole page and safely use a fast %.1f mm lift.\n\n",
               TOOL_LIFT_HEIGHT);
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

    eta_snapshot_t eta;
    ui_compute_eta_snapshot(state, &eta);

    char st_elapsed[32];
    char st_rem[32];
    char st_est[32];
    char tot_elapsed[32];
    char tot_rem[32];
    char tot_est[32];

    ui_format_duration(eta.stage_elapsed_sec, st_elapsed, sizeof(st_elapsed));
    ui_format_duration(eta.stage_remaining_sec, st_rem, sizeof(st_rem));
    ui_format_duration(eta.stage_total_est_sec, st_est, sizeof(st_est));
    ui_format_duration(eta.total_elapsed_sec, tot_elapsed, sizeof(tot_elapsed));
    ui_format_duration(eta.total_remaining_sec, tot_rem, sizeof(tot_rem));
    ui_format_duration(eta.total_est_sec, tot_est, sizeof(tot_est));

    if (isatty(STDOUT_FILENO)) {
        if (g_dashboard_lines_drawn > 0) {
            printf("\033[%dA", g_dashboard_lines_drawn);
        }

        int lines = 0;
        const char *cur_pen_name = color_pen_name(state->current_pen);

        printf("\rStage %d/%d [%s] - %3d%% (%d/%d dots)\033[K\n",
               state->active_pass_index,
               state->total_active_passes,
               cur_pen_name,
               percent,
               state->pass_dots_done,
               state->pass_dots_total);
        lines++;

        printf("  Current Stage [%-7s] : Elapsed %s | Remaining %s | Est. Total %s\033[K\n",
               cur_pen_name, st_elapsed, st_rem, st_est);
        lines++;

        printf("  All Stages Combined     : Elapsed %s | Remaining %s | Est. Total %s\033[K\n",
               tot_elapsed, tot_rem, tot_est);
        lines++;

        if (state->pass_count > 0 && state->pass_count <= MAX_COLOR_PASSES) {
            for (int i = 0; i < state->pass_count; i++) {
                const char *p_name = color_pen_name(state->pass_order[i]);
                char p_est[32];
                char p_rem[32];
                ui_format_duration(eta.pass_est_sec[i], p_est, sizeof(p_est));
                ui_format_duration(eta.pass_remaining_sec[i], p_rem, sizeof(p_rem));

                if (i == state->current_pass_index) {
                    printf("    Stage %d | %-8s : ACTIVE  (%6d dots | Rem %s / Est %s)\033[K\n",
                           i + 1, p_name, state->pass_dots[i], p_rem, p_est);
                } else if (state->pass_status[i] == PASS_STATUS_DONE) {
                    if (state->pass_seconds[i] > 0.0) {
                        printf("    Stage %d | %-8s : DONE    (%6d dots | Actual %s)\033[K\n",
                               i + 1, p_name, state->pass_dots[i], p_est);
                    } else {
                        printf("    Stage %d | %-8s : DONE    (%6d dots | Est ~%s)\033[K\n",
                               i + 1, p_name, state->pass_dots[i], p_est);
                    }
                } else if (state->pass_status[i] == PASS_STATUS_EMPTY || state->pass_dots[i] <= 0) {
                    printf("    Stage %d | %-8s : EMPTY   (     0 dots)\033[K\n",
                           i + 1, p_name);
                } else {
                    printf("    Stage %d | %-8s : PENDING (%6d dots | Est ~%s)\033[K\n",
                           i + 1, p_name, state->pass_dots[i], p_est);
                }
                lines++;
            }
        }

        g_dashboard_lines_drawn = lines;
    } else {
        printf("\r[Stage %d/%d %s] %3d%% | Stage Rem %s / Est %s | Total Rem %s / Est %s",
               state->active_pass_index,
               state->total_active_passes,
               color_pen_name(state->current_pen),
               percent,
               st_rem,
               st_est,
               tot_rem,
               tot_est);
        if (state->pass_count > 0 && state->pass_count <= MAX_COLOR_PASSES) {
            printf(" |");
            for (int i = 0; i < state->pass_count; i++) {
                char p_est[32];
                ui_format_duration(eta.pass_est_sec[i], p_est, sizeof(p_est));
                printf(" S%d:%c=%s", i + 1, color_pen_name(state->pass_order[i])[0], p_est);
            }
        }
        printf("   ");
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
    double sec_per_dot = ui_estimate_sec_per_dot(state->completed_dots, state->completed_seconds);

    int total_rem_sec = 0;
    int total_est_sec = 0;
    char dur_buf[32];
    char rem_buf[32];
    char tot_buf[32];

    printf("\n--- MULTI-STAGE JOB STATUS (%s, %dx%d dots) ---\n",
           color_mode_name(plan->mode), plan->dim.target_width, plan->dim.target_height);
    for (int i = 0; i < plan->pass_count; i++) {
        const char *pen_name = color_pen_name(plan->pass_order[i]);
        int dots = plan->pass_dots[i];
        const char *badge = "[PENDING]";
        if (dots <= 0 || state->pass_status[i] == PASS_STATUS_EMPTY) {
            badge = "[EMPTY]";
            printf("  Pass %d | %-8s : %6d dots  %-9s\n", i + 1, pen_name, dots, badge);
        } else if (state->pass_status[i] == PASS_STATUS_DONE) {
            badge = "[DONE]";
            if (state->pass_seconds[i] > 0.0) {
                int act_sec = (int)(state->pass_seconds[i] + 0.5);
                total_est_sec += act_sec;
                ui_format_duration(act_sec, dur_buf, sizeof(dur_buf));
                printf("  Pass %d | %-8s : %6d dots  %-9s (actual %s)\n",
                       i + 1, pen_name, dots, badge, dur_buf);
            } else {
                int est_sec = (int)((double)dots * sec_per_dot + 0.5);
                total_est_sec += est_sec;
                ui_format_duration(est_sec, dur_buf, sizeof(dur_buf));
                printf("  Pass %d | %-8s : %6d dots  %-9s (est. ~%s)\n",
                       i + 1, pen_name, dots, badge, dur_buf);
            }
        } else {
            badge = (i == next_idx) ? "[NEXT]" : "[PENDING]";
            int est_sec = (int)((double)dots * sec_per_dot + 0.5);
            total_rem_sec += est_sec;
            total_est_sec += est_sec;
            ui_format_duration(est_sec, dur_buf, sizeof(dur_buf));
            printf("  Pass %d | %-8s : %6d dots  %-9s (est. ~%s)\n",
                   i + 1, pen_name, dots, badge, dur_buf);
        }
    }
    ui_format_duration((state->completed_seconds > 0.0) ? (int)(state->completed_seconds + 0.5) : 0,
                       dur_buf, sizeof(dur_buf));
    ui_format_duration(total_rem_sec, rem_buf, sizeof(rem_buf));
    ui_format_duration(total_est_sec, tot_buf, sizeof(tot_buf));
    printf("  Progress: %d/%d dots plotted (%s elapsed), %d color pass(es) remaining.\n",
           state->completed_dots, plan->total_dots, dur_buf, remaining);
    printf("  Estimated Remaining: ~%s | Estimated Total (all stages): ~%s\n",
           rem_buf, tot_buf);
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
