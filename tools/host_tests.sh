#!/usr/bin/env bash
# Host (PC) unit tests for DipStick Lite code that can't run in the simulators:
# the DSP table and ISR math, printf formats, analyzer math, calibration repair.
# Run from anywhere:  tools/host_tests.sh
# Also checks that every %f in the Lite build goes through ARG_F() (check_argf.py).
set -euo pipefail
cd "$(dirname "$0")/.."
T=$(mktemp -d); trap 'rm -rf "$T"' EXIT
CFLAGS="-O2 -Wall -Wextra -Wno-unused-function -Werror"
run() {   # name, extra gcc args...
  local name=$1; shift
  gcc $CFLAGS "$@" -o "$T/$name" "tools/test_$name.c" -lm
  echo "== test_$name"; "$T/$name" | tail -n 2
}
run chprintf
run cal_repair
run analyzer
run dsp
# The fixed IF table in dsp.c must equal what generate_DSP_Table builds with
# the firmware's own vna_sincosf. vna_math.c needs the whole firmware header,
# so it is built here against a small stand-in.
V="$T/vna_math"; mkdir -p "$V"
cp vna_math.c vna_math.h "$V/"
cat > "$V/nanovna.h" <<'HDR'
#include <math.h>
#include <stdint.h>
#include <stdbool.h>
#define FFT_SIZE 256
#define FFT_N 8
#define __VNA_USE_MATH_TABLES__
#define VNA_PI 3.14159265358979323846f
#define SWAP(t,a,b) do{t _x=(a);(a)=(b);(b)=_x;}while(0)
#define vna_fmaf fmaf
#include "vna_math.h"
HDR
gcc -O1 -w -c "$V/vna_math.c" -o "$V/vna_math.o"
gcc $CFLAGS -o "$T/dsp_table" tools/test_dsp_table.c "$V/vna_math.o" -lm
echo "== test_dsp_table"; "$T/dsp_table" | tail -n 3
python3 tools/check_argf.py
