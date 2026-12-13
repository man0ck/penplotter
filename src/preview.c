#include "preview.h"
#include "config.h"

#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

typedef struct {
    uint8_t r;
    uint8_t g;
    uint8_t b;
} ink_rgb_t;

static ink_rgb_t get_pen_ink_rgb(pen_color_t pen) {
    switch (pen) {
        case PEN_BLACK:
            return (ink_rgb_t){25, 25, 28};
        case PEN_RED:
            return (ink_rgb_t){215, 35, 40};
        case PEN_GREEN:
            return (ink_rgb_t){25, 165, 65};
        case PEN_BLUE:
            return (ink_rgb_t){30, 80, 215};
        case PEN_CYAN:
            return (ink_rgb_t){0, 175, 225};
        case PEN_MAGENTA:
            return (ink_rgb_t){210, 30, 145};
        case PEN_YELLOW:
            return (ink_rgb_t){240, 205, 15};
        case PEN_NONE:
        default:
            return (ink_rgb_t){255, 255, 255};
    }
}

static void render_dot_cell(uint8_t *rgb_buf, int img_w, int cell_x, int cell_y, ink_rgb_t ink) {
    const float center = ((float)PREVIEW_CELL_PX - 1.0f) * 0.5f;
    const float radius = 3.4f;
    const float feather = 0.6f;
    const float r_inner = radius - feather;
    const float r_outer = radius + feather;

    int base_px = cell_x * PREVIEW_CELL_PX;
    int base_py = cell_y * PREVIEW_CELL_PX;

    for (int dy = 0; dy < PREVIEW_CELL_PX; dy++) {
        float fy = (float)dy - center;
        int py = base_py + dy;

        for (int dx = 0; dx < PREVIEW_CELL_PX; dx++) {
            float fx = (float)dx - center;
            float dist = sqrtf((fx * fx) + (fy * fy));

            if (dist >= r_outer) {
                continue;
            }

            float coverage = 1.0f;
            if (dist > r_inner) {
                coverage = (r_outer - dist) / (2.0f * feather);
            }

            size_t idx = ((size_t)py * (size_t)img_w + (size_t)(base_px + dx)) * 3U;
            rgb_buf[idx + 0] = (uint8_t)(255.0f + coverage * ((float)ink.r - 255.0f) + 0.5f);
            rgb_buf[idx + 1] = (uint8_t)(255.0f + coverage * ((float)ink.g - 255.0f) + 0.5f);
            rgb_buf[idx + 2] = (uint8_t)(255.0f + coverage * ((float)ink.b - 255.0f) + 0.5f);
        }
    }
}

static int has_bmp_extension(const char *path) {
    size_t len = strlen(path);
    if (len < 4U) {
        return 0;
    }
    return (strcasecmp(path + len - 4U, ".bmp") == 0);
}

static void write_u16_le(uint8_t *dst, uint16_t val) {
    dst[0] = (uint8_t)(val & 0xFFU);
    dst[1] = (uint8_t)((val >> 8) & 0xFFU);
}

static void write_u32_le(uint8_t *dst, uint32_t val) {
    dst[0] = (uint8_t)(val & 0xFFU);
    dst[1] = (uint8_t)((val >> 8) & 0xFFU);
    dst[2] = (uint8_t)((val >> 16) & 0xFFU);
    dst[3] = (uint8_t)((val >> 24) & 0xFFU);
}

static void write_u32_be(uint8_t *dst, uint32_t val) {
    dst[0] = (uint8_t)((val >> 24) & 0xFFU);
    dst[1] = (uint8_t)((val >> 16) & 0xFFU);
    dst[2] = (uint8_t)((val >> 8) & 0xFFU);
    dst[3] = (uint8_t)(val & 0xFFU);
}

static uint32_t crc32_update(uint32_t crc, const uint8_t *data, size_t len) {
    uint32_t c = crc ^ 0xFFFFFFFFU;
    for (size_t i = 0; i < len; i++) {
        c ^= (uint32_t)data[i];
        for (int b = 0; b < 8; b++) {
            if ((c & 1U) != 0U) {
                c = (c >> 1) ^ 0xEDB88320U;
            } else {
                c >>= 1;
            }
        }
    }
    return c ^ 0xFFFFFFFFU;
}

