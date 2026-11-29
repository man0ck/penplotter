#ifndef PENPLOTTER_PLOTTER_H
#define PENPLOTTER_PLOTTER_H

#include "color.h"
#include "serial.h"

/**
 * @file plotter.h
 * @brief CNC motion control sequences, multi-color tool changes, and Boustrophedon plotting engine.
 */

/**
 * @brief Homes X/Y/Z axes, positions at the tool-change zone, and calibrates a pen at Z=VIRTUAL_ZERO_PLANE_Z.
 *
 * @param conn              Pointer to an active serial connection.
 * @param pen               Pen color to be inserted by the operator.
 * @param active_pass_index 1-based index of the active pass being calibrated.
 * @param active_passes     Total number of active passes in the job.
 * @return int              0 on success, -1 on serial communication failure.
 */
int plotter_home_and_calibrate_pen(serial_conn_t *conn, pen_color_t pen, int active_pass_index, int active_passes);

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
 * @brief Executes all active color passes in the pre-computed plan using Boustrophedon pathing.
 *
 * @param conn     Pointer to an active serial connection.
 * @param plan     Pointer to the pre-computed color separation plan.
 * @param z_offset User-defined relative Z offset from the paper surface in mm.
 * @return int     0 on success, -1 on failure.
 */
int plotter_run_job(serial_conn_t *conn, const color_plan_t *plan, float z_offset);

#endif // PENPLOTTER_PLOTTER_H
