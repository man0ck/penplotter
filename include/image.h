#ifndef PENPLOTTER_IMAGE_H
#define PENPLOTTER_IMAGE_H

#include <stdint.h>

/**
 * @file image.h
 * @brief Image loading, physical bed aspect-ratio scaling, and RGBA pixel block sampling.
 */

/**
 * @brief Holds a loaded RGBA image buffer and its pixel dimensions.
 */
typedef struct {
    unsigned char *pixels;
    int width;
    int height;
    int channels;
} image_data_t;

/**
 * @brief Holds both original source pixel dimensions and scaled physical dot dimensions.
 */
typedef struct {
    int orig_width;
    int orig_height;
    int target_width;
    int target_height;
} image_dim_t;

/**
 * @brief Represents an alpha-composited 8-bit RGB color sample over white paper.
 */
typedef struct {
    uint8_t r;
    uint8_t g;
    uint8_t b;
} rgb_pixel_t;

/**
 * @brief Loads an image from disk into memory via stb_image (normalized to 4-channel RGBA).
 *
 * @param filename Path to the input image file (PNG, JPG, BMP, etc.).
 * @param out_img  Output structure receiving the allocated image buffer and dimensions.
 * @return int     0 on success, -1 on failure.
 */
int image_load(const char *filename, image_data_t *out_img);

/**
 * @brief Releases the pixel buffer allocated by image_load().
 *
 * @param img Pointer to the image structure to release.
 */
void image_free(image_data_t *img);

/**
 * @brief Computes target dot grid dimensions constrained to the DIN A5 printable area.
 *
 * Preserves aspect ratio and keeps 1:1 dot-per-pixel scaling whenever the image
 * already fits within MAX_PRINT_WIDTH_MM x MAX_PRINT_HEIGHT_MM (138 x 185 mm on DIN A5
 * with 5 mm safety margin).
 *
 * @param orig_width  Source image width in pixels.
 * @param orig_height Source image height in pixels.
 * @return image_dim_t Calculated original and target dot dimensions.
 */
image_dim_t image_calculate_scaling(int orig_width, int orig_height);

/**
 * @brief Computes the centered physical front-left origin (mm) for an image on the DIN A5 printable area.
 *
 * Centers images narrower or shorter than MAX_PRINT_WIDTH_MM x MAX_PRINT_HEIGHT_MM
 * symmetrically inside [PHYSICAL_OFFSET_X, PHYSICAL_OFFSET_X + MAX_PRINT_WIDTH_MM - 1]
 * and [PHYSICAL_OFFSET_Y, PHYSICAL_OFFSET_Y + MAX_PRINT_HEIGHT_MM - 1].
 *
 * @param dim          Target dot dimensions of the scaled image.
 * @param out_origin_x Optional output physical X start coordinate (mm).
 * @param out_origin_y Optional output physical Y start coordinate (mm).
 */
void image_get_print_origin(image_dim_t dim, float *out_origin_x, float *out_origin_y);

/**
 * @brief Computes the alpha-composited average RGB color for a mapped pixel block.
 *
 * Transparent regions are composited against white paper (255, 255, 255).
 *
 * @param img      Pointer to the loaded RGBA image structure.
 * @param dim      Source and target scaling dimensions.
 * @param target_x X coordinate in the target dot grid.
 * @param target_y Y coordinate in the target dot grid.
 * @return rgb_pixel_t Averaged RGB color in [0, 255] per channel.
 */
rgb_pixel_t image_sample_block_rgb(const image_data_t *img, image_dim_t dim, int target_x, int target_y);

/**
 * @brief Computes the alpha-composited average luminance (0-255) for a mapped pixel block.
 *
 * @param img      Pointer to the loaded RGBA image structure.
 * @param dim      Source and target scaling dimensions.
 * @param target_x X coordinate in the target dot grid.
 * @param target_y Y coordinate in the target dot grid.
 * @return int     Average ITU-R BT.601 luminance in [0, 255] (255 = white paper).
 */
int image_get_block_average(const image_data_t *img, image_dim_t dim, int target_x, int target_y);

#endif // PENPLOTTER_IMAGE_H
