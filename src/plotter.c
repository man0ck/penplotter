#include "plotter.h"
#include "config.h"
#include "ui.h"

#include <limits.h>
#include <math.h>
#include <stdio.h>
#include <string.h>
#include <time.h>

_Static_assert((int)(PHYSICAL_OFFSET_X) + (MAX_PRINT_WIDTH_MM - 1) <= (int)(PRINTER_BED_MAX_X),
               "MAX_PRINT_WIDTH_MM + PHYSICAL_OFFSET_X exceeds PRINTER_BED_MAX_X");
_Static_assert((int)(PHYSICAL_OFFSET_Y) + (MAX_PRINT_HEIGHT_MM - 1) <= (int)(PRINTER_BED_MAX_Y),
               "MAX_PRINT_HEIGHT_MM + PHYSICAL_OFFSET_Y exceeds PRINTER_BED_MAX_Y");
_Static_assert(MAX_PRINT_WIDTH_MM + 2 * (int)(PAPER_MARGIN_MM) <= PAPER_WIDTH_MM,
               "MAX_PRINT_WIDTH_MM + margins exceeds DIN A5 PAPER_WIDTH_MM");

int plotter_check_firmware_bounds(serial_conn_t *conn, image_dim_t dim) {
    if (conn == NULL) {
        return -1;
    }

    float fw_max_x = 0.0f;
    float fw_max_y = 0.0f;
    int rc = serial_query_soft_endstops(conn, &fw_max_x, &fw_max_y);
    if (rc < 0) {
        return -1;
    }
    if (rc == 0) {
        printf("Note: Firmware did not report M211 soft-endstop limits; skipping runtime bounds check.\n");
        return 0;
    }

    int max_step_x = (dim.target_width > 1) ? (dim.target_width - 1) : 0;
    int max_step_y = (dim.target_height > 1) ? (dim.target_height - 1) : 0;
    float origin_x = PHYSICAL_OFFSET_X;
    float origin_y = PHYSICAL_OFFSET_Y;
    image_get_print_origin(dim, &origin_x, &origin_y);
    float req_max_x = origin_x + ((float)max_step_x * DOT_PITCH_MM);
    float req_max_y = origin_y + ((float)max_step_y * DOT_PITCH_MM);

    if (req_max_x > fw_max_x + 0.05f || req_max_y > fw_max_y + 0.05f) {
        fprintf(stderr,
                "\nError: Job exceeds printer firmware soft-endstop limits!\n"
                "  Job requires   : X <= %.2f mm, Y <= %.2f mm (%dx%d dots)\n"
                "  Firmware limit : Max X = %.2f mm, Max Y = %.2f mm\n"
                "  Aborting before motion so Marlin does not clamp rows/columns onto one line.\n"
                "  Adjust MAX_PRINT_WIDTH_MM / MAX_PRINT_HEIGHT_MM or PHYSICAL_OFFSET_X/Y in include/config.h.\n",
                req_max_x, req_max_y, dim.target_width, dim.target_height,
                fw_max_x, fw_max_y);
        return -1;
    }

    printf("Firmware bed limits verified (Max X=%.1f mm, Max Y=%.1f mm; job uses X<=%.1f mm, Y<=%.1f mm).\n",
           fw_max_x, fw_max_y, req_max_x, req_max_y);
    return 0;
}

static float clamp_z(float z, float lo, float hi) {
    if (z < lo) {
        return lo;
    }
    if (z > hi) {
        return hi;
    }
    return z;
}

static float round_z_01mm(float z) {
    return roundf(z * 100.0f) / 100.0f;
}

int plotter_apply_z_motion_limits(serial_conn_t *conn) {
    if (conn == NULL) {
        return -1;
    }
    if (serial_send_gcode_fmt(conn, "M201 Z%d", Z_MAX_ACCEL_MM_S2) != 0) {
        return -1;
    }
    if (serial_send_gcode_fmt(conn, "M205 Z%.2f", Z_JERK_MM_S) != 0) {
        return -1;
    }
    return 0;
}

int plotter_should_prelift(float current_z, float target_retract_z) {
    float cur_rounded = round_z_01mm(current_z);
    float tgt_rounded = round_z_01mm(target_retract_z);
    return (tgt_rounded - cur_rounded >= PRELIFT_MIN_DELTA_MM - 0.0005f) ? 1 : 0;
}

float plotter_compute_approach_z(float prev_z) {
    const float z_min = VIRTUAL_ZERO_PLANE_Z - MAX_Z_OFFSET;
    const float z_max = VIRTUAL_ZERO_PLANE_Z + MAX_Z_OFFSET;
    return round_z_01mm(clamp_z(prev_z + LEVELING_APPROACH_OFFSET, z_min, z_max));
}

