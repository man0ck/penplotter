#ifndef PENPLOTTER_JOB_STATE_H
#define PENPLOTTER_JOB_STATE_H

#include "color.h"
#include "leveling.h"
#include <limits.h>
#include <stddef.h>

/**
 * @file job_state.h
 * @brief Persistent multi-stage / multi-day job state serialization and pass scheduling helpers.
 */

/** Current serialization format version for .plotjob files. */
#define JOB_STATE_VERSION 1

/**
 * @brief Execution status of an individual color pass within a multi-stage job.
 */
typedef enum {
    PASS_STATUS_PENDING = 0, /**< Pass contains printable dots and has not been plotted yet. */
    PASS_STATUS_DONE = 1,    /**< Pass has been plotted and saved. */
    PASS_STATUS_EMPTY = 2    /**< Pass has 0 printable dots in this image. */
} pass_status_t;

/**
 * @brief Persistent state of a multi-stage plotting job stored in a .plotjob file.
 */
typedef struct {
    int version;                                 /**< File format version (JOB_STATE_VERSION). */
    char image_path[PATH_MAX];                   /**< Source image path used to generate the dot plan. */
    char serial_port[PATH_MAX];                  /**< Serial port used for the job (if any). */
    color_mode_t color_mode;                     /**< Color separation mode (mono/rgb/rgbk/cmyk). */
    float z_offset;                              /**< Fine Z pressure offset in millimeters. */
    int target_width;                            /**< Scaled dot grid width. */
    int target_height;                           /**< Scaled dot grid height. */
    int pass_count;                              /**< Total passes in the color mode. */
    pass_status_t pass_status[MAX_COLOR_PASSES]; /**< Per-pass completion status. */
    double pass_seconds[MAX_COLOR_PASSES];       /**< Actual active plotting seconds recorded for completed passes. */
    int completed_dots;                          /**< Cumulative physical dots plotted across completed passes. */
    double completed_seconds;                    /**< Cumulative active plotting time across completed passes. */
    bed_mesh_t mesh;                             /**< Saved 5-point paper surface mesh. */
} job_state_t;

/**
 * @brief Initializes a fresh job_state_t from a computed color_plan_t.
 *
 * @param state       Output job state structure.
 * @param image_path  Input image file path.
 * @param serial_port Serial port path (may be NULL or empty).
 * @param z_offset    User pressure offset in millimeters.
 * @param plan        Computed color separation plan.
 */
void job_state_init(job_state_t *state,
                    const char *image_path,
                    const char *serial_port,
                    float z_offset,
                    const color_plan_t *plan);

/**
 * @brief Saves a job_state_t checkpoint file to disk in key=value text format.
 *
 * @param path  Destination .plotjob file path.
 * @param state Pointer to the job state to persist.
 * @return int  0 on success, -1 on I/O or validation error.
 */
int job_state_save(const char *path, const job_state_t *state);

/**
 * @brief Loads and validates a saved .plotjob file from disk.
 *
 * @param path      Source .plotjob file path.
 * @param out_state Output structure populated on success.
 * @return int      0 on success, -1 on file error or corrupt/unsupported data.
 */
int job_state_load(const char *path, job_state_t *out_state);

/**
 * @brief Verifies that a loaded job_state_t matches the color mode and dimensions of a plan.
 *
 * @param state Loaded job state.
 * @param plan  Recomputed color separation plan for the image.
 * @return int  0 if compatible, -1 on mismatch.
 */
int job_state_validate_plan(const job_state_t *state, const color_plan_t *plan);

/**
 * @brief Returns the 0-based index of the next pending non-empty color pass.
 *
 * @param state Current job state.
 * @param plan  Color separation plan.
 * @return int  0-based pass index, or -1 if all non-empty passes are complete.
 */
int job_state_next_pending_pass(const job_state_t *state, const color_plan_t *plan);

/**
 * @brief Counts how many non-empty color passes remain pending.
 *
 * @param state Current job state.
 * @param plan  Color separation plan.
 * @return int  Number of pending passes with > 0 dots.
 */
int job_state_count_remaining(const job_state_t *state, const color_plan_t *plan);

/**
 * @brief Builds a default .plotjob filename in the current directory from an image path.
 *
 * @param image_path Input image path.
 * @param out_path   Destination buffer.
 * @param out_size   Size of out_path in bytes.
 * @return int       0 on success, -1 if output buffer is invalid or too small.
 */
int job_state_default_path(const char *image_path, char *out_path, size_t out_size);

/**
 * @brief Resolves a pass selector string ("next", "1"-"4", or color name) into a 0-based pass index.
 *
 * @param spec           Selector string.
 * @param plan           Computed color separation plan.
 * @param state          Current job state (used when spec is "next"; may be NULL otherwise).
 * @param out_pass_index Output 0-based pass index on success.
 * @return int           0 on success, -1 if invalid or the selected pass has 0 dots.
 */
int job_state_resolve_pass_spec(const char *spec,
                                const color_plan_t *plan,
                                const job_state_t *state,
                                int *out_pass_index);

#endif // PENPLOTTER_JOB_STATE_H
