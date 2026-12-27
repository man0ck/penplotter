#include "wizard.h"
#include "config.h"
#include "image.h"
#include "job_state.h"

#include <ctype.h>
#include <dirent.h>
#include <errno.h>
#include <glob.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <unistd.h>

#define WIZARD_MAX_LISTED_IMAGES 40
#define WIZARD_MAX_PORTS         32

/* Step helper return codes */
#define WIZ_OK     0
#define WIZ_CANCEL 1
#define WIZ_EOF   -1

typedef struct {
    char path[PATH_MAX];
    char label[256];
    int has_rw;
} detected_port_t;

static void safe_copy(char *dst, size_t dst_size, const char *src) {
    if (dst_size == 0) {
        return;
    }
    if (src == NULL) {
        dst[0] = '\0';
        return;
    }
    snprintf(dst, dst_size, "%s", src);
}

static int join_path(char *dst, size_t dst_size, const char *dir, const char *name) {
    size_t dlen = strlen(dir);
    size_t nlen = strlen(name);
    int need_slash = (dlen > 0 && dir[dlen - 1] != '/') ? 1 : 0;
    size_t total = dlen + (size_t)need_slash + nlen;

    if (dst_size == 0 || total >= dst_size) {
        return -1;
    }

    memcpy(dst, dir, dlen);
    if (need_slash) {
        dst[dlen] = '/';
    }
    memcpy(dst + dlen + (size_t)need_slash, name, nlen + 1);
    return 0;
}

static int read_line(const char *prompt, char *buf, size_t n) {
    if (buf == NULL || n == 0) {
        return -1;
    }

    if (prompt != NULL) {
        printf("%s", prompt);
        fflush(stdout);
    }

    if (fgets(buf, (int)n, stdin) == NULL) {
        buf[0] = '\0';
        return -1;
    }

    size_t len = strlen(buf);
    if (len == 0 || buf[len - 1] != '\n') {
        int ch = 0;
        while ((ch = getchar()) != '\n' && ch != EOF) {
        }
    }

    while (len > 0 && (buf[len - 1] == '\n' || buf[len - 1] == '\r' ||
                       isspace((unsigned char)buf[len - 1]))) {
        buf[--len] = '\0';
    }

    size_t start = 0;
    while (buf[start] != '\0' && isspace((unsigned char)buf[start])) {
        start++;
    }
    if (start > 0) {
        memmove(buf, buf + start, len - start + 1);
        len -= start;
    }

    /* Strip one pair of surrounding quotes (common when dragging files into a terminal) */
    if (len >= 2 && ((buf[0] == '\'' && buf[len - 1] == '\'') ||
                     (buf[0] == '"' && buf[len - 1] == '"'))) {
        memmove(buf, buf + 1, len - 2);
        buf[len - 2] = '\0';
        len -= 2;
    }

    /* Expand leading ~ to $HOME */
    if (buf[0] == '~' && (buf[1] == '/' || buf[1] == '\0')) {
        const char *home = getenv("HOME");
        if (home != NULL) {
            size_t hlen = strlen(home);
            size_t rlen = strlen(buf + 1);
            if (hlen + rlen < n && hlen + rlen < PATH_MAX) {
                char expanded[PATH_MAX];
                memcpy(expanded, home, hlen);
                memcpy(expanded + hlen, buf + 1, rlen + 1);
                memcpy(buf, expanded, hlen + rlen + 1);
            }
        }
    }

    return 0;
}

static int is_quit(const char *buf) {
    return (strcasecmp(buf, "q") == 0 ||
            strcasecmp(buf, "quit") == 0 ||
            strcasecmp(buf, "exit") == 0);
}

static int parse_positive_index(const char *buf, int max_val, int *out_idx) {
    if (buf == NULL || buf[0] == '\0') {
        return -1;
    }
    for (const char *p = buf; *p != '\0'; p++) {
        if (!isdigit((unsigned char)*p)) {
            return -1;
        }
    }
    errno = 0;
    char *endptr = NULL;
    long val = strtol(buf, &endptr, 10);
    if (errno != 0 || endptr == buf || *endptr != '\0' || val < 1 || val > (long)max_val) {
        return -1;
    }
    *out_idx = (int)val;
    return 0;
}

static int ask_yes_no(const char *question, int default_yes) {
    char buf[128];
    const char *hint = default_yes ? "[Y/n]" : "[y/N]";

    for (;;) {
        printf("%s %s: ", question, hint);
        fflush(stdout);
        if (read_line(NULL, buf, sizeof(buf)) < 0) {
            return WIZ_EOF;
        }
        if (is_quit(buf)) {
            return -2; /* cancel */
        }
        if (buf[0] == '\0') {
            return default_yes ? 1 : 0;
        }
        if (strcasecmp(buf, "y") == 0 || strcasecmp(buf, "yes") == 0) {
            return 1;
        }
        if (strcasecmp(buf, "n") == 0 || strcasecmp(buf, "no") == 0) {
            return 0;
        }
        printf("  Please type 'y' (yes) or 'n' (no), or press ENTER for the default.\n");
    }
}

static void print_step_header(int step, int total_steps, const char *title) {
    printf("\n========================================================================\n");
    printf("  SETUP STEP %d/%d: %s\n", step, total_steps, title);
    printf("========================================================================\n");
}

static int has_supported_image_ext(const char *name) {
    static const char *exts[] = {
        ".png", ".jpg", ".jpeg", ".bmp", ".gif", ".tga", ".ppm", ".pgm"
    };
    const char *dot = strrchr(name, '.');
    if (dot == NULL) {
        return 0;
    }
    for (size_t i = 0; i < sizeof(exts) / sizeof(exts[0]); i++) {
        if (strcasecmp(dot, exts[i]) == 0) {
            return 1;
        }
    }
    return 0;
}

static int has_job_file_ext(const char *name) {
    const char *dot = strrchr(name, '.');
    return (dot != NULL && strcasecmp(dot, DEFAULT_JOB_EXT) == 0);
}

static int cmp_str_ptr(const void *a, const void *b) {
    const char *const *sa = (const char *const *)a;
    const char *const *sb = (const char *const *)b;
    return strcmp(*sa, *sb);
}

static void free_string_list(char **items, size_t count) {
    if (items == NULL) {
        return;
    }
    for (size_t i = 0; i < count; i++) {
        free(items[i]);
    }
    free(items);
}

static size_t list_files_in_dir(const char *dir_path,
                                int (*filter_fn)(const char *),
                                char ***out_names) {
    *out_names = NULL;
    DIR *dir = opendir(dir_path);
    if (dir == NULL) {
        return 0;
    }

    char **names = NULL;
    size_t count = 0;
    size_t cap = 0;
    struct dirent *ent = NULL;

    while ((ent = readdir(dir)) != NULL) {
        if (ent->d_name[0] == '.') {
            continue;
        }
        if (filter_fn != NULL && !filter_fn(ent->d_name)) {
            continue;
        }

        char full[PATH_MAX];
        if (join_path(full, sizeof(full), dir_path, ent->d_name) != 0) {
            continue;
        }

        struct stat st;
        if (stat(full, &st) != 0 || !S_ISREG(st.st_mode)) {
            continue;
        }

        if (count == cap) {
            size_t new_cap = (cap == 0) ? 16 : cap * 2;
            char **tmp = realloc(names, new_cap * sizeof(char *));
            if (tmp == NULL) {
                free_string_list(names, count);
                closedir(dir);
                return 0;
            }
            names = tmp;
            cap = new_cap;
        }

        size_t nlen = strlen(ent->d_name);
        char *copy = malloc(nlen + 1);
        if (copy == NULL) {
            free_string_list(names, count);
            closedir(dir);
            return 0;
        }
        memcpy(copy, ent->d_name, nlen + 1);
        names[count++] = copy;
    }

    closedir(dir);

    if (count > 1) {
        qsort(names, count, sizeof(char *), cmp_str_ptr);
    }
    *out_names = names;
    return count;
}

