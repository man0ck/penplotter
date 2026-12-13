#ifndef PENPLOTTER_LEVELING_H
#define PENPLOTTER_LEVELING_H

#include "image.h"

/**
 * @file leveling.h
 * @brief 5-point (4 corners + center) interactive paper surface mesh for dynamic Z compensation.
 */

/**
 * @brief Piecewise-linear 4-triangle bed leveling model anchored at the image center.
 *
 * Stores relative height deviations (delta_*) of the 4 image corners relative to the
 * image center. Because the deltas capture bed/paper geometry independently of the
 * specific pen length, subsequent color passes only need a 1-point center touch-off
 * via leveling_set_pen_reference() to shift the entire mesh cleanly.
 */
typedef struct {
    int enabled;       /**< 1 if 5-point leveling is active, 0 for flat fallback. */
    float x_min;       /**< Left physical X boundary of the image (mm). */
    float x_max;       /**< Right physical X boundary of the image (mm). */
    float y_min;       /**< Front physical Y boundary of the image (mm). */
    float y_max;       /**< Back physical Y boundary of the image (mm). */
    float z_pen_ref;   /**< Calibrated Z height at image center for the current pen (mm). */
    float delta_fl;    /**< Front-Left  (x_min, y_min) Z deviation relative to center (mm). */
    float delta_fr;    /**< Front-Right (x_max, y_min) Z deviation relative to center (mm). */
    float delta_br;    /**< Back-Right  (x_max, y_max) Z deviation relative to center (mm). */
    float delta_bl;    /**< Back-Left   (x_min, y_max) Z deviation relative to center (mm). */
    float min_delta;   /**< Minimum deviation across all 5 probe points (mm). */
    float max_delta;   /**< Maximum deviation across all 5 probe points (mm). */
} bed_mesh_t;

/**
 * @brief Initializes a flat bed mesh covering the target image bounding box.
 *
 * @param mesh Output mesh structure to initialize.
 * @param dim  Target grid dimensions used to compute physical X/Y bounds.
 */
void leveling_init_flat(bed_mesh_t *mesh, image_dim_t dim);

/**
 * @brief Populates the 4-triangle surface mesh from 5 calibrated physical Z heights.
 *
 * @param mesh     Mesh structure previously initialized with leveling_init_flat().
 * @param z_fl     Calibrated Z height at Front-Left  (x_min, y_min).
 * @param z_fr     Calibrated Z height at Front-Right (x_max, y_min).
 * @param z_br     Calibrated Z height at Back-Right  (x_max, y_max).
 * @param z_bl     Calibrated Z height at Back-Left   (x_min, y_max).
 * @param z_center Calibrated Z height at Center      ((x_min+x_max)/2, (y_min+y_max)/2).
 */
void leveling_set_points(bed_mesh_t *mesh,
                         float z_fl,
                         float z_fr,
                         float z_br,
                         float z_bl,
                         float z_center);

/**
 * @brief Updates the center pen reference height for a newly swapped pen while keeping bed deltas.
 *
 * @param mesh     Active bed mesh structure.
 * @param z_center Newly calibrated center Z height for the current pen (mm).
 */
void leveling_set_pen_reference(bed_mesh_t *mesh, float z_center);

/**
 * @brief Computes the physical XY coordinates of the image center.
 *
 * @param mesh  Active bed mesh structure.
 * @param out_x Output physical X coordinate (mm).
 * @param out_y Output physical Y coordinate (mm).
 */
void leveling_get_center(const bed_mesh_t *mesh, float *out_x, float *out_y);

/**
 * @brief Evaluates the interpolated paper surface Z height at any physical (X, Y) position.
 *
 * @param mesh   Active bed mesh structure.
 * @param phys_x Physical printer X coordinate (mm).
 * @param phys_y Physical printer Y coordinate (mm).
 * @return float Interpolated paper surface Z height (mm).
 */
float leveling_get_surface_z(const bed_mesh_t *mesh, float phys_x, float phys_y);

#endif // PENPLOTTER_LEVELING_H
