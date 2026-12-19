#include "serial.h"
#include "config.h"

#include <errno.h>
#include <fcntl.h>
#include <math.h>
#include <poll.h>
#include <stdarg.h>
#include <stdlib.h>
#include <string.h>
#include <termios.h>
#include <unistd.h>

int serial_open(serial_conn_t *conn, const char *port_name, const char *log_path) {
    if (conn == NULL || port_name == NULL || log_path == NULL) {
        return -1;
    }

    conn->fd = -1;
    conn->logfile = fopen(log_path, "w");
    if (conn->logfile == NULL) {
        perror("Could not create log file");
        return -1;
    }

    int fd = open(port_name, O_RDWR | O_NOCTTY | O_SYNC);
    if (fd < 0) {
        perror("Failed to open serial port");
        fclose(conn->logfile);
        conn->logfile = NULL;
        return -1;
    }

    struct termios tty;
    if (tcgetattr(fd, &tty) != 0) {
        perror("Failed to get serial attributes");
        close(fd);
        fclose(conn->logfile);
        conn->logfile = NULL;
        return -1;
    }

    cfsetospeed(&tty, B115200);
    cfsetispeed(&tty, B115200);

    tty.c_cflag |= (CLOCAL | CREAD);
    tty.c_cflag &= ~PARENB;
    tty.c_cflag &= ~CSTOPB;
    tty.c_cflag &= ~CSIZE;
    tty.c_cflag |= CS8;
    tty.c_cflag &= ~CRTSCTS;
    tty.c_iflag &= ~(IXON | IXOFF | IXANY | ICRNL | INLCR | IGNCR | ISTRIP | BRKINT | PARMRK);
    tty.c_lflag &= ~(ICANON | ECHO | ECHOE | ISIG);
    tty.c_oflag &= ~OPOST;
    tty.c_cc[VMIN] = 1;
    tty.c_cc[VTIME] = 0;

    if (tcsetattr(fd, TCSANOW, &tty) != 0) {
        perror("Failed to configure serial port");
        close(fd);
        fclose(conn->logfile);
        conn->logfile = NULL;
        return -1;
    }

    conn->fd = fd;
    fprintf(conn->logfile, "--- Start Plotter Communication ---\n");
    fflush(conn->logfile);

    sleep(SERIAL_BOOT_DELAY_SEC);
    serial_drain_rx(conn, 250);
    return 0;
}

int serial_drain_rx(serial_conn_t *conn, int idle_timeout_ms) {
    if (conn == NULL || conn->fd < 0) {
        return -1;
    }
    if (idle_timeout_ms < 0) {
        idle_timeout_ms = 0;
    }

    int total_drained = 0;
    char line[512];
    size_t line_pos = 0;

    for (;;) {
        struct pollfd pfd;
        pfd.fd = conn->fd;
        pfd.events = POLLIN;
        pfd.revents = 0;

        int prc = poll(&pfd, 1, idle_timeout_ms);
        if (prc == 0) {
            break;
        }
        if (prc < 0) {
            if (errno == EINTR) {
                continue;
            }
            return -1;
        }
        if (!(pfd.revents & (POLLIN | POLLERR | POLLHUP))) {
            break;
        }

        char chunk[256];
        ssize_t n = read(conn->fd, chunk, sizeof(chunk));
        if (n < 0) {
            if (errno == EINTR) {
                continue;
            }
            return -1;
        }
        if (n == 0) {
            break;
        }

        total_drained += (int)n;

        if (conn->logfile != NULL) {
            for (ssize_t i = 0; i < n; i++) {
                char c = chunk[i];
                if (c == '\r') {
                    continue;
                }
                if (c == '\n') {
                    line[line_pos] = '\0';
                    fprintf(conn->logfile, "RX (boot/flush): %s\n", line);
                    line_pos = 0;
                } else if (line_pos < sizeof(line) - 1) {
                    line[line_pos++] = c;
                } else {
                    line[line_pos] = '\0';
                    fprintf(conn->logfile, "RX (boot/flush): %s\n", line);
                    line_pos = 0;
                    line[line_pos++] = c;
                }
            }
            fflush(conn->logfile);
        }
    }

    if (conn->logfile != NULL && line_pos > 0) {
        line[line_pos] = '\0';
        fprintf(conn->logfile, "RX (boot/flush): %s\n", line);
        fflush(conn->logfile);
    }

    return total_drained;
}

