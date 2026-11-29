#include "color.h"
#include "config.h"

#include <stdlib.h>
#include <strings.h>

/**
 * @brief 4x4 normalized Bayer matrix (0..15) for deterministic spatial color mixing.
 */
static const int BAYER_4X4[4][4] = {
    { 0,  8,  2, 10},
    {12,  4, 14,  6},
    { 3, 11,  1,  9},
    {15,  7, 13,  5}
};

static int max3_int(int a, int b, int c) {
    int m = (a > b) ? a : b;
    return (m > c) ? m : c;
}

static int min3_int(int a, int b, int c) {
    int m = (a < b) ? a : b;
    return (m < c) ? m : c;
}

int color_parse_mode(const char *mode_str, color_mode_t *out_mode) {
    if (mode_str == NULL || out_mode == NULL) {
        return -1;
    }

    if (strcasecmp(mode_str, "mono") == 0 || strcasecmp(mode_str, "bw") == 0) {
        *out_mode = COLOR_MODE_MONO;
        return 0;
    }
    if (strcasecmp(mode_str, "rgb") == 0) {
        *out_mode = COLOR_MODE_RGB;
        return 0;
    }
    if (strcasecmp(mode_str, "rgbk") == 0) {
        *out_mode = COLOR_MODE_RGBK;
        return 0;
    }
    if (strcasecmp(mode_str, "cmyk") == 0) {
        *out_mode = COLOR_MODE_CMYK;
        return 0;
    }

    return -1;
}

const char *color_mode_name(color_mode_t mode) {
    switch (mode) {
        case COLOR_MODE_MONO:
            return "MONO";
        case COLOR_MODE_RGB:
            return "RGB";
        case COLOR_MODE_RGBK:
            return "RGBK";
        case COLOR_MODE_CMYK:
            return "CMYK";
        default:
            return "UNKNOWN";
    }
}

const char *color_pen_name(pen_color_t pen) {
    switch (pen) {
        case PEN_BLACK:
            return "BLACK";
        case PEN_RED:
            return "RED";
        case PEN_GREEN:
            return "GREEN";
        case PEN_BLUE:
            return "BLUE";
        case PEN_CYAN:
            return "CYAN";
        case PEN_MAGENTA:
            return "MAGENTA";
        case PEN_YELLOW:
            return "YELLOW";
        case PEN_NONE:
        default:
            return "NONE";
    }
}

pen_color_t color_classify_pixel(rgb_pixel_t px, color_mode_t mode, int target_x, int target_y) {
    int r = (int)px.r;
    int g = (int)px.g;
    int b = (int)px.b;
    int luma = (77 * r + 150 * g + 29 * b) >> 8;

    if (mode == COLOR_MODE_MONO) {
        if (luma < GRAYSCALE_THRESHOLD) {
            return PEN_BLACK;
        }
        return PEN_NONE;
    }

    int max_c = max3_int(r, g, b);
    int min_c = min3_int(r, g, b);
    int chroma = max_c - min_c;

    // Low-chroma pixels are achromatic (white, neutral gray, or black)
    if (chroma < COLOR_CHROMA_MIN) {
        if (luma >= GRAYSCALE_THRESHOLD) {
            return PEN_NONE;
        }
        if (mode == COLOR_MODE_RGB) {
            // Balanced 3-pen pointillist optical mixing for dark neutrals when no black pen is used
            int idx = (target_x + target_y) % 3;
            if (idx == 0) {
                return PEN_RED;
            } else if (idx == 1) {
                return PEN_GREEN;
            } else {
                return PEN_BLUE;
            }
        }
        return PEN_BLACK;
    }

    // Reject very pale near-white backgrounds
    if (min_c >= COLOR_WHITE_FLOOR) {
        return PEN_NONE;
    }

    int bayer = BAYER_4X4[target_y & 3][target_x & 3];

    if (mode == COLOR_MODE_RGB || mode == COLOR_MODE_RGBK) {
        int cr = r - min_c;
        int cg = g - min_c;
        int cb = b - min_c;
        int ck = 0;

        if (mode == COLOR_MODE_RGBK && max_c < GRAYSCALE_THRESHOLD) {
            ck = GRAYSCALE_THRESHOLD - max_c;
        }

        int total = cr + cg + cb + ck;
        int threshold = (bayer * total) / 16;

        if (threshold < cr) {
            return PEN_RED;
        } else if (threshold < cr + cg) {
            return PEN_GREEN;
        } else if (threshold < cr + cg + cb) {
            return PEN_BLUE;
        } else {
            return PEN_BLACK;
        }
    }

    // COLOR_MODE_CMYK subtractive separation with under-color removal
    int r_inv = 255 - r;
    int g_inv = 255 - g;
    int b_inv = 255 - b;
    int k_ucr = min3_int(r_inv, g_inv, b_inv);

    int c_val = r_inv - k_ucr;
    int m_val = g_inv - k_ucr;
    int y_val = b_inv - k_ucr;
    int k_val = (max_c < GRAYSCALE_THRESHOLD) ? (GRAYSCALE_THRESHOLD - max_c) : 0;

    int total_ink = c_val + m_val + y_val + k_val;
    int threshold = (bayer * total_ink) / 16;

    if (threshold < y_val) {
        return PEN_YELLOW;
    } else if (threshold < y_val + m_val) {
        return PEN_MAGENTA;
    } else if (threshold < y_val + m_val + c_val) {
        return PEN_CYAN;
    } else {
        return PEN_BLACK;
    }
}

