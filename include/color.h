#ifndef PENPLOTTER_COLOR_H
#define PENPLOTTER_COLOR_H

#include "image.h"

/**
 * @file color.h
 * @brief Multi-color channel separation and pointillist layer planning.
 */

/** Maximum number of color passes in any supported plotting mode. */
#define MAX_COLOR_PASSES 4

/**
 * @brief Supported color separation modes.
 */
typedef enum {
    COLOR_MODE_MONO = 0, /**< Single-pass grayscale threshold (Black). */
    COLOR_MODE_RGB,      /**< 3-pass RGB channel separation (Red, Green, Blue). */
    COLOR_MODE_RGBK,     /**< 4-pass RGB + Black key channel (Red, Green, Blue, Black). */
    COLOR_MODE_CMYK      /**< 4-pass subtractive CMYK separation (Yellow, Magenta, Cyan, Black). */
} color_mode_t;

/**
 * @brief Discrete physical pen colors assigned to grid cells.
 */
typedef enum {
    PEN_NONE = 0,
    PEN_BLACK,
    PEN_RED,
    PEN_GREEN,
    PEN_BLUE,
    PEN_CYAN,
    PEN_MAGENTA,
    PEN_YELLOW
} pen_color_t;

/**
 * @brief Pre-computed dot grid and per-channel pass statistics for a plot job.
 */
typedef struct {
    color_mode_t mode;
    image_dim_t dim;
    unsigned char *grid;                /**< Target-sized array of pen_color_t values. */
    pen_color_t pass_order[MAX_COLOR_PASSES]; /**< Ordered lightest-to-darkest to prevent nib contamination. */
    int pass_dots[MAX_COLOR_PASSES];    /**< Dot count scheduled for each pass. */
    int pass_count;                     /**< Total passes defined by the mode (1, 3, or 4). */
    int active_passes;                  /**< Number of passes with at least 1 dot to plot. */
    int total_dots;                     /**< Sum of printable dots across all passes. */
} color_plan_t;

/**
 * @brief Parses a CLI mode string (case-insensitive) into a color_mode_t value.
 *
 * @param mode_str Input string ("mono", "rgb", "rgbk", "cmyk").
 * @param out_mode Output enum value on success.
 * @return int     0 on success, -1 if unrecognized.
 */
int color_parse_mode(const char *mode_str, color_mode_t *out_mode);

/**
 * @brief Returns a human-readable uppercase label for a color mode.
 *
 * @param mode Color mode enum.
 * @return const char* Static string label.
 */
const char *color_mode_name(color_mode_t mode);

/**
 * @brief Returns a human-readable uppercase name for a physical pen color.
 *
 * @param pen Pen color enum.
 * @return const char* Static string label (e.g., "RED", "BLACK").
 */
const char *color_pen_name(pen_color_t pen);

/**
 * @brief Classifies an RGB sample into a single physical pen color at (target_x, target_y).
 *
 * Assigns at most one pen per coordinate to prevent paper over-saturation and nib bleed,
 * using deterministic 4x4 Bayer ordered dithering to optically mix secondary hues in
 * pointillist style.
 *
 * @param px       Alpha-composited RGB block color.
 * @param mode     Selected color separation mode.
 * @param target_x X coordinate in the target dot grid.
 * @param target_y Y coordinate in the target dot grid.
 * @return pen_color_t Assigned pen color (or PEN_NONE for white/background).
 */
pen_color_t color_classify_pixel(rgb_pixel_t px, color_mode_t mode, int target_x, int target_y);

/**
 * @brief Analyzes the scaled image and builds a complete multi-pass plotting plan.
 *
 * @param img      Pointer to the loaded source image.
 * @param dim      Calculated source and target dimensions.
 * @param mode     Selected color separation mode.
 * @param out_plan Output plan structure (caller must release with color_free_plan()).
 * @return int     0 on success, -1 on allocation failure.
 */
int color_build_plan(const image_data_t *img, image_dim_t dim, color_mode_t mode, color_plan_t *out_plan);

/**
 * @brief Frees heap memory owned by a color_plan_t structure.
 *
 * @param plan Pointer to the plan structure to clean up.
 */
void color_free_plan(color_plan_t *plan);

#endif // PENPLOTTER_COLOR_H
