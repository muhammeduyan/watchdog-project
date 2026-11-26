CC ?= gcc
CFLAGS = -std=c11 -D_XOPEN_SOURCE=700 -Wall -Wextra -Werror -pedantic -O2 -Iinclude
LDFLAGS =

BUILD_DIR = build
SRC_DIR = src
INC_DIR = include
WORKER_DIR = workers

WATCHDOG_SRCS = \
	$(SRC_DIR)/main.c \
	$(SRC_DIR)/signal_manager.c \
	$(SRC_DIR)/process_manager.c \
	$(SRC_DIR)/logger.c

WATCHDOG_OBJS = $(patsubst $(SRC_DIR)/%.c,$(BUILD_DIR)/%.o,$(WATCHDOG_SRCS))
HEADERS = $(INC_DIR)/types.h $(INC_DIR)/logger.h $(INC_DIR)/signal_manager.h $(INC_DIR)/process_manager.h

TARGET = watchdog
WORKER = worker

.PHONY: all clean test

all: $(TARGET) $(WORKER)

$(BUILD_DIR):
	mkdir -p $(BUILD_DIR)

$(BUILD_DIR)/%.o: $(SRC_DIR)/%.c $(HEADERS) | $(BUILD_DIR)
	$(CC) $(CFLAGS) -c $< -o $@

$(TARGET): $(WATCHDOG_OBJS)
	$(CC) $(CFLAGS) $(WATCHDOG_OBJS) -o $@ $(LDFLAGS)

$(WORKER): $(WORKER_DIR)/worker.c
	$(CC) $(CFLAGS) $< -o $@ $(LDFLAGS)

test: all
	chmod +x tests/test_scenarios.sh
	./tests/test_scenarios.sh

clean:
	rm -rf $(BUILD_DIR) $(TARGET) $(WORKER) *.dSYM