static uint32_t adler32_update(uint32_t adler, const uint8_t *data, size_t len) {
    uint32_t s1 = adler & 0xFFFFU;
    uint32_t s2 = (adler >> 16) & 0xFFFFU;
    const uint32_t mod_adler = 65521U;

    for (size_t i = 0; i < len; i++) {
        s1 = (s1 + (uint32_t)data[i]) % mod_adler;
        s2 = (s2 + s1) % mod_adler;
    }
    return (s2 << 16) | s1;
}

static int write_png_chunk(FILE *fp, const char type[4], const uint8_t *data, uint32_t len) {
    uint8_t len_be[4];
    write_u32_be(len_be, len);
    if (fwrite(len_be, 1U, 4U, fp) != 4U) {
        return -1;
    }
    if (fwrite(type, 1U, 4U, fp) != 4U) {
        return -1;
    }
    if (len > 0U && fwrite(data, 1U, (size_t)len, fp) != (size_t)len) {
        return -1;
    }

    uint32_t crc = crc32_update(0U, (const uint8_t *)type, 4U);
    if (len > 0U) {
        crc = crc32_update(crc, data, (size_t)len);
    }

    uint8_t crc_be[4];
    write_u32_be(crc_be, crc);
    if (fwrite(crc_be, 1U, 4U, fp) != 4U) {
        return -1;
    }

    return 0;
}

static int save_bmp_file(const char *output_path, const uint8_t *rgb_buf, int width, int height) {
    size_t row_bytes = (size_t)width * 3U;
    size_t padded_row = (row_bytes + 3U) & ~((size_t)3U);
    size_t pixel_data_bytes = padded_row * (size_t)height;
    size_t file_bytes = 54U + pixel_data_bytes;

    if (file_bytes > 0xFFFFFFFFUL) {
        return -1;
    }

    uint8_t *row_buf = (uint8_t *)calloc(1U, padded_row);
    if (row_buf == NULL) {
        return -1;
    }

    FILE *fp = fopen(output_path, "wb");
    if (fp == NULL) {
        free(row_buf);
        return -1;
    }

    uint8_t header[54];
    memset(header, 0, sizeof(header));
    header[0] = 'B';
    header[1] = 'M';
    write_u32_le(&header[2], (uint32_t)file_bytes);
    write_u32_le(&header[10], 54U);
    write_u32_le(&header[14], 40U);
    write_u32_le(&header[18], (uint32_t)width);
    write_u32_le(&header[22], (uint32_t)height);
    write_u16_le(&header[26], 1U);
    write_u16_le(&header[28], 24U);
    write_u32_le(&header[34], (uint32_t)pixel_data_bytes);

    int status = 0;
    if (fwrite(header, 1U, sizeof(header), fp) != sizeof(header)) {
        status = -1;
    }

    for (int y = height - 1; y >= 0 && status == 0; y--) {
        const uint8_t *src_row = rgb_buf + ((size_t)y * row_bytes);
        for (int x = 0; x < width; x++) {
            size_t off = (size_t)x * 3U;
            row_buf[off + 0] = src_row[off + 2];
            row_buf[off + 1] = src_row[off + 1];
            row_buf[off + 2] = src_row[off + 0];
        }
        if (fwrite(row_buf, 1U, padded_row, fp) != padded_row) {
            status = -1;
        }
    }

    if (fclose(fp) != 0) {
        status = -1;
    }
    free(row_buf);
    return status;
}