static int prompt_image(wizard_session_t *s, int step, int total_steps, char *out_path, size_t out_size) {
    print_step_header(step, total_steps, "CHOOSE INPUT IMAGE");
    printf("  Pick the picture you want to plot. Supported formats: PNG, JPG, BMP, GIF,\n");
    printf("  TGA, PPM, PGM. The image is automatically scaled and centered on DIN A5\n");
    printf("  paper (%d x %d mm, %.0f mm margin -> max %d x %d mm); transparent areas\n",
           PAPER_WIDTH_MM, PAPER_HEIGHT_MM, PAPER_MARGIN_MM,
           MAX_PRINT_WIDTH_MM, MAX_PRINT_HEIGHT_MM);
    printf("  are treated as white paper.\n");

    for (;;) {
        char **files = NULL;
        size_t count = list_files_in_dir(s->browse_dir, has_supported_image_ext, &files);
        int shown = (count > WIZARD_MAX_LISTED_IMAGES) ? WIZARD_MAX_LISTED_IMAGES : (int)count;

        printf("\n  Image files in '%s':\n", s->browse_dir);
        if (count == 0) {
            printf("    (No image files found here. Type a file path, drag-and-drop a file,\n");
            printf("     or type a folder path such as ~/Pictures to browse it.)\n");
        } else {
            for (int i = 0; i < shown; i++) {
                printf("    %2d) %s\n", i + 1, files[i]);
            }
            if ((size_t)shown < count) {
                printf("    ... and %zu more file(s) (type the filename to select).\n",
                       count - (size_t)shown);
            }
        }

        if (s->has_previous && s->image_path[0] != '\0') {
            printf("\n  Default [ENTER] = %s\n", s->image_path);
        }
        printf("  Type a number, file path, or folder path. Type 'q' to cancel.\n");

        char buf[PATH_MAX];
        int rc = read_line("  Image: ", buf, sizeof(buf));
        if (rc < 0) {
            free_string_list(files, count);
            return WIZ_EOF;
        }
        if (is_quit(buf)) {
            free_string_list(files, count);
            return WIZ_CANCEL;
        }

        if (buf[0] == '\0') {
            if (s->has_previous && s->image_path[0] != '\0') {
                struct stat st;
                if (stat(s->image_path, &st) == 0 && S_ISREG(st.st_mode) &&
                    access(s->image_path, R_OK) == 0) {
                    safe_copy(out_path, out_size, s->image_path);
                    free_string_list(files, count);
                    return WIZ_OK;
                }
                printf("  Previous image '%s' is no longer accessible.\n", s->image_path);
            } else {
                printf("  Please choose a number from the list or type an image file path.\n");
            }
            free_string_list(files, count);
            continue;
        }

        int idx = 0;
        if (shown > 0 && parse_positive_index(buf, shown, &idx) == 0) {
            int copy_rc = (strcmp(s->browse_dir, ".") == 0)
                          ? (snprintf(out_path, out_size, "%s", files[idx - 1]) >= 0 &&
                             strlen(files[idx - 1]) < out_size ? 0 : -1)
                          : join_path(out_path, out_size, s->browse_dir, files[idx - 1]);
            if (copy_rc == 0) {
                free_string_list(files, count);
                return WIZ_OK;
            }
            printf("  Path is too long.\n");
            free_string_list(files, count);
            continue;
        }

        free_string_list(files, count);

        char candidate[PATH_MAX];
        safe_copy(candidate, sizeof(candidate), buf);
        struct stat st;
        if (stat(candidate, &st) != 0 && strcmp(s->browse_dir, ".") != 0 && buf[0] != '/') {
            char in_browse[PATH_MAX];
            if (join_path(in_browse, sizeof(in_browse), s->browse_dir, buf) == 0 &&
                stat(in_browse, &st) == 0) {
                safe_copy(candidate, sizeof(candidate), in_browse);
            }
        }

        if (stat(candidate, &st) != 0) {
            printf("  File not found: '%s'. Please check the name or path and try again.\n", buf);
            continue;
        }

        if (S_ISDIR(st.st_mode)) {
            char resolved[PATH_MAX];
            if (realpath(candidate, resolved) != NULL) {
                safe_copy(s->browse_dir, sizeof(s->browse_dir), resolved);
            } else {
                safe_copy(s->browse_dir, sizeof(s->browse_dir), candidate);
            }
            printf("  Browsing folder: %s\n", s->browse_dir);
            continue;
        }

        if (!S_ISREG(st.st_mode)) {
            printf("  '%s' is not a regular file.\n", candidate);
            continue;
        }
        if (access(candidate, R_OK) != 0) {
            printf("  Cannot read '%s' (permission denied).\n", candidate);
            continue;
        }

        if (!has_supported_image_ext(candidate)) {
            printf("  Note: '%s' does not have a standard image extension; trying anyway.\n", candidate);
        }

        safe_copy(out_path, out_size, candidate);
        return WIZ_OK;
    }
}

static const char *color_mode_pens_desc(color_mode_t mode) {
    switch (mode) {
        case COLOR_MODE_MONO:
            return "1 pen: BLACK";
        case COLOR_MODE_RGB:
            return "3 pens: RED -> GREEN -> BLUE";
        case COLOR_MODE_RGBK:
            return "4 pens: RED -> GREEN -> BLUE -> BLACK";
        case COLOR_MODE_CMYK:
            return "4 pens: YELLOW -> MAGENTA -> CYAN -> BLACK";
        default:
            return "UNKNOWN";
    }
}

static int prompt_color_mode(const wizard_session_t *s, int step, int total_steps, color_mode_t *out_mode) {
    print_step_header(step, total_steps, "CHOOSE COLOR MODE");
    printf("  Choose how many pen colors to use. Multi-color modes ask you to swap\n");
    printf("  pens between passes (from lightest to darkest) to blend colors.\n\n");
    printf("    1) mono - Black & white (1 pen: BLACK)\n");
    printf("    2) rgb  - Color (3 pens: RED, GREEN, BLUE)\n");
    printf("    3) rgbk - Color + black outlines (4 pens: RED, GREEN, BLUE, BLACK)\n");
    printf("    4) cmyk - Printer-style color (4 pens: YELLOW, MAGENTA, CYAN, BLACK)\n\n");

    color_mode_t def_mode = s->has_previous ? s->args.color_mode : COLOR_MODE_MONO;
    printf("  Type a number (1-4) or mode name. Press ENTER for %s. Type 'q' to cancel.\n",
           color_mode_name(def_mode));

    for (;;) {
        char buf[64];
        int rc = read_line("  Color mode: ", buf, sizeof(buf));
        if (rc < 0) {
            return WIZ_EOF;
        }
        if (is_quit(buf)) {
            return WIZ_CANCEL;
        }
        if (buf[0] == '\0') {
            *out_mode = def_mode;
            return WIZ_OK;
        }

        int idx = 0;
        if (parse_positive_index(buf, 4, &idx) == 0) {
            *out_mode = (color_mode_t)(idx - 1);
            return WIZ_OK;
        }

        if (color_parse_mode(buf, out_mode) == 0) {
            return WIZ_OK;
        }

        printf("  Invalid choice '%s'. Enter 1-4 or mono/rgb/rgbk/cmyk.\n", buf);
    }
}

