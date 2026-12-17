#include "color.h"
#include "config.h"
#include "image.h"
#include "plotter.h"
#include "preview.h"
#include "serial.h"
#include "ui.h"
#include "wizard.h"

#include <stdio.h>
#include <string.h>

/**
 * @file main.c
 * @brief Application entry point: guided interactive loop or CLI argument parsing and job execution.
 */

static int run_job(const cli_args_t *args) {
    image_data_t img;
    if (image_load(args->image_filename, &img) != 0) {
        printf("Image error: Could not load '%s'.\n", args->image_filename);
        return 1;
    }

    printf("Original image '%s' loaded: %dx%d pixels (%d source channels)\n",
           args->image_filename, img.width, img.height, img.channels);

    image_dim_t dim = image_calculate_scaling(img.width, img.height);

    color_plan_t plan;
    if (color_build_plan(&img, dim, args->color_mode, &plan) != 0) {
        fprintf(stderr, "Error: Failed to allocate color separation plan.\n");
        image_free(&img);
        return 1;
    }

    // Raw source buffer is no longer needed once the target grid is classified
    image_free(&img);

    ui_print_color_plan(&plan);

    if (args->preview_path != NULL) {
        if (preview_save_image(&plan, args->preview_path) != 0) {
            fprintf(stderr, "Error: Could not write preview image to '%s'.\n", args->preview_path);
            color_free_plan(&plan);
            return 1;
        }
        if (!args->dry_run) {
            printf("Preview image saved to '%s'.\n", args->preview_path);
        }
    }

    if (args->dry_run) {
        ui_print_dry_run_summary(&plan, args->preview_path);
        color_free_plan(&plan);
        return 0;
    }

    if (plan.total_dots == 0) {
        printf("Nothing to plot: image contains 0 printable dots in %s mode. Exiting.\n",
               color_mode_name(args->color_mode));
        color_free_plan(&plan);
        return 0;
    }

    serial_conn_t conn;
    if (serial_open(&conn, args->serial_port, PLOTTER_LOG_FILENAME) != 0) {
        color_free_plan(&plan);
        return 1;
    }

    int status = plotter_run_job(&conn, &plan, args->z_offset, args->skip_leveling);

    serial_close(&conn);
    color_free_plan(&plan);

    return (status == 0) ? 0 : 1;
}

int main(int argc, char *argv[]) {
    int start_wizard = (argc == 1) ||
                       (argc == 2 && (strcmp(argv[1], "-i") == 0 ||
                                      strcmp(argv[1], "--interactive") == 0 ||
                                      strcmp(argv[1], "--wizard") == 0));

    if (start_wizard) {
        wizard_session_t session;
        wizard_session_init(&session);
        wizard_print_welcome();

        while (wizard_prompt_job(&session) == 0) {
            int st = run_job(&session.args);
            wizard_finish_job(st, &session.args);
        }

        printf("Goodbye!\n");
        return 0;
    }

    cli_args_t args;
    int parse_rc = ui_parse_args(argc, argv, &args);
    if (parse_rc != 0) {
        return (parse_rc > 0) ? 0 : 1;
    }

    return run_job(&args);
}
