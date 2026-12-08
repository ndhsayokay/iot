# Build & chạy unit test lõi PAAPI trên máy tính (không cần ESP32).
#   make test   – biên dịch và chạy
#   make clean  – xoá thư mục build

CC      := gcc
CFLAGS  := -std=c99 -Wall -Wextra -Werror -pedantic -O1 -g -Icomponents/paapi/include
LDLIBS  := -lm

SRCS    := $(wildcard components/paapi/src/*.c) test/test_paapi.c
HDRS    := $(wildcard components/paapi/include/*.h)
BUILD   := build/test
BIN     := $(BUILD)/test_paapi

.PHONY: test clean

test: $(BIN)
	./$(BIN)

$(BIN): $(SRCS) $(HDRS)
	@mkdir -p $(BUILD)
	$(CC) $(CFLAGS) $(SRCS) -o $@ $(LDLIBS)

clean:
	rm -rf build
