PROJECT := f2c23t_hello
VERSION ?= v2026.10.1-u11
BUILD_ROOT ?= build
BUILD ?= $(BUILD_ROOT)
DIST ?= dist
APP_BASE ?= 0x08008000
APP_FLASH_SIZE ?= 0x00038000
FW_STAGE_BASE ?= 0x08040000
HW_TARGET ?= lt-hw4
HW_TARGET_HW40 ?= 0
DMM_UART_BAUD ?= 9600
FPGA_SPI_BR ?= 2
SCOPE_HW_CAPTURE ?= 1
SCOPE_ANALOG_CONFIG ?= 1
SCOPE_ATTENUATOR_CONFIG ?= 1

CLANG ?= clang
RUST_LLD := $(shell find $(HOME)/.rustup/toolchains -path '*/bin/rust-lld' | head -1)
LLD_DIR := $(BUILD)/lld

CFLAGS := \
	-DFIRMWARE_VERSION_TEXT='"$(VERSION)"' \
	-target armv7em-none-eabi \
	-mcpu=cortex-m4 \
	-mthumb \
	-mfpu=fpv4-sp-d16 \
	-mfloat-abi=softfp \
	-ffreestanding \
	-fno-builtin \
	-fdata-sections \
	-ffunction-sections \
	-fno-unwind-tables \
	-fno-asynchronous-unwind-tables \
	-Os \
	-Wall \
	-Wextra \
	-Werror \
	-I src \
	-DAPP_BASE_ADDR=$(APP_BASE)u \
	-DAPP_FLASH_SIZE_BYTES=$(APP_FLASH_SIZE)u \
	-DFW_STAGE_BASE_ADDR=$(FW_STAGE_BASE)u \
	-DHW_TARGET_HW40=$(HW_TARGET_HW40) \
	-DDMM_UART_BAUD=$(DMM_UART_BAUD) \
	-DFPGA_SPI_BR=$(FPGA_SPI_BR) \
	-DSCOPE_HW_CAPTURE=$(SCOPE_HW_CAPTURE) \
	-DSCOPE_ANALOG_CONFIG=$(SCOPE_ANALOG_CONFIG) \
	-DSCOPE_ATTENUATOR_CONFIG=$(SCOPE_ATTENUATOR_CONFIG)

LDFLAGS := \
	-target armv7em-none-eabi \
	-mcpu=cortex-m4 \
	-mthumb \
	-nostdlib \
	-fuse-ld=lld \
	-B$(LLD_DIR) \
	-Wl,-T,$(BUILD)/linker.ld \
	-Wl,--gc-sections \
	-Wl,-Map,$(BUILD)/$(PROJECT).map

SRCS := src/startup.c src/board.c src/display.c src/font.c src/dmm.c src/settings.c src/fpga.c src/scope.c src/siggen.c src/fw_update.c src/screenshot.c src/w25q.c src/usb_msc.c src/bootloader.c src/ui.c src/ui_persist.c src/ui_keys.c src/ui_dmm.c src/ui_gen.c src/ui_scope.c src/ui_scope_ctl.c src/ui_scope_draw.c src/ui_math.c src/ui_views.c src/ui_export.c src/ui_remote.c src/main.c src/fft.c src/arb_csv.c src/fpga_bitstream_unpack.c src/inflate.c src/fonts_gen.c src/i18n.c src/i18n_strings.c src/theme.c src/ui_screens.c src/meter.c src/remote.c src/boot_entry.c src/input.c src/text.c src/dmm_log.c src/dmm_tools.c
ifeq ($(HW_TARGET_HW40),1)
BITSTREAM_BIN := fpga/bitstream_hw4.bin
else
BITSTREAM_BIN := fpga/bitstream_lt_hw4.bin
endif
OBJS := $(patsubst src/%.c,$(BUILD)/%.o,$(SRCS)) $(BUILD)/fpga_bitstream_gen.o

# The FPGA bitstream is DEFLATE-compressed at build time (115 KB -> 14 KB on HW4.0).
$(BUILD)/fpga_bitstream_gen.c: $(BITSTREAM_BIN) tools/bitstream_pack.py
	@mkdir -p $(BUILD)
	python3 tools/bitstream_pack.py pack $< $@

