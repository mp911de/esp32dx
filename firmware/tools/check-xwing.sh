#!/bin/bash
set -eu
HERE="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd -P)"
ROOT="$(dirname "$HERE")"
BUILD="$ROOT/build/native"
MEDIA="$BUILD/xwing"
RUN="$MEDIA/install"
PROOF_SINCE="$(date +%s)"
trap 'python3 "$ROOT/tools/gate-proof.py" check-xwing $? "$PROOF_SINCE" "$RUN"' EXIT
trap 'exit 143' TERM

[ "$#" -eq 0 ] || { echo 'Usage: check-xwing.sh'; exit 2; }
cd "$ROOT"
rm -rf "$RUN"
mkdir -p "$RUN"
install -m 644 "$BUILD/baseline/baseline.img" "$RUN/xwing.img"
for disk in 1 2 3 4 5; do
  install -m 644 "$MEDIA/disk$disk.img" "$RUN/disk$disk.img"
done

swaps=()
for disk in 2 3 4 5; do
  swaps+=(--after "Please insert the X-Wing Disk $disk" --capture "$RUN/ask$disk.ppm"
    --after "Please insert the X-Wing Disk $disk" --change-floppy "$RUN/disk$disk.img"
    --at-ms 0 --key-events "57,-57")
done
"$BUILD/esp386dx-native" --bios "$BUILD/bios.bin" --vga-bios "$BUILD/vgabios.bin" \
  --disk "$RUN/xwing.img" --floppy "$RUN/disk1.img" --boot disk --keyboard de \
  --after-line 'C:\>' --type $'A:\rINSTALL\r' \
  --after 'EMS Memory Advice' --capture "$RUN/ems-advice.ppm" \
  --after 'EMS Memory Advice' --type ' ' \
  --after 'MAIN MENU' --capture "$RUN/menu.ppm" \
  --at-ms 0 --key-events 28,-28 \
  --after 'a local fixed drive' --capture "$RUN/drive.ppm" \
  --after 'a local fixed drive' --key-events 28,-28 \
  --after 'INSTALLATION DIRECTORY' --capture "$RUN/directory.ppm" \
  --after 'INSTALLATION DIRECTORY' --change-floppy "$RUN/disk1.img" \
  --at-ms 0 --key-events 28,-28 \
  "${swaps[@]}" \
  --after 'MAIN MENU' --change-floppy "$RUN/disk1.img" \
  --after 'MAIN MENU' --capture "$RUN/installed.ppm" \
  --at-ms 0 --key-events 108,-108 --at-ms 0 --key-events 108,-108 \
  --at-ms 0 --key-events 108,-108 --at-ms 0 --key-events 108,-108 \
  --after 'Exits this program' --capture "$RUN/exit.ppm" \
  --at-ms 0 --key-events 28,-28 \
  --after 'Do you wish to read it now' --type n \
  --expect 'Installation complete!' --timeout 600 --screenshot "$RUN/quit.ppm" > "$RUN/install.log" 2>&1
grep -E '^(Floppy changed|MATCH)' "$RUN/install.log"
for disk in 1 2 3 4 5; do
  cmp "$MEDIA/disk$disk.img" "$RUN/disk$disk.img"
done

"$BUILD/esp386dx-native" --bios "$BUILD/bios.bin" --vga-bios "$BUILD/vgabios.bin" \
  --disk "$RUN/xwing.img" --boot disk --keyboard de \
  --after-line 'C:\>' --type $'CLS\rDIR C:\\XWING /S /W\rDIR C:\\XWING\\LANDRU.CFG\rECHO XWING_LISTED\r' \
  --expect-line XWING_LISTED --timeout 60 --screenshot "$RUN/listed.ppm" > "$RUN/listed.log" 2>&1
grep -A1 'Anzahl angezeigter Dateien' "$RUN/listed.log"
grep 'LANDRU  *CFG' "$RUN/listed.ppm.txt"

cmake -DIMAGE="$RUN/xwing.img" -DOUT="$RUN/xwing-ems.img" -DTOOL="$BUILD/diskview-tool" -P "$ROOT/native/xwing-ems.cmake"

