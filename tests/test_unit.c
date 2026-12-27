#include "test_framework.h"

#include "color.h"
#include "config.h"
#include "image.h"
#include "job_state.h"
#include "leveling.h"
#include "plotter.h"
#include "preview.h"
#include "serial.h"
#include "ui.h"
#include "wizard.h"

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <unistd.h>

/* --- Helpers for synthetic RGBA images --- */

static image_data_t make_rgba_image(int width, int height, unsigned char *buf) {
    image_data_t img;
    img.pixels = buf;
    img.width = width;
    img.height = height;
    img.channels = 4;
    return img;
}

static void set_rgba_pixel(unsigned char *buf,
                           int width,
                           int x,
                           int y,
                           uint8_t r,
                           uint8_t g,
                           uint8_t b,
                           uint8_t a) {
    size_t idx = ((size_t)y * (size_t)width + (size_t)x) * 4U;
    buf[idx + 0] = r;
    buf[idx + 1] = g;
    buf[idx + 2] = b;
    buf[idx + 3] = a;
}

/* --- Image Tests --- */

static void test_image_scaling_fits_1to1(void) {
    image_dim_t dim = image_calculate_scaling(100, 80);
    ASSERT_EQ_INT(100, dim.orig_width);
    ASSERT_EQ_INT(80, dim.orig_height);
    ASSERT_EQ_INT(100, dim.target_width);
    ASSERT_EQ_INT(80, dim.target_height);
}

static void test_image_scaling_width_limited(void) {
    image_dim_t dim = image_calculate_scaling(MAX_PRINT_WIDTH_MM * 2, 100);
    ASSERT_EQ_INT(MAX_PRINT_WIDTH_MM, dim.target_width);
    ASSERT_EQ_INT(50, dim.target_height);

    float ox = 0.0f;
    float oy = 0.0f;
    image_get_print_origin(dim, &ox, &oy);
    ASSERT_NEAR(PHYSICAL_OFFSET_X, ox, 1e-4);
    ASSERT_NEAR(PHYSICAL_OFFSET_Y + 0.5f * (float)(MAX_PRINT_HEIGHT_MM - 50) * DOT_PITCH_MM, oy, 1e-4);
    ASSERT_TRUE(ox + (float)(dim.target_width - 1) * DOT_PITCH_MM <= PRINTER_BED_MAX_X);
    ASSERT_TRUE(oy + (float)(dim.target_height - 1) * DOT_PITCH_MM <= PRINTER_BED_MAX_Y);
}

static void test_image_scaling_height_limited(void) {
    image_dim_t dim = image_calculate_scaling(100, MAX_PRINT_HEIGHT_MM * 2);
    ASSERT_EQ_INT(50, dim.target_width);
    ASSERT_EQ_INT(MAX_PRINT_HEIGHT_MM, dim.target_height);

    float ox = 0.0f;
    float oy = 0.0f;
    image_get_print_origin(dim, &ox, &oy);
    ASSERT_NEAR(PHYSICAL_OFFSET_X + 0.5f * (float)(MAX_PRINT_WIDTH_MM - 50) * DOT_PITCH_MM, ox, 1e-4);
    ASSERT_NEAR(PHYSICAL_OFFSET_Y, oy, 1e-4);
    ASSERT_TRUE(ox + (float)(dim.target_width - 1) * DOT_PITCH_MM <= PRINTER_BED_MAX_X);
    ASSERT_TRUE(oy + (float)(dim.target_height - 1) * DOT_PITCH_MM <= PRINTER_BED_MAX_Y);
}

static void test_image_a5_geometry_and_centering(void) {
    /* DIN A5 (148x210 mm) with 5 mm margin -> 138x185 mm printable inside 220x220 bed */
    ASSERT_EQ_INT(148, PAPER_WIDTH_MM);
    ASSERT_EQ_INT(210, PAPER_HEIGHT_MM);
    ASSERT_NEAR(5.0f, PAPER_MARGIN_MM, 1e-5);
    ASSERT_EQ_INT(138, MAX_PRINT_WIDTH_MM);
    ASSERT_EQ_INT(185, MAX_PRINT_HEIGHT_MM);
    ASSERT_NEAR(67.0f, PHYSICAL_OFFSET_X, 1e-5);
    ASSERT_NEAR(35.0f, PHYSICAL_OFFSET_Y, 1e-5);

    /* Exact A5 aspect ratio image (1480x2100) scales down cleanly to <= 138x185 */
    image_dim_t a5_dim = image_calculate_scaling(1480, 2100);
    ASSERT_EQ_INT(130, a5_dim.target_width);
    ASSERT_EQ_INT(185, a5_dim.target_height);

    /* Centered symmetrically inside X=67..204, Y=35..219 */
    float ox = 0.0f;
    float oy = 0.0f;
    image_get_print_origin(a5_dim, &ox, &oy);
    ASSERT_NEAR(71.0f, ox, 1e-4);
    ASSERT_NEAR(35.0f, oy, 1e-4);
    float max_x = ox + (float)(a5_dim.target_width - 1) * DOT_PITCH_MM;
    float max_y = oy + (float)(a5_dim.target_height - 1) * DOT_PITCH_MM;
    ASSERT_NEAR(200.0f, max_x, 1e-4);
    ASSERT_NEAR(219.0f, max_y, 1e-4);
    /* Left/right symmetry within [67, 204] */
    ASSERT_NEAR(ox - PHYSICAL_OFFSET_X,
                (PHYSICAL_OFFSET_X + (float)(MAX_PRINT_WIDTH_MM - 1) * DOT_PITCH_MM) - max_x,
                1e-4);
}

static void test_image_sample_alpha_compositing(void) {
    unsigned char buf[4 * 4] = {0};
    /* (0,0): opaque black */
    set_rgba_pixel(buf, 2, 0, 0, 0, 0, 0, 255);
    /* (1,0): fully transparent black -> white paper */
    set_rgba_pixel(buf, 2, 1, 0, 0, 0, 0, 0);
    /* (0,1): ~50% alpha black -> mid-gray (~127) */
    set_rgba_pixel(buf, 2, 0, 1, 0, 0, 0, 128);
    /* (1,1): opaque white */
    set_rgba_pixel(buf, 2, 1, 1, 255, 255, 255, 255);

    image_data_t img = make_rgba_image(2, 2, buf);
    image_dim_t dim = {2, 2, 2, 2};

    rgb_pixel_t p00 = image_sample_block_rgb(&img, dim, 0, 0);
    ASSERT_EQ_INT(0, p00.r);
    ASSERT_EQ_INT(0, p00.g);
    ASSERT_EQ_INT(0, p00.b);

    rgb_pixel_t p10 = image_sample_block_rgb(&img, dim, 1, 0);
    ASSERT_EQ_INT(255, p10.r);
    ASSERT_EQ_INT(255, p10.g);
    ASSERT_EQ_INT(255, p10.b);

    rgb_pixel_t p01 = image_sample_block_rgb(&img, dim, 0, 1);
    ASSERT_NEAR(127.0, p01.r, 1.0);
    ASSERT_NEAR(127.0, p01.g, 1.0);
    ASSERT_NEAR(127.0, p01.b, 1.0);

    ASSERT_EQ_INT(0, image_get_block_average(&img, dim, 0, 0));
    ASSERT_EQ_INT(255, image_get_block_average(&img, dim, 1, 1));
}

