#!/usr/bin/env bash
# DipStick Lite build check: size report, free flash and RAM, and the symbol
# contract in tools/lite_symbols.txt. Run after `make TARGET=F072`.
#   tools/check_lite.sh [build/H.elf]
# Exits non-zero if a symbol rule is broken. Writes a Markdown summary to
# $GITHUB_STEP_SUMMARY when that is set (GitHub Actions).
set -euo pipefail
cd "$(dirname "$0")/.."
ELF=${1:-build/H.elf}
MAP=${ELF%.elf}.map
NM=arm-none-eabi-nm
[ -f "$ELF" ] && [ -f "$MAP" ] || { echo "no $ELF / $MAP: build with make TARGET=F072 first"; exit 2; }

hex() { printf '%d' "$1"; }
# Flash limit and RAM size from the memory map the linker used
flash_len=$(awk '$1 == "flash0" {print $3; exit}' "$MAP")
ram_len=$(awk '$1 == "ram0" {print $3; exit}' "$MAP")
read -r text data bss _ < <(arm-none-eabi-size "$ELF" | awk 'NR == 2')
used=$((text + data))
limit=$(hex "$flash_len")
heap_base=$($NM "$ELF" | awk '$3 == "__heap_base__" {print $1}')
heap_end=$($NM "$ELF" | awk '$3 == "__heap_end__" {print $1}')
ram_free=$(( 0x$heap_end - 0x$heap_base ))
ram_used=$(( $(hex "$ram_len") - ram_free ))

# Flash by area (symbol sizes after linking)
area() {   # name regex
  $NM -S "$ELF" | awk -v re="$2" -v n="$1" '
    function hex(h,   i, v) { v = 0; h = tolower(h); for (i = 1; i <= length(h); i++) v = v * 16 + index("0123456789abcdef", substr(h, i, 1)) - 1; return v }
    $3 ~ /^[tTrRdD]$/ && $4 ~ re {s += hex($2)} END {printf "%-26s %6d\n", n, s}'
}
report=$(
  echo "Flash: $used of $limit bytes ($((limit - used)) free)"
  echo "RAM:   $ram_used of $(hex "$ram_len") bytes ($ram_free free)"
  echo
  area "Lite screens (l_*)"     '^l_'
  area "Analyzer (dt_*)"        '^dt_([^f]|f[^o])'
  area "Smooth fonts"           '^dt_font_'
  area "Stock fonts"            '^(x5x7|x6x10|x7x11b|x11x14|numfont)'
  area "USB shell commands"     '^(cmd_|VNAShell|shell_|commands$)'
  area "SD card (FatFs, disk)"  '^(f_|disk_|SD_|follow_path|mount_volume|check_fs|put_fat|get_fat|create_chain|dir_|move_window|sync_|ld_clust|st_clust|gen_numname|remove_chain|create_name|find_volume|validate|clst2sect|get_ldnumber|ff_)'
  area "USB stack"              '^(_usb|usb|sdu|SDU|ibq|obq|iq|oq)'
  area "printf"                 '^(chvprintf|chsnprintf|chprintf|plot_printf|lcd_printf)'
  area "Soft float (libgcc)"    '^__(aeabi_[fdl]|.*[sd]f[23]?$)'
)
echo "$report"

# Symbol contract
fails=0
# Names without the compiler's suffixes (l_text.lto_priv.0, l_textf.constprop.0)
syms=$($NM "$ELF" | awk '{n = $NF; sub(/\..*/, "", n); print n}' | sort -u)
while read -r line; do
  line=${line%%#*}; line=${line//[[:space:]]/}
  [ -z "$line" ] && continue
  want=${line:0:1}; name=${line:1}
  if grep -qx -- "$name" <<<"$syms"; then have=1; else have=0; fi
  if [ "$want" = "+" ] && [ $have = 0 ]; then echo "FAIL missing: $name"; fails=$((fails + 1)); fi
  if [ "$want" = "-" ] && [ $have = 1 ]; then echo "FAIL should be gone: $name"; fails=$((fails + 1)); fi
done < tools/lite_symbols.txt
echo "Symbol contract: $fails problem(s)"

if [ -n "${GITHUB_STEP_SUMMARY:-}" ]; then
  { echo "### DipStick Lite"; echo '```'; echo "$report"; echo '```'; echo "Symbol contract: $fails problem(s)"; } >> "$GITHUB_STEP_SUMMARY"
fi
exit $((fails > 0))
