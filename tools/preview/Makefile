# Host preview of the redesigned screens: `make -C tools/preview` writes PNGs to tools/preview/out/.
ROOT := ../..
OUT := out
BUILD := build
CC ?= cc
CFLAGS := -O1 -g -Wall -Wextra -I $(ROOT)/src -DHOST_PREVIEW=1

SRCS := $(BUILD)/display_host.c $(ROOT)/src/font.c $(ROOT)/src/fonts_gen.c $(ROOT)/src/theme.c \
        $(ROOT)/src/ui_screens.c $(ROOT)/src/i18n.c $(ROOT)/src/meter.c $(ROOT)/src/text.c stubs.c main.c

all: $(OUT)/.done

# hw.h with the register accessors redirected to dummy variables, and a copy of
# display.c that includes it (quote-includes resolve next to the including file).
$(BUILD)/hw_host.h: $(ROOT)/src/hw.h
	@mkdir -p $(BUILD)
	sed -e 's/^#define REG32(addr).*/extern volatile uint32_t hw_dummy32;\n#define REG32(addr) (hw_dummy32)/' \
	    -e 's/^#define REG16(addr).*/extern volatile uint16_t hw_dummy16;\n#define REG16(addr) (hw_dummy16)/' \
	    $< > $@

$(BUILD)/display_host.c: $(ROOT)/src/display.c $(BUILD)/hw_host.h
	sed -e 's/#include "hw.h"/#include "hw_host.h"/' $< > $@

$(BUILD)/preview: $(SRCS) $(ROOT)/src/ui_screens.h $(ROOT)/src/theme.h $(ROOT)/src/i18n.h
	$(CC) $(CFLAGS) $(SRCS) -o $@

$(OUT)/.done: $(BUILD)/preview
	@mkdir -p $(OUT)
	./$(BUILD)/preview $(OUT)
	python3 -c "import glob; from PIL import Image; [Image.open(p).save(p[:-4]+'.png') for p in glob.glob('$(OUT)/*.ppm')]"
	rm -f $(OUT)/*.ppm
	@touch $@

clean:
	rm -rf $(BUILD) $(OUT)

.PHONY: all clean