$(BUILD)/fpga_bitstream_gen.o: $(BUILD)/fpga_bitstream_gen.c
	$(CLANG) $(CFLAGS) -c $< -o $@

HOST_TEST_FLAGS := -std=c11 -O2 -Wall -Wextra -Werror -ffunction-sections -fdata-sections -fsanitize=address,undefined
ifeq ($(shell uname -s),Darwin)
HOST_TEST_LINK := -Wl,-dead_strip
else
HOST_TEST_LINK := -Wl,--gc-sections -lm
endif
UI_TEST_EXTRA := tests/ui_screens_stub.c src/i18n.c src/i18n_strings.c src/meter.c src/text.c src/dmm_log.c src/dmm_tools.c
UI_SOURCES := $(wildcard src/ui.c src/ui_*.c) src/ui_internal.h tests/ui_unity.h
HOST_TEST_BINS := $(BUILD_ROOT)/tests/bootloader-old $(BUILD_ROOT)/tests/bootloader-hw4 \
                  $(BUILD_ROOT)/tests/bootloader_export-old $(BUILD_ROOT)/tests/bootloader_export-hw4 \
                  $(BUILD_ROOT)/tests/dmm-old $(BUILD_ROOT)/tests/dmm-hw4 \
                  $(BUILD_ROOT)/tests/scope_window-old $(BUILD_ROOT)/tests/scope_window-hw4 \
                  $(BUILD_ROOT)/tests/scope_measurements-old $(BUILD_ROOT)/tests/scope_measurements-hw4 \
                  $(BUILD_ROOT)/tests/fft $(BUILD_ROOT)/tests/meter $(BUILD_ROOT)/tests/inflate $(BUILD_ROOT)/tests/remote-old $(BUILD_ROOT)/tests/remote-hw4 $(BUILD_ROOT)/tests/boot_entry $(BUILD_ROOT)/tests/input $(BUILD_ROOT)/tests/dmm_log $(BUILD_ROOT)/tests/screenshot $(BUILD_ROOT)/tests/dmm_tools \
                  $(BUILD_ROOT)/tests/generator-old $(BUILD_ROOT)/tests/generator-hw4 \
                  $(BUILD_ROOT)/tests/fpga_timing-old $(BUILD_ROOT)/tests/fpga_timing-hw4

.PHONY: all clean clean-dist release release-lt-hw4 release-hw4 test test-tools test-app app test-i18n check manual i18n

all: $(BUILD)/$(PROJECT).bin

# Everything: firmware host tests, host tools, the macOS app's core.
check: test-i18n test test-tools test-app

test-tools:
	python3 -m unittest tests/test_tools.py

# Translation tables (i18n/*.csv) -> firmware and app sources.
i18n:
	python3 tools/i18n_gen.py

test-i18n:
	python3 tools/i18n_gen.py --check

# The desktop app (apps/openscope: Rust core + Tauri/Vue UI). rustup's
# toolchain first on PATH: a system rustc may be older or lack the targets.
RUSTUP_BIN := $(shell rustup which cargo 2>/dev/null | xargs dirname 2>/dev/null)
APP_ENV := PATH="$(RUSTUP_BIN):$$PATH"
APP_UI := apps/openscope/desktop

$(APP_UI)/node_modules: $(APP_UI)/package.json $(APP_UI)/package-lock.json
	cd $(APP_UI) && npm ci && touch node_modules

test-app: $(APP_UI)/node_modules
	cd $(APP_UI) && npx vue-tsc --noEmit && npx vite build
	cd apps/openscope && $(APP_ENV) cargo test --workspace -q
	cd apps/openscope && $(APP_ENV) cargo clippy --workspace --all-targets -q -- -D warnings

# Installable app for this OS (macOS .app/.dmg, Windows installer, Linux .deb/AppImage).
app: $(APP_UI)/node_modules
	cd $(APP_UI) && $(APP_ENV) npx tauri build

# User manual (Ukrainian) as PDF, rendered with WebKit (docs/manual/html2pdf.swift).
MANUAL_LANGS := uk en bg fr it es id

