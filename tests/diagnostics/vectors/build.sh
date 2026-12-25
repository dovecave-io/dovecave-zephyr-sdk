#!/bin/sh
# Builds firmware-1.elf and firmware-2.elf. The files in this directory are the output of the
# Zephyr SDK 1.0.1 (gcc 14.3.0). Another compiler gives other addresses.
#   build.sh <prefix of the tools, for example /opt/zephyr-sdk/gnu/arm-zephyr-eabi/bin/arm-zephyr-eabi->
set -eu
P=${1:?prefix of the tools}
cd "$(dirname "$0")"
for n in 1 2; do
    "${P}gcc" -c -mcpu=cortex-m33 -mthumb -Og -gdwarf-5 -ffreestanding -fno-common \
        "-ffile-prefix-map=$PWD=/home/developer/app" \
        "-ffile-prefix-map=$PWD/firmware-$n=/home/developer/app" \
        "$PWD/firmware-$n/src/main.c" -o "firmware-$n.o"
    "${P}ld" -T firmware.ld -e z_thread_entry --build-id=sha1 "firmware-$n.o" -o "firmware-$n.elf"
    rm "firmware-$n.o"
    chmod 644 "firmware-$n.elf"
done