static void test_image_load_missing_file(void) {
    image_data_t img;
    memset(&img, 0, sizeof(img));
    ASSERT_EQ_INT(-1, image_load("/tmp/nonexistent_penplotter_file.png", &img));
}

/* --- Color Tests --- */

static void test_color_parse_mode(void) {
    color_mode_t mode = COLOR_MODE_MONO;

    ASSERT_EQ_INT(0, color_parse_mode("mono", &mode));
    ASSERT_EQ_INT(COLOR_MODE_MONO, mode);

    ASSERT_EQ_INT(0, color_parse_mode("bw", &mode));
    ASSERT_EQ_INT(COLOR_MODE_MONO, mode);

    ASSERT_EQ_INT(0, color_parse_mode("MONO", &mode));
    ASSERT_EQ_INT(COLOR_MODE_MONO, mode);

    ASSERT_EQ_INT(0, color_parse_mode("rgb", &mode));
    ASSERT_EQ_INT(COLOR_MODE_RGB, mode);

    ASSERT_EQ_INT(0, color_parse_mode("RGBK", &mode));
    ASSERT_EQ_INT(COLOR_MODE_RGBK, mode);

    ASSERT_EQ_INT(0, color_parse_mode("cmyk", &mode));
    ASSERT_EQ_INT(COLOR_MODE_CMYK, mode);

    ASSERT_EQ_INT(-1, color_parse_mode("", &mode));
    ASSERT_EQ_INT(-1, color_parse_mode("hsl", &mode));
    ASSERT_EQ_INT(-1, color_parse_mode(NULL, &mode));
    ASSERT_EQ_INT(-1, color_parse_mode("mono", NULL));
}

static void test_color_names(void) {
    ASSERT_EQ_STR("MONO", color_mode_name(COLOR_MODE_MONO));
    ASSERT_EQ_STR("RGB", color_mode_name(COLOR_MODE_RGB));
    ASSERT_EQ_STR("RGBK", color_mode_name(COLOR_MODE_RGBK));
    ASSERT_EQ_STR("CMYK", color_mode_name(COLOR_MODE_CMYK));

    ASSERT_EQ_STR("BLACK", color_pen_name(PEN_BLACK));
    ASSERT_EQ_STR("RED", color_pen_name(PEN_RED));
    ASSERT_EQ_STR("GREEN", color_pen_name(PEN_GREEN));
    ASSERT_EQ_STR("BLUE", color_pen_name(PEN_BLUE));
    ASSERT_EQ_STR("YELLOW", color_pen_name(PEN_YELLOW));
    ASSERT_EQ_STR("MAGENTA", color_pen_name(PEN_MAGENTA));
    ASSERT_EQ_STR("CYAN", color_pen_name(PEN_CYAN));
    ASSERT_EQ_STR("NONE", color_pen_name(PEN_NONE));
}

static void test_color_classify_modes(void) {
    rgb_pixel_t black = {0, 0, 0};
    rgb_pixel_t dark = {10, 10, 10};
    rgb_pixel_t light = {240, 240, 240};
    rgb_pixel_t white = {255, 255, 255};
    rgb_pixel_t red = {255, 0, 0};
    rgb_pixel_t green = {0, 255, 0};
    rgb_pixel_t blue = {0, 0, 255};
    rgb_pixel_t yellow = {255, 255, 0};
    rgb_pixel_t magenta = {255, 0, 255};
    rgb_pixel_t cyan = {0, 255, 255};

    /* MONO */
    ASSERT_EQ_INT(PEN_BLACK, color_classify_pixel(dark, COLOR_MODE_MONO, 0, 0));
    ASSERT_EQ_INT(PEN_NONE, color_classify_pixel(light, COLOR_MODE_MONO, 0, 0));

    /* RGB */
    ASSERT_EQ_INT(PEN_RED, color_classify_pixel(red, COLOR_MODE_RGB, 0, 0));
    ASSERT_EQ_INT(PEN_GREEN, color_classify_pixel(green, COLOR_MODE_RGB, 0, 0));
    ASSERT_EQ_INT(PEN_BLUE, color_classify_pixel(blue, COLOR_MODE_RGB, 0, 0));
    ASSERT_EQ_INT(PEN_NONE, color_classify_pixel(white, COLOR_MODE_RGB, 0, 0));

    /* RGBK */
    ASSERT_EQ_INT(PEN_BLACK, color_classify_pixel(black, COLOR_MODE_RGBK, 0, 0));
    ASSERT_EQ_INT(PEN_RED, color_classify_pixel(red, COLOR_MODE_RGBK, 0, 0));

    /* CMYK */
    ASSERT_EQ_INT(PEN_YELLOW, color_classify_pixel(yellow, COLOR_MODE_CMYK, 0, 0));
    ASSERT_EQ_INT(PEN_MAGENTA, color_classify_pixel(magenta, COLOR_MODE_CMYK, 0, 0));
    ASSERT_EQ_INT(PEN_CYAN, color_classify_pixel(cyan, COLOR_MODE_CMYK, 0, 0));
    ASSERT_EQ_INT(PEN_BLACK, color_classify_pixel(black, COLOR_MODE_CMYK, 0, 0));
    ASSERT_EQ_INT(PEN_NONE, color_classify_pixel(white, COLOR_MODE_CMYK, 0, 0));
}

