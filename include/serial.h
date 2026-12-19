#ifndef PENPLOTTER_SERIAL_H
#define PENPLOTTER_SERIAL_H

#include <stdio.h>

/**
 * @file serial.h
 * @brief POSIX UART communication and G-code streaming interface for Marlin firmware.
 */

/**
 * @brief Encapsulates an active serial connection and its communication log stream.
 */
typedef struct {
    int fd;
    FILE *logfile;
} serial_conn_t;

/**
 * @brief Opens the UART serial port (115200 8N1, raw blocking mode) and initializes TX/RX logging.
 *
 * @param conn      Pointer to the serial connection structure to initialize.
 * @param port_name Device path to the serial interface (e.g., "/dev/ttyUSB0").
 * @param log_path  File path where TX/RX G-code traffic will be logged.
 * @return int      0 on success, -1 on failure.
 */
int serial_open(serial_conn_t *conn, const char *port_name, const char *log_path);

/**
 * @brief Drains any pending boot banners or stale bytes from the serial RX buffer.
 *
 * Reads until the line stays idle for idle_timeout_ms and logs discarded lines to
 * conn->logfile (if open) with an "RX (boot/flush): " prefix.
 *
 * @param conn            Pointer to an active serial connection.
 * @param idle_timeout_ms Idle timeout in milliseconds before returning.
 * @return int            Total number of bytes drained (>= 0), or -1 on error.
 */
int serial_drain_rx(serial_conn_t *conn, int idle_timeout_ms);

/**
 * @brief Transmits a single G-code command and blocks synchronously until Marlin replies "ok\n".
 *
 * @param conn Pointer to an active serial connection.
 * @param cmd  Null-terminated G-code string without trailing newline.
 * @return int 0 on success, -1 on serial I/O error.
 */
int serial_send_gcode(serial_conn_t *conn, const char *cmd);

/**
 * @brief Formats and transmits a G-code command using printf-style syntax.
 *
 * @param conn Pointer to an active serial connection.
 * @param fmt  printf-compatible format string.
 * @return int 0 on success, -1 on formatting or serial I/O error.
 */
int serial_send_gcode_fmt(serial_conn_t *conn, const char *fmt, ...)
    __attribute__((format(printf, 2, 3)));

/**
 * @brief Closes the serial file descriptor and flushes/closes the communication log file.
 *
 * @param conn Pointer to the serial connection structure to close.
 */
void serial_close(serial_conn_t *conn);

#endif // PENPLOTTER_SERIAL_H
