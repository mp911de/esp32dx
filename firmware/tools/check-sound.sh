#!/bin/bash
set -eu
HERE="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd -P)"
ROOT="$(dirname "$HERE")"
BUILD="$ROOT/build/native"
OUTPUT="$BUILD/sound"
PROOF_SINCE="$(date +%s)"
trap 'python3 "$ROOT/tools/gate-proof.py" check-sound $? "$PROOF_SINCE" "$OUTPUT" "$OUTPUT/sb.wav" "$OUTPUT/adlib.wav"' EXIT
trap 'exit 143' TERM

[ "$#" -eq 0 ] || { echo 'Usage: check-sound.sh'; exit 2; }
cd "$ROOT"
mkdir -p "$OUTPUT"
"$BUILD/sound-test" > "$OUTPUT/clock.log"
cat "$OUTPUT/clock.log"
install -m 644 "$BUILD/sound-card.img" "$OUTPUT/"
rc=0
"$BUILD/esp386dx-native" --bios "$BUILD/bios.bin" --vga-bios "$BUILD/vgabios.bin" \
  --floppy "$OUTPUT/sound-card.img" --boot floppy --run-for 5 --screenshot "$OUTPUT/card.ppm" \
  --after-line 'Card rows OK' --capture "$OUTPUT/card.ppm" \
  > "$OUTPUT/card.log" 2>&1 || rc=$?
[ "$rc" -eq 2 ]
grep 'Card rows OK' "$OUTPUT/card.log" || { tail "$OUTPUT/card.log"; exit 1; }
sed -nE 's/^(Unsupported sound .*) at [[:xdigit:]]{4}:[[:xdigit:]]{8}$/\1/p' "$OUTPUT/card.log" > "$OUTPUT/card.txt"
diff -u "$BUILD/sound-card.txt" "$OUTPUT/card.txt"

"$BUILD/sound-stress"
for bits in 8 16; do
  stream="$OUTPUT/stream-$bits"
  install -m 644 "$BUILD/stream-$bits.img" "$stream.img"
  "$BUILD/esp386dx-native" --bios "$BUILD/bios.bin" --vga-bios "$BUILD/vgabios.bin" \
    --floppy "$stream.img" --boot floppy --slice-us 512 --screenshot "$stream.ppm" \
    --expect 'STREAM done' --timeout 5 --wav "$stream.wav" --sound-trace "$stream.csv" > "$stream.log" 2>&1
done

for kind in sb adlib sb8000 sb22000; do
  install -m 644 "$BUILD/sound-$kind.img" "$OUTPUT/sound-$kind.img"
done

for mode in frame-wrap resets ahead 80 95; do
  "$BUILD/sound-device" "$BUILD/bios.bin" "$BUILD/vgabios.bin" "$OUTPUT/sound-sb.img" - 128 64 default "$mode"
done

probe() {
  local kind="$1" block="$2" slice="$3" speed="$4" name="$5" mode="$6"
  "$BUILD/sound-machine" "$BUILD/bios.bin" "$BUILD/vgabios.bin" "$OUTPUT/sound-$kind.img" \
    "$OUTPUT/$name.wav" "$block" "$slice" "$speed" "$mode" "$OUTPUT/$name.csv" > "$OUTPUT/$name.log" 2>&1
}
for kind in sb adlib; do
  probe "$kind" 128 64 default "$kind" "$kind"
done
python3 -I "$ROOT/native/sound-pcm.py" "$OUTPUT/sb.wav" "$OUTPUT/stream-8.wav" "$OUTPUT/stream-16.wav"
python3 -I "$ROOT/native/sound-check.py" "$OUTPUT/sb.wav" "$OUTPUT/adlib.wav"
install -m 644 "$BUILD/sound-commands.img" "$OUTPUT/"
commands=("$BUILD/esp386dx-native" --bios "$BUILD/bios.bin" --vga-bios "$BUILD/vgabios.bin"
  --floppy "$OUTPUT/sound-commands.img" --boot floppy --screenshot "$OUTPUT/commands.ppm")
"${commands[@]}" --expect 'DSP replies 8/16-bit IRQ OPL timer OK' --timeout 8 \
  --wav "$OUTPUT/commands.wav" --sound-trace "$OUTPUT/commands.csv" > "$OUTPUT/commands.log" 2>&1
python3 -I "$ROOT/native/sound-dac.py" "$OUTPUT/commands.csv" "$OUTPUT/commands.wav"
grep -E '^(dsp|irq|mixer-read|mixer-write|opl|dma),' "$OUTPUT/commands.csv" | cut -d, -f1,5,6,10-15 > "$OUTPUT/events.txt"
rc=0
"${commands[@]}" --run-for 6 --at-ms 4500 --key-events 28,-28 > "$OUTPUT/unknown.log" 2>&1 || rc=$?
[ "$rc" -eq 2 ]
grep '^Unsupported sound' "$OUTPUT/unknown.log" > "$OUTPUT/unknown.txt"
python3 -I "$ROOT/native/claims.py" "$ROOT/native/sound.claims" "$OUTPUT" "$BUILD/read-text"
ramps=()
for speed in default 16mhz 33mhz 40mhz; do
  for slice in 64 512; do
    for block in 64 128 512; do
      ramps+=("$OUTPUT/sb-$speed-$slice-$block.wav")
      probe sb "$block" "$slice" "$speed" "sb-$speed-$slice-$block" sb
    done
  done
done
for block in 64 512; do
  probe adlib "$block" 64 default "adlib-$block" adlib
done
for kind in sb8000 sb22000; do
  for block in 64 128 512; do
    ramps+=("$OUTPUT/$kind-$block.wav")
    probe "$kind" "$block" 64 default "$kind-$block" "$kind"
  done
