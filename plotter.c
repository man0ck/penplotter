#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <fcntl.h>
#include <termios.h>
#include <unistd.h>
#include <time.h> 

#define STB_IMAGE_IMPLEMENTATION
#include "stb_image.h"

// --- CONFIGURABLE PLOTTER CONSTANTS ---

// Physical dimensions and offsets of the plotter bed in mm
const float PHYSICAL_OFFSET_X = 62.0f; // X-offset from the printer's home position (0,0) to the start of the usable plotting area on the paper.
const float PHYSICAL_OFFSET_Y = 30.0f; // Y-offset from the printer's home position (0,0) to the start of the usable plotting area on the paper.
const int MAX_PRINT_WIDTH_MM = 173;
const int MAX_PRINT_HEIGHT_MM = 195;

// Safe position for tool changes in mm
const float TOOL_CHANGE_X = 45.0f;
const float TOOL_CHANGE_Y = 35.0f;

// Z-axis heights in mm
const float VIRTUAL_ZERO_PLANE_Z = 10.0f; // The reference Z-height for tool changes
const float TOOL_LIFT_HEIGHT = 1.5f;      // Safe travel height above the zero plane
const float MAX_Z_OFFSET = 2.0f;          // Safety limit for user-provided Z-offset

// Plotting parameters
const float DOT_PITCH_MM = 1.0f;     // The distance between dots, effectively the plot resolution. 1.0 = 1 dot/mm.
const int GRAYSCALE_THRESHOLD = 128; // Value below which a pixel is considered "black"
const int DOT_DWELL_MS = 100;        // Milliseconds to pause the pen on the paper for each dot

// --- DATA STRUCTURES ---

/**
 * @brief Structure holding both original and calculated target image dimensions.
 */
typedef struct {
    int orig_width;
    int orig_height;
    int target_width;
    int target_height;
} image_dim_t;

/**
 * @brief Global file pointer for logging serial communication (TX/RX).
 */
FILE *logfile;

// --- HARDWARE COMMUNICATION ---

/**
 * @brief Sends a G-code command over the serial port and blocks until "ok\n" is received.
 *
 * Logs both transmitted (TX) and received (RX) data to the global logfile.
 * @param fd The file descriptor of the open serial port.
 * @param cmd The null-terminated G-code string to send.
 */
void send_gcode(int fd, const char* cmd) {
    char buf[512];
    int pos = 0;
    
    if (write(fd, cmd, strlen(cmd)) < 0) {
        perror("Error writing command to serial port");
    }
    if (write(fd, "\n", 1) < 0) {
        perror("Error writing newline to serial port");
    }
    
    fprintf(logfile, "TX: %s\n", cmd);
    fflush(logfile); 
    
    while (1) {
        char c;
        int n = read(fd, &c, 1); 
        
        if (n > 0) {
            buf[pos++] = c;
            if (pos >= 511) {
                fprintf(stderr, "Error: Serial buffer overflow\n");
                exit(1);
            }
            
            if (c == '\n') {
                buf[pos] = '\0'; 
                fprintf(logfile, "RX: %s", buf);
                
                if (strncmp(buf, "ok", 2) == 0) {
                    break; 
                }
                pos = 0; 
            }
        } else if (n < 0) {
            perror("Error reading from serial port");
            break;
        }
    }
}

/**
 * @brief Opens and configures the serial port for 3D printer communication.
 *
 * Sets up the connection to 115200 baud, 8N1, raw input/output, and blocking reads.
 * @param port_name The path to the serial device (e.g., "/dev/ttyUSB0").
 * @return int The file descriptor on success, or -1 on failure.
 */
int setup_serial_connection(const char* port_name) {
    int fd = open(port_name, O_RDWR | O_NOCTTY | O_SYNC);
    if (fd < 0) { 
        return -1; 
    }

    struct termios tty;
    tcgetattr(fd, &tty); // Read current attributes

    cfsetospeed(&tty, B115200); // Set output baud rate to 115200
    cfsetispeed(&tty, B115200); // Set input baud rate to 115200

    tty.c_cflag |= (CLOCAL | CREAD); // Enable receiver, ignore modem control lines
    tty.c_cflag &= ~PARENB; // Disable parity
    tty.c_cflag &= ~CSTOPB; // Use 1 stop bit
    tty.c_cflag &= ~CSIZE; // Clear character size mask
    tty.c_cflag |= CS8; // Set character size to 8 bits
    tty.c_cflag &= ~CRTSCTS; // Disable hardware flow control (RTS/CTS)
    tty.c_lflag &= ~(ICANON | ECHO | ECHOE | ISIG); // Disable canonical mode, echo, and signals (raw input)
    tty.c_oflag &= ~OPOST; // Disable output processing (raw output)
    tty.c_cc[VMIN]  = 1; // Blocking read until 1 character arrives
    tty.c_cc[VTIME] = 0; // No inter-character timer
    tcsetattr(fd, TCSANOW, &tty); // Apply settings immediately

    sleep(2); 
    return fd;
}