static void find_by_id_label(const char *dev_path, char *out_label, size_t label_size) {
    out_label[0] = '\0';

    char target_real[PATH_MAX];
    if (realpath(dev_path, target_real) == NULL) {
        return;
    }

    glob_t g;
    memset(&g, 0, sizeof(g));
    if (glob("/dev/serial/by-id/*", GLOB_NOSORT, NULL, &g) != 0) {
        globfree(&g);
        return;
    }

    for (size_t i = 0; i < g.gl_pathc; i++) {
        char link_real[PATH_MAX];
        if (realpath(g.gl_pathv[i], link_real) != NULL &&
            strcmp(link_real, target_real) == 0) {
            const char *slash = strrchr(g.gl_pathv[i], '/');
            const char *base = (slash != NULL) ? (slash + 1) : g.gl_pathv[i];
            safe_copy(out_label, label_size, base);
            break;
        }
    }

    globfree(&g);
}

static int scan_serial_ports(detected_port_t *ports, int max_ports) {
    static const char *patterns[] = {
        "/dev/ttyUSB*",
        "/dev/ttyACM*",
        "/dev/cu.usbserial*",
        "/dev/cu.usbmodem*"
    };

    glob_t g;
    memset(&g, 0, sizeof(g));
    int flags = GLOB_NOSORT;

    for (size_t i = 0; i < sizeof(patterns) / sizeof(patterns[0]); i++) {
        int grc = glob(patterns[i], flags, NULL, &g);
        if (grc == 0 || grc == GLOB_NOMATCH) {
            flags |= GLOB_APPEND;
        }
    }

    int count = 0;
    for (size_t i = 0; i < g.gl_pathc && count < max_ports; i++) {
        const char *p = g.gl_pathv[i];
        int dup = 0;
        for (int j = 0; j < count; j++) {
            if (strcmp(ports[j].path, p) == 0) {
                dup = 1;
                break;
            }
        }
        if (dup) {
            continue;
        }

        safe_copy(ports[count].path, sizeof(ports[count].path), p);
        find_by_id_label(p, ports[count].label, sizeof(ports[count].label));
        ports[count].has_rw = (access(p, R_OK | W_OK) == 0);
        count++;
    }

    globfree(&g);
    return count;
}

static int prompt_serial_port(const char *preferred_default,
                              int step,
                              int total_steps,
                              char *out_port,
                              size_t out_size) {
    print_step_header(step, total_steps, "CHOOSE PRINTER USB PORT");
    printf("  This is the USB connection to your 3D printer. Plug in the USB cable\n");
    printf("  and switch the printer ON before scanning.\n");

    for (;;) {
        detected_port_t ports[WIZARD_MAX_PORTS];
        int count = scan_serial_ports(ports, WIZARD_MAX_PORTS);

        const char *def_port = NULL;
        if (preferred_default != NULL && preferred_default[0] != '\0' &&
            access(preferred_default, F_OK) == 0) {
            def_port = preferred_default;
        } else if (count > 0) {
            def_port = ports[0].path;
        }

        printf("\n  Detected serial ports:\n");
        if (count == 0) {
            printf("    (None found. Check that the USB cable is plugged in, the printer is\n");
            printf("     switched ON, and wait a few seconds after power-on.)\n");
        } else {
            for (int i = 0; i < count; i++) {
                printf("    %2d) %s", i + 1, ports[i].path);
                if (ports[i].label[0] != '\0') {
                    printf(" (%s)", ports[i].label);
                }
                if (!ports[i].has_rw) {
                    printf(" [no permission - run: sudo usermod -aG dialout $USER, then log out/in]");
                }
                printf("\n");
            }
        }

        if (def_port != NULL) {
            printf("\n  Default [ENTER] = %s\n", def_port);
        }
        printf("  Type a number, a device path, or 'r' to rescan. Type 'q' to cancel.\n");

        char buf[PATH_MAX];
        int rc = read_line("  Serial port: ", buf, sizeof(buf));
        if (rc < 0) {
            return WIZ_EOF;
        }
        if (is_quit(buf)) {
            return WIZ_CANCEL;
        }
        if (strcasecmp(buf, "r") == 0 || strcasecmp(buf, "rescan") == 0) {
            continue;
        }

        if (buf[0] == '\0') {
            if (def_port != NULL) {
                safe_copy(out_port, out_size, def_port);
                return WIZ_OK;
            }
            printf("  No default port available. Plug in the printer and type 'r' to rescan, or enter a path.\n");
            continue;
        }

        int idx = 0;
        if (count > 0 && parse_positive_index(buf, count, &idx) == 0) {
            safe_copy(out_port, out_size, ports[idx - 1].path);
            if (!ports[idx - 1].has_rw) {
                printf("  Warning: no read/write permission on '%s' (you may need the dialout group).\n",
                       out_port);
            }
            return WIZ_OK;
        }

        if (access(buf, F_OK) != 0) {
            printf("  Port not found: '%s'. Type 'r' to rescan or enter a valid device path.\n", buf);
            continue;
        }

        safe_copy(out_port, out_size, buf);
        if (access(out_port, R_OK | W_OK) != 0) {
            printf("  Warning: no read/write permission on '%s' (run: sudo usermod -aG dialout $USER, then log out/in).\n",
                   out_port);
        }
        return WIZ_OK;
    }
}

static int parse_z_number(const char *input, float *out_val) {
    char clean[64];
    safe_copy(clean, sizeof(clean), input);
    for (size_t i = 0; clean[i] != '\0'; i++) {
        if (clean[i] == ',') {
            clean[i] = '.';
        }
    }

    errno = 0;
    char *endptr = NULL;
    float val = strtof(clean, &endptr);
    if (errno != 0 || endptr == clean || *endptr != '\0' || !isfinite(val)) {
        printf("  '%s' is not a valid number. Examples: -0.10, 0.0, +0.10\n", input);
        return -1;
    }
    if (val < -MAX_Z_OFFSET || val > MAX_Z_OFFSET) {
        printf("  Safety limit: pressure offset %.2f mm must be between -%.1f and +%.1f mm.\n",
               val, MAX_Z_OFFSET, MAX_Z_OFFSET);
        return -1;
    }
    *out_val = val;
    return 0;
}