static void test_color_build_plan_cmyk_and_empty(void) {
    unsigned char buf[16 * 4] = {0};
    for (int y = 0; y < 4; y++) {
        for (int x = 0; x < 4; x++) {
            if (x < 2 && y < 2) {
                set_rgba_pixel(buf, 4, x, y, 255, 255, 0, 255);   /* Yellow */
            } else if (x >= 2 && y < 2) {
                set_rgba_pixel(buf, 4, x, y, 255, 0, 255, 255);   /* Magenta */
            } else if (x < 2 && y >= 2) {
                set_rgba_pixel(buf, 4, x, y, 0, 255, 255, 255);   /* Cyan */
            } else {
                set_rgba_pixel(buf, 4, x, y, 0, 0, 0, 255);       /* Black */
            }
        }
    }

    image_data_t img = make_rgba_image(4, 4, buf);
    image_dim_t dim = {4, 4, 4, 4};

    color_plan_t plan;
    ASSERT_EQ_INT(0, color_build_plan(&img, dim, COLOR_MODE_CMYK, &plan));
    ASSERT_EQ_INT(4, plan.pass_count);
    ASSERT_EQ_INT(PEN_YELLOW, plan.pass_order[0]);
    ASSERT_EQ_INT(PEN_MAGENTA, plan.pass_order[1]);
    ASSERT_EQ_INT(PEN_CYAN, plan.pass_order[2]);
    ASSERT_EQ_INT(PEN_BLACK, plan.pass_order[3]);
    ASSERT_EQ_INT(16, plan.total_dots);
    ASSERT_EQ_INT(4, plan.active_passes);
    color_free_plan(&plan);

    /* All-white image produces 0 dots */
    unsigned char white_buf[16 * 4];
    memset(white_buf, 255, sizeof(white_buf));
    image_data_t white_img = make_rgba_image(4, 4, white_buf);

    color_plan_t empty_plan;
    ASSERT_EQ_INT(0, color_build_plan(&white_img, dim, COLOR_MODE_CMYK, &empty_plan));
    ASSERT_EQ_INT(0, empty_plan.total_dots);
    ASSERT_EQ_INT(0, empty_plan.active_passes);
    color_free_plan(&empty_plan);
}

/* --- Leveling Tests --- */

static void test_leveling_flat_fallback(void) {
    bed_mesh_t mesh;
    image_dim_t dim = {21, 11, 21, 11};
    leveling_init_flat(&mesh, dim);

    float ox = 0.0f;
    float oy = 0.0f;
    image_get_print_origin(dim, &ox, &oy);

    ASSERT_EQ_INT(0, mesh.enabled);
    ASSERT_NEAR(ox, mesh.x_min, 1e-5);
    ASSERT_NEAR(ox + 20.0f * DOT_PITCH_MM, mesh.x_max, 1e-5);
    ASSERT_NEAR(oy, mesh.y_min, 1e-5);
    ASSERT_NEAR(oy + 10.0f * DOT_PITCH_MM, mesh.y_max, 1e-5);
    ASSERT_NEAR(VIRTUAL_ZERO_PLANE_Z,
                leveling_get_surface_z(&mesh, mesh.x_min, mesh.y_min),
                1e-5);
    ASSERT_NEAR(VIRTUAL_ZERO_PLANE_Z,
                leveling_get_surface_z(&mesh, mesh.x_max, mesh.y_max),
                1e-5);
}

static float eval_tilted_plane(float x, float y, float xc, float yc) {
    return 10.0f + 0.01f * (x - xc) - 0.005f * (y - yc);
}

static void test_leveling_5point_exact_and_plane(void) {
    bed_mesh_t mesh;
    image_dim_t dim = {41, 41, 41, 41};
    leveling_init_flat(&mesh, dim);

    float xc = 0.0f;
    float yc = 0.0f;
    leveling_get_center(&mesh, &xc, &yc);

    float z_fl = eval_tilted_plane(mesh.x_min, mesh.y_min, xc, yc);
    float z_fr = eval_tilted_plane(mesh.x_max, mesh.y_min, xc, yc);
    float z_br = eval_tilted_plane(mesh.x_max, mesh.y_max, xc, yc);
    float z_bl = eval_tilted_plane(mesh.x_min, mesh.y_max, xc, yc);
    float z_c  = eval_tilted_plane(xc, yc, xc, yc);

    leveling_set_points(&mesh, z_fl, z_fr, z_br, z_bl, z_c);
    ASSERT_EQ_INT(1, mesh.enabled);
    ASSERT_TRUE(mesh.min_delta < 0.0f);
    ASSERT_TRUE(mesh.max_delta > 0.0f);

    /* Exact match at all 5 calibration points */
    ASSERT_NEAR(z_fl, leveling_get_surface_z(&mesh, mesh.x_min, mesh.y_min), 1e-4);
    ASSERT_NEAR(z_fr, leveling_get_surface_z(&mesh, mesh.x_max, mesh.y_min), 1e-4);
    ASSERT_NEAR(z_br, leveling_get_surface_z(&mesh, mesh.x_max, mesh.y_max), 1e-4);
    ASSERT_NEAR(z_bl, leveling_get_surface_z(&mesh, mesh.x_min, mesh.y_max), 1e-4);
    ASSERT_NEAR(z_c,  leveling_get_surface_z(&mesh, xc, yc), 1e-4);

    /* Interior points in each of the 4 triangles */
    float dx = mesh.x_max - mesh.x_min;
    float dy = mesh.y_max - mesh.y_min;
    float pts[4][2] = {
        {mesh.x_min + 0.50f * dx, mesh.y_min + 0.20f * dy}, /* Bottom */
        {mesh.x_min + 0.80f * dx, mesh.y_min + 0.50f * dy}, /* Right */
        {mesh.x_min + 0.50f * dx, mesh.y_min + 0.80f * dy}, /* Top */
        {mesh.x_min + 0.20f * dx, mesh.y_min + 0.50f * dy}  /* Left */
    };

    for (int i = 0; i < 4; i++) {
        float expected = eval_tilted_plane(pts[i][0], pts[i][1], xc, yc);
        float actual = leveling_get_surface_z(&mesh, pts[i][0], pts[i][1]);
        ASSERT_NEAR(expected, actual, 1e-4);
    }
}

static void test_leveling_pen_reference_shift(void) {
    bed_mesh_t mesh;
    image_dim_t dim = {21, 21, 21, 21};
    leveling_init_flat(&mesh, dim);

    float xc = 0.0f;
    float yc = 0.0f;
    leveling_get_center(&mesh, &xc, &yc);

    leveling_set_points(&mesh, 9.8f, 10.2f, 10.1f, 9.9f, 10.0f);
    float d_fl = mesh.delta_fl;
    float d_fr = mesh.delta_fr;
    float d_br = mesh.delta_br;
    float d_bl = mesh.delta_bl;

    leveling_set_pen_reference(&mesh, 10.5f);

    ASSERT_NEAR(d_fl, mesh.delta_fl, 1e-6);
    ASSERT_NEAR(d_fr, mesh.delta_fr, 1e-6);
    ASSERT_NEAR(d_br, mesh.delta_br, 1e-6);
    ASSERT_NEAR(d_bl, mesh.delta_bl, 1e-6);

    ASSERT_NEAR(10.3f, leveling_get_surface_z(&mesh, mesh.x_min, mesh.y_min), 1e-4);
    ASSERT_NEAR(10.7f, leveling_get_surface_z(&mesh, mesh.x_max, mesh.y_min), 1e-4);
    ASSERT_NEAR(10.6f, leveling_get_surface_z(&mesh, mesh.x_max, mesh.y_max), 1e-4);
    ASSERT_NEAR(10.4f, leveling_get_surface_z(&mesh, mesh.x_min, mesh.y_max), 1e-4);
    ASSERT_NEAR(10.5f, leveling_get_surface_z(&mesh, xc, yc), 1e-4);
}