// --- LOGIC & MATH ---

/**
 * @brief Calculates the average grayscale value for a mapped block of pixels.
 *
 * Used to scale down the original image into the target hardware resolution.
 * @param img      Pointer to the loaded image byte array.
 * @param orig_w   Original width of the image.
 * @param orig_h   Original height of the image.
 * @param target_x The current X coordinate in the target print resolution.
 * @param target_y The current Y coordinate in the target print resolution.
 * @param target_w The total width of the target print resolution.
 * @param target_h The total height of the target print resolution.
 * @return int     The calculated average grayscale value (0-255). Returns 255 (white) if no pixels are found.
 */
int get_block_average(unsigned char* img, int orig_w, int orig_h, int target_x, int target_y, int target_w, int target_h) {
    int start_x = target_x * orig_w / target_w;
    int end_x = (target_x + 1) * orig_w / target_w;
    int start_y = target_y * orig_h / target_h;
    int end_y = (target_y + 1) * orig_h / target_h;

    // Safety check ensuring we always sample at least 1 pixel
    if (end_x == start_x) {
        end_x++;
    }
    if (end_y == start_y) {
        end_y++;
    }

    long sum = 0;
    int count = 0;

    for (int y = start_y; y < end_y && y < orig_h; y++) {
        for (int x = start_x; x < end_x && x < orig_w; x++) {
            sum += img[y * orig_w + x];
            count++;
        }
    }
    
    if (count > 0) {
        return (sum / count);
    } else {
        return 255;
    }
}

/**
 * @brief Calculates the target print dimensions based on physical printer limits.
 *
 * Ensures the image fits within a hardcoded maximum area (173x195 mm) while
 * strictly maintaining the original aspect ratio.
 * @param orig_width  The width of the loaded source image.
 * @param orig_height The height of the loaded source image.
 * @return image_dim_t A structure containing the original and calculated target dimensions.
 */
image_dim_t calculate_image_scaling(int orig_width, int orig_height) {
    image_dim_t dim;
    dim.orig_width = orig_width;
    dim.orig_height = orig_height;

    // Calculate the maximum number of dots that fit on the print bed
    int max_dots_x = (int)(MAX_PRINT_WIDTH_MM / DOT_PITCH_MM);
    int max_dots_y = (int)(MAX_PRINT_HEIGHT_MM / DOT_PITCH_MM);
    
    // The program interprets the source image's pixel dimensions as the desired dot dimensions.
    if (orig_width <= max_dots_x && orig_height <= max_dots_y) {
        printf("Image dimensions (%dx%d dots) within limits. Printing 1:1 dot-per-pixel.\n", orig_width, orig_height);
        dim.target_width = orig_width;
        dim.target_height = orig_height;
    } else {
        float scale_x = (float)max_dots_x / orig_width;
        float scale_y = (float)max_dots_y / orig_height;
        
        float scale = (scale_y < scale_x) ? scale_y : scale_x;
        
        dim.target_width = (int)(orig_width * scale);
        dim.target_height = (int)(orig_height * scale);
        printf("Image exceeds maximum print area, new target resolution for printing: %dx%d dots.\n", dim.target_width, dim.target_height);
    }
    return dim;
}

// --- USER INTERFACE ---

/**
 * @brief Renders a compact progress update in the terminal.
 *
 * The Estimated Time of Arrival (ETA) is strictly based on actual dots plotted,
 * avoiding time distortion from skipping white space.
 * @param current_pixel The number of pixels processed so far.
 * @param total_pixels  The total number of pixels in the target image.
 * @param current_dot   The number of physical dots plotted so far.
 * @param total_dots    The total number of physical dots to be plotted.
 * @param start_time    The Unix timestamp when the plotting started.
 */
void print_progress(int current_pixel, int total_pixels, int current_dot, int total_dots, time_t start_time) {
    time_t current_time = time(NULL);
    double elapsed = difftime(current_time, start_time);
    
    int percent = (current_pixel * 100) / total_pixels;
    int eta_seconds = 0;
    
    if (elapsed > 0 && current_dot > 0) {
        double time_per_dot = elapsed / current_dot;
        int remaining_dots = total_dots - current_dot;
        eta_seconds = (int)(remaining_dots * time_per_dot);
    }
    
    int eta_min = eta_seconds / 60;
    int eta_sec = eta_seconds % 60;

    printf("\rProgress: %3d%% | ETA: %02d:%02d min   ", percent, eta_min, eta_sec);
    fflush(stdout); 
}

