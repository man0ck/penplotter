# --- Compiler Settings ---
CC = gcc
CFLAGS = -Wall -Wextra -O3 -std=gnu11
LDFLAGS = -lm

# --- Project Files ---
TARGET = plotter
SRCS = plotter.c
OBJS = $(SRCS:.c=.o)
HEADERS = stb_image.h

# --- Default Target ---
# Typing 'make' will invoke this target by default.
all: $(TARGET)

# --- Linking ---
# Links the compiled object files into the final executable.
$(TARGET): $(OBJS)
	$(CC) $(CFLAGS) -o $(TARGET) $(OBJS) $(LDFLAGS)

# --- Compilation ---
# Compiles the C source files into object files.
# Recompiles automatically if plotter.c or stb_image.h changes.
%.o: %.c $(HEADERS)
	$(CC) $(CFLAGS) -c $< -o $@

# --- Cleanup ---
# Removes generated binaries and object files to keep the repository clean.
# Invoke with 'make clean'.
clean:
	rm -f $(OBJS) $(TARGET)

# --- Phony Targets ---
# Tells make that 'all' and 'clean' are not actual files, preventing conflicts.
.PHONY: all clean