/* --- Preview Tests --- */

static void test_preview_save_png_and_bmp_roundtrip(void) {
    const char *png_path = "/tmp/penplotter_ut_preview.png";
    const char *bmp_path = "/tmp/penplotter_ut_preview.bmp";

    ASSERT_EQ_INT(-1, preview_save_image(NULL, png_path));

    unsigned char buf[16 * 4] = {0};
    for (int y = 0; y < 4; y++) {
        for (int x = 0; x < 4; x++) {
            if (x < 2 && y < 2) {
                set_rgba_pixel(buf, 4, x, y, 255, 0, 0, 255);
            } else if (x >= 2 && y < 2) {
                set_rgba_pixel(buf, 4, x, y, 0, 255, 0, 255);
            } else if (x < 2 && y >= 2) {
                set_rgba_pixel(buf, 4, x, y, 0, 0, 255, 255);
            } else {
                set_rgba_pixel(buf, 4, x, y, 0, 0, 0, 255);
            }
        }
    }

    image_data_t img = make_rgba_image(4, 4, buf);
    image_dim_t dim = {4, 4, 4, 4};

    color_plan_t plan;
    ASSERT_EQ_INT(0, color_build_plan(&img, dim, COLOR_MODE_RGBK, &plan));

    ASSERT_EQ_INT(0, preview_save_image(&plan, png_path));
    ASSERT_EQ_INT(0, preview_save_image(&plan, bmp_path));

    /* Verify PNG magic bytes */
    FILE *fp_png = fopen(png_path, "rb");
    ASSERT_NOT_NULL(fp_png);
    unsigned char png_hdr[4] = {0};
    ASSERT_EQ_INT(4, fread(png_hdr, 1, 4, fp_png));
    fclose(fp_png);
    ASSERT_EQ_INT(0x89, png_hdr[0]);
    ASSERT_EQ_INT('P', png_hdr[1]);
    ASSERT_EQ_INT('N', png_hdr[2]);
    ASSERT_EQ_INT('G', png_hdr[3]);

    /* Verify BMP magic bytes */
    FILE *fp_bmp = fopen(bmp_path, "rb");
    ASSERT_NOT_NULL(fp_bmp);
    unsigned char bmp_hdr[2] = {0};
    ASSERT_EQ_INT(2, fread(bmp_hdr, 1, 2, fp_bmp));
    fclose(fp_bmp);
    ASSERT_EQ_INT('B', bmp_hdr[0]);
    ASSERT_EQ_INT('M', bmp_hdr[1]);

    /* Reload both via stb_image and confirm pixel dimensions */
    image_data_t loaded_png;
    ASSERT_EQ_INT(0, image_load(png_path, &loaded_png));
    ASSERT_EQ_INT(4 * PREVIEW_CELL_PX, loaded_png.width);
    ASSERT_EQ_INT(4 * PREVIEW_CELL_PX, loaded_png.height);
    image_free(&loaded_png);

    image_data_t loaded_bmp;
    ASSERT_EQ_INT(0, image_load(bmp_path, &loaded_bmp));
    ASSERT_EQ_INT(4 * PREVIEW_CELL_PX, loaded_bmp.width);
    ASSERT_EQ_INT(4 * PREVIEW_CELL_PX, loaded_bmp.height);
    image_free(&loaded_bmp);

    remove(png_path);
    remove(bmp_path);
    color_free_plan(&plan);
}

/* --- UI CLI Parsing Tests --- */

static void test_ui_parse_live_and_options(void) {
    cli_args_t args;

    char *argv3[] = {"plotter", "/dev/ttyUSB0", "art.png", "-0.10"};
    ASSERT_EQ_INT(0, ui_parse_args(4, argv3, &args));
    ASSERT_EQ_STR("/dev/ttyUSB0", args.serial_port);
    ASSERT_EQ_STR("art.png", args.image_filename);
    ASSERT_NEAR(-0.10, args.z_offset, 1e-4);
    ASSERT_EQ_INT(COLOR_MODE_MONO, args.color_mode);
    ASSERT_EQ_INT(0, args.dry_run);
    ASSERT_EQ_INT(0, args.skip_leveling);
    ASSERT_NULL(args.preview_path);

    char *argv4[] = {
        "plotter", "/dev/ttyACM0", "art.png", "0.15", "cmyk",
        "--no-leveling", "--preview", "check.png"
    };
    ASSERT_EQ_INT(0, ui_parse_args(8, argv4, &args));
    ASSERT_EQ_STR("/dev/ttyACM0", args.serial_port);
    ASSERT_EQ_STR("art.png", args.image_filename);
    ASSERT_NEAR(0.15, args.z_offset, 1e-4);
    ASSERT_EQ_INT(COLOR_MODE_CMYK, args.color_mode);
    ASSERT_EQ_INT(0, args.dry_run);
    ASSERT_EQ_INT(1, args.skip_leveling);
    ASSERT_EQ_STR("check.png", args.preview_path);
}

static void test_ui_parse_dry_run_and_help(void) {
    cli_args_t args;

    char *argv_dry[] = {
        "plotter", "--dry-run", "img.png", "rgbk", "--preview", "out.bmp"
    };
    ASSERT_EQ_INT(0, ui_parse_args(6, argv_dry, &args));
    ASSERT_EQ_INT(1, args.dry_run);
    ASSERT_EQ_STR("img.png", args.image_filename);
    ASSERT_EQ_INT(COLOR_MODE_RGBK, args.color_mode);
    ASSERT_EQ_STR("out.bmp", args.preview_path);
    ASSERT_NULL(args.serial_port);

    char *argv_help[] = {"plotter", "-h"};
    ASSERT_EQ_INT(1, ui_parse_args(2, argv_help, &args));
}

static void test_ui_parse_errors(void) {
    cli_args_t args;

    char *bad_z_hi[] = {"plotter", "/dev/ttyUSB0", "a.png", "2.5"};
    ASSERT_EQ_INT(-1, ui_parse_args(4, bad_z_hi, &args));

    char *bad_z_lo[] = {"plotter", "/dev/ttyUSB0", "a.png", "-2.5"};
    ASSERT_EQ_INT(-1, ui_parse_args(4, bad_z_lo, &args));

    char *bad_z_str[] = {"plotter", "/dev/ttyUSB0", "a.png", "abc"};
    ASSERT_EQ_INT(-1, ui_parse_args(4, bad_z_str, &args));

    char *bad_mode[] = {"plotter", "/dev/ttyUSB0", "a.png", "0.0", "hsv"};
    ASSERT_EQ_INT(-1, ui_parse_args(5, bad_mode, &args));

    char *bad_flag[] = {"plotter", "--invalid"};
    ASSERT_EQ_INT(-1, ui_parse_args(2, bad_flag, &args));

    char *bad_prev[] = {"plotter", "--dry-run", "a.png", "--preview"};
    ASSERT_EQ_INT(-1, ui_parse_args(4, bad_prev, &args));

    char *too_many[] = {"plotter", "p", "img", "0.0", "mono", "extra"};
    ASSERT_EQ_INT(-1, ui_parse_args(6, too_many, &args));
}

