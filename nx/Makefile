OUT := build/PhantomDust-NX
NX := $(DEVKITPRO)/libnx
ARCH := -march=armv8-a+crc+crypto -mtune=cortex-a57 -mtp=soft -fPIE
CCNX := $(DEVKITPRO)/devkitA64/bin/aarch64-none-elf-gcc

$(OUT).nro: $(OUT).elf $(OUT).nacp
	elf2nro $< $@ --nacp=$(OUT).nacp

$(OUT).elf: main.c image.c image.h guest.c boot.c boot.h ohci.c ohci.h gpu.c gpu.h pushbuf.c pushbuf.h hwtest.c hwtest.h guest.h synthetic.inc Makefile | build
	$(CCNX) $(ARCH) -O2 -g -Wall -Wextra -D__SWITCH__ -isystem $(NX)/include \
	    -specs=$(NX)/switch.specs main.c image.c guest.c boot.c ohci.c gpu.c pushbuf.c hwtest.c -fwrapv -L$(NX)/lib -lnx -lm -o $@

$(OUT).nacp: Makefile | build
	nacptool --create PhantomDust-NX DaemonArchangel 0.4.0 $@

build:
	mkdir -p build

.PHONY: test
test: | build
	$(CC) -DNX_HOST_TEST -std=c11 -Wall -Wextra -Werror -fsanitize=address,undefined -no-pie image.c guest.c boot.c ohci.c gpu.c pushbuf.c hwtest.c test.c -lm -O2 -fwrapv -o build/test
	./build/test

.PHONY: retail
retail: | build
	$(CC) -std=c11 -Wall -Wextra -Werror -O2 -fwrapv image.c boot.c ohci.c gpu.c pushbuf.c runner.c -lm -o build/runner
	./build/runner "$(XBE)"