done
for kind in sb sb8000 sb22000 adlib; do
  irq=
  for block in 64 128 512; do
    for mode in recorded silent; do
      name="$OUTPUT/device-$kind-$block"
      wave="$name.wav"
      if [ "$mode" = silent ]; then
        wave=-
        name="$name-silent"
      fi
      "$BUILD/sound-device" "$BUILD/bios.bin" "$BUILD/vgabios.bin" "$OUTPUT/sound-$kind.img" \
        "$wave" "$block" 64 default "$kind" "$name.csv" > "$name.log" 2>&1
      if [ "$kind" = adlib ]; then break; fi
      if [ "$mode" = recorded ]; then ramps+=("$wave"); fi
      now="$(sed -n 's/^sound .* irq=\([0-9][0-9]*\)$/\1/p' "$name.log")"
      echo "device $kind block=$block $mode irq=$now"
      [ "$now" -gt 0 ] && [ "${irq:-$now}" = "$now" ] || exit 1
      irq="$now"
    done
  done
done
python3 -I "$ROOT/native/sound-pcm.py" "${ramps[@]}"
for kind in speaker sb adlib; do
  live=()
  for load in halted busy; do
    install -m 644 "$BUILD/signal-$kind-$load.img" "$OUTPUT/"
    for speed in 3500000 58000000 76000000; do
      name="$OUTPUT/live-$kind-$load-$speed"
      "$BUILD/sound-live" "$BUILD/bios.bin" "$BUILD/vgabios.bin" "$OUTPUT/signal-$kind-$load.img" \
        "$name.wav" "$speed" 200 10 > "$name.log" 2>&1
      live+=("$name.wav")
    done
  done
  python3 -I "$ROOT/native/sound-signal.py" "$kind" "${live[@]}"
  python3 -I "$ROOT/native/sound-signal.py" --self-test "$kind" "${live[0]}"
done
install -m 644 "$BUILD/sound-e2.img" "$BUILD/machine/probe-shutdown.img" "$OUTPUT/"
"$BUILD/esp386dx-native" --bios "$BUILD/bios.bin" --vga-bios "$BUILD/vgabios.bin" --floppy "$OUTPUT/sound-e2.img" \
  --boot floppy --expect 'E2 DOWN 7E BA 00' --timeout 15 --screenshot "$OUTPUT/e2.ppm" > "$OUTPUT/e2.log" 2>&1
grep -q 'E2 DMA 3A 08 00 2' "$OUTPUT/e2.ppm.txt"
grep -q 'E2 UP F8 9D 00' "$OUTPUT/e2.ppm.txt"
grep 'E2' "$OUTPUT/e2.ppm.txt"
stop=0
"$BUILD/esp386dx-native" --bios "$BUILD/bios.bin" --vga-bios "$BUILD/vgabios.bin" --floppy "$OUTPUT/probe-shutdown.img" \
  --boot floppy --on-shutdown end --expect 'never' --timeout 10 --screenshot "$OUTPUT/stop.ppm" --wav "$OUTPUT/stop.wav" > "$OUTPUT/stop.log" 2>&1 || stop=$?
[ "$stop" -eq 3 ] || { echo "FAIL the CPU shutdown ended the run with $stop, expected 3"; exit 1; }
grep -q '^Guest stopped: CPU shutdown at ' "$OUTPUT/stop.log"
python3 -I "$ROOT/native/audio-length.py" "$OUTPUT/stop.wav" "$OUTPUT/stop.log"
memory() {
  od -An -tu1 -j "$2" -N 1 "$OUTPUT/$1.bin" | tr -d ' '
}
blaster() {
  local name="$1" seconds="$2"
  shift 2
  "$BUILD/esp386dx-native" --bios "$BUILD/bios.bin" --vga-bios "$BUILD/vgabios.bin" --floppy "$OUTPUT/sound-sb.img" \
    --boot floppy --run-for "$seconds" --screenshot "$OUTPUT/$name.ppm" --dump-memory "$OUTPUT/$name.bin" "$@" > "$OUTPUT/$name.log" 2>&1
}
for seconds in 3 5; do
  blaster "pull-$seconds-silent" "$seconds"
  blaster "pull-$seconds-recorded" "$seconds" --wav "$OUTPUT/pull-$seconds-recorded.wav"
  blaster "pull-$seconds-again" "$seconds" --wav "$OUTPUT/pull-$seconds-again.wav"
  cmp "$OUTPUT/pull-$seconds-silent.bin" "$OUTPUT/pull-$seconds-recorded.bin"
  cmp "$OUTPUT/pull-$seconds-recorded.bin" "$OUTPUT/pull-$seconds-again.bin"
  cmp "$OUTPUT/pull-$seconds-silent.ppm" "$OUTPUT/pull-$seconds-recorded.ppm"
  cmp "$OUTPUT/pull-$seconds-recorded.wav" "$OUTPUT/pull-$seconds-again.wav"
done
[ "$(memory pull-3-silent 1281)" -eq 1 ] && [ "$(memory pull-3-silent 1280)" -eq 0 ] || { echo 'FAIL sound pull: no DMA in progress at 3 s'; exit 1; }
[ "$(memory pull-5-silent 1280)" -ge 1 ] || { echo 'FAIL sound pull: no Sound Blaster interrupt by 5 s'; exit 1; }
cmp -n "$(($(wc -c < "$OUTPUT/pull-3-recorded.wav") - 44))" <(tail -c +45 "$OUTPUT/pull-3-recorded.wav") <(tail -c +45 "$OUTPUT/pull-5-recorded.wav")
echo "sound pull: DMA in progress at 3 s, interrupt by 5 s, same Guest memory, frame and recording with and without a recording file at both"