/* --- Wizard Session Tests --- */

static void test_wizard_session_init(void) {
    wizard_session_t session;
    wizard_session_init(&session);

    ASSERT_EQ_STR(".", session.browse_dir);
    ASSERT_EQ_INT(0, session.has_previous);
    ASSERT_EQ_INT(COLOR_MODE_MONO, session.args.color_mode);
    ASSERT_NEAR(-0.10, session.args.z_offset, 1e-4);
}

/* --- Multi-Stage Job State & Alignment Tests --- */

static void test_job_state_save_load_roundtrip(void) {
    const char *job_path = "/tmp/penplotter_ut_state.plotjob";

    unsigned char buf[16 * 4] = {0};
    for (int y = 0; y < 4; y++) {
        for (int x = 0; x < 4; x++) {
            if (x < 2 && y < 2) {
                set_rgba_pixel(buf, 4, x, y, 255, 255, 0, 255);
            } else if (x >= 2 && y < 2) {
                set_rgba_pixel(buf, 4, x, y, 255, 0, 255, 255);
            } else if (x < 2 && y >= 2) {
                set_rgba_pixel(buf, 4, x, y, 0, 255, 255, 255);
            } else {
                set_rgba_pixel(buf, 4, x, y, 0, 0, 0, 255);
            }
        }
    }

    image_data_t img = make_rgba_image(4, 4, buf);
    image_dim_t dim = {4, 4, 4, 4};
    color_plan_t plan;
    ASSERT_EQ_INT(0, color_build_plan(&img, dim, COLOR_MODE_CMYK, &plan));

    job_state_t state;
    job_state_init(&state, "artwork/painting.png", "/dev/ttyUSB0", -0.15f, &plan);
    state.pass_status[0] = PASS_STATUS_DONE;
    state.pass_seconds[0] = 12.5;
    state.completed_dots = 4;
    state.completed_seconds = 12.5;
    leveling_set_points(&state.mesh, 9.8f, 10.2f, 10.1f, 9.9f, 10.0f);

    ASSERT_EQ_INT(0, job_state_save(job_path, &state));

    job_state_t loaded;
    ASSERT_EQ_INT(0, job_state_load(job_path, &loaded));
    ASSERT_EQ_INT(JOB_STATE_VERSION, loaded.version);
    ASSERT_EQ_STR("artwork/painting.png", loaded.image_path);
    ASSERT_EQ_STR("/dev/ttyUSB0", loaded.serial_port);
    ASSERT_EQ_INT(COLOR_MODE_CMYK, loaded.color_mode);
    ASSERT_NEAR(-0.15, loaded.z_offset, 1e-4);
    ASSERT_EQ_INT(4, loaded.target_width);
    ASSERT_EQ_INT(4, loaded.target_height);
    ASSERT_EQ_INT(4, loaded.pass_count);
    ASSERT_EQ_INT(PASS_STATUS_DONE, loaded.pass_status[0]);
    ASSERT_EQ_INT(PASS_STATUS_PENDING, loaded.pass_status[1]);
    ASSERT_EQ_INT(PASS_STATUS_PENDING, loaded.pass_status[2]);
    ASSERT_EQ_INT(PASS_STATUS_PENDING, loaded.pass_status[3]);
    ASSERT_NEAR(12.5, loaded.pass_seconds[0], 1e-3);
    ASSERT_NEAR(0.0, loaded.pass_seconds[1], 1e-3);
    ASSERT_EQ_INT(4, loaded.completed_dots);
    ASSERT_NEAR(12.5, loaded.completed_seconds, 1e-3);
    ASSERT_EQ_INT(1, loaded.mesh.enabled);
    ASSERT_NEAR(10.0f, loaded.mesh.z_pen_ref, 1e-4);
    ASSERT_NEAR(-0.2f, loaded.mesh.delta_fl, 1e-4);

    ASSERT_EQ_INT(0, job_state_validate_plan(&loaded, &plan));

    color_plan_t mismatch_plan;
    image_dim_t dim_other = {4, 4, 8, 8};
    mismatch_plan = plan;
    mismatch_plan.dim = dim_other;
    ASSERT_EQ_INT(-1, job_state_validate_plan(&loaded, &mismatch_plan));

    remove(job_path);
    color_free_plan(&plan);
}

static void test_job_state_pass_selection_and_default_path(void) {
    char job_name[128];
    ASSERT_EQ_INT(0, job_state_default_path("/home/user/art/starry_night.png", job_name, sizeof(job_name)));
    ASSERT_EQ_STR("starry_night.plotjob", job_name);
    ASSERT_EQ_INT(0, job_state_default_path("wave", job_name, sizeof(job_name)));
    ASSERT_EQ_STR("wave.plotjob", job_name);

    unsigned char buf[16 * 4] = {0};
    for (int y = 0; y < 4; y++) {
        for (int x = 0; x < 4; x++) {
            /* Only YELLOW and BLACK dots; MAGENTA and CYAN are empty */
            if (x < 2) {
                set_rgba_pixel(buf, 4, x, y, 255, 255, 0, 255);
            } else {
                set_rgba_pixel(buf, 4, x, y, 0, 0, 0, 255);
            }
        }
    }
    image_data_t img = make_rgba_image(4, 4, buf);
    image_dim_t dim = {4, 4, 4, 4};
    color_plan_t plan;
    ASSERT_EQ_INT(0, color_build_plan(&img, dim, COLOR_MODE_CMYK, &plan));

    job_state_t state;
    job_state_init(&state, "wave.png", "/dev/ttyUSB0", -0.10f, &plan);
    ASSERT_EQ_INT(PASS_STATUS_PENDING, state.pass_status[0]);
    ASSERT_EQ_INT(PASS_STATUS_EMPTY, state.pass_status[1]);
    ASSERT_EQ_INT(PASS_STATUS_EMPTY, state.pass_status[2]);
    ASSERT_EQ_INT(PASS_STATUS_PENDING, state.pass_status[3]);
    ASSERT_EQ_INT(2, job_state_count_remaining(&state, &plan));
    ASSERT_EQ_INT(0, job_state_next_pending_pass(&state, &plan));

    state.pass_status[0] = PASS_STATUS_DONE;
    ASSERT_EQ_INT(1, job_state_count_remaining(&state, &plan));
    ASSERT_EQ_INT(3, job_state_next_pending_pass(&state, &plan));

    int idx = -1;
    ASSERT_EQ_INT(0, job_state_resolve_pass_spec("next", &plan, &state, &idx));
    ASSERT_EQ_INT(3, idx);
    ASSERT_EQ_INT(0, job_state_resolve_pass_spec("4", &plan, &state, &idx));
    ASSERT_EQ_INT(3, idx);
    ASSERT_EQ_INT(0, job_state_resolve_pass_spec("black", &plan, &state, &idx));
    ASSERT_EQ_INT(3, idx);
    ASSERT_EQ_INT(-1, job_state_resolve_pass_spec("magenta", &plan, &state, &idx)); /* empty pass */
    ASSERT_EQ_INT(-1, job_state_resolve_pass_spec("9", &plan, &state, &idx));

    state.pass_status[3] = PASS_STATUS_DONE;
    ASSERT_EQ_INT(0, job_state_count_remaining(&state, &plan));
    ASSERT_EQ_INT(-1, job_state_next_pending_pass(&state, &plan));

    color_free_plan(&plan);
}