static int plotter_jog_point(serial_conn_t *conn, float start_z, float *out_calibrated_z) {
    const float z_min = VIRTUAL_ZERO_PLANE_Z - MAX_Z_OFFSET;
    const float z_max = VIRTUAL_ZERO_PLANE_Z + MAX_Z_OFFSET;

    float current_z = round_z_01mm(clamp_z(start_z, z_min, z_max));
    float step_mm = LEVELING_STEP_MEDIUM;
    int hit_limit = 0;

    // Safety net: ensure physical Z matches clamped software Z before the first keypress
    if (fabsf(current_z - start_z) > 0.005f) {
        if (serial_send_gcode_fmt(conn, "G1 Z%.2f F%d", current_z, FEEDRATE_Z_SETUP) != 0) {
            return -1;
        }
        if (serial_send_gcode(conn, "M400") != 0) {
            return -1;
        }
    }

    ui_flush_input();
    ui_jog_mode_begin();
    ui_print_leveling_status(current_z, step_mm, hit_limit);

    while (1) {
        jog_key_t key = ui_read_jog_key();
        hit_limit = 0;
        int moved = 0;

        switch (key) {
            case JOG_KEY_UP: {
                float next_z = round_z_01mm(current_z + step_mm);
                if (next_z > z_max) {
                    next_z = z_max;
                    hit_limit = 1;
                }
                if (next_z != current_z) {
                    current_z = next_z;
                    moved = 1;
                }
                break;
            }
            case JOG_KEY_DOWN: {
                float next_z = round_z_01mm(current_z - step_mm);
                if (next_z < z_min) {
                    next_z = z_min;
                    hit_limit = 1;
                }
                if (next_z != current_z) {
                    current_z = next_z;
                    moved = 1;
                }
                break;
            }
            case JOG_KEY_STEP_COARSE:
                step_mm = LEVELING_STEP_COARSE;
                break;
            case JOG_KEY_STEP_MEDIUM:
                step_mm = LEVELING_STEP_MEDIUM;
                break;
            case JOG_KEY_STEP_FINE:
                step_mm = LEVELING_STEP_FINE;
                break;
            case JOG_KEY_STEP_ULTRAFINE:
                step_mm = LEVELING_STEP_ULTRAFINE;
                break;
            case JOG_KEY_CONFIRM:
                ui_jog_mode_end();
                printf("\n    Saved Z = %.2f mm.\n", current_z);
                *out_calibrated_z = current_z;
                return 0;
            case JOG_KEY_ABORT:
                ui_jog_mode_end();
                printf("\n\nLeveling aborted by user. Lifting pen to safe height (Z=%.2f mm)...\n",
                       SAFE_TRAVEL_Z);
                serial_send_gcode_fmt(conn, "G1 Z%.2f F%d", SAFE_TRAVEL_Z, FEEDRATE_Z_SETUP);
                serial_send_gcode(conn, "M400");
                return -1;
            case JOG_KEY_NONE:
            default:
                continue;
        }

        if (moved) {
            if (serial_send_gcode_fmt(conn, "G1 Z%.2f F%d", current_z, FEEDRATE_Z_PLOT) != 0) {
                ui_jog_mode_end();
                return -1;
            }
            if (serial_send_gcode(conn, "M400") != 0) {
                ui_jog_mode_end();
                return -1;
            }
        }

        ui_print_leveling_status(current_z, step_mm, hit_limit);
    }
}

static int move_to_probe_point(serial_conn_t *conn,
                               float safe_travel_z,
                               float target_x,
                               float target_y,
                               float approach_z) {
    if (serial_send_gcode_fmt(conn, "G1 Z%.2f F%d", safe_travel_z, FEEDRATE_Z_SETUP) != 0) {
        return -1;
    }
    if (serial_send_gcode_fmt(conn, "G1 X%.2f Y%.2f F%d",
                              target_x, target_y, FEEDRATE_XY_TRAVEL) != 0) {
        return -1;
    }
    if (serial_send_gcode_fmt(conn, "G1 Z%.2f F%d", approach_z, FEEDRATE_Z_SETUP) != 0) {
        return -1;
    }
    if (serial_send_gcode(conn, "M400") != 0) {
        return -1;
    }
    return 0;
}

