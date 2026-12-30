#!/bin/bash
# Builds out/cpdec.dll (Windows CE, MIPS32) with clang and celd.py. Linux/WSL/macOS.
# CLANG=/path/to/clang picks a compiler; it needs the mipsel target (Debian/Ubuntu: apt install clang).
set -euo pipefail
cd "$(dirname "$0")"
T=../../third_party/wince-carplay-starter
if [ -z "${CLANG:-}" ]; then
  for c in clang $(ls /usr/bin/clang-* 2>/dev/null | grep -E 'clang-[0-9]+$' || true) /opt/homebrew/opt/llvm/bin/clang /usr/local/opt/llvm/bin/clang; do
    if command -v "$c" >/dev/null && "$c" --print-targets 2>/dev/null | grep -qw mipsel; then CLANG=$c; break; fi
  done
fi
[ -n "${CLANG:-}" ] || { echo "no clang with the mipsel target found"; exit 1; }
mkdir -p out
./fast.sh
CF="--target=mipsel-unknown-none-elf -march=mips32 -mabi=32 -msoft-float -mno-abicalls -fno-pic -mno-gpopt -G0 -ffreestanding -fno-builtin -fshort-wchar
 -mno-check-zero-division -Os -ffunction-sections -fdata-sections -fno-stack-protector -fno-asynchronous-unwind-tables -fno-unwind-tables -I$T/decoder"
"$CLANG" $CF -w $(tr -d '\r' < $T/decoder/h264.flags) -I. -c out/h264fast.c -o out/h264sw.o
"$CLANG" $CF -c $T/decoder/h264_mips.S -o out/h264_mips.o
"$CLANG" $CF -O2 -Wall -Wextra -c y2r.c -o out/y2r.o
"$CLANG" $CF -c y2r_mips.S -o out/y2r_mips.o
"$CLANG" $CF -Wall -Wextra -c cpdec_dll.c -o out/cpdec_dll.o
ex=(); for e in abi need open decode size update forget pic sum mended; do ex+=(--export "cpdec_$e"); done
python3 -I $T/tools/celd.py -o out/cpdec.dll --dll --entry DllEntry "${ex[@]}" --order $T/decoder/h264.order --map out/cpdec.map \
  out/h264_mips.o out/h264sw.o out/y2r.o out/y2r_mips.o out/cpdec_dll.o