static int prompt_z_offset(float def_z, int step, int total_steps, float *out_z) {
    static const float presets[4] = {-0.10f, 0.00f, -0.20f, 0.10f};

    print_step_header(step, total_steps, "PEN PRESSURE (Z OFFSET)");
    printf("  Fine-tune how firmly the pen presses onto the paper after calibration.\n");
    printf("  Allowed range: -%.1f to +%.1f mm (negative = firmer, positive = lighter).\n\n",
           MAX_Z_OFFSET, MAX_Z_OFFSET);
    printf("    1) -0.10 mm - Slightly firmer dot pressure (recommended)\n");
    printf("    2)  0.00 mm - Light kiss right at the calibrated paper surface\n");
    printf("    3) -0.20 mm - Firmer pressure for stiff nibs or textured paper\n");
    printf("    4) +0.10 mm - Slightly lighter touch for soft felt tips\n\n");
    printf("  Default [ENTER] = %+.2f mm\n", def_z);
    printf("  Type 1-4 or enter any number in mm (e.g. -0.15). Type 'q' to cancel.\n");

    for (;;) {
        char buf[64];
        int rc = read_line("  Z offset (mm): ", buf, sizeof(buf));
        if (rc < 0) {
            return WIZ_EOF;
        }
        if (is_quit(buf)) {
            return WIZ_CANCEL;
        }
        if (buf[0] == '\0') {
            *out_z = def_z;
            return WIZ_OK;
        }

        /* Bare digits 1..4 without sign or decimal point pick preset options */
        if (buf[1] == '\0' && buf[0] >= '1' && buf[0] <= '4') {
            *out_z = presets[buf[0] - '1'];
            return WIZ_OK;
        }

        float parsed = 0.0f;
        if (parse_z_number(buf, &parsed) == 0) {
            *out_z = parsed;
            return WIZ_OK;
        }
    }
}

static int prompt_leveling(const wizard_session_t *s, int step, int total_steps, int *out_skip) {
    print_step_header(step, total_steps, "5-POINT PAPER LEVELING");
    printf("  Printer beds and paper are never 100%% flat. Interactive leveling checks\n");
    printf("  the 4 corners and center (~2 minutes) so every dot hits cleanly with a\n");
    printf("  fast %.1f mm pen lift. Recommended for all plots.\n\n", TOOL_LIFT_HEIGHT);

    int default_run = s->has_previous ? !s->args.skip_leveling : 1;
    int ans = ask_yes_no("  Run 5-point paper leveling?", default_run);
    if (ans == WIZ_EOF) {
        return WIZ_EOF;
    }
    if (ans < 0) {
        return WIZ_CANCEL;
    }
    *out_skip = !ans;
    return WIZ_OK;
}

static int has_preview_extension(const char *path) {
    const char *slash = strrchr(path, '/');
    const char *base = (slash != NULL) ? (slash + 1) : path;
    const char *dot = strrchr(base, '.');
    if (dot == NULL) {
        return 0; /* no extension */
    }
    if (strcasecmp(dot, ".png") == 0 || strcasecmp(dot, ".bmp") == 0) {
        return 1; /* supported */
    }
    return -1; /* unsupported extension */
}

static int prompt_preview_filename(const wizard_session_t *s, char *out_path, size_t out_size) {
    const char *def_path = (s->has_previous && s->preview_path[0] != '\0')
                           ? s->preview_path
                           : DEFAULT_PREVIEW_PATH;

    printf("  Default [ENTER] = %s (supported formats: .png or .bmp)\n", def_path);
    printf("  Type a filename, or 'q' to cancel.\n");

    for (;;) {
        char buf[PATH_MAX];
        int rc = read_line("  Preview file: ", buf, sizeof(buf));
        if (rc < 0) {
            return WIZ_EOF;
        }
        if (is_quit(buf)) {
            return WIZ_CANCEL;
        }
        if (buf[0] == '\0') {
            safe_copy(out_path, out_size, def_path);
            return WIZ_OK;
        }

        int ext_status = has_preview_extension(buf);
        if (ext_status == 1) {
            safe_copy(out_path, out_size, buf);
            return WIZ_OK;
        }
        if (ext_status == 0) {
            int written = snprintf(out_path, out_size, "%s.png", buf);
            if (written < 0 || (size_t)written >= out_size) {
                printf("  Filename is too long.\n");
                continue;
            }
            printf("  Using '%s'.\n", out_path);
            return WIZ_OK;
        }

        printf("  Please use a .png or .bmp extension (for example: preview.png).\n");
    }
}

static int prompt_preview_step(const wizard_session_t *s,
                               int step,
                               int total_steps,
                               int dry_run,
                               char *out_path,
                               size_t out_size) {
    if (dry_run) {
        print_step_header(step, total_steps, "PREVIEW OUTPUT FILE");
        printf("  The preview image shows every simulated dot in its pen color so you\n");
        printf("  can inspect the result before using paper or ink.\n\n");
        return prompt_preview_filename(s, out_path, out_size);
    }

    print_step_header(step, total_steps, "OPTIONAL PREVIEW IMAGE");
    printf("  You can save a simulated PNG or BMP preview image right before the\n");
    printf("  printer starts moving.\n\n");

    int default_save = s->has_previous ? (s->args.preview_path != NULL) : 0;
    int ans = ask_yes_no("  Save a preview image before plotting?", default_save);
    if (ans == WIZ_EOF) {
        return WIZ_EOF;
    }
    if (ans < 0) {
        return WIZ_CANCEL;
    }
    if (ans == 0) {
        out_path[0] = '\0';
        return WIZ_OK;
    }

    return prompt_preview_filename(s, out_path, out_size);
}

static int prompt_schedule_and_job_file(const wizard_session_t *s,
                                        int step,
                                        int total_steps,
                                        const char *image_path,
                                        int *out_staged,
                                        char *out_job_file,
                                        size_t out_size) {
    print_step_header(step, total_steps, "PRINT SCHEDULE (ALL AT ONCE OR MULTI-STAGE)");
    printf("  For multi-color jobs, you can either print all colors in one session or\n");
    printf("  save a checkpoint file (.plotjob) after each color so you can pause\n");
    printf("  overnight and resume the next color on another day.\n\n");
    printf("    1) All colors in one session\n");
    printf("    2) Multi-stage - save progress after each color (pause/resume anytime)\n\n");

    int default_staged = s->has_previous ? (s->args.interactive_stage_pause || s->job_file[0] != '\0') : 0;
    printf("  Default [ENTER] = %d (%s). Type 'q' to cancel.\n",
           default_staged ? 2 : 1,
           default_staged ? "Multi-stage" : "All at once");

    int staged = 0;
    for (;;) {
        char buf[64];
        int rc = read_line("  Schedule [1-2]: ", buf, sizeof(buf));
        if (rc < 0) {
            return WIZ_EOF;
        }
        if (is_quit(buf)) {
            return WIZ_CANCEL;
        }
        if (buf[0] == '\0') {
            staged = default_staged;
            break;
        }
        if (strcmp(buf, "1") == 0) {
            staged = 0;
            break;
        }
        if (strcmp(buf, "2") == 0) {
            staged = 1;
            break;
        }
        printf("  Please choose 1 or 2.\n");
    }

    *out_staged = staged;
    if (!staged) {
        out_job_file[0] = '\0';
        return WIZ_OK;
    }

    char def_job[PATH_MAX];
    if (s->has_previous && s->job_file[0] != '\0' && strcmp(s->image_path, image_path) == 0) {
        safe_copy(def_job, sizeof(def_job), s->job_file);
    } else if (job_state_default_path(image_path, def_job, sizeof(def_job)) != 0) {
        safe_copy(def_job, sizeof(def_job), "job" DEFAULT_JOB_EXT);
    }

    printf("\n  Choose a filename for your saved progress checkpoint:\n");
    printf("  Default [ENTER] = %s\n", def_job);
    for (;;) {
        char buf[PATH_MAX];
        int rc = read_line("  Job file: ", buf, sizeof(buf));
        if (rc < 0) {
            return WIZ_EOF;
        }
        if (is_quit(buf)) {
            return WIZ_CANCEL;
        }
        if (buf[0] == '\0') {
            safe_copy(out_job_file, out_size, def_job);
            return WIZ_OK;
        }

        const char *slash = strrchr(buf, '/');
        const char *base = (slash != NULL) ? (slash + 1) : buf;
        const char *dot = strrchr(base, '.');
        if (dot == NULL) {
            size_t blen = strlen(buf);
            size_t elen = strlen(DEFAULT_JOB_EXT);
            if (blen + elen >= out_size) {
                printf("  Filename is too long.\n");
                continue;
            }
            memcpy(out_job_file, buf, blen);
            memcpy(out_job_file + blen, DEFAULT_JOB_EXT, elen + 1);
            printf("  Using '%s'.\n", out_job_file);
            return WIZ_OK;
        }
        safe_copy(out_job_file, out_size, buf);
        return WIZ_OK;
    }
}

