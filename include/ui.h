#ifndef PENPLOTTER_UI_H
#define PENPLOTTER_UI_H

#include "color.h"
#include "job_state.h"
#include "leveling.h"

/**
 * @file ui.h
 * @brief Command-line parsing, interactive keyboard jogging, beginner-friendly prompts, and ETA UI.
 */

/**
 * @brief Z-axis leveling strategy for a plotting session.
 */
typedef enum {
    LEVELING_MODE_FULL_5POINT = 0, /**< Full 4-corner + center 5-point paper leveling. */
    LEVELING_MODE_CENTER_ONLY,     /**< Quick 1-point center touch-off reusing saved 5-point bed shape. */
    LEVELING_MODE_SKIP             /**< Skip leveling and plot on flat VIRTUAL_ZERO_PLANE_Z. */
} leveling_mode_t;

/**
 * @brief Pass selection mode for single-pass or multi-stage plotting.
 */
typedef enum {
    PASS_SELECT_ALL = 0,  /**< Plot all remaining non-empty color passes. */
    PASS_SELECT_NEXT,     /**< Plot only the next pending pass from a saved job. */
    PASS_SELECT_SPECIFIC  /**< Plot one specific pass chosen by number or pen color. */
} pass_select_mode_t;

/**
 * @brief Validated command-line parameters for a plotting or dry-run session.
 */
typedef struct {
    const char *serial_port;
    const char *image_filename;
    float z_offset;
    color_mode_t color_mode;
    int dry_run;
    const char *preview_path;
    int skip_leveling;
    const char *job_file;
    int resume_job;
    int has_z_offset_override;
    int has_port_override;
    pass_select_mode_t pass_select;
    int target_pass_index;
    const char *pass_spec;
    leveling_mode_t leveling_mode;
    int run_alignment_check;
    int alignment_explicit;
    int leveling_explicit;
    int interactive_stage_pause;
} cli_args_t;

/**
 * @brief Normalized keyboard actions for interactive Z-axis paper leveling and XY alignment.
 */
typedef enum {
    JOG_KEY_NONE = 0,
    JOG_KEY_UP,
    JOG_KEY_DOWN,
    JOG_KEY_STEP_COARSE,
    JOG_KEY_STEP_MEDIUM,
    JOG_KEY_STEP_FINE,
    JOG_KEY_STEP_ULTRAFINE,
    JOG_KEY_CONFIRM,
    JOG_KEY_ABORT,
    JOG_KEY_LIFT_TOGGLE,
    JOG_KEY_REPEAT
} jog_key_t;

/**
 * @brief Tracks empirical plotting timing across multiple passes while excluding manual pauses.
 */
typedef struct {
    int active_pass_index;                        /**< 1-based index of the current active color pass. */
    int total_active_passes;                      /**< Total number of non-empty color passes. */
    pen_color_t current_pen;                      /**< Pen color currently mounted. */
    int pass_pixel_done;                          /**< Grid cells traversed in the current pass. */
    int pass_pixel_total;                         /**< Total grid cells in the target resolution. */
    int pass_dots_done;                           /**< Physical dots plotted in the current pass. */
    int pass_dots_total;                          /**< Total physical dots scheduled in the current pass. */
    int completed_dots;                           /**< Dots completed in earlier passes. */
    int job_total_dots;                           /**< Total physical dots across all passes. */
    double completed_seconds;                     /**< Active plotting seconds accumulated in earlier passes. */
    double current_pass_elapsed;                  /**< Active plotting seconds elapsed in the current pass. */
    int current_pass_index;                       /**< 0-based pass index into pass_order[]/pass_dots[]. */
    int pass_count;                               /**< Number of defined passes (0 = legacy fallback). */
    pen_color_t pass_order[MAX_COLOR_PASSES];     /**< Pen color order for each pass. */
    int pass_dots[MAX_COLOR_PASSES];              /**< Scheduled dot counts for each pass. */
    pass_status_t pass_status[MAX_COLOR_PASSES];  /**< Completion status for each pass. */
    double pass_seconds[MAX_COLOR_PASSES];        /**< Actual elapsed seconds for completed passes. */
} progress_state_t;

/**
 * @brief Computed ETA snapshot covering the active stage, all stages combined, and each stage individually.
 */
