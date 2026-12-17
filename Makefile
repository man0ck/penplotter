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
LIB_OBJS = $(filter-out $(BUILD_DIR)/main.o,$(OBJS))
HEADERS = $(wildcard $(INC_DIR)/*.h)
TEST_BIN = $(BUILD_DIR)/test_unit

# --- Default Target ---
all: $(TARGET)

# --- Linking ---
$(TARGET): $(OBJS)
	$(CC) $(CFLAGS) -o $(TARGET) $(OBJS) $(LDFLAGS)

$(TEST_BIN): tests/test_unit.c tests/test_framework.h $(LIB_OBJS) $(HEADERS) | $(BUILD_DIR)
	$(CC) $(CFLAGS) -Itests tests/test_unit.c $(LIB_OBJS) -o $(TEST_BIN) $(LDFLAGS)

# --- Compilation ---
$(BUILD_DIR)/%.o: $(SRC_DIR)/%.c $(HEADERS) | $(BUILD_DIR)
	$(CC) $(CFLAGS) -c $< -o $@

$(BUILD_DIR):
	mkdir -p $(BUILD_DIR)

# --- Tests ---
test: $(TARGET) $(TEST_BIN)
	./$(TEST_BIN)
	bash tests/test_cli.sh

# --- Cleanup ---
clean:
	rm -rf $(BUILD_DIR) $(TARGET)

.PHONY: all clean test