// --- PRINTER CONTROL FLOW ---

/**
 * @brief Executes the initial CNC hardware sequence before plotting.
 *
 * Homes all axes, moves to the tool change position, and blocks execution
 * until the user confirms the pen is inserted by pressing Enter.
 * @param fd The file descriptor of the serial port.
 */
void init_printer_sequence(int fd) {
    char cmd[64];
    printf("\n--- INITIALIZATION ---\n");
    printf("Sending full auto-home (X, Y, Z)...\n");
    send_gcode(fd, "G28"); 
    send_gcode(fd, "G90");     

    printf("Elevating to physical zero plane (Z=%.2f mm)...\n", VIRTUAL_ZERO_PLANE_Z);
    sprintf(cmd, "G1 Z%.2f F300", VIRTUAL_ZERO_PLANE_Z);
    send_gcode(fd, cmd);

    printf("Moving to tool-change position over the paper (X=%.1f, Y=%.1f)...\n", TOOL_CHANGE_X, TOOL_CHANGE_Y);
    sprintf(cmd, "G1 X%.1f Y%.1f F3000", TOOL_CHANGE_X, TOOL_CHANGE_Y);
    send_gcode(fd, cmd);

    printf("\n>>> ACTION REQUIRED <<<\n");
    printf("The printer is now exactly at the ZERO plane (Offset 0.0).\n");
    printf("Please insert the pen now so that the tip lightly touches the paper.\n");
    printf("Then press the [ENTER] key to start printing...\n");

    while (getchar() != '\n') {
    } 

    printf("Start confirmation received. Lifting pen and starting plot...\n");
    
    sprintf(cmd, "G1 Z%.2f F150", VIRTUAL_ZERO_PLANE_Z + TOOL_LIFT_HEIGHT);
    send_gcode(fd, cmd);
}

/**
 * @brief Executes the final CNC hardware sequence after plotting.
 *
 * Retracts the tool to a safe height, presents the print bed to the user,
 * and ensures all asynchronous planner buffers are emptied via the M400 command.
 * @param fd The file descriptor of the serial port.
 */
void finalize_printer_sequence(int fd) {
    char cmd[64];

    sprintf(cmd, "G1 Z%.2f F300", VIRTUAL_ZERO_PLANE_Z + TOOL_LIFT_HEIGHT);
    send_gcode(fd, cmd);

    sprintf(cmd, "G1 X%.1f Y%.1f F3000", TOOL_CHANGE_X, TOOL_CHANGE_Y);
    send_gcode(fd, cmd);
    send_gcode(fd, "M400");

    printf("\n\n--- FINISHED ---\n");
}

/**
 * @brief Core plotting routine mapping pixel values to physical G-code moves.
 *
 * Iterates through the image applying a boustrophedon (zigzag) path to
 * minimize travel time. Utilizes a 2-pass approach for highly accurate ETA calculation.
 * @param fd     The file descriptor of the serial port.
 * @param img    Pointer to the loaded image byte array.
 * @param dim    The image dimensions struct (original and target).
 * @param z_draw The calculated Z-height for drawing.
 */
