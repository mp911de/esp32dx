#!/bin/bash
set -eu
HERE="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd -P)"
ROOT="$(dirname "$HERE")"
BUILD="$ROOT/build/native"
OUTPUT="$BUILD/sound"
PROOF_SINCE="$(date +%s)"
trap 'python3 "$ROOT/tools/gate-proof.py" check-sound $? "$PROOF_SINCE" "$OUTPUT" "$OUTPUT/sb.wav" "$OUTPUT/sbpro8000.wav" "$OUTPUT/stereo.wav" "$OUTPUT/fast-sbpro.wav" "$OUTPUT/volume-sbpro.wav" "$OUTPUT/adlib.wav"' EXIT
trap 'exit 143' TERM

[ "$#" -eq 0 ] || { echo 'Usage: check-sound.sh'; exit 2; }
cd "$ROOT"
mkdir -p "$OUTPUT"
"$BUILD/sound-test" > "$OUTPUT/clock.log"
cat "$OUTPUT/clock.log"
for card in sb16 sbpro adlib none; do
  install -m 644 "$BUILD/sound-card-$card.img" "$OUTPUT/"
  refused="$BUILD/sound-card-$card.refused"
  "$BUILD/esp386dx-native" --bios "$BUILD/bios.bin" --vga-bios "$BUILD/vgabios.bin" --sound "$card" \
    --floppy "$OUTPUT/sound-card-$card.img" --boot floppy --expect-line 'Card rows OK' --timeout 5 --screenshot "$OUTPUT/card-$card.ppm" \
    --unsupported-sound "$(($(wc -l < "$refused")))" \
    > "$OUTPUT/card-$card.log" 2>&1 || { tail -n 5 "$OUTPUT/card-$card.log"; echo "FAIL the Guest does not find the card $card alone"; exit 1; }
  echo "ok   card $card: $(grep -m 1 'Card rows OK' "$OUTPUT/card-$card.log")"
  sed -n 's/^Unsupported sound \(.*\) at .*/\1/p' "$OUTPUT/card-$card.log" | diff "$refused" - || { echo "FAIL the card $card refuses other requests than listed"; exit 1; }
done

"$BUILD/sound-stress"
for bits in 8 16; do
  stream="$OUTPUT/stream-$bits"
  install -m 644 "$BUILD/stream-$bits.img" "$stream.img"
  "$BUILD/esp386dx-native" --bios "$BUILD/bios.bin" --vga-bios "$BUILD/vgabios.bin" \
    --floppy "$stream.img" --boot floppy --slice-us 512 --screenshot "$stream.ppm" \
    --expect 'STREAM done' --timeout 5 --wav "$stream.wav" --sound-trace "$stream.csv" > "$stream.log" 2>&1
done

for kind in sb adlib sb8000 sb22000 sbpro8000; do
  install -m 644 "$BUILD/sound-$kind.img" "$OUTPUT/sound-$kind.img"
done

for mode in frame-wrap resets speaker-reset ahead 80 95; do
  "$BUILD/sound-device" "$BUILD/bios.bin" "$BUILD/vgabios.bin" "$OUTPUT/sound-sb.img" - 128 64 default "$mode"
done

probe() {
  local kind="$1" block="$2" slice="$3" speed="$4" name="$5" mode="$6"
  "$BUILD/sound-machine" "$BUILD/bios.bin" "$BUILD/vgabios.bin" "$OUTPUT/sound-$kind.img" \
    "$OUTPUT/$name.wav" "$block" "$slice" "$speed" "$mode" "$OUTPUT/$name.csv" > "$OUTPUT/$name.log" 2>&1
}
for kind in sb adlib sbpro8000; do
  probe "$kind" 128 64 default "$kind" "$kind"
done
python3 -I "$ROOT/native/sound-pcm.py" "$OUTPUT/sb.wav" "$OUTPUT/sbpro8000.wav" "$OUTPUT/stream-8.wav" "$OUTPUT/stream-16.wav"
python3 -I "$ROOT/native/sound-check.py" "$OUTPUT/sb.wav" "$OUTPUT/sbpro8000.wav" "$OUTPUT/adlib.wav"
install -m 644 "$BUILD/sound-commands.img" "$OUTPUT/"
"$BUILD/esp386dx-native" --bios "$BUILD/bios.bin" --vga-bios "$BUILD/vgabios.bin" \
  --floppy "$OUTPUT/sound-commands.img" --boot floppy --screenshot "$OUTPUT/commands.ppm" \
  --expect 'DSP replies 8/16-bit IRQ OPL timer OK' --timeout 8 \
  --wav "$OUTPUT/commands.wav" --sound-trace "$OUTPUT/commands.csv" > "$OUTPUT/commands.log" 2>&1
python3 -I "$ROOT/native/sound-dac.py" "$OUTPUT/commands.csv" "$OUTPUT/commands.wav"
install -m 644 "$BUILD/sound-stereo.img" "$BUILD/sound-stereo-clear.img" "$BUILD/sound-fast.img" "$BUILD/sound-volume.img" "$OUTPUT/"
play() {
  local name="$1" card="$2" image="$3" done="${4:-Stereo done}"
  "$BUILD/esp386dx-native" --bios "$BUILD/bios.bin" --vga-bios "$BUILD/vgabios.bin" --sound "$card" \
    --floppy "$OUTPUT/$image.img" --boot floppy --screenshot "$OUTPUT/$name.ppm" --expect-line "$done" --timeout 8 \
    --wav "$OUTPUT/$name.wav" --sound-trace "$OUTPUT/$name.csv" > "$OUTPUT/$name.log" 2>&1 \
    || { tail -n 5 "$OUTPUT/$name.log"; echo "FAIL the run $name"; exit 1; }
}
play stereo sbpro sound-stereo
play stereo-clear sbpro sound-stereo-clear
play stereo-sb16 sb16 sound-stereo
for card in sbpro sb16; do
  play "fast-$card" "$card" sound-fast 'Fast done'
