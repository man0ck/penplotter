#include "color.h"
#include "config.h"
#include "image.h"
#include "job_state.h"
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

static void copy_port_to_state(job_state_t *state, const char *port) {
    if (port == NULL) {
        return;
    }
    size_t len = strlen(port);
    if (len >= sizeof(state->serial_port)) {
        len = sizeof(state->serial_port) - 1;
    }
    memcpy(state->serial_port, port, len);
    state->serial_port[len] = '\0';
}

static int run_resumed_job(const cli_args_t *args) {
    job_state_t state;
    if (job_state_load(args->job_file, &state) != 0) {
        fprintf(stderr, "Error: Could not load saved job file '%s'.\n", args->job_file);
        return 1;
    }

    image_data_t img;
    if (image_load(state.image_path, &img) != 0) {
        printf("Image error: Could not load '%s' referenced by '%s'.\n",
               state.image_path, args->job_file);
        return 1;
    }

    printf("Original image '%s' loaded: %dx%d pixels (%d source channels)\n",
           state.image_path, img.width, img.height, img.channels);

    image_dim_t dim = image_calculate_scaling(img.width, img.height);

    color_plan_t plan;
    if (color_build_plan(&img, dim, state.color_mode, &plan) != 0) {
        fprintf(stderr, "Error: Failed to allocate color separation plan.\n");
        image_free(&img);
        return 1;
    }

    image_free(&img);

    if (job_state_validate_plan(&state, &plan) != 0) {
        fprintf(stderr, "Error: Job file '%s' does not match image '%s' (%dx%d).\n",
                args->job_file, state.image_path, dim.target_width, dim.target_height);
        color_free_plan(&plan);
        return 1;
    }

    ui_print_job_status(&plan, &state);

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

    const char *port = (args->has_port_override && args->serial_port != NULL)
                       ? args->serial_port
                       : state.serial_port;
    if (port == NULL || port[0] == '\0') {
        fprintf(stderr, "Error: No serial port saved in '%s'. Supply --port <serial_port>.\n",
                args->job_file);
        color_free_plan(&plan);
        return 1;
    }

    float z_offset = args->has_z_offset_override ? args->z_offset : state.z_offset;
    if (args->has_port_override) {
        copy_port_to_state(&state, port);
    }
    if (args->has_z_offset_override) {
        state.z_offset = z_offset;
    }

    int target_pass = args->target_pass_index;
    if (args->pass_select == PASS_SELECT_SPECIFIC && args->pass_spec != NULL) {
        if (job_state_resolve_pass_spec(args->pass_spec, &plan, &state, &target_pass) != 0) {
            fprintf(stderr, "Error: Pass '%s' is invalid or has 0 dots in %s mode.\n",
                    args->pass_spec, color_mode_name(plan.mode));
            color_free_plan(&plan);
            return 1;
        }
    }

    plotter_job_options_t opts;
    opts.z_offset = z_offset;
    opts.leveling_mode = args->leveling_explicit ? args->leveling_mode : LEVELING_MODE_FULL_5POINT;
    opts.pass_select = args->pass_select;
    opts.target_pass_index = target_pass;
    opts.run_alignment_check = args->alignment_explicit ? args->run_alignment_check : 1;
    opts.interactive_stage_pause = args->interactive_stage_pause;
    opts.job_file = args->job_file;

    serial_conn_t conn;
    if (serial_open(&conn, port, PLOTTER_LOG_FILENAME) != 0) {
        color_free_plan(&plan);
        return 1;
    }

    int status = plotter_run_staged_job(&conn, &plan, &state, &opts);

    serial_close(&conn);
    color_free_plan(&plan);

    return (status == 0) ? 0 : 1;
}

static int run_job(const cli_args_t *args) {
    if (args->resume_job) {
        return run_resumed_job(args);
    }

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

    job_state_t state;
    job_state_init(&state, args->image_filename, args->serial_port, args->z_offset, &plan);

    int target_pass = args->target_pass_index;
    if (args->pass_select == PASS_SELECT_SPECIFIC && args->pass_spec != NULL) {
        if (job_state_resolve_pass_spec(args->pass_spec, &plan, &state, &target_pass) != 0) {
            fprintf(stderr, "Error: Pass '%s' is invalid or has 0 dots in %s mode.\n",
                    args->pass_spec, color_mode_name(plan.mode));
            color_free_plan(&plan);
            return 1;
        }
    }

    if (args->job_file != NULL) {
        if (job_state_save(args->job_file, &state) != 0) {
            fprintf(stderr, "Error: Could not write initial job file '%s'.\n", args->job_file);
            color_free_plan(&plan);
            return 1;
        }
        printf("Initialized multi-stage job file '%s'.\n", args->job_file);
    }

    serial_conn_t conn;
    if (serial_open(&conn, args->serial_port, PLOTTER_LOG_FILENAME) != 0) {
        color_free_plan(&plan);
        return 1;
    }

    plotter_job_options_t opts;
    opts.z_offset = args->z_offset;
    opts.leveling_mode = args->skip_leveling ? LEVELING_MODE_SKIP : args->leveling_mode;
    opts.pass_select = args->pass_select;
    opts.target_pass_index = target_pass;
    opts.run_alignment_check = args->run_alignment_check;
    opts.interactive_stage_pause = args->interactive_stage_pause;
    opts.job_file = args->job_file;

    int status = plotter_run_staged_job(&conn, &plan, &state, &opts);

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
