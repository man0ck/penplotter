#include "job_state.h"
#include "config.h"

#include <ctype.h>
#include <errno.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

static void copy_str(char *dst, size_t dst_size, const char *src) {
    if (dst_size == 0) {
        return;
    }
    if (src == NULL) {
        dst[0] = '\0';
        return;
    }
    size_t len = strlen(src);
    if (len >= dst_size) {
        len = dst_size - 1;
    }
    memcpy(dst, src, len);
    dst[len] = '\0';
}

static int parse_int_strict(const char *s, int *out_val) {
    if (s == NULL || s[0] == '\0') {
        return -1;
    }
    errno = 0;
    char *endptr = NULL;
    long v = strtol(s, &endptr, 10);
    if (errno != 0 || endptr == s || *endptr != '\0' || v < -2147483647L || v > 2147483647L) {
        return -1;
    }
    *out_val = (int)v;
    return 0;
}

static int parse_float_strict(const char *s, float *out_val) {
    if (s == NULL || s[0] == '\0') {
        return -1;
    }
    errno = 0;
    char *endptr = NULL;
    float v = strtof(s, &endptr);
    if (errno != 0 || endptr == s || *endptr != '\0' || !isfinite(v)) {
        return -1;
    }
    *out_val = v;
    return 0;
}

static int parse_double_strict(const char *s, double *out_val) {
    if (s == NULL || s[0] == '\0') {
        return -1;
    }
    errno = 0;
    char *endptr = NULL;
    double v = strtod(s, &endptr);
    if (errno != 0 || endptr == s || *endptr != '\0' || !isfinite(v)) {
        return -1;
    }
    *out_val = v;
    return 0;
}

static const char *color_mode_lower_name(color_mode_t mode) {
    switch (mode) {
        case COLOR_MODE_MONO:
            return "mono";
        case COLOR_MODE_RGB:
            return "rgb";
        case COLOR_MODE_RGBK:
            return "rgbk";
        case COLOR_MODE_CMYK:
            return "cmyk";
        default:
            return "mono";
    }
}

void job_state_init(job_state_t *state,
                    const char *image_path,
                    const char *serial_port,
                    float z_offset,
                    const color_plan_t *plan) {
    if (state == NULL || plan == NULL) {
        return;
    }

    memset(state, 0, sizeof(*state));
    state->version = JOB_STATE_VERSION;
    copy_str(state->image_path, sizeof(state->image_path), image_path);
    copy_str(state->serial_port, sizeof(state->serial_port), serial_port);
    state->color_mode = plan->mode;
    state->z_offset = z_offset;
    state->target_width = plan->dim.target_width;
    state->target_height = plan->dim.target_height;
    state->pass_count = plan->pass_count;

    for (int i = 0; i < MAX_COLOR_PASSES; i++) {
        if (i < plan->pass_count) {
            state->pass_status[i] = (plan->pass_dots[i] > 0)
                                    ? PASS_STATUS_PENDING
                                    : PASS_STATUS_EMPTY;
        } else {
            state->pass_status[i] = PASS_STATUS_EMPTY;
        }
    }

    leveling_init_flat(&state->mesh, plan->dim);
}