void execute_plot_loop(int fd, unsigned char* img, image_dim_t dim, float z_draw) {
    int total_pixels = dim.target_width * dim.target_height;
    int total_dots = 0;
    
    printf("Pre-scanning image to calculate precise ETA...\n");
    // Pass 1: Count actual printable dots to isolate ETA from white space
    for (int target_y = 0; target_y < dim.target_height; target_y++) {
        int is_even_row = (target_y % 2 == 0);
        for (int step_x = 0; step_x < dim.target_width; step_x++) {
            int target_x = is_even_row ? step_x : (dim.target_width - 1 - step_x);
            int avg_val = get_block_average(img, dim.orig_width, dim.orig_height, target_x, target_y, dim.target_width, dim.target_height);

            if (avg_val < GRAYSCALE_THRESHOLD) {
                total_dots++;
            }
        }
    }
    
    printf("Scan complete: Found %d dots to plot.\n", total_dots);

    int current_pixel = 0;
    int current_dot = 0;
    time_t start_time = time(NULL);

    // Pass 2: Actual execution
    for (int target_y = 0; target_y < dim.target_height; target_y++) {
        int is_even_row = (target_y % 2 == 0);

        for (int step_x = 0; step_x < dim.target_width; step_x++) {
            int target_x = is_even_row ? step_x : (dim.target_width - 1 - step_x);

            if (get_block_average(img, dim.orig_width, dim.orig_height, target_x, target_y, dim.target_width, dim.target_height) < GRAYSCALE_THRESHOLD) {
                float phys_x = PHYSICAL_OFFSET_X + (target_x * DOT_PITCH_MM);
                float phys_y = PHYSICAL_OFFSET_Y + ((dim.target_height - 1 - target_y) * DOT_PITCH_MM);

                char cmd[64];
                sprintf(cmd, "G1 X%.2f Y%.2f F3000", phys_x, phys_y);
                send_gcode(fd, cmd);

                // Print dot at location
                sprintf(cmd, "G1 Z%.2f F150", z_draw);
                send_gcode(fd, cmd);
                sprintf(cmd, "G4 P%d", DOT_DWELL_MS);
                send_gcode(fd, cmd);
                
                sprintf(cmd, "G1 Z%.2f F150", VIRTUAL_ZERO_PLANE_Z + TOOL_LIFT_HEIGHT);
                send_gcode(fd, cmd);
                
                current_dot++;
            }
            
            current_pixel++;
            print_progress(current_pixel, total_pixels, current_dot, total_dots, start_time);
        }
    }
}

// --- MAIN ORCHESTRATION ---

/**
 * @brief Orchestrates the entire plotting job.
 *
 * Combines scaling calculation, hardware initialization, plot execution, and finalization.
 * @param fd          The file descriptor of the serial port.
 * @param img         Pointer to the loaded image byte array.
 * @param orig_width  Original width of the image in pixels.
 * @param orig_height Original height of the image in pixels.
 * @param z_offset    The relative offset from the paper surface in mm.
 */
void run_plot_job(int fd, unsigned char* img, int orig_width, int orig_height, float z_offset) {
    image_dim_t dim = calculate_image_scaling(orig_width, orig_height);

    // Calculate the actual drawing height by applying the user offset to the reference plane.
    float z_draw = VIRTUAL_ZERO_PLANE_Z + z_offset;

    init_printer_sequence(fd);
    execute_plot_loop(fd, img, dim, z_draw);
    finalize_printer_sequence(fd);
}

/**
 * @brief Main entry point parsing command line arguments and initiating the plot.
 *
 * @param argc The argument count.
 * @param argv The argument vector containing the executable, serial port, image path, and Z-height.
 * @return int 0 on success, 1 on failure.
 */
int main(int argc, char *argv[]) {
    if (argc != 4) {
        printf("Usage:   %s <serial_port> <image_file> <z_offset>\n", argv[0]);
        printf("Example: %s /dev/ttyUSB0 design.png -0.1\n", argv[0]);
        printf("         (0.0 is paper surface, negative values increase pressure)\n");
        return 1;
    }

    const char *serial_port = argv[1];
    const char *image_filename = argv[2];
    char *endptr;
    float z_offset = strtof(argv[3], &endptr);
    
    if (*endptr != '\0') {
        printf("Error: The Z-offset '%s' is not a valid floating-point number.\n", argv[3]);
        return 1;
    }
    
    if (z_offset < -MAX_Z_OFFSET || z_offset > MAX_Z_OFFSET) {
        printf("Safety violation: Z-offset (%.2f) must be between -%.1f and %.1f mm.\n", z_offset, MAX_Z_OFFSET, MAX_Z_OFFSET);
        return 1;
    }

    logfile = fopen("plotter_log.txt", "w");
    if (!logfile) {
        perror("Could not create log file");
        return 1;
    }
    
    fprintf(logfile, "--- Start Plotter Communication ---\n");

    int fd = setup_serial_connection(serial_port);
    if (fd < 0) {
        perror("Failed to open port"); 
        fclose(logfile);
        return 1; 
    }

    int width;
    int height;
    int channels;
    unsigned char *img = stbi_load(image_filename, &width, &height, &channels, 1);
    
    if (!img) { 
        printf("Image error: Could not load '%s'.\n", image_filename); 
        close(fd);
        fclose(logfile);
        return 1; 
    }

    printf("Original image '%s' loaded: %dx%d pixels\n", image_filename, width, height);

    run_plot_job(fd, img, width, height, z_offset);

    fprintf(logfile, "--- End Plotter Communication ---\n");

    stbi_image_free(img);
    close(fd);
    fclose(logfile);
    return 0;
}