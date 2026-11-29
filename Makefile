# --- Compiler Settings ---
CC      = gcc
CFLAGS  = -Wall -Wextra -O3 -std=gnu11 -Iinclude
LDFLAGS = -lm

# --- Project Structure ---
TARGET    = plotter
SRC_DIR   = src
INC_DIR   = include
BUILD_DIR = build

SRCS    = $(wildcard $(SRC_DIR)/*.c)
OBJS    = $(patsubst $(SRC_DIR)/%.c,$(BUILD_DIR)/%.o,$(SRCS))
HEADERS = $(wildcard $(INC_DIR)/*.h)

# --- Default Target ---
all: $(TARGET)

# --- Linking ---
$(TARGET): $(OBJS)
	$(CC) $(CFLAGS) -o $(TARGET) $(OBJS) $(LDFLAGS)

# --- Compilation ---
$(BUILD_DIR)/%.o: $(SRC_DIR)/%.c $(HEADERS) | $(BUILD_DIR)
	$(CC) $(CFLAGS) -c $< -o $@

$(BUILD_DIR):
	mkdir -p $(BUILD_DIR)

# --- Cleanup ---
clean:
	rm -rf $(BUILD_DIR) $(TARGET)

.PHONY: all clean