int plotter_home_and_calibrate_pen(serial_conn_t *conn,
                                   pen_color_t pen,
                                   int active_pass_index,
                                   int active_passes) {
    printf("\n--- HARDWARE HOMING & CALIBRATION [%s] ---\n", color_pen_name(pen));
    printf("Homing printer axes (X, Y, Z)...\n");

    if (serial_send_gcode(conn, "G28") != 0) {
        return -1;
    }
    if (serial_send_gcode(conn, "G90") != 0) {
        return -1;
    }
    // Disable stepper inactivity timeout so axes hold torque during manual pen calibration
    if (serial_send_gcode(conn, "M84 S0") != 0) {
        return -1;
    }
    // Apply conservative Z acceleration and jerk limits to prevent cumulative Z drift
    if (plotter_apply_z_motion_limits(conn) != 0) {
        return -1;
    }

    printf("Raising head to safe travel plane (Z=%.2f mm)...\n", SAFE_TRAVEL_Z);
    if (serial_send_gcode_fmt(conn, "G1 Z%.2f F%d", SAFE_TRAVEL_Z, FEEDRATE_Z_SETUP) != 0) {
        return -1;
    }

    printf("Moving to tool-change position (X=%.1f, Y=%.1f)...\n",
           TOOL_CHANGE_X, TOOL_CHANGE_Y);
    if (serial_send_gcode_fmt(conn, "G1 X%.1f Y%.1f F%d",
                              TOOL_CHANGE_X, TOOL_CHANGE_Y, FEEDRATE_XY_TRAVEL) != 0) {
        return -1;
    }

    printf("Lowering to virtual zero plane (Z=%.2f mm)...\n", VIRTUAL_ZERO_PLANE_Z);
    if (serial_send_gcode_fmt(conn, "G1 Z%.2f F%d", VIRTUAL_ZERO_PLANE_Z, FEEDRATE_Z_SETUP) != 0) {
        return -1;
    }
    if (serial_send_gcode(conn, "M400") != 0) {
        return -1;
    }

    ui_prompt_pen_insert(pen, active_pass_index, active_passes);

    // Retract immediately after Enter to prevent ink bleed while moving to next stage
    if (serial_send_gcode_fmt(conn, "G1 Z%.2f F%d",
                              VIRTUAL_ZERO_PLANE_Z + TOOL_LIFT_HEIGHT, FEEDRATE_Z_PLOT) != 0) {
        return -1;
    }

    return 0;
}

int plotter_run_5point_leveling(serial_conn_t *conn, bed_mesh_t *mesh, pen_color_t pen) {
    if (conn == NULL || mesh == NULL) {
        return -1;
    }

    float center_x = 0.0f;
    float center_y = 0.0f;
    leveling_get_center(mesh, &center_x, &center_y);

    const char *labels[5] = {
        "FRONT-LEFT CORNER",
        "FRONT-RIGHT CORNER",
        "BACK-RIGHT CORNER",
        "BACK-LEFT CORNER",
        "IMAGE CENTER"
    };
    float probe_x[5] = {mesh->x_min, mesh->x_max, mesh->x_max, mesh->x_min, center_x};
    float probe_y[5] = {mesh->y_min, mesh->y_min, mesh->y_max, mesh->y_max, center_y};
    float calibrated_z[5] = {0.0f};

    ui_print_leveling_intro(1, pen);

    const float z_min = VIRTUAL_ZERO_PLANE_Z - MAX_Z_OFFSET;
    float prev_z = VIRTUAL_ZERO_PLANE_Z;

    for (int i = 0; i < 5; i++) {
        float travel_z = round_z_01mm(clamp_z(prev_z + LEVELING_TRAVEL_LIFT, z_min, SAFE_TRAVEL_Z));
        float approach_z = plotter_compute_approach_z(prev_z);

        ui_print_leveling_point_header(i + 1, 5, labels[i], probe_x[i], probe_y[i]);

        if (move_to_probe_point(conn, travel_z, probe_x[i], probe_y[i], approach_z) != 0) {
            return -1;
        }

        if (plotter_jog_point(conn, approach_z, &calibrated_z[i]) != 0) {
            return -1;
        }

        prev_z = calibrated_z[i];
    }

    leveling_set_points(mesh,
                        calibrated_z[0],
                        calibrated_z[1],
                        calibrated_z[2],
                        calibrated_z[3],
                        calibrated_z[4]);

    ui_print_leveling_summary(mesh);

    printf("Lifting [%s] pen (+%.1f mm) and starting plot...\n",
           color_pen_name(pen), TOOL_LIFT_HEIGHT);
    if (serial_send_gcode_fmt(conn, "G1 Z%.2f F%d",
                              calibrated_z[4] + TOOL_LIFT_HEIGHT, FEEDRATE_Z_PLOT) != 0) {
        return -1;
    }

    return 0;
}

int plotter_run_center_touch_calibration(serial_conn_t *conn, bed_mesh_t *mesh, pen_color_t pen) {
    if (conn == NULL || mesh == NULL) {
        return -1;
    }

    float center_x = 0.0f;
    float center_y = 0.0f;
    leveling_get_center(mesh, &center_x, &center_y);

    const float z_min = VIRTUAL_ZERO_PLANE_Z - MAX_Z_OFFSET;
    float travel_z = round_z_01mm(clamp_z(VIRTUAL_ZERO_PLANE_Z + LEVELING_TRAVEL_LIFT, z_min, SAFE_TRAVEL_Z));
    float approach_z = plotter_compute_approach_z(VIRTUAL_ZERO_PLANE_Z);

    ui_print_leveling_intro(0, pen);
    ui_print_leveling_point_header(1, 1, "IMAGE CENTER (Pen Touch-Off)", center_x, center_y);

    if (move_to_probe_point(conn, travel_z, center_x, center_y, approach_z) != 0) {
        return -1;
    }

    float z_center = VIRTUAL_ZERO_PLANE_Z;
    if (plotter_jog_point(conn, approach_z, &z_center) != 0) {
        return -1;
    }

    leveling_set_pen_reference(mesh, z_center);

    printf("Updated [%s] center reference to Z=%.2f mm. Lifting (+%.1f mm) and starting pass...\n",
           color_pen_name(pen), z_center, TOOL_LIFT_HEIGHT);
    if (serial_send_gcode_fmt(conn, "G1 Z%.2f F%d",
                              z_center + TOOL_LIFT_HEIGHT, FEEDRATE_Z_PLOT) != 0) {
        return -1;
    }

    return 0;
}

