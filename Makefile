# Marlinspike build. `make` builds build/marlinspike; see README for tests.
CC ?= cc
BUILD ?= build
CFLAGS ?= -O2 -g
MS_CFLAGS = -std=c11 -D_POSIX_C_SOURCE=200809L -Wall -Wextra -ffp-contract=off -fno-strict-aliasing $(CFLAGS)
SRCS = $(wildcard src/*.c)
OBJS = $(SRCS:src/%.c=$(BUILD)/%.o)
HDRS = $(wildcard src/*.h)

all: $(BUILD)/marlinspike

$(BUILD)/marlinspike: $(OBJS)
	$(CC) $(CFLAGS) -o $@ $(OBJS) -lm $(LDFLAGS)

$(BUILD)/%.o: src/%.c $(HDRS) | $(BUILD)
	$(CC) $(MS_CFLAGS) -c -o $@ $<

$(BUILD):
	mkdir -p $@

test: $(BUILD)/marlinspike
	sh tests/run.sh $(BUILD)/marlinspike

# AddressSanitizer + UndefinedBehaviorSanitizer build, then the suite with and
# without a collection at every allocation (what CI's sanitizer job runs).
SAN_CC ?= clang
SAN_FLAGS = -O1 -g -fsanitize=address,undefined -fno-sanitize-recover=undefined -fno-omit-frame-pointer
sanitize:
	$(MAKE) BUILD=$(BUILD)/san CC=$(SAN_CC) CFLAGS="$(SAN_FLAGS)"
	ASAN_OPTIONS=detect_leaks=0 sh tests/run.sh $(BUILD)/san/marlinspike
	ASAN_OPTIONS=detect_leaks=0 sh tests/run.sh $(BUILD)/san/marlinspike --gc-stress

clean:
	rm -rf $(BUILD)

.PHONY: all test sanitize clean