flight() {
  local name="$1" speed="$2" scale="$3" image="$4" out="$MEDIA/flight-$1" since keys window first steer
  local enter=(--at-ms 0)
  if [ "$name" = ems ]; then
    enter=(--after-dma '1,11798')
  fi
  since="$(date +%s)"
  at() { echo $(($1 * scale / 100)); }
  first="$(at 40000)"
  rm -rf "$out"
  mkdir -p "$out"
  local start=(--bios "$BUILD/bios.bin" --vga-bios "$BUILD/vgabios.bin" --disk "$out/xwing.img"
    --boot disk --keyboard de --speed "$speed"
    --after-line 'C:\>' --type $'CD \\XWING\rXWING\r'
    --at-ms "$first" --key-events "57,-57" --at-ms "$(at 50000)" --key-events "28,-28"
    --at-ms "$(at 60500)" --key-events "28,-28" --at-ms "$(at 62000)" --capture "$out/question.ppm")
  start+=(--wav "$out/flight.wav" --sound-trace "$out/flight.csv")
  install -m 644 "$RUN/$image" "$out/xwing.img"
  "$BUILD/esp386dx-native" "${start[@]}" --run-for $(($(at 62000) / 1000 + 1)) \
    --screenshot "$out/question-end.ppm" > "$out/question.log" 2>&1
  keys="$(python3 -I "$ROOT/native/xwing-codes.py" "$MEDIA/xwing-codes.json" --frame "$out/question.ppm" --keys)"
  window=$(at 175000)
  steer=$((window + 3500))
  local samples=()
  for sample in $(seq 0 176); do
    samples+=(--at-ms $((window + sample * 17)) --capture "$out/fly-$(printf %03d "$sample").ppm")
  done
  install -m 644 "$RUN/$image" "$out/xwing.img"
  "$BUILD/esp386dx-native" "${start[@]}" \
    --at-ms "$(at 62500)" --key-events "$keys" --at-ms "$(at 64000)" --capture "$out/answer.ppm" \
    --at-ms "$(at 64500)" --key-events 28,-28 \
    --at-ms "$(at 75000)" --key-events 18,-18,31,-31,25,-25 --at-ms "$(at 76000)" --capture "$out/pilot.ppm" \
    --at-ms "$(at 76500)" --key-events 28,-28 \
    --at-ms "$(at 82000)" --mouse -20,-40,0,0 --at-ms "$(at 83500)" --mouse 0,0,0,1 --at-ms "$(at 83700)" --mouse 0,0,0,0 \
    --at-ms "$(at 92000)" --key-events 106,-106 --at-ms "$(at 94000)" --key-events 106,-106 \
    --at-ms "$(at 96000)" --key-events 106,-106 --after-pixel 472,403,ffffff --capture "$out/concourse.ppm" \
    "${enter[@]}" --key-events 28,-28 \
    --at-ms "$(at 130000)" --mouse 30,-40,0,0 --at-ms "$(at 131000)" --capture "$out/ready.ppm" \
    --at-ms "$(at 131500)" --mouse 0,0,0,1 --at-ms "$(at 131700)" --mouse 0,0,0,0 \
    --after-pixel 240,289,871f00 --capture "$out/cockpit.ppm" \
    "${samples[@]}" \
    --at-ms "$steer" --key-events 105 --at-ms $((window + 6000)) --capture "$out/turned.ppm" \
    --at-ms $((window + 6100)) --key-events -105 \
    --at-ms $((window + 7000)) --key-events 57,-57 --at-ms $((window + 7500)) --key-events 57,-57 \
    --at-ms $((window + 8000)) --key-events 57,-57 --at-ms $((window + 8050)) --capture "$out/fire.ppm" \
    --run-for $((window / 1000 + 10)) --screenshot "$out/end.ppm" > "$out/flight.log" 2>&1
  grep -q '^RUN completed' "$out/flight.log"
  if python3 -I "$ROOT/native/xwing-codes.py" "$MEDIA/xwing-codes.json" --frame "$out/pilot.ppm" > /dev/null 2>&1 || [ $? -ne 2 ]; then
    echo "$name: copy protection still open after the answer"
    python3 "$ROOT/tools/gate-proof.py" "xwing-flight-$name" 1 "$since" "$out" | tail -n 1
    return 1
  fi
  local rate
  rate="$(python3 -I "$ROOT/native/frame-rate.py" "$out" fly- 17)" || { echo "$name: $rate"; python3 "$ROOT/tools/gate-proof.py" "xwing-flight-$name" 1 "$since" "$out" | tail -n 1; return 1; }
  echo "$name: $rate, host $(($(date +%s) - since)) s for $((window / 1000 + 10)) Guest s"
  local music segments=("title=$first")
  [ "$name" != ems ] || segments+=("mission=$steer")
  music="$(python3 -I "$ROOT/native/xwing-sound.py" "$out" "${segments[@]}" 2>&1)" || { echo "$name: $music"; python3 "$ROOT/tools/gate-proof.py" "xwing-flight-$name" 1 "$since" "$out" | tail -n 1; return 1; }
  echo "$name: ${music//$'\n'/$'\n'$name: }"
  python3 "$ROOT/tools/gate-proof.py" "xwing-flight-$name" 0 "$since" "$out" | tail -n 1
}

for setting in default:100 40mhz:150 33mhz:180 16mhz:370; do
  flight "${setting%%:*}" "${setting%%:*}" "${setting##*:}" xwing.img
done
ESP386DX_TRACE_MIXER=1 flight ems default 100 xwing-ems.img
python3 -I "$ROOT/native/sound-pcm.py" "$MEDIA/flight-ems/flight.wav"
(cd "$MEDIA" && shasum -a 256 -c "$HERE/check-xwing.sha256")