static void test_plotter_find_alignment_points(void) {
    unsigned char buf[16 * 4];
    memset(buf, 255, sizeof(buf));
    /* Place two YELLOW dots at (1, 2) and (3, 0) */
    set_rgba_pixel(buf, 4, 1, 2, 255, 255, 0, 255);
    set_rgba_pixel(buf, 4, 3, 0, 255, 255, 0, 255);
    /* Place a BLACK dot at (0, 3) */
    set_rgba_pixel(buf, 4, 0, 3, 0, 0, 0, 255);

    image_data_t img = make_rgba_image(4, 4, buf);
    image_dim_t dim = {4, 4, 4, 4};
    color_plan_t plan;
    ASSERT_EQ_INT(0, color_build_plan(&img, dim, COLOR_MODE_CMYK, &plan));

    job_state_t state;
    job_state_init(&state, "dots.png", "/dev/ttyUSB0", -0.10f, &plan);

    float ox = 0.0f;
    float oy = 0.0f;
    image_get_print_origin(dim, &ox, &oy);

    /* Before any pass is DONE -> corner fallback */
    alignment_point_t pts[2];
    ASSERT_EQ_INT(0, plotter_find_alignment_points(&plan, &state, pts));
    ASSERT_EQ_INT(0, pts[0].is_printed_dot);
    ASSERT_EQ_INT(0, pts[1].is_printed_dot);
    ASSERT_NEAR(ox, pts[0].phys_x, 1e-4);
    ASSERT_NEAR(oy, pts[0].phys_y, 1e-4);
    ASSERT_NEAR(ox + 3.0f * DOT_PITCH_MM, pts[1].phys_x, 1e-4);
    ASSERT_NEAR(oy + 3.0f * DOT_PITCH_MM, pts[1].phys_y, 1e-4);

    /* Mark YELLOW (pass 0) DONE -> selects the 2 printed yellow dots */
    state.pass_status[0] = PASS_STATUS_DONE;
    ASSERT_EQ_INT(0, plotter_find_alignment_points(&plan, &state, pts));
    ASSERT_EQ_INT(1, pts[0].is_printed_dot);
    ASSERT_EQ_INT(1, pts[1].is_printed_dot);
    ASSERT_EQ_INT(PEN_YELLOW, pts[0].pen);
    ASSERT_EQ_INT(PEN_YELLOW, pts[1].pen);
    ASSERT_NEAR(ox + 1.0f * DOT_PITCH_MM, pts[0].phys_x, 1e-4);
    ASSERT_NEAR(oy + 1.0f * DOT_PITCH_MM, pts[0].phys_y, 1e-4);
    ASSERT_NEAR(ox + 3.0f * DOT_PITCH_MM, pts[1].phys_x, 1e-4);
    ASSERT_NEAR(oy + 3.0f * DOT_PITCH_MM, pts[1].phys_y, 1e-4);

    color_free_plan(&plan);
}

static void test_ui_parse_staged_and_resume_args(void) {
    cli_args_t args;

    char *argv_job[] = {
        "plotter", "/dev/ttyUSB0", "art.png", "-0.10", "cmyk",
        "--job", "art.plotjob", "--pass", "1"
    };
    ASSERT_EQ_INT(0, ui_parse_args(9, argv_job, &args));
    ASSERT_EQ_STR("art.plotjob", args.job_file);
    ASSERT_EQ_INT(0, args.resume_job);
    ASSERT_EQ_INT(PASS_SELECT_SPECIFIC, args.pass_select);
    ASSERT_EQ_STR("1", args.pass_spec);

    char *argv_res_def[] = {"plotter", "--resume", "art.plotjob"};
    ASSERT_EQ_INT(0, ui_parse_args(3, argv_res_def, &args));
    ASSERT_EQ_INT(1, args.resume_job);
    ASSERT_EQ_STR("art.plotjob", args.job_file);
    ASSERT_EQ_INT(PASS_SELECT_NEXT, args.pass_select);
    ASSERT_EQ_INT(1, args.run_alignment_check);
    ASSERT_EQ_INT(0, args.alignment_explicit);
    ASSERT_EQ_INT(0, args.leveling_explicit);

    char *argv_res_ovr[] = {
        "plotter", "--resume", "art.plotjob",
        "--pass", "magenta", "--port", "/dev/ttyACM0",
        "--z-offset", "-0.20", "--center-touch", "--no-align"
    };
    ASSERT_EQ_INT(0, ui_parse_args(11, argv_res_ovr, &args));
    ASSERT_EQ_INT(1, args.resume_job);
    ASSERT_EQ_INT(PASS_SELECT_SPECIFIC, args.pass_select);
    ASSERT_EQ_STR("magenta", args.pass_spec);
    ASSERT_EQ_INT(1, args.has_port_override);
    ASSERT_EQ_STR("/dev/ttyACM0", args.serial_port);
    ASSERT_EQ_INT(1, args.has_z_offset_override);
    ASSERT_NEAR(-0.20, args.z_offset, 1e-4);
    ASSERT_EQ_INT(LEVELING_MODE_CENTER_ONLY, args.leveling_mode);
    ASSERT_EQ_INT(1, args.leveling_explicit);
    ASSERT_EQ_INT(0, args.run_alignment_check);
    ASSERT_EQ_INT(1, args.alignment_explicit);
}

static void test_plotter_compute_approach_z(void) {
    ASSERT_NEAR(11.00, plotter_compute_approach_z(10.00f), 1e-4);
    ASSERT_NEAR(12.00, plotter_compute_approach_z(11.50f), 1e-4);
    ASSERT_NEAR(12.00, plotter_compute_approach_z(12.00f), 1e-4);
    ASSERT_NEAR(9.00,  plotter_compute_approach_z(8.00f),  1e-4);
}