static int prompt_job_file(wizard_session_t *s,
                           int step,
                           int total_steps,
                           char *out_job_path,
                           size_t out_size,
                           job_state_t *out_state,
                           color_plan_t *out_plan) {
    print_step_header(step, total_steps, "CHOOSE SAVED MULTI-STAGE JOB");
    printf("  Select the .plotjob checkpoint file created in an earlier session.\n");

    for (;;) {
        char **files = NULL;
        size_t count = list_files_in_dir(s->browse_dir, has_job_file_ext, &files);
        int shown = (count > WIZARD_MAX_LISTED_IMAGES) ? WIZARD_MAX_LISTED_IMAGES : (int)count;

        printf("\n  Saved job files in '%s':\n", s->browse_dir);
        if (count == 0) {
            printf("    (No .plotjob files found here. Type a file path, drag-and-drop\n");
            printf("     the .plotjob file, or type a folder path to browse.)\n");
        } else {
            for (int i = 0; i < shown; i++) {
                printf("    %2d) %s\n", i + 1, files[i]);
            }
            if ((size_t)shown < count) {
                printf("    ... and %zu more file(s) (type the filename to select).\n",
                       count - (size_t)shown);
            }
        }

        if (s->has_previous && s->job_file[0] != '\0') {
            printf("\n  Default [ENTER] = %s\n", s->job_file);
        }
        printf("  Type a number, .plotjob path, or folder path. Type 'q' to cancel.\n");

        char buf[PATH_MAX];
        int rc = read_line("  Job file: ", buf, sizeof(buf));
        if (rc < 0) {
            free_string_list(files, count);
            return WIZ_EOF;
        }
        if (is_quit(buf)) {
            free_string_list(files, count);
            return WIZ_CANCEL;
        }

        char candidate[PATH_MAX] = "";
        if (buf[0] == '\0') {
            if (s->has_previous && s->job_file[0] != '\0') {
                safe_copy(candidate, sizeof(candidate), s->job_file);
            } else {
                printf("  Please choose a number from the list or type a .plotjob file path.\n");
                free_string_list(files, count);
                continue;
            }
            free_string_list(files, count);
        } else {
            int idx = 0;
            if (shown > 0 && parse_positive_index(buf, shown, &idx) == 0) {
                int copy_rc = (strcmp(s->browse_dir, ".") == 0)
                              ? (strlen(files[idx - 1]) < sizeof(candidate)
                                 ? (safe_copy(candidate, sizeof(candidate), files[idx - 1]), 0)
                                 : -1)
                              : join_path(candidate, sizeof(candidate), s->browse_dir, files[idx - 1]);
                free_string_list(files, count);
                if (copy_rc != 0) {
                    printf("  Path is too long.\n");
                    continue;
                }
            } else {
                free_string_list(files, count);
                safe_copy(candidate, sizeof(candidate), buf);
                struct stat st_check;
                if (stat(candidate, &st_check) != 0 && strcmp(s->browse_dir, ".") != 0 && buf[0] != '/') {
                    char in_browse[PATH_MAX];
                    if (join_path(in_browse, sizeof(in_browse), s->browse_dir, buf) == 0 &&
                        stat(in_browse, &st_check) == 0) {
                        safe_copy(candidate, sizeof(candidate), in_browse);
                    }
                }
            }
        }

        struct stat st;
        if (stat(candidate, &st) != 0) {
            printf("  File not found: '%s'. Please check the path and try again.\n", candidate);
            continue;
        }
        if (S_ISDIR(st.st_mode)) {
            char resolved[PATH_MAX];
            if (realpath(candidate, resolved) != NULL) {
                safe_copy(s->browse_dir, sizeof(s->browse_dir), resolved);
            } else {
                safe_copy(s->browse_dir, sizeof(s->browse_dir), candidate);
            }
            printf("  Browsing folder: %s\n", s->browse_dir);
            continue;
        }
        if (!S_ISREG(st.st_mode) || access(candidate, R_OK) != 0) {
            printf("  Cannot read '%s'.\n", candidate);
            continue;
        }

        job_state_t loaded;
        if (job_state_load(candidate, &loaded) != 0) {
            printf("  '%s' is not a valid or supported .plotjob file.\n", candidate);
            continue;
        }

        image_data_t img;
        if (image_load(loaded.image_path, &img) != 0) {
            printf("  Could not load image '%s' referenced by '%s'.\n",
                   loaded.image_path, candidate);
            continue;
        }
        image_dim_t dim = image_calculate_scaling(img.width, img.height);
        color_plan_t plan;
        if (color_build_plan(&img, dim, loaded.color_mode, &plan) != 0) {
            image_free(&img);
            printf("  Error: Failed to analyze image '%s'.\n", loaded.image_path);
            continue;
        }
        image_free(&img);

        if (job_state_validate_plan(&loaded, &plan) != 0) {
            color_free_plan(&plan);
            printf("  Error: Image '%s' dimensions no longer match '%s'.\n",
                   loaded.image_path, candidate);
            continue;
        }

        ui_print_job_status(&plan, &loaded);
        safe_copy(out_job_path, out_size, candidate);
        *out_state = loaded;
        *out_plan = plan;
        return WIZ_OK;
    }
}