# User manual in every language as PDF, rendered with WebKit (docs/manual/html2pdf.swift):
# docs/manual/manual.html (Ukrainian) and manual.<code>.html -> docs/OpenScope-F2C23T-manual-<code>.pdf
manual: docs/manual/html2pdf.swift
	@for l in $(MANUAL_LANGS); do \
	  src=docs/manual/manual.$$l.html; [ $$l = uk ] && src=docs/manual/manual.html; \
	  [ -f $$src ] || continue; \
	  echo "manual $$l"; \
	  swift docs/manual/html2pdf.swift $$src docs/OpenScope-F2C23T-manual-$$l.pdf "OpenScope F2C23T · $(VERSION)"; \
	done

test: $(HOST_TEST_BINS)
	$(BUILD_ROOT)/tests/bootloader-old
	$(BUILD_ROOT)/tests/bootloader-hw4
	$(BUILD_ROOT)/tests/bootloader_export-old
	$(BUILD_ROOT)/tests/bootloader_export-hw4
	$(BUILD_ROOT)/tests/dmm-old
	$(BUILD_ROOT)/tests/dmm-hw4
	$(BUILD_ROOT)/tests/scope_window-old
	$(BUILD_ROOT)/tests/scope_window-hw4
	$(BUILD_ROOT)/tests/scope_measurements-old
	$(BUILD_ROOT)/tests/scope_measurements-hw4
	$(BUILD_ROOT)/tests/fft
	$(BUILD_ROOT)/tests/meter
	$(BUILD_ROOT)/tests/remote-old
	$(BUILD_ROOT)/tests/remote-hw4
	$(BUILD_ROOT)/tests/boot_entry
	$(BUILD_ROOT)/tests/input
	$(BUILD_ROOT)/tests/dmm_log
	$(BUILD_ROOT)/tests/screenshot
	$(BUILD_ROOT)/tests/dmm_tools
	$(BUILD_ROOT)/tests/inflate $(BUILD_ROOT)/tests/hw4.def fpga/bitstream_hw4.bin $(BUILD_ROOT)/tests/lt.def fpga/bitstream_lt_hw4.bin
	$(BUILD_ROOT)/tests/generator-old
	$(BUILD_ROOT)/tests/generator-hw4
	$(BUILD_ROOT)/tests/fpga_timing-old
	$(BUILD_ROOT)/tests/fpga_timing-hw4

$(BUILD_ROOT)/tests/bootloader-old $(BUILD_ROOT)/tests/bootloader-hw4: tests/bootloader.c src/bootloader.c src/bootloader.h src/app_config.h
	@mkdir -p $(dir $@)
	$(CLANG) $(HOST_TEST_FLAGS) -DHW_TARGET_HW40=$(if $(filter %-hw4,$@),1,0) -DAPP_BASE_ADDR=$(if $(filter %-hw4,$@),0x08007000u,0x08008000u) $< $(HOST_TEST_LINK) -o $@

$(BUILD_ROOT)/tests/bootloader_export-old $(BUILD_ROOT)/tests/bootloader_export-hw4: tests/bootloader_export.c src/usb_msc.c src/usb_msc.h src/cdc_ring.h src/bootloader.h
	@mkdir -p $(dir $@)
	$(CLANG) $(HOST_TEST_FLAGS) -DHW_TARGET_HW40=$(if $(filter %-hw4,$@),1,0) -DAPP_BASE_ADDR=$(if $(filter %-hw4,$@),0x08007000u,0x08008000u) $< $(HOST_TEST_LINK) -o $@

$(BUILD_ROOT)/tests/generator-old $(BUILD_ROOT)/tests/generator-hw4: tests/generator.c $(UI_SOURCES) src/siggen.c src/siggen.h src/fft.c src/settings.h src/fpga.h
	@mkdir -p $(dir $@)
	$(CLANG) $(HOST_TEST_FLAGS) -DHW_TARGET_HW40=$(if $(filter %-hw4,$@),1,0) $< src/siggen.c src/fft.c $(UI_TEST_EXTRA) $(HOST_TEST_LINK) -o $@

