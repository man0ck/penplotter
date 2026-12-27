#include "image.h"
#include "config.h"

#include <math.h>
#include <stdio.h>

#define STB_IMAGE_IMPLEMENTATION
#include "stb_image.h"

int image_load(const char *filename, image_data_t *out_img) {
    if (filename == NULL || out_img == NULL) {
        return -1;
    }

    int width = 0;
    int height = 0;
    int orig_channels = 0;
    unsigned char *data = stbi_load(filename, &width, &height, &orig_channels, 4);
    if (data == NULL) {
        return -1;
    }

    out_img->pixels = data;
    out_img->width = width;
    out_img->height = height;
    out_img->channels = orig_channels;
    return 0;
}

void image_free(image_data_t *img) {
    if (img != NULL && img->pixels != NULL) {
        stbi_image_free(img->pixels);
        img->pixels = NULL;
        img->width = 0;
        img->height = 0;
        img->channels = 0;
    }
}

image_dim_t image_calculate_scaling(int orig_width, int orig_height) {
    image_dim_t dim;
    dim.orig_width = orig_width;
    dim.orig_height = orig_height;

    int max_dots_x = (int)(MAX_PRINT_WIDTH_MM / DOT_PITCH_MM);
    int max_dots_y = (int)(MAX_PRINT_HEIGHT_MM / DOT_PITCH_MM);

    if (orig_width <= max_dots_x && orig_height <= max_dots_y) {
        printf("Image dimensions (%dx%d dots) within limits. Printing 1:1 dot-per-pixel.\n",
               orig_width, orig_height);
        dim.target_width = orig_width;
        dim.target_height = orig_height;
    } else {
        float scale_x = (float)max_dots_x / (float)orig_width;
        float scale_y = (float)max_dots_y / (float)orig_height;
        float scale = (scale_y < scale_x) ? scale_y : scale_x;

        dim.target_width = (int)lroundf((float)orig_width * scale);
        dim.target_height = (int)lroundf((float)orig_height * scale);
        if (dim.target_width < 1) {
            dim.target_width = 1;
        } else if (dim.target_width > max_dots_x) {
            dim.target_width = max_dots_x;
        }
        if (dim.target_height < 1) {
            dim.target_height = 1;
        } else if (dim.target_height > max_dots_y) {
            dim.target_height = max_dots_y;
        }

        printf("Image exceeds DIN A5 printable area (%dx%d mm), scaled to: %dx%d dots.\n",
               MAX_PRINT_WIDTH_MM, MAX_PRINT_HEIGHT_MM, dim.target_width, dim.target_height);
    }

    return dim;
}

void image_get_print_origin(image_dim_t dim, float *out_origin_x, float *out_origin_y) {
    float max_span_x = (float)MAX_PRINT_WIDTH_MM * DOT_PITCH_MM;
    float max_span_y = (float)MAX_PRINT_HEIGHT_MM * DOT_PITCH_MM;
    float img_span_x = (float)dim.target_width * DOT_PITCH_MM;
    float img_span_y = (float)dim.target_height * DOT_PITCH_MM;

    float pad_x = (img_span_x < max_span_x) ? (0.5f * (max_span_x - img_span_x)) : 0.0f;
    float pad_y = (img_span_y < max_span_y) ? (0.5f * (max_span_y - img_span_y)) : 0.0f;

    if (out_origin_x != NULL) {
        *out_origin_x = PHYSICAL_OFFSET_X + pad_x;
    }
    if (out_origin_y != NULL) {
        *out_origin_y = PHYSICAL_OFFSET_Y + pad_y;
    }
}

rgb_pixel_t image_sample_block_rgb(const image_data_t *img, image_dim_t dim, int target_x, int target_y) {
    int start_x = (target_x * dim.orig_width) / dim.target_width;
    int end_x = ((target_x + 1) * dim.orig_width) / dim.target_width;
    int start_y = (target_y * dim.orig_height) / dim.target_height;
    int end_y = ((target_y + 1) * dim.orig_height) / dim.target_height;

    if (end_x == start_x) {
        end_x++;
    }
    if (end_y == start_y) {
        end_y++;
    }

    long sum_r = 0;
    long sum_g = 0;
    long sum_b = 0;
    int count = 0;

    for (int y = start_y; y < end_y && y < dim.orig_height; y++) {
        for (int x = start_x; x < end_x && x < dim.orig_width; x++) {
            const unsigned char *px = &img->pixels[(y * dim.orig_width + x) * 4];
            int alpha = px[3];
            int r = (px[0] * alpha + 255 * (255 - alpha)) / 255;
            int g = (px[1] * alpha + 255 * (255 - alpha)) / 255;
            int b = (px[2] * alpha + 255 * (255 - alpha)) / 255;

            sum_r += r;
            sum_g += g;
            sum_b += b;
            count++;
        }
    }

    rgb_pixel_t result = {255, 255, 255};
    if (count > 0) {
        result.r = (uint8_t)(sum_r / count);
        result.g = (uint8_t)(sum_g / count);
        result.b = (uint8_t)(sum_b / count);
    }
    return result;
}

int image_get_block_average(const image_data_t *img, image_dim_t dim, int target_x, int target_y) {
    rgb_pixel_t rgb = image_sample_block_rgb(img, dim, target_x, target_y);
    return (77 * (int)rgb.r + 150 * (int)rgb.g + 29 * (int)rgb.b) >> 8;
}
