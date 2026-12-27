#include "leveling.h"
#include "config.h"

#include <stddef.h>

static float clamp_f(float val, float lo, float hi) {
    if (val < lo) {
        return lo;
    }
    if (val > hi) {
        return hi;
    }
    return val;
}

void leveling_init_flat(bed_mesh_t *mesh, image_dim_t dim) {
    if (mesh == NULL) {
        return;
    }

    int w_steps = (dim.target_width > 1) ? (dim.target_width - 1) : 0;
    int h_steps = (dim.target_height > 1) ? (dim.target_height - 1) : 0;
    float origin_x = PHYSICAL_OFFSET_X;
    float origin_y = PHYSICAL_OFFSET_Y;
    image_get_print_origin(dim, &origin_x, &origin_y);

    mesh->enabled = 0;
    mesh->x_min = origin_x;
    mesh->x_max = origin_x + ((float)w_steps * DOT_PITCH_MM);
    mesh->y_min = origin_y;
    mesh->y_max = origin_y + ((float)h_steps * DOT_PITCH_MM);
    mesh->z_pen_ref = VIRTUAL_ZERO_PLANE_Z;
    mesh->delta_fl = 0.0f;
    mesh->delta_fr = 0.0f;
    mesh->delta_br = 0.0f;
    mesh->delta_bl = 0.0f;
    mesh->min_delta = 0.0f;
    mesh->max_delta = 0.0f;
}

void leveling_set_points(bed_mesh_t *mesh,
                         float z_fl,
                         float z_fr,
                         float z_br,
                         float z_bl,
                         float z_center) {
    if (mesh == NULL) {
        return;
    }

    mesh->z_pen_ref = z_center;
    mesh->delta_fl = z_fl - z_center;
    mesh->delta_fr = z_fr - z_center;
    mesh->delta_br = z_br - z_center;
    mesh->delta_bl = z_bl - z_center;

    float deltas[5] = {
        0.0f,
        mesh->delta_fl,
        mesh->delta_fr,
        mesh->delta_br,
        mesh->delta_bl
    };

    float lo = deltas[0];
    float hi = deltas[0];
    for (int i = 1; i < 5; i++) {
        if (deltas[i] < lo) {
            lo = deltas[i];
        }
        if (deltas[i] > hi) {
            hi = deltas[i];
        }
    }

    mesh->min_delta = lo;
    mesh->max_delta = hi;
    mesh->enabled = 1;
}

void leveling_set_pen_reference(bed_mesh_t *mesh, float z_center) {
    if (mesh == NULL) {
        return;
    }
    mesh->z_pen_ref = z_center;
}

void leveling_get_center(const bed_mesh_t *mesh, float *out_x, float *out_y) {
    if (mesh == NULL) {
        return;
    }
    if (out_x != NULL) {
        *out_x = 0.5f * (mesh->x_min + mesh->x_max);
    }
    if (out_y != NULL) {
        *out_y = 0.5f * (mesh->y_min + mesh->y_max);
    }
}

float leveling_get_surface_z(const bed_mesh_t *mesh, float phys_x, float phys_y) {
    if (mesh == NULL) {
        return VIRTUAL_ZERO_PLANE_Z;
    }
    if (!mesh->enabled) {
        return mesh->z_pen_ref;
    }

    float span_x = mesh->x_max - mesh->x_min;
    float span_y = mesh->y_max - mesh->y_min;

    float u = (span_x > 0.001f) ? clamp_f((phys_x - mesh->x_min) / span_x, 0.0f, 1.0f) : 0.5f;
    float v = (span_y > 0.001f) ? clamp_f((phys_y - mesh->y_min) / span_y, 0.0f, 1.0f) : 0.5f;

    // Evaluate the 4-triangle mesh meeting at center (0.5, 0.5) where delta_center == 0.0
    float delta = 0.0f;
    if (v <= u && (u + v) <= 1.0f) {
        // Bottom triangle: Front-Left, Front-Right, Center
        delta = (1.0f - u - v) * mesh->delta_fl + (u - v) * mesh->delta_fr;
    } else if (u > v && (u + v) > 1.0f) {
        // Right triangle: Front-Right, Back-Right, Center
        delta = (u - v) * mesh->delta_fr + (u + v - 1.0f) * mesh->delta_br;
    } else if (v >= u && (u + v) >= 1.0f) {
        // Top triangle: Back-Right, Back-Left, Center
        delta = (u + v - 1.0f) * mesh->delta_br + (v - u) * mesh->delta_bl;
    } else {
        // Left triangle: Back-Left, Front-Left, Center
        delta = (v - u) * mesh->delta_bl + (1.0f - u - v) * mesh->delta_fl;
    }

    return mesh->z_pen_ref + delta;
}
