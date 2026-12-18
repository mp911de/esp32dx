#!/bin/bash
set -eu
HERE="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd -P)"
ROOT="$(dirname "$HERE")"
NATIVE="$ROOT/build/native"
OUT="$ROOT/build/desktop"
LOG="$OUT/device.log"
. "$HERE/mac-process.sh"
finish() {
  status=$?
  mac_stop || status=1
  for sheet in "$OUT"/*.png; do
    [ -e "$sheet" ] && echo "Proof: $sheet"
  done
  if [ "$status" -eq 0 ]; then echo 'check-desktop passed'; else echo 'check-desktop FAILED'; fi
  exit "$status"
}
trap finish EXIT
trap 'exit 143' TERM

[ "$#" -eq 0 ] || { echo 'Usage: check-desktop.sh'; exit 2; }
cd "$ROOT"
rm -rf "$OUT"
mkdir -p "$OUT/storage/images"
install -m 644 "$NATIVE/freedos.img" "$OUT/storage/freedos.img"
install -m 644 "$NATIVE/freedos.img" "$OUT/storage/images/work.img"
mkdir -p "$OUT/storage/discs/GAMES"
printf 'On the disc\r\n' > "$OUT/storage/discs/GAMES/READ.TXT"
printf 'Carried into the Disk image\r\n' > "$OUT/carried.txt"
mac_start "$LOG" ESP386_STORAGE="$OUT/storage" ESP386_BIOS="$NATIVE/bios.bin" \
  ESP386_VGA_BIOS="$NATIVE/vgabios.bin" ESP386_FLOPPY="$OUT/storage/freedos.img"
mac_boot
BASE="$MAC_BASE"
API="${BASE}api/v1"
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

curl -fsS "$API/status" | grep -q '"name":"guest","state":"running"'
echo 'ok   status names a running Guest'
seen 'Do you want to proceed' 'the FreeDOS question after its boot'
python3 "$HERE/browser.py" "$BASE" --wait '#screen' --expect '#status-text=Guest' \
  --expect '#console-log=Guest: Started' --click '#refresh-picture' --wait '#no-signal[hidden]' --screenshot "$OUT/1-freedos.png" \
  --expect '#link=Up' --click '#screen' --expect '#capture-hint=Ctrl+Alt+G' --key KeyN --key Enter
seen '^A:\\>' 'the prompt, after N and Enter typed in the Remote desktop'
python3 "$HERE/browser.py" "$BASE" --wait '#screen' --expect '#link=Up' \
  --click '#screen' --expect '#capture-hint=Ctrl+Alt+G' \
  --key KeyE --key KeyC --key KeyH --key KeyO --key Space --key KeyH --key KeyA --key KeyL --key KeyL --key KeyO \
  --key Enter
seen '^hallo$' 'the output of echo hallo, typed in the Remote desktop'
python3 "$HERE/browser.py" "$BASE" --expect '#status-text=Guest' --click '#refresh-picture' --wait '#no-signal[hidden]' --screenshot "$OUT/2-typed.png" \
  --click '#keyboard-button' --click '[data-code="KeyV"]' --click '[data-code="KeyE"]' --click '[data-code="KeyR"]' --click '[data-code="Enter"]'
seen 'FreeCom' 'the output of ver, clicked on the on-screen keyboard without capture'
python3 "$HERE/browser.py" "$BASE" --expect '#status-text=Guest' --click '#refresh-picture' --wait '#no-signal[hidden]' --screenshot "$OUT/3-keyboard.png"
python3 "$HERE/sound-capture.py" "$BASE" 2 "$OUT/silence.wav" | tee "$OUT/silence.txt"
grep -q ' peak 0 ' "$OUT/silence.txt"
echo 'ok   sound stream is silent while the Guest is silent'
python3 "$HERE/sound-capture.py" "$BASE" 4 "$OUT/bell.wav" > "$OUT/bell.txt" &
capture=$!
for _ in $(seq 100); do
  grep -q '^Sound stream open$' "$OUT/bell.txt" && break
  kill -0 "$capture" 2>/dev/null || break
  sleep 0.1
done
grep -q '^Sound stream open$' "$OUT/bell.txt" || { echo 'FAIL the bell capture did not open the sound stream'; exit 1; }
curl -fsS -X POST "$API/input/keys?codes=18,-18,46,-46,35,-35,24,-24,57,-57,29,34,-34,-29,28,-28" > /dev/null
process_ended "$capture" 30 'the bell sound capture'
cat "$OUT/bell.txt"
grep -q ' peak 3072 levels -3072 0 3072$' "$OUT/bell.txt"
echo 'ok   sound stream carries the PC speaker bell of echo Ctrl+G as a clean square wave'
python3 "$HERE/browser.py" "$BASE" --wait '#wifi-banner:not([hidden])' --click '#sound' --wait '#sound[aria-pressed="true"]' \
  --pause 600 --click '#sound' --wait '#sound[aria-pressed="false"]'
USED='image=/freedos.img'
FREE='image=/images/work.img'
refused() {
  [ "$(curl -s -o /dev/null -w '%{http_code}' -X "$1" --data-binary "@$OUT/carried.txt" "$API/$2")" = "$3" ] &&
    echo "ok   refused with $3: $1 $2"
}
python3 "$HERE/browser.py" "$BASE" --expect '#status-text=Guest' --click '#tab-files' --expect '#crumbs=SD:' \
  --select '#disc-select=/discs/GAMES' --expect '#files-message=GAMES is in the CD-ROM drive.' \
  --click '[aria-label="Open discs"]' --expect '#files=CD-ROM' --click '[aria-label="Open GAMES"]' \
  --wait '#files-note:not([hidden])' --wait '#upload-button:disabled' --pause 300 --screenshot "$OUT/4-disc.png"
curl -fsS "$API/status" | grep -q '"cdrom":"/discs/GAMES"'
[ "$(cat "$OUT/storage/discs/.inserted")" = /discs/GAMES ]
refused PUT 'files/content?path=/discs/GAMES/late.txt' 409
refused DELETE 'files?path=/discs/GAMES/READ.TXT' 409
refused POST 'files/move?from=/discs/GAMES&to=/discs/OTHER' 409
python3 "$HERE/browser.py" "$BASE" --expect '#status-text=Guest' --click '#tab-files' --expect '#crumbs=SD:' \
  --click '#disc-eject' --expect '#files-message=The CD-ROM drive is empty.'
curl -fsS -X PUT --data-binary "@$OUT/carried.txt" "$API/files/content?path=/discs/GAMES/late.txt" > /dev/null
echo 'ok   the folder in the CD-ROM drive is locked in the File explorer and free again after the drive is emptied'
curl -fsS "$API/image?$USED&path=/" | grep -q '"writable":false.*"name":"KERNEL.SYS"'
curl -fsS "$API/image/content?$USED&path=/FDCONFIG.SYS" | grep -q 'LASTDRIVE'
echo 'ok   the Disk image in drive A: lists read only and gives out a file while the Guest runs'
refused PUT "image/content?$USED&path=/carried.txt" 409
refused DELETE "image?$USED&path=/SETUP.BAT" 409
refused DELETE 'files?path=/freedos.img' 409
refused GET 'files/content?path=/freedos.img' 423
cmp "$OUT/storage/freedos.img" "$NATIVE/freedos.img"
echo 'ok   the Disk image in drive A: is unchanged'
curl -fsS -X PUT --data-binary "@$OUT/carried.txt" "$API/image/content?$FREE&path=/note.txt&wall_time=765201600" |
  grep -q '"name":"NOTE.TXT"'
curl -fsS -X PUT --data-binary "@$OUT/carried.txt" "$API/image/content?$FREE&path=/Carried%20file.txt" |
  grep -q '"name":"CARRIE~1.TXT"'
curl -fsS "$API/image/content?$FREE&path=/CARRIE~1.TXT" | cmp - "$OUT/carried.txt"
echo 'ok   an upload into a free Disk image reads back identical under its DOS name'
refused PUT "image/content?$FREE&path=/note.txt" 409
curl -fsS -X POST "$API/image/folder?$FREE&path=/docs" | grep -q '"name":"DOCS"'
curl -fsS -X POST "$API/image/move?$FREE&from=/note.txt&to=/moved.txt" | grep -q '"name":"MOVED.TXT"'
refused POST "image/move?$FREE&from=/moved.txt&to=/docs/moved.txt" 400
curl -fsS -X POST "$API/image/move?$FREE&from=/moved.txt&to=/note.txt" > /dev/null
curl -fsS -X DELETE "$API/image?$FREE&path=/docs" > /dev/null
curl -fsS "$API/image?$FREE&path=/" |
  grep -q '"writable":true.*"name":"NOTE.TXT","type":"file","size":29,"modified":"1994-04-01T12:00:00"'
echo 'ok   folder, rename and delete change a free Disk image, and the file keeps the wall time it came with'
python3 "$HERE/browser.py" "$BASE" --expect '#status-text=Guest' --click '#tab-files' --expect '#crumbs=SD:' \
  --click '[data-name="freedos.img"]' --click '#open-button' --expect '#crumbs=freedos.img' --expect '#files=KERNEL.SYS' \
  --wait '#files-note:not([hidden])' --wait '#upload-button:disabled' --pause 300 --screenshot "$OUT/5-image-in-use.png" \
  --click '#crumbs button' --wait '[data-name="freedos.img"]' --click '[aria-label="Open images"]' \
  --click '[data-name="work.img"]' --click '#open-button' --expect '#files=NOTE.TXT' --wait '#files-note[hidden]' \
  --click '#folder-button' --wait '#ask[open]' --click '#ask-name' --text 'Saved games' --click '#ask-ok' \
  --expect '#files-message=Created Saved games as SAVED_~1.' \
  --click '[data-name="CARRIE~1.TXT"]' --click '#delete-button' --wait '#ask[open]' --click '#ask-ok' \
  --expect '#files-message=Deleted CARRIE~1.TXT.' --pause 300 --screenshot "$OUT/6-image.png"
curl -fsS -X POST "$API/guest/media?drive=floppy&path=/images/work.img" > /dev/null
curl -fsS -X POST "$API/input/keys?codes=20,-20,21,-21,25,-25,18,-18,57,-57,49,-49,24,-24,20,-20,18,-18,52,-52,20,-20,45,-45,20,-20,28,-28" > /dev/null
seen '^Carried into the Disk image' 'the uploaded file, read by the Guest with type note.txt after the image went into drive A:'
curl -fsS "$API/image?$FREE&path=/" | grep -q '"writable":false.*"name":"SAVED_~1"'
refused PUT "image/content?$FREE&path=/late.txt" 409
echo 'ok   the Disk image became read only when the Guest took it into drive A:'
python3 "$HERE/browser.py" "$BASE" --wait '#screen' --expect '#console-log=Guest: Started' \
  --click '#console-input' --text reset --key Enter --expect '#console-log=Guest reset.'
grep -q '^Guest reset\.' "$LOG"
mac_boot
seen 'Please select your language' 'the FreeDOS boot menu again, after reset from the Debug console'
curl -fsS -o "$OUT/capture.jpg" "$API/screen.jpg"
file "$OUT/capture.jpg" | grep -q 'JPEG image data.*720x400'
echo 'ok   screen capture is the 720x400 text picture of the Guest as a JPEG'
python3 "$HERE/browser.py" "$BASE" --expect '#status-text=Guest' --click '#keyboard-button' --click '[data-code="Enter"]'
seen 'Do you want to proceed' 'the FreeDOS question, after Enter clicked on the on-screen keyboard'
if grep -q 'Please select your language' "$OUT/screen.txt"; then
  echo 'FAIL the boot menu is still on the Guest screen'
  exit 1
fi
python3 "$HERE/browser.py" "$BASE" --expect '#status-text=Guest' --click '#keyboard-button' --click '[data-code="ControlLeft"]' \
  --click '[data-code="AltLeft"]' --wait '[data-code="AltLeft"][aria-pressed="true"]' --click '[data-code="Delete"]' \
  --wait '[data-code="AltLeft"][aria-pressed="false"]'
mac_boot
seen 'Please select your language' 'the boot menu again, after Strg, Alt and Entf clicked on the on-screen keyboard'