static int prompt_resume_pass_selection(const color_plan_t *plan,
                                        const job_state_t *state,
                                        int step,
                                        int total_steps,
                                        pass_select_mode_t *out_mode,
                                        int *out_target_idx,
                                        int *out_interactive_pause,
                                        char *out_pass_spec,
                                        size_t spec_size) {
    print_step_header(step, total_steps, "CHOOSE WHICH COLOR PASS TO PRINT");

    int next_idx = job_state_next_pending_pass(state, plan);
    int remaining = job_state_count_remaining(state, plan);

    if (remaining > 0 && next_idx >= 0) {
        pen_color_t next_pen = plan->pass_order[next_idx];
        printf("  You can plot just the next color today, or continue through remaining\n");
        printf("  colors with an option to stop & save after each one.\n\n");
        printf("    1) Next unfinished color only (Pass %d: %s) [default]\n",
               next_idx + 1, color_pen_name(next_pen));
        printf("    2) All remaining colors (pause & ask after each color)\n");
        printf("    3) Choose a specific pass manually (1-%d or color name)\n\n",
               plan->pass_count);
        printf("  Type 1-3, press ENTER for option 1, or 'q' to cancel.\n");

        for (;;) {
            char buf[64];
            int rc = read_line("  Pass selection [1]: ", buf, sizeof(buf));
            if (rc < 0) {
                return WIZ_EOF;
            }
            if (is_quit(buf)) {
                return WIZ_CANCEL;
            }
            if (buf[0] == '\0' || strcmp(buf, "1") == 0) {
                *out_mode = PASS_SELECT_NEXT;
                *out_target_idx = next_idx;
                *out_interactive_pause = 0;
                out_pass_spec[0] = '\0';
                return WIZ_OK;
            }
            if (strcmp(buf, "2") == 0) {
                *out_mode = PASS_SELECT_ALL;
                *out_target_idx = -1;
                *out_interactive_pause = 1;
                out_pass_spec[0] = '\0';
                return WIZ_OK;
            }
            if (strcmp(buf, "3") == 0) {
                break;
            }
            printf("  Please choose 1, 2, or 3.\n");
        }
    } else {
        printf("  All printable passes in this job are already marked [DONE].\n");
        printf("  You can re-print a specific pass below, or type 'q' to return to menu.\n\n");
    }

    for (int i = 0; i < plan->pass_count; i++) {
        printf("    %d) %s (%d dots)%s\n",
               i + 1,
               color_pen_name(plan->pass_order[i]),
               plan->pass_dots[i],
               (plan->pass_dots[i] <= 0) ? " [empty]" : "");
    }
    printf("\n  Enter pass number (1-%d) or color name, or 'q' to cancel.\n", plan->pass_count);

    for (;;) {
        char buf[64];
        int rc = read_line("  Specific pass: ", buf, sizeof(buf));
        if (rc < 0) {
            return WIZ_EOF;
        }
        if (is_quit(buf)) {
            return WIZ_CANCEL;
        }
        int resolved_idx = -1;
        if (job_state_resolve_pass_spec(buf, plan, state, &resolved_idx) == 0) {
            *out_mode = PASS_SELECT_SPECIFIC;
            *out_target_idx = resolved_idx;
            *out_interactive_pause = 0;
            safe_copy(out_pass_spec, spec_size, buf);
            return WIZ_OK;
        }
        printf("  Invalid or empty pass '%s'. Enter 1-%d or a non-empty color name.\n",
               buf, plan->pass_count);
    }
}

static int prompt_resume_alignment_and_leveling(const job_state_t *state,
                                                int step,
                                                int total_steps,
                                                int *out_run_align,
                                                leveling_mode_t *out_leveling_mode) {
    print_step_header(step, total_steps, "PAPER ALIGNMENT & Z DEPTH RE-CALIBRATION");
    printf("  Before resuming, you should verify two things:\n");
    printf("    A) XY Alignment : Hover over 2 reference dots (with [L] lift to move paper)\n");
    printf("                      so the new color lands accurately on top of earlier dots.\n");
    printf("    B) Z Depth      : Re-calibrate pen-to-paper contact so dot pressure matches.\n\n");

    int align_ans = ask_yes_no("  Run 2-point paper XY alignment check?", 1);
    if (align_ans == WIZ_EOF) {
        return WIZ_EOF;
    }
    if (align_ans < 0) {
        return WIZ_CANCEL;
    }
    *out_run_align = align_ans;

    printf("\n  Choose Z depth calibration method:\n");
    printf("    1) Full 5-point paper leveling (recommended if paper moved or printer was off)\n");
    if (state->mesh.enabled) {
        printf("    2) Quick 1-point center touch-off (keeps saved 5-point bed shape; paper stayed taped)\n");
        printf("    3) Skip leveling (flat Z = %.1f mm)\n\n", VIRTUAL_ZERO_PLANE_Z);
    } else {
        printf("    2) Skip leveling (flat Z = %.1f mm)\n\n", VIRTUAL_ZERO_PLANE_Z);
    }
    printf("  Default [ENTER] = 1. Type 'q' to cancel.\n");

    for (;;) {
        char buf[64];
        int rc = read_line("  Calibration [1]: ", buf, sizeof(buf));
        if (rc < 0) {
            return WIZ_EOF;
        }
        if (is_quit(buf)) {
            return WIZ_CANCEL;
        }
        if (buf[0] == '\0' || strcmp(buf, "1") == 0) {
            *out_leveling_mode = LEVELING_MODE_FULL_5POINT;
            return WIZ_OK;
        }
        if (state->mesh.enabled) {
            if (strcmp(buf, "2") == 0) {
                *out_leveling_mode = LEVELING_MODE_CENTER_ONLY;
                return WIZ_OK;
            }
            if (strcmp(buf, "3") == 0) {
                *out_leveling_mode = LEVELING_MODE_SKIP;
                return WIZ_OK;
            }
            printf("  Please choose 1, 2, or 3.\n");
        } else {
            if (strcmp(buf, "2") == 0) {
                *out_leveling_mode = LEVELING_MODE_SKIP;
                return WIZ_OK;
            }
            printf("  Please choose 1 or 2.\n");
        }
    }
}

static void print_help_screen(void) {
    printf("\n========================================================================\n");
    printf("  HELP - WHAT DO I NEED?\n");
    printf("========================================================================\n");
    printf("  To plot on paper, you need:\n");
    printf("    1. A 3D printer (e.g., Ender 3) with a pen mount, connected by USB.\n");
    printf("    2. Paper taped or clipped flat onto the print bed.\n");
    printf("    3. One pen (for mono) or 3-4 colored pens (for rgb/rgbk/cmyk).\n");
    printf("    4. An input image file (PNG, JPG, BMP, etc.).\n\n");
    printf("  Multi-stage / multi-day color plotting:\n");
    printf("    Choose 'Multi-stage' during setup to save a .plotjob file after each\n");
    printf("    color. Tomorrow, use '2) Resume a saved multi-stage job' to check\n");
    printf("    paper alignment at 2 reference dots, re-calibrate Z depth, and\n");
    printf("    continue directly with the next color pass.\n\n");
    printf("  New here? Start with '3) Preview only'!\n");
    printf("    It creates a simulated dot image and prints the estimated duration\n");
    printf("    without connecting or moving any printer.\n\n");
    printf("  Linux USB port permissions:\n");
    printf("    If a port says [no permission], add yourself to the dialout group:\n");
    printf("      sudo usermod -aG dialout $USER\n");
    printf("    Then log out and log back in once.\n\n");
    printf("  Advanced / scripting use:\n");
    printf("    Run './plotter --help' to pass all settings as command-line arguments.\n");
    printf("========================================================================\n");
}