int plotter_change_pen_sequence(serial_conn_t *conn,
                                pen_color_t finished_pen,
                                pen_color_t next_pen,
                                int active_pass_index,
                                int active_passes) {
    if (serial_send_gcode_fmt(conn, "G1 Z%.2f F%d", SAFE_TRAVEL_Z, FEEDRATE_Z_SETUP) != 0) {
        return -1;
    }
    if (serial_send_gcode_fmt(conn, "G1 X%.1f Y%.1f F%d",
                              TOOL_CHANGE_X, TOOL_CHANGE_Y, FEEDRATE_XY_TRAVEL) != 0) {
        return -1;
    }
    if (serial_send_gcode(conn, "M400") != 0) {
        return -1;
    }

    ui_prompt_pen_removal(finished_pen, next_pen);

    return plotter_home_and_calibrate_pen(conn, next_pen, active_pass_index, active_passes);
}

int plotter_finalize_sequence(serial_conn_t *conn) {
    if (serial_send_gcode_fmt(conn, "G1 Z%.2f F%d", SAFE_TRAVEL_Z, FEEDRATE_Z_SETUP) != 0) {
        return -1;
    }
    if (serial_send_gcode_fmt(conn, "G1 X%.1f Y%.1f F%d",
                              TOOL_CHANGE_X, PARK_POSITION_Y, FEEDRATE_XY_TRAVEL) != 0) {
        return -1;
    }
    if (serial_send_gcode(conn, "M400") != 0) {
        return -1;
    }

    return 0;
}

static double monotonic_seconds(void) {
    struct timespec ts;
    if (clock_gettime(CLOCK_MONOTONIC, &ts) == 0) {
        return (double)ts.tv_sec + (double)ts.tv_nsec * 1e-9;
    }
    return (double)time(NULL);
}

