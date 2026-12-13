#include "plotter.h"
#include "config.h"
#include "ui.h"

#include <stdio.h>
#include <time.h>

static float clamp_z(float z, float lo, float hi) {
    if (z < lo) {
        return lo;
    }
    if (z > hi) {
        return hi;
    }
    return z;
}

static int plotter_jog_point(serial_conn_t *conn, float start_z, float *out_calibrated_z) {
    const float z_min = VIRTUAL_ZERO_PLANE_Z - MAX_Z_OFFSET;
    const float z_max = VIRTUAL_ZERO_PLANE_Z + MAX_Z_OFFSET;

    float current_z = clamp_z(start_z, z_min, z_max);
    float step_mm = LEVELING_STEP_MEDIUM;
    int hit_limit = 0;

    ui_print_leveling_status(current_z, step_mm, hit_limit);

    while (1) {
        jog_key_t key = ui_read_jog_key();
        hit_limit = 0;
        int moved = 0;

        switch (key) {
            case JOG_KEY_UP: {
                float next_z = current_z + step_mm;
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
                float next_z = current_z - step_mm;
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
                printf("\n    Saved Z = %.2f mm.\n", current_z);
                *out_calibrated_z = current_z;
                return 0;
            case JOG_KEY_ABORT:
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
                return -1;
            }
            if (serial_send_gcode(conn, "M400") != 0) {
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
        float travel_z = clamp_z(prev_z + LEVELING_TRAVEL_LIFT, z_min, SAFE_TRAVEL_Z);
        float approach_z = clamp_z(prev_z + LEVELING_APPROACH_OFFSET, z_min, SAFE_TRAVEL_Z);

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
    float travel_z = clamp_z(VIRTUAL_ZERO_PLANE_Z + LEVELING_TRAVEL_LIFT, z_min, SAFE_TRAVEL_Z);
    float approach_z = clamp_z(VIRTUAL_ZERO_PLANE_Z + LEVELING_APPROACH_OFFSET, z_min, SAFE_TRAVEL_Z);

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

static int execute_single_color_pass(serial_conn_t *conn,
                                     const color_plan_t *plan,
                                     const bed_mesh_t *mesh,
                                     pen_color_t pen,
                                     int pass_dots_total,
                                     int active_pass_index,
                                     float z_offset,
                                     int *io_completed_dots,
                                     double *io_completed_seconds) {
    const float z_safe_min = VIRTUAL_ZERO_PLANE_Z - MAX_Z_OFFSET;
    const float z_safe_max = VIRTUAL_ZERO_PLANE_Z + MAX_Z_OFFSET;

    int width = plan->dim.target_width;
    int height = plan->dim.target_height;
    int total_pixels = width * height;
    int current_pixel = 0;
    int current_dot = 0;
    float current_z = mesh->z_pen_ref + TOOL_LIFT_HEIGHT;
    time_t pass_start = time(NULL);

    for (int target_y = 0; target_y < height; target_y++) {
        int is_even_row = (target_y % 2 == 0);

        for (int step_x = 0; step_x < width; step_x++) {
            int target_x = is_even_row ? step_x : (width - 1 - step_x);
            pen_color_t cell_pen = (pen_color_t)plan->grid[target_y * width + target_x];

            if (cell_pen == pen) {
                float phys_x = PHYSICAL_OFFSET_X + ((float)target_x * DOT_PITCH_MM);
                float phys_y = PHYSICAL_OFFSET_Y + ((float)(height - 1 - target_y) * DOT_PITCH_MM);

                float z_surface = leveling_get_surface_z(mesh, phys_x, phys_y);
                float z_draw = clamp_z(z_surface + z_offset, z_safe_min, z_safe_max);
                float z_retract = z_surface + TOOL_LIFT_HEIGHT;

                // Pre-lift before XY travel if moving uphill across a tilted bed
                if (current_z < z_retract - 0.005f) {
                    if (serial_send_gcode_fmt(conn, "G1 Z%.2f F%d", z_retract, FEEDRATE_Z_PLOT) != 0) {
                        return -1;
                    }
                    current_z = z_retract;
                }

                if (serial_send_gcode_fmt(conn, "G1 X%.2f Y%.2f F%d",
                                          phys_x, phys_y, FEEDRATE_XY_TRAVEL) != 0) {
                    return -1;
                }
                if (serial_send_gcode_fmt(conn, "G1 Z%.2f F%d", z_draw, FEEDRATE_Z_PLOT) != 0) {
                    return -1;
                }
                if (serial_send_gcode_fmt(conn, "G4 P%d", DOT_DWELL_MS) != 0) {
                    return -1;
                }
                if (serial_send_gcode_fmt(conn, "G1 Z%.2f F%d", z_retract, FEEDRATE_Z_PLOT) != 0) {
                    return -1;
                }

                current_z = z_retract;
                current_dot++;
            }

            current_pixel++;

            progress_state_t progress = {
                .active_pass_index = active_pass_index,
                .total_active_passes = plan->active_passes,
                .current_pen = pen,
                .pass_pixel_done = current_pixel,
                .pass_pixel_total = total_pixels,
                .pass_dots_done = current_dot,
                .pass_dots_total = pass_dots_total,
                .completed_dots = *io_completed_dots,
                .job_total_dots = plan->total_dots,
                .completed_seconds = *io_completed_seconds,
                .current_pass_elapsed = difftime(time(NULL), pass_start)
            };
            ui_print_progress(&progress);
        }
    }

    *io_completed_dots += current_dot;
    *io_completed_seconds += difftime(time(NULL), pass_start);
    printf("\nCompleted [%s] pass (%d dots).\n", color_pen_name(pen), current_dot);

    return 0;
}

int plotter_run_job(serial_conn_t *conn,
                    const color_plan_t *plan,
                    float z_offset,
                    int skip_leveling) {
    if (conn == NULL || plan == NULL) {
        return -1;
    }

    ui_prompt_preflight_check();

    bed_mesh_t mesh;
    leveling_init_flat(&mesh, plan->dim);

    int completed_dots = 0;
    double completed_seconds = 0.0;
    int active_idx = 0;
    pen_color_t previous_pen = PEN_NONE;

    for (int p = 0; p < plan->pass_count; p++) {
        pen_color_t pen = plan->pass_order[p];
        int pass_dots = plan->pass_dots[p];

        if (pass_dots <= 0) {
            printf("Skipping [%s] pass (0 dots in image).\n", color_pen_name(pen));
            continue;
        }

        active_idx++;

        if (active_idx == 1) {
            if (plotter_home_and_calibrate_pen(conn, pen, active_idx, plan->active_passes) != 0) {
                return -1;
            }
            if (!skip_leveling) {
                if (plotter_run_5point_leveling(conn, &mesh, pen) != 0) {
                    return -1;
                }
            } else {
                printf("Skipping 5-point leveling (--no-leveling active; using flat Z=%.2f mm).\n",
                       VIRTUAL_ZERO_PLANE_Z);
            }
        } else {
            if (plotter_change_pen_sequence(conn, previous_pen, pen, active_idx, plan->active_passes) != 0) {
                return -1;
            }
            if (!skip_leveling) {
                if (plotter_run_center_touch_calibration(conn, &mesh, pen) != 0) {
                    return -1;
                }
            }
        }

        if (execute_single_color_pass(conn,
                                      plan,
                                      &mesh,
                                      pen,
                                      pass_dots,
                                      active_idx,
                                      z_offset,
                                      &completed_dots,
                                      &completed_seconds) != 0) {
            return -1;
        }

        previous_pen = pen;
    }

    if (plotter_finalize_sequence(conn) != 0) {
        return -1;
    }

    ui_print_job_complete(completed_dots, completed_seconds);
    return 0;
}
