#ifndef PENPLOTTER_PLOTTER_H
#define PENPLOTTER_PLOTTER_H

#include "color.h"
#include "job_state.h"
#include "leveling.h"
#include "serial.h"
#include "ui.h"

/**
 * @file plotter.h
 * @brief CNC motion control sequences, 5-point paper leveling, XY alignment, staged passes, and Boustrophedon engine.
 */

/**
 * @brief Physical coordinates and metadata of a 2-point paper XY alignment reference target.
 */
typedef struct {
    float phys_x;       /**< Physical printer X coordinate (mm). */
    float phys_y;       /**< Physical printer Y coordinate (mm). */
    pen_color_t pen;    /**< Pen color of the printed reference dot (or PEN_NONE for corner fallback). */
    int is_printed_dot; /**< 1 if pointing at an already-printed dot, 0 for bounding-box corner fallback. */
} alignment_point_t;

/**
 * @brief Configuration options for running a single-session or multi-stage plotting job.
 */
typedef struct {
    float z_offset;               /**< Fine drawing pressure offset relative to paper surface (mm). */
    leveling_mode_t leveling_mode;/**< Z calibration mode (full 5-point, center-only, or skip). */
    pass_select_mode_t pass_select;/**< Which color pass(es) to plot in this session. */
    int target_pass_index;        /**< 0-based pass index when pass_select == PASS_SELECT_SPECIFIC. */
    int run_alignment_check;      /**< Non-zero to run 2-point paper XY alignment before leveling/plotting. */
    int interactive_stage_pause;  /**< Non-zero to ask whether to continue or pause after each pass. */
    const char *job_file;         /**< Optional .plotjob checkpoint file path (may be NULL). */
} plotter_job_options_t;

/**
 * @brief Queries Marlin's M211 soft endstops and verifies the job fits within X/Y bed limits.
 *
 * Gracefully returns 0 if firmware does not report Max: limits (unsupported M211).
 *
 * @param conn Pointer to an active serial connection.
 * @param dim  Target dot dimensions of the job.
 * @return int 0 if within limits (or M211 unsupported), -1 if job exceeds limits or I/O failed.
 */
int plotter_check_firmware_bounds(serial_conn_t *conn, image_dim_t dim);

/**
 * @brief Applies conservative Z-axis acceleration (M201) and jerk (M205) limits.
 *
 * Smooths thousands of short plunge/retract reversals against gravity to prevent
 * cumulative Z step loss during long plots.
 *
 * @param conn Pointer to an active serial connection.
 * @return int 0 on success, -1 on serial communication failure.
 */
int plotter_apply_z_motion_limits(serial_conn_t *conn);

/**
 * @brief Determines whether an uphill pre-lift move is required before XY travel.
 *
 * Compares 0.01 mm rounded Z values (matching G-code output precision) and suppresses
 * redundant 0.00 mm rounding duplicates as well as tiny sub-PRELIFT_MIN_DELTA_MM micro-lifts.
 *
 * @param current_z        Current Z height in millimeters.
 * @param target_retract_z Target retraction Z height at the next dot in millimeters.
 * @return int             1 if a pre-lift should be emitted, 0 otherwise.
 */
int plotter_should_prelift(float current_z, float target_retract_z);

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
 * @brief Computes the safe, clamped leveling approach Z height for a given previous Z.
 *
 * Keeps the approach height within the interactive jog limits
 * [VIRTUAL_ZERO_PLANE_Z - MAX_Z_OFFSET, VIRTUAL_ZERO_PLANE_Z + MAX_Z_OFFSET]
 * and rounded to 0.01 mm so the first keypress moves by the exact configured step.
 *
 * @param prev_z Previous calibrated Z height in millimeters.
 * @return float Clamped and rounded approach Z height in millimeters.
 */
float plotter_compute_approach_z(float prev_z);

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
 * @brief Selects 2 maximally separated reference points for checking paper XY position and rotation.
 *
 * Uses already-printed dots from passes marked PASS_STATUS_DONE whenever at least 2 dots
 * exist (minimizing distance to Front-Left for Point 1 and maximizing separation for Point 2).
 * Falls back to Front-Left and Back-Right image bounding-box corners otherwise.
 *
 * @param plan    Computed color separation plan.
 * @param state   Current job state (may be NULL, triggering corner fallback).
 * @param out_pts Output array of 2 alignment points.
 * @return int    0 on success, -1 on invalid arguments.
 */
int plotter_find_alignment_points(const color_plan_t *plan,
                                  const job_state_t *state,
                                  alignment_point_t out_pts[2]);

/**
 * @brief Guides the user through a 2-point hover check to verify or re-align paper XY placement.
 *
 * @param conn Pointer to an active serial connection.
 * @param pts  Two alignment reference points produced by plotter_find_alignment_points().
 * @return int 0 when both points are confirmed, -1 on abort or serial failure.
 */
int plotter_run_paper_alignment(serial_conn_t *conn, const alignment_point_t pts[2]);

/**
 * @brief Executes scheduled color passes for a fresh or resumed multi-stage job, saving checkpoints.
 *
 * @param conn  Pointer to an active serial connection.
 * @param plan  Pointer to the pre-computed color separation plan.
 * @param state Persistent job state updated and saved as passes complete.
 * @param opts  Session options (pass selection, alignment check, leveling mode, pause behavior).
 * @return int  0 on success (completed or paused cleanly), -1 on failure or user abort.
 */
int plotter_run_staged_job(serial_conn_t *conn,
                           const color_plan_t *plan,
                           job_state_t *state,
                           const plotter_job_options_t *opts);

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
