#!/bin/bash
set -eu
HERE="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd -P)"
ROOT="$(dirname "$HERE")"
NATIVE="$ROOT/build/native"
OUT="$ROOT/build/picture"
LOG="$OUT/device.log"
. "$HERE/mac-process.sh"
finish() {
  status=$?
  mac_stop || status=1
  for sheet in "$OUT"/*.png; do
    [ -e "$sheet" ] && echo "Proof: $sheet"
  done
  if [ "$status" -eq 0 ]; then echo 'check-picture passed'; else echo 'check-picture FAILED'; fi
  exit "$status"
}
trap finish EXIT
trap 'exit 143' TERM

[ "$#" -eq 0 ] || { echo 'Usage: check-picture.sh'; exit 2; }
cd "$ROOT"
rm -rf "$OUT"
mkdir -p "$OUT/storage"

"$NATIVE/picture-test"
"$NATIVE/picture-jpeg-test"
"$NATIVE/picture-psram-test"
"$NATIVE/budget-test"
"$NATIVE/redraw-test" 3 2> /dev/null
"$NATIVE/redraw-test" 12 2> /dev/null
install -m 644 "$NATIVE/display-modes.img" "$OUT/display-modes.img"
for schedule in free held; do
  "$NATIVE/picture-machine" "$NATIVE/bios.bin" "$NATIVE/vgabios.bin" "$OUT/display-modes.img" "$schedule" \
    > "$OUT/machine-$schedule.log" 2>&1 || { grep -E '^FAIL' "$OUT/machine-$schedule.log"; exit 1; }
  grep '^picture-machine ' "$OUT/machine-$schedule.log" | tee "$OUT/machine-$schedule.txt"
done
free_digest="$(awk '{print $5}' "$OUT/machine-free.txt")"
held_digest="$(awk '{print $5}' "$OUT/machine-held.txt")"
[ -n "$free_digest" ] || { echo 'FAIL picture-machine named no Guest digest'; exit 1; }
[ "$free_digest" = "$held_digest" ] || { echo "FAIL the Guest state differs with a reader: $free_digest $held_digest"; exit 1; }
echo 'ok   the Guest ends in the same state with and without a reader holding the picture'

install -m 644 "$NATIVE/freedos.img" "$OUT/storage/freedos.img"
start() {
  mac_start "$LOG" "$@" ESP386_STORAGE="$OUT/storage" ESP386_BIOS="$NATIVE/bios.bin" \
    ESP386_VGA_BIOS="$NATIVE/vgabios.bin" ESP386_FLOPPY="$OUT/storage/freedos.img"
  mac_boot
  BASE="$MAC_BASE"
  API="${BASE}api/v1"
}
curl() { command curl --max-time 20 "$@"; }
seen() {
  for _ in $(seq 300); do
    curl -fsS "$API/screen.txt" > "$OUT/screen.txt"
    grep -q "$1" "$OUT/screen.txt" && { echo "ok   Guest screen shows: $2"; return 0; }
    sleep 0.3
  done
  echo "FAIL the Guest screen never showed: $2"
  cat "$OUT/screen.txt"
  return 1
}
desktop() {
  for _ in $(seq 50); do
    curl -fsS "$API/status" > "$OUT/status.json"
    grep -q "\"remote_desktop\":{$1}" "$OUT/status.json" && { echo "ok   status: $2"; return 0; }
    sleep 0.1
  done
  echo "FAIL status never said: $2"
  cat "$OUT/status.json"
  return 1
}

start
seen 'Do you want to proceed' 'the FreeDOS question after its boot'
desktop '"on":false,"bytes":0' 'no picture memory before a request'
python3 "$HERE/browser.py" "$BASE" --expect '#status-text=Guest' --expect '#no-signal=Refresh picture' \
  --click '#refresh-picture' --wait '#screen[width="720"][height="400"]' --wait '#no-signal[hidden]' \
  --screenshot "$OUT/1-snapshot.png" --until-file "$OUT/captured" &
browser=$!
for shot in 1 2 3 4 5; do
  curl -fsS -o "$OUT/snapshot-$shot.jpg" "$API/screen.jpg"
  file "$OUT/snapshot-$shot.jpg" | grep -q 'JPEG image data.*720x400' || { echo "FAIL capture $shot is no 720x400 JPEG"; exit 1; }
  desktop '"on":false,"bytes":0' "capture $shot released its picture memory"
done
: > "$OUT/captured"
process_ended "$browser" 60 'the browser'
mac_stop

start DYLD_INSERT_LIBRARIES="$NATIVE/libpicture-refuse.dylib" PICTURE_REFUSE_BYTES=576016
seen 'Do you want to proceed' 'the FreeDOS question with the 576000-byte picture and its 16-byte block header refused'
code="$(curl -s -o /dev/null -w '%{http_code}' "$API/screen.jpg")"
[ "$code" = 500 ] || { echo "FAIL screen.jpg answered $code with its memory refused, expected 500"; exit 1; }
grep -Fq 'The 720x400 picture needs 576000 bytes of PSRAM' "$LOG" || { echo 'FAIL no sentence for the refused picture memory'; exit 1; }
echo 'ok   the Remote desktop stays off with its sentence when its memory is refused'
desktop '"on":false,"bytes":0' 'the refused Remote desktop holds nothing'
curl -fsS -X POST "$API/input/keys?codes=49,-49,28,-28" > /dev/null
seen '^A:\\>' 'the prompt, so the Guest kept running without the Remote desktop'
mac_stop

start DYLD_INSERT_LIBRARIES="$NATIVE/libpicture-refuse.dylib" PICTURE_REFUSE_BYTES=1152000
seen 'Do you want to proceed' 'the FreeDOS question with the 1152000-byte encoder memory refused'
python3 "$HERE/browser.py" "$BASE" --expect '#status-text=Guest' --expect '#no-signal=Refresh picture' \
  --click '#refresh-picture' --expect '#no-signal=Could not capture' --wait '#refresh-picture:enabled'
desktop '"on":false,"bytes":0' 'a failed request releases its picture memory'
sentences="$(grep -c 'The JPEG of the 720x400 picture needs 1152000 bytes of PSRAM' "$LOG")"
[ "$sentences" -eq 1 ] || { echo "FAIL $sentences encoder refusals for one request, expected one"; exit 1; }
echo 'ok   one request gives one refusal and allows another request'
mac_stop

mkdir -p "$OUT/storage/many"
for name in $(seq -w 5000); do : > "$OUT/storage/many/file-$name.txt"; done
start DYLD_INSERT_LIBRARIES="$NATIVE/libpicture-refuse.dylib" PICTURE_REFUSE_ABOVE=262144 PICTURE_REFUSE_WHEN="$OUT/armed"
seen 'Do you want to proceed' 'the FreeDOS question before allocations above 256 KiB are refused'
: > "$OUT/armed"
curl -fsS "$API/files?path=/many" > "$OUT/many.json" || { echo 'FAIL the 5000-file folder did not list'; exit 1; }
listed="$(grep -o '"name":' "$OUT/many.json" | wc -l | tr -d ' ')"
[ "$listed" -eq 5000 ] || { echo "FAIL the folder listed $listed of 5000 files"; exit 1; }
echo 'ok   a folder of 5000 files lists completely with no allocation above 256 KiB'