static int execute_single_color_pass(serial_conn_t *conn,
                                     const color_plan_t *plan,
                                     const job_state_t *state,
                                     const bed_mesh_t *mesh,
                                     int pass_index,
                                     pen_color_t pen,
                                     int pass_dots_total,
                                     float z_offset,
                                     int *io_completed_dots,
                                     double *io_completed_seconds,
                                     double *out_pass_elapsed) {
    const float z_safe_min = VIRTUAL_ZERO_PLANE_Z - MAX_Z_OFFSET;
    const float z_safe_max = VIRTUAL_ZERO_PLANE_Z + MAX_Z_OFFSET;

    int width = plan->dim.target_width;
    int height = plan->dim.target_height;
    int total_pixels = width * height;
    int current_pixel = 0;
    int current_dot = 0;
    float origin_x = PHYSICAL_OFFSET_X;
    float origin_y = PHYSICAL_OFFSET_Y;
    image_get_print_origin(plan->dim, &origin_x, &origin_y);
    float current_z = round_z_01mm(mesh->z_pen_ref + TOOL_LIFT_HEIGHT);

    int active_rank = 0;
    for (int i = 0; i <= pass_index && i < plan->pass_count; i++) {
        if (plan->pass_dots[i] > 0) {
            active_rank++;
        }
    }
    if (active_rank < 1) {
        active_rank = 1;
    }

    progress_state_t progress;
    memset(&progress, 0, sizeof(progress));
    progress.active_pass_index = active_rank;
    progress.total_active_passes = plan->active_passes;
    progress.current_pen = pen;
    progress.pass_pixel_total = total_pixels;
    progress.pass_dots_total = pass_dots_total;
    progress.completed_dots = *io_completed_dots;
    progress.job_total_dots = plan->total_dots;
    progress.completed_seconds = *io_completed_seconds;
    progress.current_pass_index = pass_index;
    progress.pass_count = plan->pass_count;
    for (int i = 0; i < plan->pass_count && i < MAX_COLOR_PASSES; i++) {
        progress.pass_order[i] = plan->pass_order[i];
        progress.pass_dots[i] = plan->pass_dots[i];
        progress.pass_status[i] = (state != NULL) ? state->pass_status[i] : PASS_STATUS_PENDING;
        progress.pass_seconds[i] = (state != NULL) ? state->pass_seconds[i] : 0.0;
    }

    double pass_start = monotonic_seconds();
    double last_draw_elapsed = -1.0;
    ui_progress_reset();

    for (int target_y = 0; target_y < height; target_y++) {
        int is_even_row = (target_y % 2 == 0);

        for (int step_x = 0; step_x < width; step_x++) {
            int target_x = is_even_row ? step_x : (width - 1 - step_x);
            pen_color_t cell_pen = (pen_color_t)plan->grid[target_y * width + target_x];
            int dot_plotted = 0;

            if (cell_pen == pen) {
                float phys_x = origin_x + ((float)target_x * DOT_PITCH_MM);
                float phys_y = origin_y + ((float)(height - 1 - target_y) * DOT_PITCH_MM);

                float z_surface = leveling_get_surface_z(mesh, phys_x, phys_y);
                float z_draw = round_z_01mm(clamp_z(z_surface + z_offset, z_safe_min, z_safe_max));
                float z_retract = round_z_01mm(z_surface + TOOL_LIFT_HEIGHT);

                // Pre-lift before XY travel only when moving meaningfully uphill across a tilted bed
                if (plotter_should_prelift(current_z, z_retract)) {
                    if (serial_send_gcode_fmt(conn, "G1 Z%.2f F%d", z_retract, FEEDRATE_Z_PLOT) != 0) {
                        ui_progress_reset();
                        return -1;
                    }
                    current_z = z_retract;
                }

                if (serial_send_gcode_fmt(conn, "G1 X%.2f Y%.2f F%d",
                                          phys_x, phys_y, FEEDRATE_XY_TRAVEL) != 0) {
                    ui_progress_reset();
                    return -1;
                }
                if (serial_send_gcode_fmt(conn, "G1 Z%.2f F%d", z_draw, FEEDRATE_Z_PLOT) != 0) {
                    ui_progress_reset();
                    return -1;
                }
                if (serial_send_gcode_fmt(conn, "G4 P%d", DOT_DWELL_MS) != 0) {
                    ui_progress_reset();
                    return -1;
                }
                if (serial_send_gcode_fmt(conn, "G1 Z%.2f F%d", z_retract, FEEDRATE_Z_PLOT) != 0) {
                    ui_progress_reset();
                    return -1;
                }

                current_z = z_retract;
                current_dot++;
                dot_plotted = 1;
            }

            current_pixel++;
            double pass_elapsed = monotonic_seconds() - pass_start;

            if (dot_plotted || current_pixel == 1 || current_pixel == total_pixels ||
                (pass_elapsed - last_draw_elapsed) >= 0.25) {
                progress.pass_pixel_done = current_pixel;
                progress.pass_dots_done = current_dot;
                progress.current_pass_elapsed = pass_elapsed;
                ui_print_progress(&progress);
                last_draw_elapsed = pass_elapsed;
            }
        }
    }

    double total_pass_elapsed = monotonic_seconds() - pass_start;
    ui_progress_reset();

    *io_completed_dots += current_dot;
    *io_completed_seconds += total_pass_elapsed;
    if (out_pass_elapsed != NULL) {
        *out_pass_elapsed = total_pass_elapsed;
    }

    char dur_buf[32];
    ui_format_duration((int)(total_pass_elapsed + 0.5), dur_buf, sizeof(dur_buf));
    printf("\nCompleted [%s] pass (%d dots in %s).\n",
           color_pen_name(pen), current_dot, dur_buf);

    return 0;
}

int plotter_find_alignment_points(const color_plan_t *plan,
                                  const job_state_t *state,
                                  alignment_point_t out_pts[2]) {
    if (plan == NULL || out_pts == NULL) {
        return -1;
    }

    int w = plan->dim.target_width;
    int h = plan->dim.target_height;

    int done_pen_mask[8] = {0};
    if (state != NULL) {
        for (int p = 0; p < plan->pass_count; p++) {
            if (state->pass_status[p] == PASS_STATUS_DONE) {
                int pen_idx = (int)plan->pass_order[p];
                if (pen_idx > 0 && pen_idx < 8) {
                    done_pen_mask[pen_idx] = 1;
                }
            }
        }
    }

    /* Point 1: printed dot closest to physical Front-Left (target_x = 0, target_y = h - 1) */
    int found_p1 = 0;
    long best_fl_dist = LONG_MAX;
    int p1_x = 0;
    int p1_y = 0;
    pen_color_t p1_pen = PEN_NONE;

    for (int y = 0; y < h; y++) {
        for (int x = 0; x < w; x++) {
            pen_color_t c = (pen_color_t)plan->grid[y * w + x];
            if (c > PEN_NONE && (int)c < 8 && done_pen_mask[(int)c]) {
                long dx = (long)x;
                long dy = (long)(h - 1 - y);
                long d2 = dx * dx + dy * dy;
                if (!found_p1 || d2 < best_fl_dist) {
                    found_p1 = 1;
                    best_fl_dist = d2;
                    p1_x = x;
                    p1_y = y;
                    p1_pen = c;
                }
            }
        }
    }

    /* Point 2: printed dot farthest from Point 1 for best rotation sensitivity */
    int found_p2 = 0;
    long best_sep_dist = 0;
    int p2_x = 0;
    int p2_y = 0;
    pen_color_t p2_pen = PEN_NONE;

    if (found_p1) {
        for (int y = 0; y < h; y++) {
            for (int x = 0; x < w; x++) {
                pen_color_t c = (pen_color_t)plan->grid[y * w + x];
                if (c > PEN_NONE && (int)c < 8 && done_pen_mask[(int)c]) {
                    long dx = (long)(x - p1_x);
                    long dy = (long)(y - p1_y);
                    long d2 = dx * dx + dy * dy;
                    if (d2 > best_sep_dist) {
                        found_p2 = 1;
                        best_sep_dist = d2;
                        p2_x = x;
                        p2_y = y;
                        p2_pen = c;
                    }
                }
            }
        }
    }

    float origin_x = PHYSICAL_OFFSET_X;
    float origin_y = PHYSICAL_OFFSET_Y;
    image_get_print_origin(plan->dim, &origin_x, &origin_y);

    if (found_p1 && found_p2) {
        out_pts[0].phys_x = origin_x + ((float)p1_x * DOT_PITCH_MM);
        out_pts[0].phys_y = origin_y + ((float)(h - 1 - p1_y) * DOT_PITCH_MM);
        out_pts[0].pen = p1_pen;
        out_pts[0].is_printed_dot = 1;

        out_pts[1].phys_x = origin_x + ((float)p2_x * DOT_PITCH_MM);
        out_pts[1].phys_y = origin_y + ((float)(h - 1 - p2_y) * DOT_PITCH_MM);
        out_pts[1].pen = p2_pen;
        out_pts[1].is_printed_dot = 1;
        return 0;
    }

    /* Corner fallback when fewer than 2 printed dots exist */
    int max_x_step = (w > 1) ? (w - 1) : 0;
    int max_y_step = (h > 1) ? (h - 1) : 0;

    out_pts[0].phys_x = origin_x;
    out_pts[0].phys_y = origin_y;
    out_pts[0].pen = PEN_NONE;
    out_pts[0].is_printed_dot = 0;

    out_pts[1].phys_x = origin_x + ((float)max_x_step * DOT_PITCH_MM);
    out_pts[1].phys_y = origin_y + ((float)max_y_step * DOT_PITCH_MM);
    out_pts[1].pen = PEN_NONE;
    out_pts[1].is_printed_dot = 0;
    return 0;
}

