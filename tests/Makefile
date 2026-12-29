.DEFAULT_GOAL := test

CC ?= cc
HOST_BUILD_DIR ?= build/tests
RTC_STUB_SOURCE := tests/stubs/rtc.c
FATFS_UNICODE_SOURCE := libdragon/src/fatfs/ffunicode.c
FATFS_UNICODE_DEPS := $(FATFS_UNICODE_SOURCE) libdragon/src/fatfs/ff.h libdragon/src/fatfs/ffconf.h
HOST_FLAGS := -std=gnu11 -Wall -Wextra -Werror -g -Itests/stubs -Isrc -isystem src/libs/acutest
SANITIZE_FLAGS := -fsanitize=address,undefined -fno-sanitize-recover=undefined -fno-omit-frame-pointer

.PHONY: test test-sanitize
test: test-ed64-pro test-home
test-sanitize: test-ed64-pro-sanitize test-home-sanitize

include tests/ed64_pro/host.mk

ROM_INFO_TEST := $(HOST_BUILD_DIR)/rom_info_test
ROM_INFO_SANITIZE := $(HOST_BUILD_DIR)/rom_info_test_sanitize
ROM_INFO_DEPS := tests/rom_info_test.c src/menu/rom_info.c src/menu/rom_info.h \
	src/menu/ini_parser.c src/menu/ini_parser.h src/menu/path.c src/menu/path.h \
	src/boot/cic.c src/boot/cic.h tests/stubs/libdragon.h tests/stubs/rdk.h src/libs/acutest/acutest.h \
	$(wildcard src/libs/miniz/*.h) src/libs/miniz_export.h tests/Makefile
ROM_INFO_FLAGS := -ffunction-sections -fdata-sections -Isrc/libs -Isrc/libs/miniz
ifeq ($(shell uname -s),Darwin)
ROM_INFO_LINK_FLAGS := -Wl,-dead_strip
else
ROM_INFO_LINK_FLAGS := -Wl,--gc-sections
endif

.PHONY: test-rom-info test-rom-info-sanitize
test-rom-info: $(ROM_INFO_TEST)
	$(ROM_INFO_TEST)

test-rom-info-sanitize: $(ROM_INFO_SANITIZE)
	$(ROM_INFO_SANITIZE)

$(ROM_INFO_TEST): $(ROM_INFO_DEPS)
	@mkdir -p $(dir $@)
	$(CC) $(CPPFLAGS) $(CFLAGS) $(HOST_FLAGS) $(ROM_INFO_FLAGS) -O2 tests/rom_info_test.c $(LDFLAGS) $(ROM_INFO_LINK_FLAGS) -o $@

$(ROM_INFO_SANITIZE): $(ROM_INFO_DEPS)
	@mkdir -p $(dir $@)
	$(CC) $(CPPFLAGS) $(CFLAGS) $(HOST_FLAGS) $(ROM_INFO_FLAGS) -O1 $(SANITIZE_FLAGS) tests/rom_info_test.c $(LDFLAGS) $(ROM_INFO_LINK_FLAGS) -o $@

HOME_TEST := $(HOST_BUILD_DIR)/home_test
HOME_SANITIZE := $(HOST_BUILD_DIR)/home_test_sanitize
HOME_SOURCES := tests/home_test.c tests/stubs/dir.c src/flashcart/sd_cache.c
HOME_DEPS := $(HOME_SOURCES) src/menu/game_library.c src/menu/game_library.h src/menu/cover_image.c \
	src/menu/game_filter.c src/menu/game_filter.h src/menu/ini_parser.c src/menu/ini_parser.h \
	src/menu/cover_flow.c src/menu/cover_flow.h src/flashcart/sd_cache.h \
	src/menu/cover_image.h src/menu/cover_pack.c src/menu/cover_pack.h tests/stubs/dir.h \
	tests/stubs/libdragon.h tests/stubs/rdk.h src/libs/acutest/acutest.h tests/Makefile

.PHONY: test-home test-home-sanitize
test-home: $(HOME_TEST)
	$(HOME_TEST)

test-home-sanitize: $(HOME_SANITIZE)
	$(HOME_SANITIZE)

$(HOME_TEST): $(HOME_DEPS)
	@mkdir -p $(dir $@)
	$(CC) $(CPPFLAGS) $(CFLAGS) $(HOST_FLAGS) -O2 $(HOME_SOURCES) $(LDFLAGS) -lm -o $@

$(HOME_SANITIZE): $(HOME_DEPS)
	@mkdir -p $(dir $@)
	$(CC) $(CPPFLAGS) $(CFLAGS) $(HOST_FLAGS) -O1 $(SANITIZE_FLAGS) $(HOME_SOURCES) $(LDFLAGS) -lm -o $@