done
for card in sbpro sb16 adlib; do
  play "volume-$card" "$card" sound-volume 'Volume done'
  python3 -I "$ROOT/native/sound-volume.py" "$card" "$OUTPUT/volume-$card.wav"
done
python3 -I "$ROOT/native/sound-pcm.py" "$OUTPUT/fast-sbpro.wav" "$OUTPUT/fast-sb16.wav"
python3 -I "$ROOT/native/sound-stereo.py" "$OUTPUT/stereo.wav"
grep -E '^(dsp|irq|mixer-read|mixer-write|opl|dma),' "$OUTPUT/commands.csv" | cut -d, -f1,5,6,10-15 > "$OUTPUT/events.txt"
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
for kind in sb8000 sb22000 sbpro8000; do
  for block in 64 128 512; do
    ramps+=("$OUTPUT/$kind-$block.wav")
    probe "$kind" "$block" 64 default "$kind-$block" "$kind"
  done
done
for kind in sb sb8000 sb22000 sbpro8000 adlib; do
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
for mode in REAL VIRTUAL_8086; do
  name="$OUTPUT/detect-$mode"
  install -m 644 "$BUILD/sound-detect-$mode.img" "$name.img"
  for speed in 3500000 58000000; do
    "$BUILD/sound-live" "$BUILD/bios.bin" "$BUILD/vgabios.bin" "$name.img" "$name.wav" "$speed" 200 1 > "$name.log" 2>&1 \
      || { echo "FAIL 100 status reads do not find the AdLib, mode $mode at $speed"; exit 1; }
  done
  echo "ok   100 status reads find the AdLib, mode $mode"
done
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
for tone in adlib-adlib adlib-none speaker-none; do
  kind="${tone%-*}"
  name="$OUTPUT/card-tone-$tone"
  "$BUILD/esp386dx-native" --bios "$BUILD/bios.bin" --vga-bios "$BUILD/vgabios.bin" --sound "${tone#*-}" \
    --floppy "$OUTPUT/signal-$kind-halted.img" --boot floppy --run-for 8 --screenshot "$name.ppm" \
    --wav "$name.wav" --dump-memory "$name.bin" > "$name.log" 2>&1
  if [ "$tone" != adlib-none ]; then
    python3 -I "$ROOT/native/sound-signal.py" "$kind" "$name.wav"
  fi
done
[ "$(memory card-tone-adlib-none 1280)" -eq 1 ] || { echo 'FAIL the AdLib program did not run without a card'; exit 1; }
cmp -n "$((7 * 44100 * 4))" <(tail -c +45 "$OUTPUT/card-tone-adlib-none.wav") /dev/zero \
  || { echo 'FAIL expected 7 s of silence from the AdLib program without a card'; exit 1; }
echo 'ok   the AdLib program is silent without a card'
blaster() {
  local name="$1" phase="$2"
  shift 2
  "$BUILD/esp386dx-native" --bios "$BUILD/bios.bin" --vga-bios "$BUILD/vgabios.bin" --floppy "$OUTPUT/sound-sb.img" \
    --boot floppy --expect-line "SB $phase" --timeout 5 --screenshot "$OUTPUT/$name.ppm" --dump-memory "$OUTPUT/$name.bin" "$@" > "$OUTPUT/$name.log" 2>&1
}
for phase in playing complete; do
  blaster "pull-$phase-silent" "$phase"
  blaster "pull-$phase-recorded" "$phase" --wav "$OUTPUT/pull-$phase-recorded.wav"
  blaster "pull-$phase-again" "$phase" --wav "$OUTPUT/pull-$phase-again.wav"
  cmp "$OUTPUT/pull-$phase-silent.bin" "$OUTPUT/pull-$phase-recorded.bin"
  cmp "$OUTPUT/pull-$phase-recorded.bin" "$OUTPUT/pull-$phase-again.bin"
  cmp "$OUTPUT/pull-$phase-silent.ppm" "$OUTPUT/pull-$phase-recorded.ppm"
  cmp "$OUTPUT/pull-$phase-recorded.wav" "$OUTPUT/pull-$phase-again.wav"
done
[ "$(memory pull-playing-silent 1281)" -eq 1 ] && [ "$(memory pull-playing-silent 1280)" -eq 0 ] || { echo 'FAIL sound pull: expected active DMA'; exit 1; }
[ "$(memory pull-complete-silent 1280)" -eq 1 ] || { echo 'FAIL sound pull: expected one Sound Blaster interrupt'; exit 1; }
cmp -n "$(($(wc -c < "$OUTPUT/pull-playing-recorded.wav") - 44))" <(tail -c +45 "$OUTPUT/pull-playing-recorded.wav") <(tail -c +45 "$OUTPUT/pull-complete-recorded.wav")
echo "sound pull: recording preserved the Guest memory and frame during DMA and after its interrupt"
