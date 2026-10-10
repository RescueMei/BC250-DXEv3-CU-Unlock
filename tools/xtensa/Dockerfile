# Xtensa toolchain container for the BC-250 SMU governor.
#
# The SMU is an Xtensa (little-endian) core.  The community verifies that the
# Espressif xtensa-esp32-elf toolchain builds working SMU payloads (see the
# SomnacinDumper-CPUCoreMod project), so we use the same family.
#
# Build:
#   podman build -t localhost/bc250-xtensa:latest tools/xtensa
#
# Use (disassembly / compile):
#   podman run --rm -v "$PWD:$PWD:Z" -w "$PWD" localhost/bc250-xtensa:latest \
#     xtensa-esp32-elf-objdump -D -b binary -m xtensa firmware/smu_fw_robin3.bin
FROM debian:bookworm-slim

ARG XTENSA_VERSION=14.2.0_20241119
ARG XTENSA_TARBALL=xtensa-esp-elf-${XTENSA_VERSION}-x86_64-linux-gnu.tar.xz
ARG XTENSA_URL=https://github.com/espressif/crosstool-NG/releases/download/esp-${XTENSA_VERSION}/${XTENSA_TARBALL}

RUN apt-get update \
 && apt-get install -y --no-install-recommends ca-certificates curl xz-utils make xxd \
 && rm -rf /var/lib/apt/lists/*

RUN mkdir -p /opt/xtensa \
 && curl -fsSL "$XTENSA_URL" -o /tmp/xtensa.tar.xz \
 && tar -xJf /tmp/xtensa.tar.xz -C /opt/xtensa \
 && rm -f /tmp/xtensa.tar.xz

# The unified toolchain installs under /opt/xtensa/xtensa-esp-elf with
# xtensa-esp-elf-* binaries.  Provide the historical xtensa-esp32-elf-* names
# (used by the reference payload Makefile) as symlinks.
RUN set -eux; \
    bin="$(dirname "$(find /opt/xtensa -type f -name 'xtensa-esp-elf-gcc' | head -n1)")"; \
    echo "$bin" > /etc/bc250-xtensa-bin; \
    for t in "$bin"/xtensa-esp-elf-*; do \
      n="$(basename "$t")"; ln -sf "$t" "$bin/xtensa-esp32-elf-${n#xtensa-esp-elf-}"; \
    done

ENV PATH=/opt/xtensa/xtensa-esp-elf/bin:$PATH

# The unified xtensa-esp-elf toolchain defaults to a generic BIG-endian core.
# The SMU is little-endian; selecting the esp32 core config (via GNU_CONFIG, a
# shared object shipped in the toolchain lib dir) produces elf32-xtensa-le with
# the same instruction encoding as the firmware (e.g. entry a1,32 = 36 41 00).
ENV XTENSA_GNU_CONFIG=/opt/xtensa/xtensa-esp-elf/lib/xtensa_esp32.so

RUN xtensa-esp-elf-gcc --version | head -n1 \
 && xtensa-esp32-elf-objdump --version | head -n1 \
 && test -f "$XTENSA_GNU_CONFIG" \
 && printf 'void f(void){*(volatile unsigned*)0x13430=1;}\n' > /tmp/t.c \
 && xtensa-esp32-elf-gcc -mlongcalls -mtext-section-literals -nostdlib -c -o /tmp/t.o /tmp/t.c \
 && xtensa-esp32-elf-objdump -f /tmp/t.o | grep -q elf32-xtensa-le \
 && echo "little-endian esp32 config verified"
