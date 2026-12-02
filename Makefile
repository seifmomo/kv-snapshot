# KV Snapshot - C99 build
#
# Works with mingw32-make on Windows and GNU make on Linux/macOS.
# No third-party libraries are required; Winsock is part of Windows.

CC ?= gcc
ifeq ($(origin CC),default)
CC = gcc
endif
CFLAGS ?= -std=c99 -O2 -Wall -Wextra -pedantic
CPPFLAGS += -Isrc
LDFLAGS ?=

SOURCES = \
	src/buffer.c \
	src/cli.c \
	src/error.c \
	src/hashmap.c \
	src/json.c \
	src/main.c \
	src/platform.c \
	src/server.c \
	src/sha256.c \
	src/snapshot.c \
	src/store.c \
	src/utf8.c \
	src/util.c

LIB_SOURCES = $(filter-out src/main.c,$(SOURCES))
TEST_SOURCES = tests/test_main.c tests/test_store.c tests/test_snapshot.c \
	tests/test_failure.c tests/test_api.c tests/test_json.c

ifeq ($(OS),Windows_NT)
EXE = .exe
LIBS = -lws2_32
RUN =
RM_F = cmd /c del /Q /F
else
EXE =
CFLAGS += -D_POSIX_C_SOURCE=200809L
LIBS = -pthread
RUN = ./
RM_F = rm -f
endif

BIN = kv-snapshot$(EXE)
TEST_BIN = kv-snapshot-tests$(EXE)

.PHONY: all test clean run

all: $(BIN)

$(BIN): $(SOURCES) $(wildcard src/*.h)
	$(CC) $(CFLAGS) $(CPPFLAGS) $(SOURCES) -o $(BIN) $(LDFLAGS) $(LIBS)

$(TEST_BIN): $(TEST_SOURCES) $(LIB_SOURCES) $(wildcard src/*.h) $(wildcard tests/*.h)
	$(CC) $(CFLAGS) $(CPPFLAGS) $(TEST_SOURCES) $(LIB_SOURCES) -o $(TEST_BIN) \
		$(LDFLAGS) $(LIBS)

test: $(TEST_BIN)
	$(RUN)$(TEST_BIN)

run: $(BIN)
	$(RUN)$(BIN) serve --port 8090 --demo

clean:
	-$(RM_F) $(BIN) $(TEST_BIN)
	-$(RM_F) *.o
