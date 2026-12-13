#ifndef PENPLOTTER_PLOTTER_H
#define PENPLOTTER_PLOTTER_H

#include "color.h"
#include "leveling.h"
#include "serial.h"

/**
 * @file plotter.h
 * @brief CNC motion control sequences, 5-point paper leveling, multi-color swaps, and Boustrophedon engine.
 */

/**
 * @brief Homes X/Y/Z axes, moves to tool-change zone, and calibrates a pen at Z=VIRTUAL_ZERO_PLANE_Z.
 *
 * @param conn              Pointer to an active serial connection.
 * @param pen               Pen color to be inserted by the operator.
 * @param active_pass_index 1-based index of the active pass being calibrated.
 * @param active_passes     Total number of active passes in the job.
 * @return int              0 on success, -1 on serial communication failure.
 */
int plotter_home_and_calibrate_pen(serial_conn_t *conn,
                                   pen_color_t pen,
                                   int active_pass_index,
                                   int active_passes);

/**
 * @brief Runs interactive 5-point (4 corners + center) keyboard paper leveling.
 *
 * @param conn Pointer to an active serial connection.
 * @param mesh Bed mesh structure populated with the 5 calibrated Z heights.
 * @param pen  Currently mounted pen color (used for user prompts).
 * @return int 0 on success, -1 on user abort or serial error.
 */
int plotter_run_5point_leveling(serial_conn_t *conn, bed_mesh_t *mesh, pen_color_t pen);

/**
 * @brief Runs interactive 1-point center touch-off for Pass 2+ while preserving 5-point bed geometry.
 *
 * @param conn Pointer to an active serial connection.
 * @param mesh Active bed mesh whose center pen reference height is updated.
 * @param pen  Newly mounted pen color.
 * @return int 0 on success, -1 on user abort or serial error.
 */
int plotter_run_center_touch_calibration(serial_conn_t *conn, bed_mesh_t *mesh, pen_color_t pen);

/**
 * @brief Executes a safe multi-color pen change between two passes.
 *
 * Raises Z to SAFE_TRAVEL_Z, prompts pen removal, re-homes G28 to eliminate accumulated
 * Z-backlash or accidental belt shifts during manual handling, and calibrates the next pen.
 *
 * @param conn              Pointer to an active serial connection.
 * @param finished_pen      Pen color that just completed its pass.
 * @param next_pen          Pen color to load next.
 * @param active_pass_index 1-based index of the upcoming active pass.
 * @param active_passes     Total number of active passes in the job.
 * @return int              0 on success, -1 on serial communication failure.
 */
int plotter_change_pen_sequence(serial_conn_t *conn,
                                pen_color_t finished_pen,
                                pen_color_t next_pen,
                                int active_pass_index,
                                int active_passes);

/**
 * @brief Retracts the pen, presents the bed forward (Y=190.0), and drains planner buffers (M400).
 *
 * @param conn Pointer to an active serial connection.
 * @return int 0 on success, -1 on serial communication failure.
 */
int plotter_finalize_sequence(serial_conn_t *conn);

/**
 * @brief Executes all active color passes with optional 5-point leveling and dynamic Z compensation.
 *
 * @param conn          Pointer to an active serial connection.
 * @param plan          Pointer to the pre-computed color separation plan.
 * @param z_offset      User-defined relative Z offset from the calibrated paper surface in mm.
 * @param skip_leveling Non-zero to skip interactive leveling and use flat VIRTUAL_ZERO_PLANE_Z.
 * @return int          0 on success, -1 on failure or user abort.
 */
int plotter_run_job(serial_conn_t *conn,
                    const color_plan_t *plan,
                    float z_offset,
                    int skip_leveling);

#endif // PENPLOTTER_PLOTTER_H