static int save_png_file(const char *output_path, const uint8_t *rgb_buf, int width, int height) {
    size_t row_bytes = (size_t)width * 3U;
    size_t raw_scanline_bytes = 1U + row_bytes;
    size_t raw_total_bytes = raw_scanline_bytes * (size_t)height;

    uint8_t *raw_img = (uint8_t *)malloc(raw_total_bytes);
    if (raw_img == NULL) {
        return -1;
    }

    for (int y = 0; y < height; y++) {
        uint8_t *dst_line = raw_img + ((size_t)y * raw_scanline_bytes);
        const uint8_t *src_line = rgb_buf + ((size_t)y * row_bytes);
        dst_line[0] = 0; // PNG filter type 0 (None)
        memcpy(dst_line + 1U, src_line, row_bytes);
    }

    const size_t max_block = 65535U;
    size_t num_blocks = (raw_total_bytes == 0U) ? 1U : ((raw_total_bytes + max_block - 1U) / max_block);
    size_t zlib_bytes = 2U + (num_blocks * 5U) + raw_total_bytes + 4U;

    uint8_t *zlib_stream = (uint8_t *)malloc(zlib_bytes);
    if (zlib_stream == NULL) {
        free(raw_img);
        return -1;
    }

    size_t zpos = 0U;
    zlib_stream[zpos++] = 0x78U; // CMF: DEFLATE with 32K window
    zlib_stream[zpos++] = 0x01U; // FLG: FCHECK passes ((0x78*256 + 0x01) % 31 == 0)

    size_t offset = 0U;
    for (size_t b = 0U; b < num_blocks; b++) {
        size_t rem = raw_total_bytes - offset;
        uint16_t chunk_len = (rem > max_block) ? (uint16_t)max_block : (uint16_t)rem;
        uint16_t chunk_nlen = (uint16_t)(~chunk_len);
        uint8_t bfinal = (b + 1U == num_blocks) ? 1U : 0U;

        zlib_stream[zpos++] = bfinal; // BFINAL | BTYPE=00 (uncompressed stored block)
        write_u16_le(&zlib_stream[zpos], chunk_len);
        zpos += 2U;
        write_u16_le(&zlib_stream[zpos], chunk_nlen);
        zpos += 2U;

        if (chunk_len > 0U) {
            memcpy(&zlib_stream[zpos], &raw_img[offset], (size_t)chunk_len);
            zpos += (size_t)chunk_len;
            offset += (size_t)chunk_len;
        }
    }

    uint32_t adler = adler32_update(1U, raw_img, raw_total_bytes);
    write_u32_be(&zlib_stream[zpos], adler);
    zpos += 4U;

    free(raw_img);

    FILE *fp = fopen(output_path, "wb");
    if (fp == NULL) {
        free(zlib_stream);
        return -1;
    }

    static const uint8_t png_sig[8] = {137, 80, 78, 71, 13, 10, 26, 10};
    int status = 0;

    if (fwrite(png_sig, 1U, sizeof(png_sig), fp) != sizeof(png_sig)) {
        status = -1;
    }

    if (status == 0) {
        uint8_t ihdr[13];
        write_u32_be(&ihdr[0], (uint32_t)width);
        write_u32_be(&ihdr[4], (uint32_t)height);
        ihdr[8] = 8;  // 8-bit depth
        ihdr[9] = 2;  // RGB truecolor
        ihdr[10] = 0; // Compression method 0
        ihdr[11] = 0; // Filter method 0
        ihdr[12] = 0; // Non-interlaced
        status = write_png_chunk(fp, "IHDR", ihdr, (uint32_t)sizeof(ihdr));
    }

    if (status == 0) {
        status = write_png_chunk(fp, "IDAT", zlib_stream, (uint32_t)zpos);
    }

    if (status == 0) {
        status = write_png_chunk(fp, "IEND", NULL, 0U);
    }

    if (fclose(fp) != 0) {
        status = -1;
    }
    free(zlib_stream);
    return status;
}

int preview_save_image(const color_plan_t *plan, const char *output_path) {
    if (plan == NULL || plan->grid == NULL || output_path == NULL) {
        return -1;
    }

    int grid_w = plan->dim.target_width;
    int grid_h = plan->dim.target_height;
    int img_w = grid_w * PREVIEW_CELL_PX;
    int img_h = grid_h * PREVIEW_CELL_PX;
    size_t buf_bytes = (size_t)img_w * (size_t)img_h * 3U;

    uint8_t *rgb_buf = (uint8_t *)malloc(buf_bytes);
    if (rgb_buf == NULL) {
        return -1;
    }

    // Fill canvas with white paper background
    memset(rgb_buf, 255, buf_bytes);

    for (int y = 0; y < grid_h; y++) {
        for (int x = 0; x < grid_w; x++) {
            pen_color_t pen = (pen_color_t)plan->grid[y * grid_w + x];
            if (pen != PEN_NONE) {
                render_dot_cell(rgb_buf, img_w, x, y, get_pen_ink_rgb(pen));
            }
        }
    }

    int rc = 0;
    if (has_bmp_extension(output_path)) {
        rc = save_bmp_file(output_path, rgb_buf, img_w, img_h);
    } else {
        rc = save_png_file(output_path, rgb_buf, img_w, img_h);
    }

    free(rgb_buf);
    return rc;
}