$(BUILD_ROOT)/tests/fpga_timing-old $(BUILD_ROOT)/tests/fpga_timing-hw4: tests/fpga_timing.c src/fpga.c src/fpga.h src/hw.h
	@mkdir -p $(dir $@)
	$(CLANG) $(HOST_TEST_FLAGS) -DHW_TARGET_HW40=$(if $(filter %-hw4,$@),1,0) $< $(HOST_TEST_LINK) -o $@

$(BUILD_ROOT)/tests/dmm-old $(BUILD_ROOT)/tests/dmm-hw4: tests/dmm.c src/dmm.c src/dmm.h $(UI_SOURCES) src/settings.h src/hw.h Makefile
	@mkdir -p $(dir $@)
	$(CLANG) $(HOST_TEST_FLAGS) -DHW_TARGET_HW40=$(if $(filter %-hw4,$@),1,0) -DFIRMWARE_VERSION_TEXT='"$(VERSION)"' $< $(UI_TEST_EXTRA) $(HOST_TEST_LINK) -o $@

$(BUILD_ROOT)/tests/%-old: tests/%.c $(UI_SOURCES) src/settings.h src/fft.h
	@mkdir -p $(dir $@)
	$(CLANG) $(HOST_TEST_FLAGS) -DHW_TARGET_HW40=0 $< $(UI_TEST_EXTRA) $(HOST_TEST_LINK) -o $@

$(BUILD_ROOT)/tests/%-hw4: tests/%.c $(UI_SOURCES) src/settings.h src/fft.h
	@mkdir -p $(dir $@)
	$(CLANG) $(HOST_TEST_FLAGS) -DHW_TARGET_HW40=1 $< $(UI_TEST_EXTRA) $(HOST_TEST_LINK) -o $@

$(BUILD_ROOT)/tests/inflate: tests/inflate.c src/inflate.c src/inflate.h $(BUILD_ROOT)/tests/hw4.def $(BUILD_ROOT)/tests/lt.def
	@mkdir -p $(dir $@)
	$(CLANG) $(HOST_TEST_FLAGS) $< $(HOST_TEST_LINK) -o $@

$(BUILD_ROOT)/tests/hw4.def: fpga/bitstream_hw4.bin tools/bitstream_pack.py
	@mkdir -p $(dir $@)
	python3 -c "import sys,zlib; c=zlib.compressobj(9,zlib.DEFLATED,-9,9); d=open(sys.argv[1],'rb').read(); open(sys.argv[2],'wb').write(c.compress(d)+c.flush())" $< $@

$(BUILD_ROOT)/tests/lt.def: fpga/bitstream_lt_hw4.bin tools/bitstream_pack.py
	@mkdir -p $(dir $@)
	python3 -c "import sys,zlib; c=zlib.compressobj(9,zlib.DEFLATED,-9,9); d=open(sys.argv[1],'rb').read(); open(sys.argv[2],'wb').write(c.compress(d)+c.flush())" $< $@

$(BUILD_ROOT)/tests/remote-old $(BUILD_ROOT)/tests/remote-hw4: tests/remote.c src/remote.c src/remote.h src/ui.h src/dmm_modes.h src/siggen.h tests/fixtures/remote_replies.txt
	@mkdir -p $(dir $@)
	$(CLANG) $(HOST_TEST_FLAGS) -DHW_TARGET_HW40=$(if $(filter %-hw4,$@),1,0) $< $(HOST_TEST_LINK) -o $@

$(BUILD_ROOT)/tests/boot_entry: tests/boot_entry.c src/boot_entry.c src/fw_update.h
	@mkdir -p $(dir $@)
	$(CLANG) $(HOST_TEST_FLAGS) $< $(HOST_TEST_LINK) -o $@

$(BUILD_ROOT)/tests/input: tests/input.c src/input.c src/input.h src/board.h
	@mkdir -p $(dir $@)
	$(CLANG) $(HOST_TEST_FLAGS) $< src/input.c $(HOST_TEST_LINK) -o $@

$(BUILD_ROOT)/tests/dmm_log: tests/dmm_log.c src/dmm_log.c src/dmm_log.h src/text.c src/dmm_modes.h
	@mkdir -p $(dir $@)
	$(CLANG) $(HOST_TEST_FLAGS) $< src/dmm_log.c src/text.c $(HOST_TEST_LINK) -o $@