static void print_job_summary(int dry_run,
                              const char *image_path,
                              color_mode_t color_mode,
                              const char *serial_port,
                              float z_offset,
                              int skip_leveling,
                              const char *preview_path,
                              int staged,
                              const char *job_file) {
    printf("\n========================================================================\n");
    printf("  JOB SUMMARY\n");
    printf("========================================================================\n");
    printf("  Mode           : %s\n", dry_run ? "Preview only (no printer)" : "Plot with printer");
    printf("  Input Image    : %s\n", image_path);
    printf("  Color Mode     : %s (%s)\n", color_mode_name(color_mode), color_mode_pens_desc(color_mode));
    if (!dry_run) {
        if (color_mode != COLOR_MODE_MONO) {
            printf("  Schedule       : %s\n",
                   staged ? "Multi-stage (save & ask after each color)" : "All colors in one session");
            if (staged && job_file[0] != '\0') {
                printf("  Job File       : %s\n", job_file);
            }
        }
        printf("  Serial Port    : %s\n", serial_port);
        printf("  Pen Pressure   : %+.2f mm\n", z_offset);
        printf("  Paper Leveling : %s\n", skip_leveling ? "Skipped (flat Z=10.0 mm)" : "Enabled (5-point interactive)");
        printf("  Preview Image  : %s\n", (preview_path[0] != '\0') ? preview_path : "None");
    } else {
        printf("  Preview Output : %s\n", preview_path);
    }
    printf("========================================================================\n");
}

static void print_resume_summary(const char *job_file,
                                 const job_state_t *state,
                                 const char *serial_port,
                                 float z_offset,
                                 pass_select_mode_t pass_select,
                                 int target_pass_idx,
                                 pen_color_t target_pen,
                                 int run_align,
                                 leveling_mode_t leveling_mode) {
    const char *lvl_desc = "Full 5-point interactive";
    if (leveling_mode == LEVELING_MODE_CENTER_ONLY) {
        lvl_desc = "Quick 1-point center touch-off";
    } else if (leveling_mode == LEVELING_MODE_SKIP) {
        lvl_desc = "Skipped (flat Z=10.0 mm)";
    }

    printf("\n========================================================================\n");
    printf("  RESUME JOB SUMMARY\n");
    printf("========================================================================\n");
    printf("  Job File       : %s\n", job_file);
    printf("  Input Image    : %s (%s)\n", state->image_path, color_mode_name(state->color_mode));
    if (pass_select == PASS_SELECT_NEXT) {
        printf("  Passes to Plot : Next pass only (Pass %d: %s)\n",
               target_pass_idx + 1, color_pen_name(target_pen));
    } else if (pass_select == PASS_SELECT_SPECIFIC) {
        printf("  Passes to Plot : Specific pass (Pass %d: %s)\n",
               target_pass_idx + 1, color_pen_name(target_pen));
    } else {
        printf("  Passes to Plot : All remaining (pause & ask after each color)\n");
    }
    printf("  Serial Port    : %s\n", serial_port);
    printf("  Pen Pressure   : %+.2f mm\n", z_offset);
    printf("  XY Alignment   : %s\n", run_align ? "2-point paper hover check" : "Skipped");
    printf("  Z Calibration  : %s\n", lvl_desc);
    printf("========================================================================\n");
}

static void commit_session_settings(wizard_session_t *s,
                                    int dry_run,
                                    const char *image_path,
                                    color_mode_t color_mode,
                                    const char *serial_port,
                                    float z_offset,
                                    int skip_leveling,
                                    const char *preview_path,
                                    int staged,
                                    const char *job_file) {
    safe_copy(s->image_path, sizeof(s->image_path), image_path);
    if (!dry_run) {
        safe_copy(s->serial_port, sizeof(s->serial_port), serial_port);
    }
    if (preview_path[0] != '\0') {
        safe_copy(s->preview_path, sizeof(s->preview_path), preview_path);
    } else if (!dry_run) {
        s->preview_path[0] = '\0';
    }
    if (!dry_run && staged && job_file[0] != '\0') {
        safe_copy(s->job_file, sizeof(s->job_file), job_file);
    } else if (!dry_run) {
        s->job_file[0] = '\0';
    }

    memset(&s->args, 0, sizeof(s->args));
    s->args.dry_run = dry_run;
    s->args.image_filename = s->image_path;
    s->args.color_mode = color_mode;
    s->args.serial_port = dry_run ? NULL : s->serial_port;
    s->args.z_offset = z_offset;
    s->args.skip_leveling = skip_leveling;
    s->args.leveling_mode = skip_leveling ? LEVELING_MODE_SKIP : LEVELING_MODE_FULL_5POINT;
    s->args.preview_path = (preview_path[0] != '\0') ? s->preview_path : NULL;
    s->args.pass_select = PASS_SELECT_ALL;
    s->args.target_pass_index = -1;
    if (!dry_run && staged && s->job_file[0] != '\0') {
        s->args.job_file = s->job_file;
        s->args.interactive_stage_pause = 1;
    }
    s->has_previous = 1;
}

static int run_wizard_steps(wizard_session_t *s, int dry_run) {
    for (;;) {
        char image_path[PATH_MAX] = "";
        char serial_port[PATH_MAX] = "";
        char preview_path[PATH_MAX] = "";
        char job_file[PATH_MAX] = "";
        color_mode_t color_mode = s->has_previous ? s->args.color_mode : COLOR_MODE_MONO;
        float z_offset = s->has_previous ? s->args.z_offset : -0.10f;
        int skip_leveling = s->has_previous ? s->args.skip_leveling : 0;
        int staged = 0;

        int total_steps = dry_run ? 3 : 6;
        int step = 1;
        int rc = prompt_image(s, step++, total_steps, image_path, sizeof(image_path));
        if (rc != WIZ_OK) {
            return rc;
        }

        rc = prompt_color_mode(s, step++, total_steps, &color_mode);
        if (rc != WIZ_OK) {
            return rc;
        }

        if (!dry_run && color_mode != COLOR_MODE_MONO) {
            total_steps = 7;
            rc = prompt_schedule_and_job_file(s, step++, total_steps, image_path,
                                              &staged, job_file, sizeof(job_file));
            if (rc != WIZ_OK) {
                return rc;
            }
        }

        if (!dry_run) {
            const char *def_port = (s->has_previous && s->serial_port[0] != '\0')
                                   ? s->serial_port : NULL;
            rc = prompt_serial_port(def_port, step++, total_steps, serial_port, sizeof(serial_port));
            if (rc != WIZ_OK) {
                return rc;
            }

            rc = prompt_z_offset(z_offset, step++, total_steps, &z_offset);
            if (rc != WIZ_OK) {
                return rc;
            }

            rc = prompt_leveling(s, step++, total_steps, &skip_leveling);
            if (rc != WIZ_OK) {
                return rc;
            }
        }

        rc = prompt_preview_step(s, step++, total_steps, dry_run, preview_path, sizeof(preview_path));
        if (rc != WIZ_OK) {
            return rc;
        }

        /* Save answers as defaults even if the user edits or cancels at confirmation */
        commit_session_settings(s, dry_run, image_path, color_mode,
                                serial_port, z_offset, skip_leveling, preview_path,
                                staged, job_file);

        print_job_summary(dry_run, image_path, color_mode, serial_port,
                          z_offset, skip_leveling, preview_path, staged, job_file);

        int confirm = ask_yes_no("  Start now?", 1);
        if (confirm == WIZ_EOF) {
            return WIZ_EOF;
        }
        if (confirm == 1) {
            return WIZ_OK;
        }
        if (confirm < 0) {
            return WIZ_CANCEL;
        }

        printf("\n  1) Change settings (start over with these as defaults)\n");
        printf("  2) Back to main menu\n");
        char buf[64];
        if (read_line("  Choice [1]: ", buf, sizeof(buf)) < 0) {
            return WIZ_EOF;
        }
        if (is_quit(buf) || strcmp(buf, "2") == 0) {
            return WIZ_CANCEL;
        }
    }
}