int job_state_save(const char *path, const job_state_t *state) {
    if (path == NULL || path[0] == '\0' || state == NULL) {
        return -1;
    }

    FILE *fp = fopen(path, "w");
    if (fp == NULL) {
        return -1;
    }

    fprintf(fp, "# CNC Pen Plotter multi-stage job state\n");
    fprintf(fp, "version=%d\n", state->version);
    fprintf(fp, "image_path=%s\n", state->image_path);
    fprintf(fp, "serial_port=%s\n", state->serial_port);
    fprintf(fp, "color_mode=%s\n", color_mode_lower_name(state->color_mode));
    fprintf(fp, "z_offset=%.4f\n", state->z_offset);
    fprintf(fp, "target_width=%d\n", state->target_width);
    fprintf(fp, "target_height=%d\n", state->target_height);
    fprintf(fp, "pass_count=%d\n", state->pass_count);
    for (int i = 0; i < MAX_COLOR_PASSES; i++) {
        fprintf(fp, "pass_status_%d=%d\n", i, (int)state->pass_status[i]);
    }
    for (int i = 0; i < MAX_COLOR_PASSES; i++) {
        fprintf(fp, "pass_seconds_%d=%.3f\n", i, state->pass_seconds[i]);
    }
    fprintf(fp, "completed_dots=%d\n", state->completed_dots);
    fprintf(fp, "completed_seconds=%.3f\n", state->completed_seconds);

    fprintf(fp, "mesh_enabled=%d\n", state->mesh.enabled);
    fprintf(fp, "mesh_x_min=%.4f\n", state->mesh.x_min);
    fprintf(fp, "mesh_x_max=%.4f\n", state->mesh.x_max);
    fprintf(fp, "mesh_y_min=%.4f\n", state->mesh.y_min);
    fprintf(fp, "mesh_y_max=%.4f\n", state->mesh.y_max);
    fprintf(fp, "mesh_z_pen_ref=%.4f\n", state->mesh.z_pen_ref);
    fprintf(fp, "mesh_delta_fl=%.4f\n", state->mesh.delta_fl);
    fprintf(fp, "mesh_delta_fr=%.4f\n", state->mesh.delta_fr);
    fprintf(fp, "mesh_delta_br=%.4f\n", state->mesh.delta_br);
    fprintf(fp, "mesh_delta_bl=%.4f\n", state->mesh.delta_bl);
    fprintf(fp, "mesh_min_delta=%.4f\n", state->mesh.min_delta);
    fprintf(fp, "mesh_max_delta=%.4f\n", state->mesh.max_delta);

    int write_err = ferror(fp);
    if (fclose(fp) != 0 || write_err != 0) {
        return -1;
    }
    return 0;
}

