#include "plotter.h"
#include "config.h"
#include "ui.h"

#include <stdio.h>
#include <time.h>

int plotter_home_and_calibrate_pen(serial_conn_t *conn, pen_color_t pen, int active_pass_index, int active_passes) {
    printf("\n--- HARDWARE HOMING & CALIBRATION [%s] ---\n", color_pen_name(pen));
    printf("Sending full auto-home (X, Y, Z)...\n");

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

    printf("Moving to tool-change position over the paper (X=%.1f, Y=%.1f)...\n",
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

    printf("Confirmation received. Lifting [%s] pen and starting pass...\n", color_pen_name(pen));
    if (serial_send_gcode_fmt(conn, "G1 Z%.2f F%d",
                              VIRTUAL_ZERO_PLANE_Z + TOOL_LIFT_HEIGHT, FEEDRATE_Z_PLOT) != 0) {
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

    printf("\n\n--- FINISHED ---\n");
    return 0;
}

static int execute_single_color_pass(serial_conn_t *conn,
                                     const color_plan_t *plan,
                                     pen_color_t pen,
                                     int pass_dots_total,
                                     int active_pass_index,
                                     float z_draw,
                                     int *io_completed_dots,
                                     double *io_completed_seconds) {
    int width = plan->dim.target_width;
    int height = plan->dim.target_height;
    int total_pixels = width * height;
    int current_pixel = 0;
    int current_dot = 0;
    time_t pass_start = time(NULL);

    for (int target_y = 0; target_y < height; target_y++) {
        int is_even_row = (target_y % 2 == 0);

        for (int step_x = 0; step_x < width; step_x++) {
            int target_x = is_even_row ? step_x : (width - 1 - step_x);
            pen_color_t cell_pen = (pen_color_t)plan->grid[target_y * width + target_x];

            if (cell_pen == pen) {
                float phys_x = PHYSICAL_OFFSET_X + ((float)target_x * DOT_PITCH_MM);
                float phys_y = PHYSICAL_OFFSET_Y + ((float)(height - 1 - target_y) * DOT_PITCH_MM);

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
                if (serial_send_gcode_fmt(conn, "G1 Z%.2f F%d",
                                          VIRTUAL_ZERO_PLANE_Z + TOOL_LIFT_HEIGHT, FEEDRATE_Z_PLOT) != 0) {
                    return -1;
                }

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

int plotter_run_job(serial_conn_t *conn, const color_plan_t *plan, float z_offset) {
    if (conn == NULL || plan == NULL) {
        return -1;
    }

    float z_draw = VIRTUAL_ZERO_PLANE_Z + z_offset;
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
        } else {
            if (plotter_change_pen_sequence(conn, previous_pen, pen, active_idx, plan->active_passes) != 0) {
                return -1;
            }
        }

        if (execute_single_color_pass(conn,
                                      plan,
                                      pen,
                                      pass_dots,
                                      active_idx,
                                      z_draw,
                                      &completed_dots,
                                      &completed_seconds) != 0) {
            return -1;
        }

        previous_pen = pen;
    }

    if (plotter_finalize_sequence(conn) != 0) {
        return -1;
    }

    return 0;
}
