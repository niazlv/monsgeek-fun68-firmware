# FUN68 own firmware: one image per example in examples/NN_name/main.c.
#   make                 build all examples
#   make 02_usb_hello    build one; image: build/02_usb_hello.bin (starts at 0x08005000)
#   make check-02_usb_hello   validate the image with tools/fun68_flash.py (no device I/O)
CC      = arm-none-eabi-gcc
OBJCOPY = arm-none-eabi-objcopy
SIZE    = arm-none-eabi-size
BUILD   = build
TUSB    = lib/tinyusb/src

ARCH    = -mcpu=cortex-m4 -mthumb -mfloat-abi=soft
# uint32_t is `unsigned long` in this GCC, and the format check of cdc_fmt would ask %lu for it: make it `unsigned int`,
# the same 32 bits
INT32   = -U__UINT32_TYPE__ -U__INT32_TYPE__ '-D__UINT32_TYPE__=unsigned int' -D__INT32_TYPE__=int
DEFS    = -DCFG_TUSB_MCU=OPT_MCU_AT32F402_405 -DAT32F405RCT7 $(INT32)
OPT     ?= -O2 # -Os held performance mode back: no inlining of the per-key getters (measured: decide 50 us per scan)
# measured on the whole image (31.12): the first line -1.2 KB, the second -0.3 KB. And no -fdata-sections: with it every
# variable needs an address of its own in the code (4 bytes at each use), without it one anchor serves the file, -1.8 KB
COLD_OPT ?= -Os -fno-tree-tail-merge -fno-schedule-insns2 -fno-tree-loop-im -fno-move-loop-invariants \
            -fira-algorithm=priority -fno-tree-dominator-opts -fno-if-conversion -fno-caller-saves
# but the scan and the lighting took 2 % more instructions that way (tools/emu_speed.py), so there it all stays
LIGHT_OPT ?= -Os -fno-tree-tail-merge -fno-schedule-insns2 -fdata-sections
LIGHT_SRC = src/fx.c src/light.c src/demos.c
# the scan path aligned: without it any change in the cold code linked before moved the hot loops across flash lines
# and the scan rate wandered 14.5k..15.4k from build to build (31.12). What wandered after that was the sensor interrupt:
# it lives in RAM now (FROM_RAM in src/cold.h)
HOT_ALIGN ?= -falign-loops=32 -fdata-sections
SCAN_SRC  = src/sensors.c src/keyboard.c src/analog.c src/actuation.c src/adv.c src/game.c
CFLAGS  = $(ARCH) $(OPT) -g3 -std=c11 -ffunction-sections -ffreestanding $(DEFS) -Isrc -I$(TUSB)
WARN    = -Wall -Wextra -Werror -Wno-override-init
LDFLAGS = $(ARCH) -T fun68.ld -nostartfiles --specs=nano.specs --specs=nosys.specs -Wl,--gc-sections $(LINK_EXTRA)

BASE_SRC = src/startup.c src/guard.c
USB_SRC  = src/clock.c src/fw.c src/usb_desc.c src/vendor_cmd.c src/cdc_io.c src/sensors.c \
           src/keyboard.c src/leds.c src/radio.c src/settings.c src/analog.c src/actuation.c src/aout.c src/demos.c src/predict.c src/text.c src/game.c src/typing.c src/aircon.c src/adv.c src/profiles.c src/rycompat.c src/fx.c src/light.c src/macro.c src/actions.c \
           src/keymap_fun68.c src/words.c src/div64.c src/gpio.c
TUSB_SRC = $(TUSB)/tusb.c $(TUSB)/common/tusb_fifo.c $(TUSB)/device/usbd.c \
           $(TUSB)/class/hid/hid_device.c $(TUSB)/class/cdc/cdc_device.c $(TUSB)/class/midi/midi_device.c \
           $(TUSB)/portable/synopsys/dwc2/dcd_dwc2.c $(TUSB)/portable/synopsys/dwc2/dwc2_common.c