int job_state_load(const char *path, job_state_t *out_state) {
    if (path == NULL || path[0] == '\0' || out_state == NULL) {
        return -1;
    }

    FILE *fp = fopen(path, "r");
    if (fp == NULL) {
        return -1;
    }

    job_state_t s;
    memset(&s, 0, sizeof(s));
    int has_version = 0;
    int has_image = 0;
    int has_mode = 0;
    int has_w = 0;
    int has_h = 0;
    int has_pass_count = 0;

    char line[PATH_MAX + 256];
    while (fgets(line, (int)sizeof(line), fp) != NULL) {
        size_t len = strlen(line);
        while (len > 0 && (line[len - 1] == '\n' || line[len - 1] == '\r')) {
            line[--len] = '\0';
        }
        if (len == 0 || line[0] == '#') {
            continue;
        }

        char *eq = strchr(line, '=');
        if (eq == NULL) {
            continue;
        }
        *eq = '\0';
        const char *key = line;
        const char *val = eq + 1;

        if (strcmp(key, "version") == 0) {
            if (parse_int_strict(val, &s.version) != 0) {
                fclose(fp);
                return -1;
            }
            has_version = 1;
        } else if (strcmp(key, "image_path") == 0) {
            copy_str(s.image_path, sizeof(s.image_path), val);
            has_image = (s.image_path[0] != '\0');
        } else if (strcmp(key, "serial_port") == 0) {
            copy_str(s.serial_port, sizeof(s.serial_port), val);
        } else if (strcmp(key, "color_mode") == 0) {
            if (color_parse_mode(val, &s.color_mode) != 0) {
                fclose(fp);
                return -1;
            }
            has_mode = 1;
        } else if (strcmp(key, "z_offset") == 0) {
            if (parse_float_strict(val, &s.z_offset) != 0) {
                fclose(fp);
                return -1;
            }
        } else if (strcmp(key, "target_width") == 0) {
            if (parse_int_strict(val, &s.target_width) != 0) {
                fclose(fp);
                return -1;
            }
            has_w = 1;
        } else if (strcmp(key, "target_height") == 0) {
            if (parse_int_strict(val, &s.target_height) != 0) {
                fclose(fp);
                return -1;
            }
            has_h = 1;
        } else if (strcmp(key, "pass_count") == 0) {
            if (parse_int_strict(val, &s.pass_count) != 0) {
                fclose(fp);
                return -1;
            }
            has_pass_count = 1;
        } else if (strncmp(key, "pass_status_", 12) == 0 &&
                   key[12] >= '0' && key[12] <= '3' && key[13] == '\0') {
            int idx = key[12] - '0';
            int st_val = 0;
            if (parse_int_strict(val, &st_val) != 0 || st_val < 0 || st_val > 2) {
                fclose(fp);
                return -1;
            }
            s.pass_status[idx] = (pass_status_t)st_val;
        } else if (strncmp(key, "pass_seconds_", 13) == 0 &&
                   key[13] >= '0' && key[13] <= '3' && key[14] == '\0') {
            int idx = key[13] - '0';
            double sec_val = 0.0;
            if (parse_double_strict(val, &sec_val) != 0 || sec_val < 0.0) {
                fclose(fp);
                return -1;
            }
            s.pass_seconds[idx] = sec_val;
        } else if (strcmp(key, "completed_dots") == 0) {
            if (parse_int_strict(val, &s.completed_dots) != 0 || s.completed_dots < 0) {
                fclose(fp);
                return -1;
            }
        } else if (strcmp(key, "completed_seconds") == 0) {
            if (parse_double_strict(val, &s.completed_seconds) != 0 || s.completed_seconds < 0.0) {
                fclose(fp);
                return -1;
            }
        } else if (strcmp(key, "mesh_enabled") == 0) {
            if (parse_int_strict(val, &s.mesh.enabled) != 0) {
                fclose(fp);
                return -1;
            }
        } else if (strcmp(key, "mesh_x_min") == 0) {
            if (parse_float_strict(val, &s.mesh.x_min) != 0) {
                fclose(fp);
                return -1;
            }
        } else if (strcmp(key, "mesh_x_max") == 0) {
            if (parse_float_strict(val, &s.mesh.x_max) != 0) {
                fclose(fp);
                return -1;
            }
        } else if (strcmp(key, "mesh_y_min") == 0) {
            if (parse_float_strict(val, &s.mesh.y_min) != 0) {
                fclose(fp);
                return -1;
            }
        } else if (strcmp(key, "mesh_y_max") == 0) {
            if (parse_float_strict(val, &s.mesh.y_max) != 0) {
                fclose(fp);
                return -1;
            }
        } else if (strcmp(key, "mesh_z_pen_ref") == 0) {
            if (parse_float_strict(val, &s.mesh.z_pen_ref) != 0) {
                fclose(fp);
                return -1;
            }
        } else if (strcmp(key, "mesh_delta_fl") == 0) {
            if (parse_float_strict(val, &s.mesh.delta_fl) != 0) {
                fclose(fp);
                return -1;
            }
        } else if (strcmp(key, "mesh_delta_fr") == 0) {
            if (parse_float_strict(val, &s.mesh.delta_fr) != 0) {
                fclose(fp);
                return -1;
            }
        } else if (strcmp(key, "mesh_delta_br") == 0) {
            if (parse_float_strict(val, &s.mesh.delta_br) != 0) {
                fclose(fp);
                return -1;
            }
        } else if (strcmp(key, "mesh_delta_bl") == 0) {
            if (parse_float_strict(val, &s.mesh.delta_bl) != 0) {
                fclose(fp);
                return -1;
            }
        } else if (strcmp(key, "mesh_min_delta") == 0) {
            if (parse_float_strict(val, &s.mesh.min_delta) != 0) {
                fclose(fp);
                return -1;
            }
        } else if (strcmp(key, "mesh_max_delta") == 0) {
            if (parse_float_strict(val, &s.mesh.max_delta) != 0) {
                fclose(fp);
                return -1;
            }
        }
    }

    fclose(fp);

    if (!has_version || s.version != JOB_STATE_VERSION ||
        !has_image || !has_mode || !has_w || !has_h || !has_pass_count ||
        s.target_width <= 0 || s.target_height <= 0 ||
        s.pass_count < 1 || s.pass_count > MAX_COLOR_PASSES ||
        s.z_offset < -MAX_Z_OFFSET || s.z_offset > MAX_Z_OFFSET) {
        return -1;
    }

    *out_state = s;
    return 0;
}