int plotter_run_paper_alignment(serial_conn_t *conn, const alignment_point_t pts[2]) {
    if (conn == NULL || pts == NULL) {
        return -1;
    }

    const float z_min = VIRTUAL_ZERO_PLANE_Z - MAX_Z_OFFSET;
    const float z_max = SAFE_TRAVEL_Z;
    const float default_hover_z = VIRTUAL_ZERO_PLANE_Z + ALIGNMENT_HOVER_OFFSET;

    ui_print_alignment_intro();

    for (int idx = 0; idx < 2; idx++) {
        char label[96];
        if (pts[idx].is_printed_dot) {
            snprintf(label, sizeof(label), "PRINTED %s DOT (Point %d)",
                     color_pen_name(pts[idx].pen), idx + 1);
        } else {
            snprintf(label, sizeof(label), "%s",
                     (idx == 0) ? "FRONT-LEFT IMAGE CORNER" : "BACK-RIGHT IMAGE CORNER");
        }

        ui_print_alignment_point_header(idx + 1, 2, label, pts[idx].phys_x, pts[idx].phys_y);

        if (move_to_probe_point(conn, SAFE_TRAVEL_Z,
                                pts[idx].phys_x, pts[idx].phys_y, default_hover_z) != 0) {
            return -1;
        }

        float current_z = round_z_01mm(default_hover_z);
        float saved_hover_z = current_z;
        float step_mm = LEVELING_STEP_MEDIUM;
        int is_lifted = 0;
        int hit_limit = 0;

        ui_flush_input();
        ui_jog_mode_begin();
        ui_print_alignment_status(current_z, step_mm, is_lifted, hit_limit);

        for (;;) {
            jog_key_t key = ui_read_jog_key();
            hit_limit = 0;
            int moved = 0;
            int fast_move = 0;

            switch (key) {
                case JOG_KEY_UP:
                    if (!is_lifted) {
                        float next_z = round_z_01mm(current_z + step_mm);
                        if (next_z > z_max) {
                            next_z = z_max;
                            hit_limit = 1;
                        }
                        if (next_z != current_z) {
                            current_z = next_z;
                            moved = 1;
                        }
                    }
                    break;
                case JOG_KEY_DOWN:
                    if (!is_lifted) {
                        float next_z = round_z_01mm(current_z - step_mm);
                        if (next_z < z_min) {
                            next_z = z_min;
                            hit_limit = 1;
                        }
                        if (next_z != current_z) {
                            current_z = next_z;
                            moved = 1;
                        }
                    }
                    break;
                case JOG_KEY_STEP_COARSE:
                    step_mm = LEVELING_STEP_COARSE;
                    break;
                case JOG_KEY_STEP_MEDIUM:
                    step_mm = LEVELING_STEP_MEDIUM;
                    break;
                case JOG_KEY_STEP_FINE:
                    step_mm = LEVELING_STEP_FINE;
                    break;
                case JOG_KEY_STEP_ULTRAFINE:
                    step_mm = LEVELING_STEP_ULTRAFINE;
                    break;
                case JOG_KEY_LIFT_TOGGLE:
                    if (!is_lifted) {
                        saved_hover_z = current_z;
                        current_z = SAFE_TRAVEL_Z;
                        is_lifted = 1;
                    } else {
                        current_z = saved_hover_z;
                        is_lifted = 0;
                    }
                    moved = 1;
                    fast_move = 1;
                    break;
                case JOG_KEY_REPEAT:
                    ui_jog_mode_end();
                    printf("\n    Repeating alignment check from Point 1...\n");
                    idx = -1;
                    goto next_point;
                case JOG_KEY_CONFIRM:
                    ui_jog_mode_end();
                    printf("\n    Alignment point %d/2 confirmed.\n", idx + 1);
                    goto next_point;
                case JOG_KEY_ABORT:
                    ui_jog_mode_end();
                    printf("\n\nAlignment aborted by user. Lifting pen to safe height (Z=%.2f mm)...\n",
                           SAFE_TRAVEL_Z);
                    serial_send_gcode_fmt(conn, "G1 Z%.2f F%d", SAFE_TRAVEL_Z, FEEDRATE_Z_SETUP);
                    serial_send_gcode(conn, "M400");
                    return -1;
                case JOG_KEY_NONE:
                default:
                    continue;
            }

            if (moved) {
                int feed = fast_move ? FEEDRATE_Z_SETUP : FEEDRATE_Z_PLOT;
                if (serial_send_gcode_fmt(conn, "G1 Z%.2f F%d", current_z, feed) != 0) {
                    ui_jog_mode_end();
                    return -1;
                }
                if (serial_send_gcode(conn, "M400") != 0) {
                    ui_jog_mode_end();
                    return -1;
                }
            }

            ui_print_alignment_status(current_z, step_mm, is_lifted, hit_limit);
        }

    next_point:
        ui_jog_mode_end();
    }

    if (serial_send_gcode_fmt(conn, "G1 Z%.2f F%d", SAFE_TRAVEL_Z, FEEDRATE_Z_SETUP) != 0) {
        return -1;
    }
    if (serial_send_gcode(conn, "M400") != 0) {
        return -1;
    }

    printf("Paper XY alignment verified.\n");
    return 0;
}

