#ifndef PENPLOTTER_PREVIEW_H
#define PENPLOTTER_PREVIEW_H

#include "color.h"

/**
 * @file preview.h
 * @brief Pointillism preview image renderer (PNG and BMP) without printer hardware.
 */

/**
 * @brief Renders a pre-computed color_plan_t dot matrix to a PNG or BMP file.
 *
 * Each 1 mm grid cell is drawn at PREVIEW_CELL_PX resolution as an anti-aliased
 * ink dot over white paper, matching the physical dot placement and pen colors.
 * Writes uncompressed 24-bit BMP if output_path ends with ".bmp" (case-insensitive),
 * or spec-compliant 24-bit RGB PNG otherwise.
 *
 * @param plan        Pointer to the computed color separation plan.
 * @param output_path Destination image file path (e.g., "preview.png" or "preview.bmp").
 * @return int        0 on success, -1 on allocation or file I/O error.
 */
int preview_save_image(const color_plan_t *plan, const char *output_path);

#endif // PENPLOTTER_PREVIEW_H