int job_state_validate_plan(const job_state_t *state, const color_plan_t *plan) {
    if (state == NULL || plan == NULL) {
        return -1;
    }
    if (state->color_mode != plan->mode) {
        return -1;
    }
    if (state->target_width != plan->dim.target_width ||
        state->target_height != plan->dim.target_height) {
        return -1;
    }
    if (state->pass_count != plan->pass_count) {
        return -1;
    }
    return 0;
}

int job_state_next_pending_pass(const job_state_t *state, const color_plan_t *plan) {
    if (state == NULL || plan == NULL) {
        return -1;
    }
    for (int i = 0; i < plan->pass_count; i++) {
        if (state->pass_status[i] == PASS_STATUS_PENDING && plan->pass_dots[i] > 0) {
            return i;
        }
    }
    return -1;
}

int job_state_count_remaining(const job_state_t *state, const color_plan_t *plan) {
    if (state == NULL || plan == NULL) {
        return 0;
    }
    int count = 0;
    for (int i = 0; i < plan->pass_count; i++) {
        if (state->pass_status[i] == PASS_STATUS_PENDING && plan->pass_dots[i] > 0) {
            count++;
        }
    }
    return count;
}

int job_state_default_path(const char *image_path, char *out_path, size_t out_size) {
    if (out_path == NULL || out_size == 0) {
        return -1;
    }

    const char *base = "job";
    if (image_path != NULL && image_path[0] != '\0') {
        const char *slash = strrchr(image_path, '/');
        base = (slash != NULL && slash[1] != '\0') ? (slash + 1) : image_path;
    }

    const char *dot = strrchr(base, '.');
    size_t stem_len = (dot != NULL && dot != base) ? (size_t)(dot - base) : strlen(base);
    if (stem_len == 0) {
        base = "job";
        stem_len = 3;
    }

    const char *ext = DEFAULT_JOB_EXT;
    size_t ext_len = strlen(ext);
    if (stem_len + ext_len >= out_size) {
        return -1;
    }

    memcpy(out_path, base, stem_len);
    memcpy(out_path + stem_len, ext, ext_len + 1);
    return 0;
}

int job_state_resolve_pass_spec(const char *spec,
                                const color_plan_t *plan,
                                const job_state_t *state,
                                int *out_pass_index) {
    if (spec == NULL || plan == NULL || out_pass_index == NULL) {
        return -1;
    }

    if (strcasecmp(spec, "next") == 0) {
        int next_idx = job_state_next_pending_pass(state, plan);
        if (next_idx < 0) {
            return -1;
        }
        *out_pass_index = next_idx;
        return 0;
    }

    int idx = -1;
    if (parse_int_strict(spec, &idx) == 0) {
        if (idx >= 1 && idx <= plan->pass_count) {
            if (plan->pass_dots[idx - 1] <= 0) {
                return -1;
            }
            *out_pass_index = idx - 1;
            return 0;
        }
        return -1;
    }

    for (int i = 0; i < plan->pass_count; i++) {
        const char *pen_name = color_pen_name(plan->pass_order[i]);
        if (strcasecmp(spec, pen_name) == 0) {
            if (plan->pass_dots[i] <= 0) {
                return -1;
            }
            *out_pass_index = i;
            return 0;
        }
    }

    return -1;
}