static int apply_initial_leveling(serial_conn_t *conn,
                                  const color_plan_t *plan,
                                  job_state_t *state,
                                  pen_color_t pen,
                                  const plotter_job_options_t *opts) {
    if (opts->leveling_mode == LEVELING_MODE_SKIP) {
        leveling_init_flat(&state->mesh, plan->dim);
        printf("Skipping paper leveling (using flat Z=%.2f mm).\n", VIRTUAL_ZERO_PLANE_Z);
        return 0;
    }

    if (opts->leveling_mode == LEVELING_MODE_CENTER_ONLY) {
        if (state->mesh.enabled) {
            if (plotter_run_center_touch_calibration(conn, &state->mesh, pen) != 0) {
                return -1;
            }
            if (opts->job_file != NULL && job_state_save(opts->job_file, state) != 0) {
                fprintf(stderr, "Warning: Could not save updated center Z to '%s'.\n", opts->job_file);
            }
            return 0;
        }
        printf("No saved 5-point mesh found; running full 5-point leveling instead.\n");
    }

    if (plotter_run_5point_leveling(conn, &state->mesh, pen) != 0) {
        return -1;
    }
    if (opts->job_file != NULL && job_state_save(opts->job_file, state) != 0) {
        fprintf(stderr, "Warning: Could not save calibrated bed mesh to '%s'.\n", opts->job_file);
    }
    return 0;
}

