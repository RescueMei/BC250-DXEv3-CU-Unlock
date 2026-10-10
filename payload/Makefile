# Build the CU-unlock SMU payload (run inside the bc250-xtensa container):
#
#   cu.bin / cu.h   native Xtensa CU service payload; cu.h is embedded by the
#                   DXE driver and injected into SMU SRAM on a free tick slot.
#
# NOTE: do NOT link libgcc.  Its float helpers use FP-assist instructions the
# SMU's Xtensa core does not implement; the payload is integer-only.
CC       = xtensa-esp32-elf-gcc
OBJCOPY  = xtensa-esp32-elf-objcopy

CFLAGS   = -mlongcalls -mtext-section-literals -nostdlib -ffreestanding \
           -fno-builtin -fno-stack-protector -Os -Wall -Wextra
LDFLAGS  = -nostdlib -T linker.ld -Wl,--gc-sections -Wl,-Map=cu.map

OBJS = src/entry.o src/cu.o

all: cu.bin cu.h

src/entry.o: src/entry.S src/cu_layout.h
	$(CC) $(CFLAGS) -c -o $@ $<
src/cu.o: src/cu.c src/cu_map.h src/sram.h src/cu_state.h src/cu_layout.h
	$(CC) $(CFLAGS) -c -o $@ $<

cu.elf: $(OBJS) linker.ld
	$(CC) -o $@ $(OBJS) $(LDFLAGS)
cu.bin: cu.elf
	$(OBJCOPY) -O binary $< $@
	@printf 'cu.bin size: '; wc -c < $@
cu.h: cu.bin
	xxd -i -n cu_payload $< > $@

clean:
	rm -f src/*.o cu.elf cu.bin cu.h cu.map

.PHONY: all clean
