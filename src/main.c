#include "color.h"
#include "config.h"
#include "image.h"
#include "plotter.h"
#include "serial.h"
#include "ui.h"

#include <stdio.h>

/**
 * @file main.c
 * @brief Application entry point coordinating CLI parsing, image/color analysis, UART setup, and plotting.
 */

int main(int argc, char *argv[]) {
    cli_args_t args;
    int parse_rc = ui_parse_args(argc, argv, &args);
    if (parse_rc != 0) {
        return (parse_rc > 0) ? 0 : 1;
    }

    image_data_t img;
    if (image_load(args.image_filename, &img) != 0) {
        printf("Image error: Could not load '%s'.\n", args.image_filename);
        return 1;
    }

    printf("Original image '%s' loaded: %dx%d pixels (%d source channels)\n",
           args.image_filename, img.width, img.height, img.channels);

    image_dim_t dim = image_calculate_scaling(img.width, img.height);

    color_plan_t plan;
    if (color_build_plan(&img, dim, args.color_mode, &plan) != 0) {
        fprintf(stderr, "Error: Failed to allocate color separation plan.\n");
        image_free(&img);
        return 1;
    }

    // Raw source buffer is no longer needed once the target grid is classified
    image_free(&img);

    ui_print_color_plan(&plan);

    if (plan.total_dots == 0) {
        printf("Nothing to plot: image contains 0 printable dots in %s mode. Exiting.\n",
               color_mode_name(args.color_mode));
        color_free_plan(&plan);
        return 0;
    }

    serial_conn_t conn;
    if (serial_open(&conn, args.serial_port, PLOTTER_LOG_FILENAME) != 0) {
        color_free_plan(&plan);
        return 1;
    }

    int status = plotter_run_job(&conn, &plan, args.z_offset);

    serial_close(&conn);
    color_free_plan(&plan);

    return (status == 0) ? 0 : 1;
}
