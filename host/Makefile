# Host-side build of src/ui.c against the same U8g2 version the firmware uses.
# Fetch U8g2 first:  pio pkg install -e esp01_1m -l "olikraus/U8g2@2.36.18" --no-save
# Then:              make -C host -j8          (writes host/out/*.png + index.html)

U8G2_SRC ?= ../.pio/libdeps/esp01_1m/U8g2/src
CLIB     := $(U8G2_SRC)/clib
BUILD    := build
OUT      := out

CC       ?= cc
CFLAGS   := -std=c11 -O1 -Wall -Wextra -Werror -I$(U8G2_SRC) -I../src
LIBFLAGS := -O1 -w -I$(U8G2_SRC)

CLIB_SRCS := $(wildcard $(CLIB)/*.c)
CLIB_OBJS := $(patsubst $(CLIB)/%.c,$(BUILD)/u8g2/%.o,$(CLIB_SRCS))

.PHONY: all png clean
all: png

$(CLIB)/u8g2.h:
	$(error U8g2 not found at $(U8G2_SRC); run the pio pkg install command above)

$(BUILD)/u8g2/%.o: $(CLIB)/%.c | $(CLIB)/u8g2.h
	@mkdir -p $(@D)
	$(CC) $(LIBFLAGS) -c $< -o $@

$(BUILD)/libu8g2.a: $(CLIB_OBJS)
	ar rcs $@ $^

$(BUILD)/render: render.c ../src/ui.c ../src/ui.h ../src/ui_state.h $(BUILD)/libu8g2.a
	$(CC) $(CFLAGS) render.c ../src/ui.c $(BUILD)/libu8g2.a -o $@

png: $(BUILD)/render
	rm -rf $(OUT) && mkdir -p $(OUT)
	./$(BUILD)/render $(OUT)
	python3 pbm2png.py $(OUT)

clean:
	rm -rf $(BUILD) $(OUT)
