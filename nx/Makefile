OUT := build/PhantomDust-NX
NX := $(DEVKITPRO)/libnx
ARCH := -march=armv8-a+crc+crypto -mtune=cortex-a57 -mtp=soft -fPIE
CCNX := $(DEVKITPRO)/devkitA64/bin/aarch64-none-elf-gcc

$(OUT).nro: $(OUT).elf $(OUT).nacp
	elf2nro $< $@ --nacp=$(OUT).nacp

$(OUT).elf: main.c image.c image.h Makefile | build
	$(CCNX) $(ARCH) -O2 -g -Wall -Wextra -D__SWITCH__ -isystem $(NX)/include \
	    -specs=$(NX)/switch.specs main.c image.c -L$(NX)/lib -lnx -o $@

$(OUT).nacp: Makefile | build
	nacptool --create PhantomDust-NX DaemonArchangel 0.1.0 $@

build:
	mkdir -p build

.PHONY: test
test: | build
	$(CC) -std=c11 -Wall -Wextra -Werror -fsanitize=address,undefined -no-pie image.c test.c -o build/test
	./build/test