$(BUILD_ROOT)/tests/screenshot: tests/screenshot.c src/screenshot.c src/screenshot.h
	@mkdir -p $(dir $@)
	$(CLANG) $(HOST_TEST_FLAGS) $< $(HOST_TEST_LINK) -o $@

$(BUILD_ROOT)/tests/dmm_tools: tests/dmm_tools.c src/dmm_tools.c src/dmm_tools.h src/text.c src/text.h
	@mkdir -p $(dir $@)
	$(CLANG) $(HOST_TEST_FLAGS) $< $(HOST_TEST_LINK) -o $@

$(BUILD_ROOT)/tests/meter: tests/meter.c src/meter.c src/meter.h
	@mkdir -p $(dir $@)
	$(CLANG) $(HOST_TEST_FLAGS) $< $(HOST_TEST_LINK) -o $@

$(BUILD_ROOT)/tests/fft: tests/fft.c src/fft.c src/fft.h
	@mkdir -p $(dir $@)
	$(CLANG) $(HOST_TEST_FLAGS) $< $(HOST_TEST_LINK) -o $@

$(LLD_DIR)/ld.lld:
	@test -n "$(RUST_LLD)" || (echo "rust-lld not found; install an ARM linker or Rust toolchain with rust-lld" >&2; exit 1)
	@mkdir -p $(LLD_DIR)
	@ln -sf "$(RUST_LLD)" $(LLD_DIR)/ld.lld

$(BUILD)/linker.ld: linker.ld
	@mkdir -p $(BUILD)
	sed \
		-e 's/ORIGIN = 0x08008000/ORIGIN = $(APP_BASE)/' \
		-e 's/LENGTH = 224K/LENGTH = $(APP_FLASH_SIZE)/' \
		$< > $@

# Size-optimised (-Oz) translation units: UI drawing, text, settings and file
# helpers whose speed does not matter. Drivers, the scope engine (ui_scope.c,
# ui_scope_draw.c, ui_math.c), the UI core and
# timing-sensitive code stay at -Os.
SIZE_OPT_UNITS := ui_screens theme i18n i18n_strings meter remote text dmm_log dmm_tools settings arb_csv bootloader screenshot inflate fpga_bitstream_unpack \
                  ui_persist ui_keys ui_views ui_export ui_remote ui_scope_ctl

# -MMD -MP: rebuild objects when a header they include changes; Makefile:
# flags (e.g. SIZE_OPT_UNITS) apply on the next build.
$(BUILD)/%.o: src/%.c Makefile
	@mkdir -p $(BUILD)
	$(CLANG) $(CFLAGS) $(if $(filter $*,$(SIZE_OPT_UNITS)),-Oz) -MMD -MP -c $< -o $@

-include $(OBJS:.o=.d)

$(BUILD)/$(PROJECT).elf: $(OBJS) $(BUILD)/linker.ld $(LLD_DIR)/ld.lld
	$(CLANG) $(LDFLAGS) $(OBJS) -o $@

$(BUILD)/$(PROJECT).bin: $(BUILD)/$(PROJECT).elf tools/elf2bin.py
	python3 tools/elf2bin.py $< $@ $(APP_BASE)

clean:
	rm -rf $(BUILD_ROOT)

clean-dist:
	rm -f $(DIST)/*.bin   # keeps $(DIST)/rollback/

release: clean-dist
	$(MAKE) release-lt-hw4
	$(MAKE) release-hw4

release-lt-hw4:
	$(MAKE) BUILD=$(BUILD_ROOT)/lt-hw4 APP_BASE=0x08008000 HW_TARGET=lt-hw4 HW_TARGET_HW40=0 all
	@mkdir -p $(DIST)
	cp $(BUILD_ROOT)/lt-hw4/$(PROJECT).bin $(DIST)/F2C23T-$(VERSION)-08008000.bin

release-hw4:
	$(MAKE) BUILD=$(BUILD_ROOT)/hw4.0 APP_BASE=0x08007000 HW_TARGET=hw4.0 HW_TARGET_HW40=1 all
	@mkdir -p $(DIST)
	cp $(BUILD_ROOT)/hw4.0/$(PROJECT).bin $(DIST)/F2C23T-$(VERSION)-HW4.0-08007000.bin