static void test_serial_drain_rx_prevents_ok_desync(void) {
    int sv[2] = {-1, -1};
    ASSERT_EQ_INT(0, socketpair(AF_UNIX, SOCK_STREAM, 0, sv));

    serial_conn_t conn;
    conn.fd = sv[0];
    conn.logfile = NULL;

    const char *stale = "start\necho:Marlin\nok\n";
    ssize_t stale_len = (ssize_t)strlen(stale);
    ASSERT_EQ_INT(stale_len, write(sv[1], stale, (size_t)stale_len));

    int drained = serial_drain_rx(&conn, 50);
    ASSERT_EQ_INT(stale_len, drained);
    ASSERT_EQ_INT(0, serial_drain_rx(&conn, 20));

    const char *fresh_ok = "ok\n";
    ASSERT_EQ_INT((ssize_t)strlen(fresh_ok), write(sv[1], fresh_ok, strlen(fresh_ok)));
    ASSERT_EQ_INT(0, serial_send_gcode(&conn, "G90"));

    char tx_buf[16] = {0};
    ssize_t tx_n = read(sv[1], tx_buf, sizeof(tx_buf) - 1);
    ASSERT_EQ_INT(4, tx_n);
    ASSERT_EQ_STR("G90\n", tx_buf);
    ASSERT_EQ_INT(0, serial_drain_rx(&conn, 20));

    close(sv[0]);
    close(sv[1]);
}

static void test_ui_format_duration(void) {
    char buf[32];

    ui_format_duration(0, buf, sizeof(buf));
    ASSERT_EQ_STR("00:00", buf);

    ui_format_duration(-15, buf, sizeof(buf));
    ASSERT_EQ_STR("00:00", buf);

    ui_format_duration(65, buf, sizeof(buf));
    ASSERT_EQ_STR("01:05", buf);

    ui_format_duration(3599, buf, sizeof(buf));
    ASSERT_EQ_STR("59:59", buf);

    ui_format_duration(3661, buf, sizeof(buf));
    ASSERT_EQ_STR("01:01:01", buf);
}

static void test_ui_eta_snapshot_multistage(void) {
    double base = ui_baseline_sec_per_dot();
    ASSERT_TRUE(base > 0.0);
    ASSERT_NEAR(base, ui_estimate_sec_per_dot(0, 0.0), 1e-6);
    ASSERT_NEAR(base, ui_estimate_sec_per_dot(5, 0.2), 1e-6);

    /* Blend at 5 dots: 50% baseline + 50% empirical (2.0 s/dot) */
    ASSERT_NEAR(0.5 * base + 0.5 * 2.0, ui_estimate_sec_per_dot(5, 10.0), 1e-6);

    /* Pure empirical at >= 10 dots */
    ASSERT_NEAR(2.0, ui_estimate_sec_per_dot(20, 40.0), 1e-6);

    /* Multi-stage snapshot: Pass 0 DONE (actual 100s), Pass 1 ACTIVE (20/50 dots in 40s),
       Pass 2 PENDING (30 dots), Pass 3 EMPTY (0 dots). */
    progress_state_t st;
    memset(&st, 0, sizeof(st));
    st.active_pass_index = 2;
    st.total_active_passes = 3;
    st.current_pen = PEN_MAGENTA;
    st.pass_dots_done = 20;
    st.pass_dots_total = 50;
    st.completed_dots = 50;
    st.job_total_dots = 130;
    st.completed_seconds = 100.0;
    st.current_pass_elapsed = 40.0;
    st.current_pass_index = 1;
    st.pass_count = 4;
    st.pass_order[0] = PEN_YELLOW;
    st.pass_order[1] = PEN_MAGENTA;
    st.pass_order[2] = PEN_CYAN;
    st.pass_order[3] = PEN_BLACK;
    st.pass_dots[0] = 50;
    st.pass_dots[1] = 50;
    st.pass_dots[2] = 30;
    st.pass_dots[3] = 0;
    st.pass_status[0] = PASS_STATUS_DONE;
    st.pass_status[1] = PASS_STATUS_PENDING;
    st.pass_status[2] = PASS_STATUS_PENDING;
    st.pass_status[3] = PASS_STATUS_EMPTY;
    st.pass_seconds[0] = 100.0;

    eta_snapshot_t eta;
    ui_compute_eta_snapshot(&st, &eta);

    /* Empirical rate: (100 + 40) / (50 + 20) = 2.0 s/dot */
    ASSERT_NEAR(2.0, eta.sec_per_dot, 1e-6);
    ASSERT_EQ_INT(40, eta.stage_elapsed_sec);
    ASSERT_EQ_INT(60, eta.stage_remaining_sec);
    ASSERT_EQ_INT(100, eta.stage_total_est_sec);
    ASSERT_EQ_INT(eta.stage_elapsed_sec + eta.stage_remaining_sec, eta.stage_total_est_sec);

    ASSERT_EQ_INT(140, eta.total_elapsed_sec);
    ASSERT_EQ_INT(120, eta.total_remaining_sec);
    ASSERT_EQ_INT(260, eta.total_est_sec);
    ASSERT_EQ_INT(eta.total_elapsed_sec + eta.total_remaining_sec, eta.total_est_sec);

    ASSERT_EQ_INT(100, eta.pass_est_sec[0]);
    ASSERT_EQ_INT(0, eta.pass_remaining_sec[0]);
    ASSERT_EQ_INT(100, eta.pass_est_sec[1]);
    ASSERT_EQ_INT(60, eta.pass_remaining_sec[1]);
    ASSERT_EQ_INT(60, eta.pass_est_sec[2]);
    ASSERT_EQ_INT(60, eta.pass_remaining_sec[2]);
    ASSERT_EQ_INT(0, eta.pass_est_sec[3]);
    ASSERT_EQ_INT(0, eta.pass_remaining_sec[3]);

    int sum_rem = eta.pass_remaining_sec[0] + eta.pass_remaining_sec[1] +
                  eta.pass_remaining_sec[2] + eta.pass_remaining_sec[3];
    ASSERT_EQ_INT(sum_rem, eta.total_remaining_sec);
}

