#include "wizard.h"
#include "config.h"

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

static size_t list_images_in_dir(const char *dir_path, char ***out_names) {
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
        if (!has_supported_image_ext(ent->d_name)) {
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
    printf("  TGA, PPM, PGM. The image is automatically scaled to fit on the paper\n");
    printf("  (max %d x %d mm), and transparent areas are treated as white paper.\n",
           MAX_PRINT_WIDTH_MM, MAX_PRINT_HEIGHT_MM);

    for (;;) {
        char **files = NULL;
        size_t count = list_images_in_dir(s->browse_dir, &files);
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

static int prompt_serial_port(const wizard_session_t *s, int step, int total_steps, char *out_port, size_t out_size) {
    print_step_header(step, total_steps, "CHOOSE PRINTER USB PORT");
    printf("  This is the USB connection to your 3D printer. Plug in the USB cable\n");
    printf("  and switch the printer ON before scanning.\n");

    for (;;) {
        detected_port_t ports[WIZARD_MAX_PORTS];
        int count = scan_serial_ports(ports, WIZARD_MAX_PORTS);

        const char *def_port = NULL;
        if (s->has_previous && s->serial_port[0] != '\0' && access(s->serial_port, F_OK) == 0) {
            def_port = s->serial_port;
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

static int prompt_z_offset(const wizard_session_t *s, int step, int total_steps, float *out_z) {
    static const float presets[4] = {-0.10f, 0.00f, -0.20f, 0.10f};
    float def_z = s->has_previous ? s->args.z_offset : -0.10f;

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
    printf("  fast 1.0 mm pen lift. Recommended for all plots.\n\n");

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

static void print_help_screen(void) {
    printf("\n========================================================================\n");
    printf("  HELP - WHAT DO I NEED?\n");
    printf("========================================================================\n");
    printf("  To plot on paper, you need:\n");
    printf("    1. A 3D printer (e.g., Ender 3) with a pen mount, connected by USB.\n");
    printf("    2. Paper taped or clipped flat onto the print bed.\n");
    printf("    3. One pen (for mono) or 3-4 colored pens (for rgb/rgbk/cmyk).\n");
    printf("    4. An input image file (PNG, JPG, BMP, etc.).\n\n");
    printf("  New here? Start with '2) Preview only'!\n");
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
                              const char *preview_path) {
    printf("\n========================================================================\n");
    printf("  JOB SUMMARY\n");
    printf("========================================================================\n");
    printf("  Mode           : %s\n", dry_run ? "Preview only (no printer)" : "Plot with printer");
    printf("  Input Image    : %s\n", image_path);
    printf("  Color Mode     : %s (%s)\n", color_mode_name(color_mode), color_mode_pens_desc(color_mode));
    if (!dry_run) {
        printf("  Serial Port    : %s\n", serial_port);
        printf("  Pen Pressure   : %+.2f mm\n", z_offset);
        printf("  Paper Leveling : %s\n", skip_leveling ? "Skipped (flat Z=10.0 mm)" : "Enabled (5-point interactive)");
        printf("  Preview Image  : %s\n", (preview_path[0] != '\0') ? preview_path : "None");
    } else {
        printf("  Preview Output : %s\n", preview_path);
    }
    printf("========================================================================\n");
}

static void commit_session_settings(wizard_session_t *s,
                                    int dry_run,
                                    const char *image_path,
                                    color_mode_t color_mode,
                                    const char *serial_port,
                                    float z_offset,
                                    int skip_leveling,
                                    const char *preview_path) {
    safe_copy(s->image_path, sizeof(s->image_path), image_path);
    if (!dry_run) {
        safe_copy(s->serial_port, sizeof(s->serial_port), serial_port);
    }
    if (preview_path[0] != '\0') {
        safe_copy(s->preview_path, sizeof(s->preview_path), preview_path);
    } else if (!dry_run) {
        s->preview_path[0] = '\0';
    }

    memset(&s->args, 0, sizeof(s->args));
    s->args.dry_run = dry_run;
    s->args.image_filename = s->image_path;
    s->args.color_mode = color_mode;
    s->args.serial_port = dry_run ? NULL : s->serial_port;
    s->args.z_offset = z_offset;
    s->args.skip_leveling = skip_leveling;
    s->args.preview_path = (preview_path[0] != '\0') ? s->preview_path : NULL;
    s->has_previous = 1;
}

static int run_wizard_steps(wizard_session_t *s, int dry_run) {
    int total_steps = dry_run ? 3 : 6;

    for (;;) {
        char image_path[PATH_MAX] = "";
        char serial_port[PATH_MAX] = "";
        char preview_path[PATH_MAX] = "";
        color_mode_t color_mode = s->has_previous ? s->args.color_mode : COLOR_MODE_MONO;
        float z_offset = s->has_previous ? s->args.z_offset : -0.10f;
        int skip_leveling = s->has_previous ? s->args.skip_leveling : 0;

        int step = 1;
        int rc = prompt_image(s, step++, total_steps, image_path, sizeof(image_path));
        if (rc != WIZ_OK) {
            return rc;
        }

        rc = prompt_color_mode(s, step++, total_steps, &color_mode);
        if (rc != WIZ_OK) {
            return rc;
        }

        if (!dry_run) {
            rc = prompt_serial_port(s, step++, total_steps, serial_port, sizeof(serial_port));
            if (rc != WIZ_OK) {
                return rc;
            }

            rc = prompt_z_offset(s, step++, total_steps, &z_offset);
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
                                serial_port, z_offset, skip_leveling, preview_path);

        print_job_summary(dry_run, image_path, color_mode, serial_port,
                          z_offset, skip_leveling, preview_path);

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
    printf("  CNC PEN PLOTTER CONTROLLER (v2.2) - GUIDED MODE\n");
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
        printf("  2) Preview only - simulate the result, no printer needed (recommended first)\n");
        printf("  3) Help - what do I need?\n");
        printf("  4) Quit\n\n");

        char buf[64];
        if (read_line("  Choose an option [1-4]: ", buf, sizeof(buf)) < 0) {
            return 1;
        }
        if (is_quit(buf) || strcmp(buf, "4") == 0) {
            return 1;
        }
        if (strcmp(buf, "3") == 0 || strcasecmp(buf, "help") == 0 || strcmp(buf, "?") == 0) {
            print_help_screen();
            continue;
        }

        int dry_run = -1;
        if (strcmp(buf, "1") == 0) {
            dry_run = 0;
        } else if (strcmp(buf, "2") == 0) {
            dry_run = 1;
        } else {
            printf("  Please choose 1, 2, 3, or 4.\n");
            continue;
        }

        int step_rc = run_wizard_steps(s, dry_run);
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
