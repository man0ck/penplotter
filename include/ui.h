#ifndef PENPLOTTER_UI_H
#define PENPLOTTER_UI_H

#include "color.h"

/**
 * @file ui.h
 * @brief Command-line argument parsing, operator prompts, color summary, and ETA display.
 */

/**
 * @brief Validated command-line parameters for a plotting session.
 */
typedef struct {
    const char *serial_port;
    const char *image_filename;
    float z_offset;
    color_mode_t color_mode;
} cli_args_t;

/**
 * @brief Tracks empirical plotting timing across multiple passes while excluding manual pauses.
 */
typedef struct {
    int active_pass_index;      /**< 1-based index of the current active color pass. */
    int total_active_passes;    /**< Total number of non-empty color passes. */
    pen_color_t current_pen;    /**< Pen color currently mounted. */
    int pass_pixel_done;        /**< Grid cells traversed in the current pass. */
    int pass_pixel_total;       /**< Total grid cells in the target resolution. */
    int pass_dots_done;         /**< Physical dots plotted in the current pass. */
    int pass_dots_total;        /**< Total physical dots scheduled in the current pass. */
    int completed_dots;         /**< Dots completed in earlier passes. */
    int job_total_dots;         /**< Total physical dots across all passes. */
    double completed_seconds;   /**< Active plotting seconds accumulated in earlier passes. */
    double current_pass_elapsed;/**< Active plotting seconds elapsed in the current pass. */
} progress_state_t;

/**
 * @brief Prints program usage instructions, color modes, and examples to stdout.
 *
 * @param prog_name Executable name (argv[0]).
 */
void ui_print_usage(const char *prog_name);

/**
 * @brief Parses and validates command-line arguments including Z-offset safety clamping.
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
 * @brief Blocks terminal execution until the operator presses [ENTER].
 */
void ui_wait_for_enter(void);

/**
 * @brief Prompts the operator to insert and calibrate a pen at the virtual zero plane.
 *
 * @param pen               Pen color to insert.
 * @param active_pass_index 1-based active pass number.
 * @param active_passes     Total number of active passes.
 */
void ui_prompt_pen_insert(pen_color_t pen, int active_pass_index, int active_passes);

/**
 * @brief Prompts the operator to remove the finished pen before re-homing for the next color.
 *
 * @param finished_pen Pen color that just finished plotting.
 * @param next_pen     Pen color scheduled next.
 */
void ui_prompt_pen_removal(pen_color_t finished_pen, pen_color_t next_pen);

/**
 * @brief Renders a live single-line terminal progress indicator with pass and overall ETA.
 *
 * @param state Pointer to the current pass/job progress snapshot.
 */
void ui_print_progress(const progress_state_t *state);

#endif // PENPLOTTER_UI_H