static int run_resume_steps(wizard_session_t *s) {
    const int total_steps = 5;

    for (;;) {
        char job_path[PATH_MAX] = "";
        char serial_port[PATH_MAX] = "";
        char pass_spec[64] = "";
        job_state_t state;
        color_plan_t plan;
        memset(&state, 0, sizeof(state));
        memset(&plan, 0, sizeof(plan));

        int step = 1;
        int rc = prompt_job_file(s, step++, total_steps, job_path, sizeof(job_path), &state, &plan);
        if (rc != WIZ_OK) {
            return rc;
        }

        pass_select_mode_t pass_select = PASS_SELECT_NEXT;
        int target_pass_idx = -1;
        int interactive_pause = 0;

        rc = prompt_resume_pass_selection(&plan, &state, step++, total_steps,
                                          &pass_select, &target_pass_idx,
                                          &interactive_pause, pass_spec, sizeof(pass_spec));
        pen_color_t target_pen = (target_pass_idx >= 0 && target_pass_idx < plan.pass_count)
                                 ? plan.pass_order[target_pass_idx]
                                 : PEN_NONE;
        color_free_plan(&plan);
        if (rc != WIZ_OK) {
            return rc;
        }

        const char *def_port = (state.serial_port[0] != '\0')
                               ? state.serial_port
                               : ((s->has_previous && s->serial_port[0] != '\0') ? s->serial_port : NULL);
        rc = prompt_serial_port(def_port, step++, total_steps, serial_port, sizeof(serial_port));
        if (rc != WIZ_OK) {
            return rc;
        }

        float z_offset = state.z_offset;
        rc = prompt_z_offset(z_offset, step++, total_steps, &z_offset);
        if (rc != WIZ_OK) {
            return rc;
        }

        int run_align = 1;
        leveling_mode_t leveling_mode = LEVELING_MODE_FULL_5POINT;
        rc = prompt_resume_alignment_and_leveling(&state, step++, total_steps,
                                                  &run_align, &leveling_mode);
        if (rc != WIZ_OK) {
            return rc;
        }

        safe_copy(s->job_file, sizeof(s->job_file), job_path);
        safe_copy(s->image_path, sizeof(s->image_path), state.image_path);
        safe_copy(s->serial_port, sizeof(s->serial_port), serial_port);
        safe_copy(s->pass_spec, sizeof(s->pass_spec), pass_spec);

        memset(&s->args, 0, sizeof(s->args));
        s->args.resume_job = 1;
        s->args.job_file = s->job_file;
        s->args.image_filename = s->image_path;
        s->args.color_mode = state.color_mode;
        s->args.serial_port = s->serial_port;
        s->args.has_port_override = 1;
        s->args.z_offset = z_offset;
        s->args.has_z_offset_override = 1;
        s->args.pass_select = pass_select;
        s->args.target_pass_index = target_pass_idx;
        s->args.pass_spec = (s->pass_spec[0] != '\0') ? s->pass_spec : NULL;
        s->args.interactive_stage_pause = interactive_pause;
        s->args.run_alignment_check = run_align;
        s->args.alignment_explicit = 1;
        s->args.leveling_mode = leveling_mode;
        s->args.leveling_explicit = 1;
        s->args.skip_leveling = (leveling_mode == LEVELING_MODE_SKIP);
        s->has_previous = 1;

        print_resume_summary(s->job_file, &state, serial_port, z_offset,
                             pass_select, target_pass_idx, target_pen,
                             run_align, leveling_mode);

        int confirm = ask_yes_no("  Start now?", 1);
        if (confirm == WIZ_EOF) {
            return WIZ_EOF;
        }
        if (confirm == 1) {
            return WIZ_OK;
        }
        if (confirm < 0) {
            return WIZ_CANCEL;
        }

        printf("\n  1) Change settings (start over with these as defaults)\n");
        printf("  2) Back to main menu\n");
        char buf[64];
        if (read_line("  Choice [1]: ", buf, sizeof(buf)) < 0) {
            return WIZ_EOF;
        }
        if (is_quit(buf) || strcmp(buf, "2") == 0) {
            return WIZ_CANCEL;
        }
    }
}

void wizard_session_init(wizard_session_t *s) {
    if (s == NULL) {
        return;
    }
    memset(s, 0, sizeof(*s));
    safe_copy(s->browse_dir, sizeof(s->browse_dir), ".");
    s->args.color_mode = COLOR_MODE_MONO;
    s->args.z_offset = -0.10f;
}

void wizard_print_welcome(void) {
    printf("========================================================================\n");
    printf("  CNC PEN PLOTTER CONTROLLER (v2.3) - GUIDED MODE\n");
    printf("========================================================================\n");
    printf("  This assistant guides you step by step through every setting.\n");
    printf("  - Press ENTER to accept suggested defaults.\n");
    printf("  - Type 'q' at any prompt to go back to the main menu.\n");
    printf("  Tip: Try 'Preview only' first to check your image without a printer.\n");
}

int wizard_prompt_job(wizard_session_t *s) {
    if (s == NULL) {
        return 1;
    }

    for (;;) {
        printf("\n========================================================================\n");
        printf("  MAIN MENU\n");
        printf("========================================================================\n");
        printf("  1) Plot an image with the printer\n");
        printf("  2) Resume a saved multi-stage job (continue next color)\n");
        printf("  3) Preview only - simulate the result, no printer needed (recommended first)\n");
        printf("  4) Help - what do I need?\n");
        printf("  5) Quit\n\n");

        char buf[64];
        if (read_line("  Choose an option [1-5]: ", buf, sizeof(buf)) < 0) {
            return 1;
        }
        if (is_quit(buf) || strcmp(buf, "5") == 0) {
            return 1;
        }
        if (strcmp(buf, "4") == 0 || strcasecmp(buf, "help") == 0 || strcmp(buf, "?") == 0) {
            print_help_screen();
            continue;
        }

        int step_rc = WIZ_CANCEL;
        if (strcmp(buf, "1") == 0) {
            step_rc = run_wizard_steps(s, 0);
        } else if (strcmp(buf, "2") == 0) {
            step_rc = run_resume_steps(s);
        } else if (strcmp(buf, "3") == 0) {
            step_rc = run_wizard_steps(s, 1);
        } else {
            printf("  Please choose 1, 2, 3, 4, or 5.\n");
            continue;
        }

        if (step_rc == WIZ_OK) {
            return 0;
        }
        if (step_rc == WIZ_EOF) {
            return 1;
        }
        printf("\n  Cancelled. Returning to main menu.\n");
    }
}

void wizard_finish_job(int status, const cli_args_t *args) {
    printf("\n");
    if (status == 0) {
        if (args != NULL && args->dry_run && args->preview_path != NULL) {
            printf("  Job finished successfully! Preview saved to '%s'.\n", args->preview_path);
        } else {
            printf("  Job finished successfully!\n");
        }
    } else {
        printf("  The job did not complete (see messages above).\n");
        printf("  Nothing is lost - you can adjust your settings and try again.\n");
    }

    printf("\n  >>> Press [ENTER] to return to the main menu... ");
    fflush(stdout);
    ui_wait_for_enter();
}