int plotter_run_staged_job(serial_conn_t *conn,
                           const color_plan_t *plan,
                           job_state_t *state,
                           const plotter_job_options_t *opts) {
    if (conn == NULL || plan == NULL || state == NULL || opts == NULL) {
        return -1;
    }

    int scheduled[MAX_COLOR_PASSES];
    int scheduled_count = 0;

    if (opts->pass_select == PASS_SELECT_NEXT) {
        int next_p = job_state_next_pending_pass(state, plan);
        if (next_p >= 0) {
            scheduled[scheduled_count++] = next_p;
        }
    } else if (opts->pass_select == PASS_SELECT_SPECIFIC) {
        int p = opts->target_pass_index;
        if (p >= 0 && p < plan->pass_count && plan->pass_dots[p] > 0) {
            scheduled[scheduled_count++] = p;
        }
    } else {
        for (int p = 0; p < plan->pass_count; p++) {
            if (plan->pass_dots[p] <= 0) {
                printf("Skipping [%s] pass (0 dots in image).\n", color_pen_name(plan->pass_order[p]));
                continue;
            }
            if (state->pass_status[p] == PASS_STATUS_DONE) {
                printf("Skipping [%s] pass (already marked DONE).\n", color_pen_name(plan->pass_order[p]));
                continue;
            }
            scheduled[scheduled_count++] = p;
        }
    }

    if (scheduled_count == 0) {
        printf("Nothing to plot: no pending or selected non-empty passes remain.\n");
        return 0;
    }

    if (plotter_check_firmware_bounds(conn, plan->dim) != 0) {
        return -1;
    }

    ui_prompt_preflight_check();

    int completed_dots = state->completed_dots;
    double completed_seconds = state->completed_seconds;
    pen_color_t previous_pen = PEN_NONE;

    for (int s_idx = 0; s_idx < scheduled_count; s_idx++) {
        int p = scheduled[s_idx];
        pen_color_t pen = plan->pass_order[p];
        int pass_dots = plan->pass_dots[p];

        if (s_idx == 0) {
            if (plotter_home_and_calibrate_pen(conn, pen, 1, scheduled_count) != 0) {
                return -1;
            }
            if (opts->run_alignment_check) {
                alignment_point_t align_pts[2];
                if (plotter_find_alignment_points(plan, state, align_pts) != 0) {
                    return -1;
                }
                if (plotter_run_paper_alignment(conn, align_pts) != 0) {
                    return -1;
                }
            }
            if (apply_initial_leveling(conn, plan, state, pen, opts) != 0) {
                return -1;
            }
        } else {
            if (opts->interactive_stage_pause) {
                if (serial_send_gcode_fmt(conn, "G1 Z%.2f F%d", SAFE_TRAVEL_Z, FEEDRATE_Z_SETUP) != 0) {
                    return -1;
                }
                if (serial_send_gcode_fmt(conn, "G1 X%.1f Y%.1f F%d",
                                          TOOL_CHANGE_X, TOOL_CHANGE_Y, FEEDRATE_XY_TRAVEL) != 0) {
                    return -1;
                }
                if (serial_send_gcode(conn, "M400") != 0) {
                    return -1;
                }

                int remaining_now = job_state_count_remaining(state, plan);
                if (!ui_prompt_stage_continue(previous_pen, pen, remaining_now)) {
                    break;
                }

                ui_prompt_pen_removal(previous_pen, pen);
                if (plotter_home_and_calibrate_pen(conn, pen, s_idx + 1, scheduled_count) != 0) {
                    return -1;
                }
            } else {
                if (plotter_change_pen_sequence(conn, previous_pen, pen, s_idx + 1, scheduled_count) != 0) {
                    return -1;
                }
            }

            if (opts->leveling_mode != LEVELING_MODE_SKIP) {
                if (plotter_run_center_touch_calibration(conn, &state->mesh, pen) != 0) {
                    return -1;
                }
                if (opts->job_file != NULL && job_state_save(opts->job_file, state) != 0) {
                    fprintf(stderr, "Warning: Could not save updated center Z to '%s'.\n", opts->job_file);
                }
            }
        }

        double pass_elapsed = 0.0;
        if (execute_single_color_pass(conn,
                                      plan,
                                      state,
                                      &state->mesh,
                                      p,
                                      pen,
                                      pass_dots,
                                      opts->z_offset,
                                      &completed_dots,
                                      &completed_seconds,
                                      &pass_elapsed) != 0) {
            return -1;
        }

        state->pass_status[p] = PASS_STATUS_DONE;
        state->pass_seconds[p] = pass_elapsed;
        state->completed_dots = completed_dots;
        state->completed_seconds = completed_seconds;

        if (opts->job_file != NULL) {
            if (job_state_save(opts->job_file, state) != 0) {
                fprintf(stderr, "Warning: Could not save job checkpoint to '%s'.\n", opts->job_file);
            } else {
                printf("Saved checkpoint [%s DONE] to '%s'.\n", color_pen_name(pen), opts->job_file);
            }
        }

        previous_pen = pen;
    }

    if (plotter_finalize_sequence(conn) != 0) {
        return -1;
    }

    int remaining = job_state_count_remaining(state, plan);
    if (remaining == 0) {
        ui_print_job_complete(state->completed_dots, state->completed_seconds);
    } else {
        int next_idx = job_state_next_pending_pass(state, plan);
        pen_color_t next_pen = (next_idx >= 0) ? plan->pass_order[next_idx] : PEN_NONE;
        ui_print_stage_paused(opts->job_file, previous_pen, next_pen, remaining);
    }
    return 0;
}

int plotter_run_job(serial_conn_t *conn,
                    const color_plan_t *plan,
                    float z_offset,
                    int skip_leveling) {
    if (conn == NULL || plan == NULL) {
        return -1;
    }

    job_state_t state;
    job_state_init(&state, "", "", z_offset, plan);

    plotter_job_options_t opts;
    opts.z_offset = z_offset;
    opts.leveling_mode = skip_leveling ? LEVELING_MODE_SKIP : LEVELING_MODE_FULL_5POINT;
    opts.pass_select = PASS_SELECT_ALL;
    opts.target_pass_index = -1;
    opts.run_alignment_check = 0;
    opts.interactive_stage_pause = 0;
    opts.job_file = NULL;

    return plotter_run_staged_job(conn, plan, &state, &opts);
}