int serial_parse_m211_max(const char *line, float *out_max_x, float *out_max_y) {
    if (line == NULL || out_max_x == NULL || out_max_y == NULL) {
        return -1;
    }

    const char *max_ptr = strstr(line, "Max:");
    if (max_ptr == NULL) {
        return -1;
    }
    max_ptr += 4;

    const char *x_ptr = strchr(max_ptr, 'X');
    const char *y_ptr = strchr(max_ptr, 'Y');
    if (x_ptr == NULL || y_ptr == NULL) {
        return -1;
    }

    char *end_x = NULL;
    float max_x = strtof(x_ptr + 1, &end_x);
    if (end_x == x_ptr + 1 || !isfinite(max_x) || max_x <= 0.0f) {
        return -1;
    }

    char *end_y = NULL;
    float max_y = strtof(y_ptr + 1, &end_y);
    if (end_y == y_ptr + 1 || !isfinite(max_y) || max_y <= 0.0f) {
        return -1;
    }

    *out_max_x = max_x;
    *out_max_y = max_y;
    return 0;
}

int serial_query_soft_endstops(serial_conn_t *conn, float *out_max_x, float *out_max_y) {
    if (conn == NULL || conn->fd < 0 || out_max_x == NULL || out_max_y == NULL) {
        return -1;
    }

    const char *cmd = "M211";
    if (write(conn->fd, cmd, strlen(cmd)) < 0) {
        perror("Error writing M211 command to serial port");
        return -1;
    }
    if (write(conn->fd, "\n", 1) < 0) {
        perror("Error writing newline to serial port");
        return -1;
    }

    if (conn->logfile != NULL) {
        fprintf(conn->logfile, "TX: %s\n", cmd);
        fflush(conn->logfile);
    }

    char buf[512];
    int pos = 0;
    int found = 0;
    float max_x = 0.0f;
    float max_y = 0.0f;

    while (1) {
        char c;
        ssize_t n = read(conn->fd, &c, 1);

        if (n > 0) {
            buf[pos++] = c;
            if (pos >= (int)sizeof(buf) - 1) {
                fprintf(stderr, "Error: Serial RX buffer overflow\n");
                return -1;
            }

            if (c == '\n') {
                buf[pos] = '\0';
                if (conn->logfile != NULL) {
                    fprintf(conn->logfile, "RX: %s", buf);
                    fflush(conn->logfile);
                }

                if (!found && serial_parse_m211_max(buf, &max_x, &max_y) == 0) {
                    found = 1;
                }

                if (strncmp(buf, "ok", 2) == 0) {
                    break;
                }
                pos = 0;
            }
        } else if (n < 0) {
            perror("Error reading from serial port");
            return -1;
        }
    }

    if (found) {
        *out_max_x = max_x;
        *out_max_y = max_y;
        return 1;
    }
    return 0;
}

int serial_send_gcode(serial_conn_t *conn, const char *cmd) {
    if (conn == NULL || conn->fd < 0 || cmd == NULL) {
        return -1;
    }

    char buf[512];
    int pos = 0;

    if (write(conn->fd, cmd, strlen(cmd)) < 0) {
        perror("Error writing command to serial port");
        return -1;
    }
    if (write(conn->fd, "\n", 1) < 0) {
        perror("Error writing newline to serial port");
        return -1;
    }

    if (conn->logfile != NULL) {
        fprintf(conn->logfile, "TX: %s\n", cmd);
        fflush(conn->logfile);
    }

    while (1) {
        char c;
        ssize_t n = read(conn->fd, &c, 1);

        if (n > 0) {
            buf[pos++] = c;
            if (pos >= (int)sizeof(buf) - 1) {
                fprintf(stderr, "Error: Serial RX buffer overflow\n");
                return -1;
            }

            if (c == '\n') {
                buf[pos] = '\0';
                if (conn->logfile != NULL) {
                    fprintf(conn->logfile, "RX: %s", buf);
                    fflush(conn->logfile);
                }

                if (strncmp(buf, "ok", 2) == 0) {
                    break;
                }
                pos = 0;
            }
        } else if (n < 0) {
            perror("Error reading from serial port");
            return -1;
        }
    }

    return 0;
}

int serial_send_gcode_fmt(serial_conn_t *conn, const char *fmt, ...) {
    char cmd[128];
    va_list args;

    va_start(args, fmt);
    int written = vsnprintf(cmd, sizeof(cmd), fmt, args);
    va_end(args);

    if (written < 0 || written >= (int)sizeof(cmd)) {
        fprintf(stderr, "Error: Formatted G-code command truncated or invalid\n");
        return -1;
    }

    return serial_send_gcode(conn, cmd);
}

void serial_close(serial_conn_t *conn) {
    if (conn == NULL) {
        return;
    }

    if (conn->logfile != NULL) {
        fprintf(conn->logfile, "--- End Plotter Communication ---\n");
        fclose(conn->logfile);
        conn->logfile = NULL;
    }

    if (conn->fd >= 0) {
        close(conn->fd);
        conn->fd = -1;
    }
}
