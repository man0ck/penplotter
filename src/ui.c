#include "ui.h"
#include "config.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

void ui_print_usage(const char *prog_name) {
    printf("Usage:   %s <serial_port> <image_file> <z_offset> [color_mode]\n\n", prog_name);
    printf("Arguments:\n");
    printf("  <serial_port>   Serial device path (e.g., /dev/ttyUSB0, /dev/ttyACM0)\n");
    printf("  <image_file>    Input image path (PNG, JPG, BMP, etc.)\n");
    printf("  <z_offset>      Drawing pressure offset in mm (-%.1f to +%.1f, 0.0 = paper surface)\n",
           MAX_Z_OFFSET, MAX_Z_OFFSET);
    printf("  [color_mode]    Optional color separation mode (default: mono):\n");
    printf("                    mono  - Single-pass grayscale threshold (BLACK)\n");
    printf("                    rgb   - 3-pass RGB separation (RED, GREEN, BLUE)\n");
    printf("                    rgbk  - 4-pass RGB + Black separation (RED, GREEN, BLUE, BLACK)\n");
    printf("                    cmyk  - 4-pass subtractive separation (YELLOW, MAGENTA, CYAN, BLACK)\n\n");
    printf("Examples:\n");
    printf("  %s /dev/ttyUSB0 artwork.png -0.15\n", prog_name);
    printf("  %s /dev/ttyUSB0 colorful.png -0.10 rgbk\n", prog_name);
}

int ui_parse_args(int argc, char *argv[], cli_args_t *out_args) {
    if (out_args == NULL) {
        return -1;
    }

    if (argc == 2 && (strcmp(argv[1], "-h") == 0 || strcmp(argv[1], "--help") == 0)) {
        ui_print_usage(argv[0]);
        return 1;
    }

    if (argc != 4 && argc != 5) {
        ui_print_usage(argv[0]);
        return -1;
    }

    char *endptr = NULL;
    float z_offset = strtof(argv[3], &endptr);

    if (endptr == argv[3] || *endptr != '\0') {
        printf("Error: The Z-offset '%s' is not a valid floating-point number.\n", argv[3]);
        return -1;
    }

    if (z_offset < -MAX_Z_OFFSET || z_offset > MAX_Z_OFFSET) {
        printf("Safety violation: Z-offset (%.2f) must be between -%.1f and %.1f mm.\n",
               z_offset, MAX_Z_OFFSET, MAX_Z_OFFSET);
        return -1;
    }

    color_mode_t mode = COLOR_MODE_MONO;
    if (argc == 5) {
        if (color_parse_mode(argv[4], &mode) != 0) {
            printf("Error: Unknown color mode '%s'. Supported modes: mono, rgb, rgbk, cmyk.\n", argv[4]);
            return -1;
        }
    }

    out_args->serial_port = argv[1];
    out_args->image_filename = argv[2];
    out_args->z_offset = z_offset;
    out_args->color_mode = mode;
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

void ui_wait_for_enter(void) {
    int ch = 0;
    while ((ch = getchar()) != '\n' && ch != EOF) {
    }
}

void ui_prompt_pen_insert(pen_color_t pen, int active_pass_index, int active_passes) {
    const char *pen_name = color_pen_name(pen);

    printf("\n>>> ACTION REQUIRED [Pass %d/%d - %s PEN] <<<\n",
           active_pass_index, active_passes, pen_name);
    printf("The printer is now exactly at the ZERO plane (Z=%.2f mm, Offset 0.0).\n",
           VIRTUAL_ZERO_PLANE_Z);
    printf("Please insert the [%s] pen so that the tip lightly touches the paper,\n", pen_name);
    printf("tighten the mount screws, and press [ENTER] to start plotting...\n");

    ui_wait_for_enter();
}

void ui_prompt_pen_removal(pen_color_t finished_pen, pen_color_t next_pen) {
    printf("\n\n--- TOOL CHANGE (%s -> %s) ---\n",
           color_pen_name(finished_pen), color_pen_name(next_pen));
    printf(">>> ACTION REQUIRED: REMOVE [%s] PEN <<<\n", color_pen_name(finished_pen));
    printf("The carriage is parked at safe clearance height (Z=%.2f mm).\n", SAFE_TRAVEL_Z);
    printf("Please remove the [%s] pen from the holder BEFORE homing.\n",
           color_pen_name(finished_pen));
    printf("Press [ENTER] once the holder is empty to re-home axes for [%s]...\n",
           color_pen_name(next_pen));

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