typedef struct {
    double sec_per_dot;                           /**< Active blended/empirical seconds-per-dot rate. */
    int stage_elapsed_sec;                        /**< Elapsed seconds in the current stage. */
    int stage_remaining_sec;                      /**< Estimated remaining seconds in the current stage. */
    int stage_total_est_sec;                      /**< Estimated total seconds for the current stage. */
    int total_elapsed_sec;                        /**< Total elapsed seconds across completed + current stage. */
    int total_remaining_sec;                      /**< Estimated remaining seconds across all pending/active stages. */
    int total_est_sec;                            /**< Estimated total seconds for all stages combined. */
    int pass_est_sec[MAX_COLOR_PASSES];           /**< Estimated (or actual if DONE) total seconds per pass. */
    int pass_remaining_sec[MAX_COLOR_PASSES];     /**< Estimated remaining seconds per pass. */
} eta_snapshot_t;

/**
 * @brief Prints program usage instructions, flags, color modes, and examples to stdout.
 *
 * @param prog_name Executable name (argv[0]).
 */
void ui_print_usage(const char *prog_name);

/**
 * @brief Parses and validates command-line flags and positional arguments.
 *
 * @param argc     Argument count from main().
 * @param argv     Argument vector from main().
 * @param out_args Output structure populated on success.
 * @return int     0 on valid arguments, 1 if help was shown, -1 on invalid input.
 */
int ui_parse_args(int argc, char *argv[], cli_args_t *out_args);

/**
 * @brief Prints a pre-scan breakdown of dots per color pass before hardware motion starts.
 *
 * @param plan Pointer to the computed multi-color plotting plan.
 */
void ui_print_color_plan(const color_plan_t *plan);

/**
 * @brief Prints physical size, dot counts, estimated duration, and preview path for dry-run mode.
 *
 * @param plan         Pointer to the computed color separation plan.
 * @param preview_path Path where the preview image was saved (may be NULL).
 */
void ui_print_dry_run_summary(const color_plan_t *plan, const char *preview_path);

/**
 * @brief Blocks terminal execution until the operator presses [ENTER].
 */
void ui_wait_for_enter(void);

/**
 * @brief Discards any unread keystrokes buffered in the terminal input queue.
 *
 * No-op when stdin is not a TTY.
 */
void ui_flush_input(void);

/**
 * @brief Enters persistent raw non-canonical, no-echo TTY mode for a jog session.
 *
 * Safe to call on non-TTYs (no-op returning 0). Always pair with ui_jog_mode_end().
 *
 * @return int 0 on success, -1 if tcgetattr/tcsetattr failed on a TTY.
 */
int ui_jog_mode_begin(void);

/**
 * @brief Restores the original TTY settings saved by ui_jog_mode_begin().
 */
void ui_jog_mode_end(void);

/**
 * @brief Reads one interactive leveling keypress (supporting raw arrow keys on TTYs).
 *
 * @return jog_key_t Normalized keyboard command.
 */
jog_key_t ui_read_jog_key(void);

/**
 * @brief Displays Step 1 pre-flight safety checklist before homing the printer.
 */
void ui_prompt_preflight_check(void);

/**
 * @brief Displays clear step-by-step instructions to insert and clamp a pen at Z=10.0 mm.
 *
 * @param pen               Pen color to insert.
 * @param active_pass_index 1-based active pass number.
 * @param active_passes     Total number of active passes.
 */
void ui_prompt_pen_insert(pen_color_t pen, int active_pass_index, int active_passes);

/**
 * @brief Prints plain-language instructions and keyboard controls for Z leveling.
 *
 * @param is_full_5point 1 for full 5-point bed calibration, 0 for 1-point center touch-off.
 * @param pen            Currently mounted pen color.
 */
void ui_print_leveling_intro(int is_full_5point, pen_color_t pen);

/**
 * @brief Announces arrival at an individual calibration point (corner or center).
 *
 * @param point_index  1-based point index.
 * @param total_points Total number of probe points (5 or 1).
 * @param label        Human-readable location label (e.g., "FRONT-LEFT CORNER").
 * @param phys_x       Physical X coordinate (mm).
 * @param phys_y       Physical Y coordinate (mm).
 */
void ui_print_leveling_point_header(int point_index,
                                    int total_points,
                                    const char *label,
                                    float phys_x,
                                    float phys_y);

/**
 * @brief Renders the live single-line Z-height and step-size status bar during jogging.
 *
 * @param current_z Current Z coordinate in millimeters.
 * @param step_mm   Currently selected step increment in millimeters.
 * @param hit_limit Non-zero if a safety Z limit prevented further movement.
 */
void ui_print_leveling_status(float current_z, float step_mm, int hit_limit);

/**
 * @brief Prints the calibrated 5-point surface heights and total bed unevenness.
 *
 * @param mesh Pointer to the populated bed mesh structure.
 */
void ui_print_leveling_summary(const bed_mesh_t *mesh);

/**
 * @brief Displays clear instructions to remove the finished pen before G28 re-homing.
 *
 * @param finished_pen Pen color that just finished plotting.
 * @param next_pen     Pen color scheduled next.
 */