static void test_serial_m211_parse_and_bounds_check(void) {
    float max_x = 0.0f;
    float max_y = 0.0f;

    ASSERT_EQ_INT(0, serial_parse_m211_max(
        "echo:Soft endstops: On   Min: X0.00 Y0.00 Z0.00   Max: X220.00 Y220.00 Z250.00\n",
        &max_x, &max_y));
    ASSERT_NEAR(220.0f, max_x, 1e-4);
    ASSERT_NEAR(220.0f, max_y, 1e-4);

    ASSERT_EQ_INT(0, serial_parse_m211_max(
        "echo:Soft endstops: Off  Min: X0.00 Y0.00 Z0.00  Max: X235.50 Y230.25 Z250.00\r\n",
        &max_x, &max_y));
    ASSERT_NEAR(235.50f, max_x, 1e-4);
    ASSERT_NEAR(230.25f, max_y, 1e-4);

    ASSERT_EQ_INT(-1, serial_parse_m211_max("echo:Unknown command: \"M211\"\n", &max_x, &max_y));
    ASSERT_EQ_INT(-1, serial_parse_m211_max("ok\n", &max_x, &max_y));

    int sv[2] = {-1, -1};
    ASSERT_EQ_INT(0, socketpair(AF_UNIX, SOCK_STREAM, 0, sv));

    serial_conn_t conn;
    conn.fd = sv[0];
    conn.logfile = NULL;

    const char *m211_reply =
        "echo:Soft endstops: On   Min: X0.00 Y0.00 Z0.00   Max: X220.00 Y220.00 Z250.00\nok\n";
    char tx_buf[16];

    /* 138x185 (max DIN A5 printable) -> X<=204, Y<=219: fits 220x220 */
    image_dim_t fit_dim = {MAX_PRINT_WIDTH_MM, MAX_PRINT_HEIGHT_MM, MAX_PRINT_WIDTH_MM, MAX_PRINT_HEIGHT_MM};
    ASSERT_EQ_INT((ssize_t)strlen(m211_reply), write(sv[1], m211_reply, strlen(m211_reply)));
    ASSERT_EQ_INT(0, plotter_check_firmware_bounds(&conn, fit_dim));
    ASSERT_EQ_INT(5, read(sv[1], tx_buf, sizeof(tx_buf)));

    /* 145x195 -> Y=35+194=229 > 220: must fail */
    image_dim_t over_dim = {145, 195, 145, 195};
    ASSERT_EQ_INT((ssize_t)strlen(m211_reply), write(sv[1], m211_reply, strlen(m211_reply)));
    ASSERT_EQ_INT(-1, plotter_check_firmware_bounds(&conn, over_dim));
    ASSERT_EQ_INT(5, read(sv[1], tx_buf, sizeof(tx_buf)));

    /* Unsupported M211 -> graceful pass */
    const char *unknown_reply = "echo:Unknown command: \"M211\"\nok\n";
    ASSERT_EQ_INT((ssize_t)strlen(unknown_reply), write(sv[1], unknown_reply, strlen(unknown_reply)));
    ASSERT_EQ_INT(0, plotter_check_firmware_bounds(&conn, over_dim));
    ASSERT_EQ_INT(5, read(sv[1], tx_buf, sizeof(tx_buf)));

    close(sv[0]);
    close(sv[1]);
}

static void test_plotter_z_motion_limits_and_prelift(void) {
    /* Safe default Z-lift and pre-lift smoothing constants */
    ASSERT_TRUE(TOOL_LIFT_HEIGHT >= 1.0f);
    ASSERT_TRUE(PRELIFT_MIN_DELTA_MM >= 0.02f);

    /* Pre-lift smoothing: suppress 0.00 mm rounding duplicates & sub-threshold micro-lifts */
    ASSERT_EQ_INT(0, plotter_should_prelift(10.776f, 10.783f)); /* both round to 10.78 */
    ASSERT_EQ_INT(0, plotter_should_prelift(10.75f, 10.76f));   /* +0.01 mm < 0.05 mm */
    ASSERT_EQ_INT(0, plotter_should_prelift(10.75f, 10.79f));   /* +0.04 mm < 0.05 mm */
    ASSERT_EQ_INT(1, plotter_should_prelift(10.75f, 10.80f));   /* +0.05 mm >= 0.05 mm */
    ASSERT_EQ_INT(1, plotter_should_prelift(10.75f, 10.92f));   /* +0.17 mm >= 0.05 mm */
    ASSERT_EQ_INT(0, plotter_should_prelift(10.85f, 10.70f));   /* downhill */

    /* M201 / M205 G-code transmission */
    int sv[2] = {-1, -1};
    ASSERT_EQ_INT(0, socketpair(AF_UNIX, SOCK_STREAM, 0, sv));

    serial_conn_t conn;
    conn.fd = sv[0];
    conn.logfile = NULL;

    const char *replies = "ok\nok\n";
    ASSERT_EQ_INT((ssize_t)strlen(replies), write(sv[1], replies, strlen(replies)));
    ASSERT_EQ_INT(0, plotter_apply_z_motion_limits(&conn));

    char tx_buf[64] = {0};
    ssize_t tx_n = read(sv[1], tx_buf, sizeof(tx_buf) - 1);
    ASSERT_TRUE(tx_n > 0);
    ASSERT_EQ_STR("M201 Z40\nM205 Z0.20\n", tx_buf);

    /* Graceful handling if firmware ignores M205 with echo:Unknown command + ok */
    const char *compat_replies = "ok\necho:Unknown command: \"M205\"\nok\n";
    ASSERT_EQ_INT((ssize_t)strlen(compat_replies),
                  write(sv[1], compat_replies, strlen(compat_replies)));
    ASSERT_EQ_INT(0, plotter_apply_z_motion_limits(&conn));

    close(sv[0]);
    close(sv[1]);
}

int main(void) {
    printf("=== Pen Plotter Unit Tests ===\n");

    RUN_TEST(test_image_scaling_fits_1to1);
    RUN_TEST(test_image_scaling_width_limited);
    RUN_TEST(test_image_scaling_height_limited);
    RUN_TEST(test_image_a5_geometry_and_centering);
    RUN_TEST(test_image_sample_alpha_compositing);
    RUN_TEST(test_image_load_missing_file);

    RUN_TEST(test_color_parse_mode);
    RUN_TEST(test_color_names);
    RUN_TEST(test_color_classify_modes);
    RUN_TEST(test_color_build_plan_cmyk_and_empty);

    RUN_TEST(test_leveling_flat_fallback);
    RUN_TEST(test_leveling_5point_exact_and_plane);
    RUN_TEST(test_leveling_pen_reference_shift);

    RUN_TEST(test_preview_save_png_and_bmp_roundtrip);

    RUN_TEST(test_ui_parse_live_and_options);
    RUN_TEST(test_ui_parse_dry_run_and_help);
    RUN_TEST(test_ui_parse_errors);

    RUN_TEST(test_wizard_session_init);

    RUN_TEST(test_job_state_save_load_roundtrip);
    RUN_TEST(test_job_state_pass_selection_and_default_path);
    RUN_TEST(test_plotter_find_alignment_points);
    RUN_TEST(test_ui_parse_staged_and_resume_args);
    RUN_TEST(test_plotter_compute_approach_z);
    RUN_TEST(test_serial_drain_rx_prevents_ok_desync);
    RUN_TEST(test_ui_format_duration);
    RUN_TEST(test_ui_eta_snapshot_multistage);
    RUN_TEST(test_serial_m211_parse_and_bounds_check);
    RUN_TEST(test_plotter_z_motion_limits_and_prelift);

    TEST_SUMMARY();
}
