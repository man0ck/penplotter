#ifndef PENPLOTTER_WIZARD_H
#define PENPLOTTER_WIZARD_H

#include "ui.h"
#include <limits.h>

/**
 * @file wizard.h
 * @brief Guided interactive REPL wizard for configuring and running plotter jobs.
 */

/**
 * @brief Persistent session state across jobs in the interactive wizard loop.
 */
typedef struct {
    char image_path[PATH_MAX];   /**< Selected input image file path. */
    char serial_port[PATH_MAX];  /**< Selected USB serial port path. */
    char preview_path[PATH_MAX]; /**< Selected preview output image path. */
    char job_file[PATH_MAX];     /**< Selected .plotjob file path for multi-stage sessions. */
    char pass_spec[64];          /**< Specific pass selector when PASS_SELECT_SPECIFIC is chosen. */
    char browse_dir[PATH_MAX];   /**< Folder currently listed in the image/job picker. */
    int has_previous;            /**< Non-zero after a job is configured so previous answers act as defaults. */
    cli_args_t args;             /**< Populated argument struct referencing the buffers above. */
} wizard_session_t;

/**
 * @brief Initializes a wizard session with default values.
 *
 * @param s Pointer to the session structure to initialize.
 */
void wizard_session_init(wizard_session_t *s);

/**
 * @brief Prints the guided mode welcome banner and basic navigation tips.
 */
void wizard_print_welcome(void);

/**
 * @brief Runs the main menu and guides the user step by step through job configuration.
 *
 * @param s Pointer to the persistent wizard session.
 * @return int 0 when a job is ready in s->args, 1 when the user chooses to quit or on EOF.
 */
int wizard_prompt_job(wizard_session_t *s);

/**
 * @brief Prints a post-job status message and waits for ENTER before returning to the main menu.
 *
 * @param status Job exit status (0 on success, non-zero on failure).
 * @param args   Arguments of the job that just finished.
 */
void wizard_finish_job(int status, const cli_args_t *args);

#endif // PENPLOTTER_WIZARD_H