void ui_prompt_pen_removal(pen_color_t finished_pen, pen_color_t next_pen);

/**
 * @brief Returns the theoretical baseline seconds per dot computed from config.h kinematics.
 *
 * @return double Estimated seconds per plotted dot before empirical measurements exist.
 */
double ui_baseline_sec_per_dot(void);

/**
 * @brief Returns a smoothed seconds-per-dot estimate blending baseline and empirical speed.
 *
 * Uses the theoretical baseline when dots_done <= 0 or elapsed_seconds < 0.5 s, blends
 * linearly over dots 1..10, and switches to pure empirical speed at 10+ dots.
 *
 * @param dots_done       Cumulative dots plotted so far.
 * @param elapsed_seconds Cumulative active plotting seconds elapsed so far.
 * @return double         Estimated seconds per dot.
 */
double ui_estimate_sec_per_dot(int dots_done, double elapsed_seconds);

/**
 * @brief Formats a duration in seconds as MM:SS (< 1 hour) or HH:MM:SS (>= 1 hour).
 *
 * Negative inputs are clamped to 00:00.
 *
 * @param total_seconds Duration in seconds.
 * @param out_buf       Destination buffer.
 * @param buf_size      Size of out_buf in bytes.
 */
void ui_format_duration(int total_seconds, char *out_buf, size_t buf_size);

/**
 * @brief Computes consistent current-stage, total, and per-stage ETA values from progress state.
 *
 * @param state   Input progress snapshot.
 * @param out_eta Output ETA snapshot structure.
 */
void ui_compute_eta_snapshot(const progress_state_t *state, eta_snapshot_t *out_eta);

/**
 * @brief Resets the in-place multi-line TTY progress dashboard line counter between passes.
 */
void ui_progress_reset(void);

/**
 * @brief Renders a live progress dashboard with current-stage, overall, and per-stage ETA.
 *
 * @param state Pointer to the current pass/job progress snapshot.
 */
void ui_print_progress(const progress_state_t *state);

/**
 * @brief Displays the final completion banner and paper removal instructions.
 *
 * @param total_dots      Total physical dots plotted across all passes.
 * @param elapsed_seconds Total active plotting time in seconds.
 */
void ui_print_job_complete(int total_dots, double elapsed_seconds);

/**
 * @brief Prints per-pass completion status ([DONE], [NEXT], [PENDING], [EMPTY]) for a saved job.
 *
 * @param plan  Computed color separation plan.
 * @param state Saved job state.
 */
void ui_print_job_status(const color_plan_t *plan, const job_state_t *state);

/**
 * @brief Prints plain-language instructions and controls for 2-point paper XY alignment check.
 */
void ui_print_alignment_intro(void);

/**
 * @brief Announces arrival at an XY alignment reference point.
 *
 * @param point_index  1-based point index (1 or 2).
 * @param total_points Total alignment points (2).
 * @param label        Human-readable point label.
 * @param phys_x       Physical printer X coordinate (mm).
 * @param phys_y       Physical printer Y coordinate (mm).
 */
void ui_print_alignment_point_header(int point_index,
                                     int total_points,
                                     const char *label,
                                     float phys_x,
                                     float phys_y);

/**
 * @brief Renders the live single-line hover status bar during 2-point paper XY alignment.
 *
 * @param current_z Current Z coordinate in millimeters.
 * @param step_mm   Currently selected Z step increment in millimeters.
 * @param is_lifted Non-zero when pen is raised to SAFE_TRAVEL_Z for paper repositioning.
 * @param hit_limit Non-zero if a safety Z limit prevented further movement.
 */
void ui_print_alignment_status(float current_z, float step_mm, int is_lifted, int hit_limit);

/**
 * @brief Asks whether to continue immediately with the next pass or stop & save for later.
 *
 * @param finished_pen     Pen color that just finished plotting.
 * @param next_pen         Next pending pen color.
 * @param remaining_passes Number of remaining pending passes.
 * @return int             1 to continue now, 0 to stop & save for later.
 */
int ui_prompt_stage_continue(pen_color_t finished_pen, pen_color_t next_pen, int remaining_passes);

/**
 * @brief Prints overnight pause instructions and resume commands after a partial multi-stage run.
 *
 * @param job_file         Path to the saved .plotjob file (may be NULL).
 * @param finished_pen     Last pen plotted in this session.
 * @param next_pen         Next pending pen color to plot on resume.
 * @param remaining_passes Number of remaining pending passes.
 */
void ui_print_stage_paused(const char *job_file,
                           pen_color_t finished_pen,
                           pen_color_t next_pen,
                           int remaining_passes);

#endif // PENPLOTTER_UI_H