static void configure_pass_order(color_mode_t mode, color_plan_t *plan) {
    // Passes are ordered lightest-to-darkest to avoid dark ink contaminating lighter pen nibs
    switch (mode) {
        case COLOR_MODE_MONO:
            plan->pass_count = 1;
            plan->pass_order[0] = PEN_BLACK;
            break;
        case COLOR_MODE_RGB:
            plan->pass_count = 3;
            plan->pass_order[0] = PEN_RED;
            plan->pass_order[1] = PEN_GREEN;
            plan->pass_order[2] = PEN_BLUE;
            break;
        case COLOR_MODE_RGBK:
            plan->pass_count = 4;
            plan->pass_order[0] = PEN_RED;
            plan->pass_order[1] = PEN_GREEN;
            plan->pass_order[2] = PEN_BLUE;
            plan->pass_order[3] = PEN_BLACK;
            break;
        case COLOR_MODE_CMYK:
            plan->pass_count = 4;
            plan->pass_order[0] = PEN_YELLOW;
            plan->pass_order[1] = PEN_MAGENTA;
            plan->pass_order[2] = PEN_CYAN;
            plan->pass_order[3] = PEN_BLACK;
            break;
    }
}

int color_build_plan(const image_data_t *img, image_dim_t dim, color_mode_t mode, color_plan_t *out_plan) {
    if (img == NULL || out_plan == NULL) {
        return -1;
    }

    size_t cell_count = (size_t)dim.target_width * (size_t)dim.target_height;
    unsigned char *grid = (unsigned char *)calloc(cell_count, sizeof(unsigned char));
    if (grid == NULL) {
        return -1;
    }

    out_plan->mode = mode;
    out_plan->dim = dim;
    out_plan->grid = grid;
    out_plan->active_passes = 0;
    out_plan->total_dots = 0;
    for (int i = 0; i < MAX_COLOR_PASSES; i++) {
        out_plan->pass_order[i] = PEN_NONE;
        out_plan->pass_dots[i] = 0;
    }

    configure_pass_order(mode, out_plan);

    for (int y = 0; y < dim.target_height; y++) {
        for (int x = 0; x < dim.target_width; x++) {
            rgb_pixel_t rgb = image_sample_block_rgb(img, dim, x, y);
            pen_color_t pen = color_classify_pixel(rgb, mode, x, y);
            grid[y * dim.target_width + x] = (unsigned char)pen;

            if (pen != PEN_NONE) {
                for (int p = 0; p < out_plan->pass_count; p++) {
                    if (out_plan->pass_order[p] == pen) {
                        out_plan->pass_dots[p]++;
                        out_plan->total_dots++;
                        break;
                    }
                }
            }
        }
    }

    for (int p = 0; p < out_plan->pass_count; p++) {
        if (out_plan->pass_dots[p] > 0) {
            out_plan->active_passes++;
        }
    }

    return 0;
}

void color_free_plan(color_plan_t *plan) {
    if (plan != NULL && plan->grid != NULL) {
        free(plan->grid);
        plan->grid = NULL;
    }
}