HDRS     = $(wildcard src/*.h) fun68.ld

EXAMPLES     = $(notdir $(wildcard examples/[0-9]*))
USB_EXAMPLES = $(filter-out 01_safety_net,$(EXAMPLES))

.PHONY: all clean text-dict size-map $(EXAMPLES) $(addprefix check-,$(EXAMPLES))
.SECONDARY:
all: $(EXAMPLES)

$(EXAMPLES): %: $(BUILD)/%.bin

$(BUILD)/01_safety_net.elf: examples/01_safety_net/main.c $(BASE_SRC) $(HDRS) | $(BUILD)
	$(CC) $(CFLAGS) $(WARN) $(LDFLAGS) -Wl,-Map=$(BUILD)/01_safety_net.map -o $@ $< $(BASE_SRC)
	$(SIZE) $@

# TinyUSB is compiled without -Werror: its warnings are not ours to fix.
# The files no keypress goes through are built for size.
TUSB_COLD = %/tusb.c %/cdc_device.c %/midi_device.c
$(BUILD)/tusb/%.o: $(TUSB)/%.c src/tusb_config.h src/at32f402_405.h | $(BUILD)
	@mkdir -p $(dir $@)
	$(CC) $(CFLAGS) $(if $(filter $(TUSB_COLD),$<),-Os) -c -o $@ $<

TUSB_OBJ = $(patsubst $(TUSB)/%.c,$(BUILD)/tusb/%.o,$(TUSB_SRC))

# Code off the scan path is built for size (-Os), the scan path for speed (-O2): -Os everywhere held the scan back
# (no inlining of the per-key getters), -O2 everywhere filled the 140 KB the bootloader gives the image (31.12).
HOT_SRC  = src/startup.c src/sensors.c src/keyboard.c src/analog.c src/actuation.c src/adv.c src/game.c src/aout.c src/leds.c \
           src/fw.c src/radio.c
SRC_OBJ  = $(patsubst src/%.c,$(BUILD)/src/%.o,$(BASE_SRC) $(USB_SRC))
# compiler -> assembly -> the console texts packed (tools/pack_text.py) -> object
PACK     = ../tools/pack_text.py
$(BUILD)/src/%.s: src/%.c $(HDRS) | $(BUILD)
	@mkdir -p $(dir $@)
	$(CC) $(CFLAGS) $(if $(filter $<,$(HOT_SRC)),$(if $(filter $<,$(SCAN_SRC)),$(HOT_ALIGN)),$(if $(filter $<,$(LIGHT_SRC)),$(LIGHT_OPT),$(COLD_OPT))) $(EXTRA) $(WARN) -S -o $@ $<
$(BUILD)/main/%.s: examples/%/main.c $(HDRS) | $(BUILD)
	@mkdir -p $(dir $@)
	$(CC) $(CFLAGS) $(COLD_OPT) $(EXTRA) $(WARN) -S -o $@ $<
$(SRC_OBJ) $(patsubst %,$(BUILD)/main/%.o,$(USB_EXAMPLES)): %.o: %.s $(PACK)
	python3 -I $(PACK) $< $*.packed.s
	$(CC) $(ARCH) -c -o $@ $*.packed.s

# a new dictionary for the texts there are now; the old one stays valid without it, only a little less fitting
text-dict: $(SRC_OBJ:.o=.s) $(BUILD)/main/08_wireless.s
	python3 -I $(PACK) --dict src/text_dict.h $^

# the map of the image: what takes the place and who calls whom (../docs/size-map.html). The first build is the image with
# the links kept, in the second the code names every table it reads
size-map:
	$(MAKE) BUILD=$(BUILD)/map LINK_EXTRA=-Wl,--emit-relocs 08_wireless
	$(MAKE) BUILD=$(BUILD)/map-names LINK_EXTRA=-Wl,--emit-relocs EXTRA=-fno-section-anchors 08_wireless
	uv run --with pyelftools python ../tools/size_graph.py $(BUILD)/map/08_wireless.elf $(BUILD)/map/08_wireless.map \
	    --tables $(BUILD)/map-names/08_wireless.elf $(BUILD)/map-names/08_wireless.map -o $(BUILD)/map/graph.json
	python3 -I ../tools/size_graph_page.py $(BUILD)/map/graph.json ../docs/size-map.html

$(addprefix $(BUILD)/,$(addsuffix .elf,$(USB_EXAMPLES))): $(BUILD)/%.elf: $(BUILD)/main/%.o $(SRC_OBJ) $(TUSB_OBJ) | $(BUILD)
	$(CC) $(LDFLAGS) -Wl,-Map=$(BUILD)/$*.map -o $@ $^
	$(SIZE) $@

$(BUILD)/%.bin: $(BUILD)/%.elf
	$(OBJCOPY) -O binary $< $@
	@echo "image $@: $$(wc -c < $@) bytes from 0x08005000"

$(addprefix check-,$(EXAMPLES)): check-%: $(BUILD)/%.bin
	python3 -I ../tools/fun68_flash.py check $<

$(BUILD):
	mkdir -p $(BUILD)

clean:
	@echo "remove $(BUILD)/ by hand"
