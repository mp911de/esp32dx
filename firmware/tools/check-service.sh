#!/bin/bash
set -eu
HERE="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd -P)"
ROOT="$(dirname "$HERE")"
OUT="$ROOT/build/service"
LOG="$OUT/device.log"
. "$HERE/mac-process.sh"
finish() {
  status=$?
  mac_stop || status=1
  for sheet in "$OUT"/*.png; do
    [ -e "$sheet" ] && echo "Proof: $sheet"
  done
  if [ "$status" -eq 0 ]; then echo 'check-service passed'; else echo 'check-service FAILED'; fi
  exit "$status"
}
trap finish EXIT
trap 'exit 143' TERM

[ "$#" -eq 0 ] || { echo 'Usage: check-service.sh'; exit 2; }
cd "$ROOT"
rm -rf "$OUT"
mkdir -p "$OUT/storage/docs/deep" "$OUT/storage/discs/GAMES" "$OUT/pack"
printf 'A game\n' > "$OUT/storage/discs/GAMES/CAT.TXT"
printf 'A disc\n' > "$OUT/storage/discs/TOOLS.ISO"
printf 'Read me first\n' > "$OUT/storage/docs/Read me.txt"
printf 'Nested\n' > "$OUT/storage/docs/deep/note.txt"
printf 'Packed elsewhere\n' > "$OUT/pack/packed.txt"
(cd "$OUT" && zip -qr "$OUT/storage/pack.zip" pack)
mac_start "$LOG" ESP386_STORAGE="$OUT/storage"
BASE="$MAC_BASE"
API="${BASE}api/v1"
curl() { command curl --max-time 20 "$@"; }
logged() {
  mac_wait_log "$LOG" "$1" && { echo "ok   system saw: $1"; return 0; }
  echo "FAIL the system never logged: $1"
  return 1
}
refused() {
  [ "$(curl -s -o /dev/null -w '%{http_code}' -X POST "$API/$1")" = 400 ] && echo "ok   refused: $1"
}

curl -fsS "$API/status" | grep -q '"name":"diagnostics"'
echo 'ok   status names diagnostics'
for asset in "" app.js app.css; do
  curl -fsS --compressed -D "$OUT/headers" "${BASE}${asset}" -o "$OUT/body"
  grep -iq '^Content-Encoding: gzip' "$OUT/headers"
  cmp "$OUT/body" "$ROOT/components/service/web/${asset:-index.html}"
  tag="$(sed -n 's/^ETag: //p' "$OUT/headers" | tr -d '\r')"
  [ -n "$tag" ]
  [ "$(curl -sS --compressed -o /dev/null -w '%{http_code}' -H "If-None-Match: $tag" "${BASE}${asset}")" = 304 ]
done
[ "$(curl -sS -o "$OUT/recovery" -w '%{http_code}' "${BASE}recovery")" = 503 ]
grep -q '/api/v1/status' "$OUT/recovery"
echo 'ok   gzip, cache validation and recovery page'
mkdir "$OUT/storage/uploads"
content="$API/files/content?path=/uploads"
for name in note.part note.kept note; do
  curl -fsS -X PUT --data-binary "$name" "$content/$name" > /dev/null
done
curl -fsS -X PUT --data-binary replaced "$content/note" > /dev/null
[ "$(curl -fsS "$content/note")" = replaced ]
for name in note.part note.kept; do
  [ "$(curl -fsS "$content/$name")" = "$name" ]
done
echo 'ok   replacing note preserves note.part and note.kept'
for name in ESP386.TMP ESP386.BAK; do
  printf 'saved' > "$OUT/storage/uploads/$name"
  [ "$(curl -s -o /dev/null -w '%{http_code}' "$content/$name")" = 400 ]
  [ "$(curl -s -o /dev/null -w '%{http_code}' -X PUT --data-binary new "$content/$name")" = 400 ]
  [ "$(curl -s -o /dev/null -w '%{http_code}' -X DELETE "$API/files?path=/uploads/$name")" = 400 ]
  [ "$(cat "$OUT/storage/uploads/$name")" = saved ]
done
refused 'files/folder?path=/uploads/esp386.tmp'
refused 'files/move?from=/uploads/note&to=/uploads/esp386.bak'
[ "$(curl -s -o /dev/null -w '%{http_code}' -X PUT --data-binary other "$content/note")" = 200 ]
[ "$(cat "$OUT/storage/uploads/ESP386.TMP")" = saved ]
[ "$(curl -fsS "$content/note")" = other ]
curl -fsS "$API/files?path=/uploads" > "$OUT/uploads.json"
for name in note note.part note.kept; do
  grep -Fq "\"name\":\"$name\"" "$OUT/uploads.json"
done
[ "$(grep -o '"name":' "$OUT/uploads.json" | wc -l)" -eq 3 ]
echo 'ok   only user files appear in the listing and the upload files are private'
rm -r "$OUT/storage/uploads"
curl -fsS -X POST "$API/input/keys?codes=30,-30,255,-255" > /dev/null
logged 'key 30 down'
logged 'key 30 up'
logged 'key 255 down'
logged 'key 255 up'
curl -fsS -X POST "$API/input/mouse?dx=25&dy=-10&buttons=1" > /dev/null
logged 'mouse at 345,390 wheel 0 buttons 1'
curl -fsS -X POST "$API/input/mouse?buttons=0" > /dev/null
logged 'mouse at 345,390 wheel 0 buttons 0'
refused 'input/keys?codes=0'
refused 'input/keys?codes=30,'
refused 'input/mouse?buttons=9'
refused 'wifi'
refused 'wifi?ssid=Workshop'
curl -fsS "$API/wifi" | grep -q '"state":"setup"'
echo 'ok   Wi-Fi starts in setup on the Device network'
finished() {
  for _ in $(seq 50); do
    curl -fsS "$API/files/job" > "$OUT/job.json"
    grep -q '"state":"running"' "$OUT/job.json" || break
    sleep 0.2
  done
  grep -q "\"action\":\"$1\",\"state\":\"done\"" "$OUT/job.json" || { cat "$OUT/job.json"; return 1; }
}
curl -fsS -X POST "$API/files/unzip?path=/pack.zip" > /dev/null
finished unzip
cmp "$OUT/pack/packed.txt" "$OUT/storage/pack/pack/packed.txt"
echo 'ok   unzip gives back the file that zip packed'
[ "$(curl -s -o /dev/null -w '%{http_code}' -X POST "$API/files/unzip?path=/pack.zip")" = 409 ]
echo 'ok   unzip refuses to write over an existing folder'
curl -fsS -X POST "$API/guest/media?drive=floppy&path=/pack.zip" > /dev/null
logged "Drive A: $OUT/storage/pack.zip"
curl -fsS -X POST "$API/guest/media?drive=floppy" > /dev/null
logged 'Drive A: empty'
refused 'guest/media?drive=tape'
curl -fsS -X POST "$API/guest/reset" > /dev/null
logged 'Diagnostics have nothing to reset.'
curl -fsS -o "$OUT/capture.jpg" "$API/screen.jpg"
file "$OUT/capture.jpg" | grep -q 'JPEG image data.*640x480'
echo 'ok   screen capture is a 640x480 JPEG'
curl -fsS "$API/screen/probe?spots=440,8,4,4,280,8,4,4,520,8,4,4" |
  grep -Fq '"spots":[[255,0,0],[0,255,0],[0,0,255]]'
echo 'ok   the screen probe reads the red, green and blue diagnostic bars'

python3 "$HERE/browser.py" "$BASE" \
  --wait '#screen' --expect '#status-text=Diagnostics' \
  --click '#refresh-picture' --wait '#no-signal[hidden]' --screenshot "$OUT/1-desktop.png" \
  --click '#screen' --expect '#capture-hint=Ctrl+Alt+G' \
  --key KeyQ --move 40,25 --button down --button up \
  --expect '#console-log=key 16 down' --expect '#console-log=key 16 up' \
  --expect '#console-log=mouse at 385,415 wheel 0 buttons 1' \
  --expect '#console-log=mouse at 385,415 wheel 0 buttons 0' \
  --click '#keyboard-button' --click '[data-code="Escape"]' --expect '#console-log=key 1 up' \
  --click '[data-code="ShiftLeft"]' --wait '[data-code="ShiftLeft"][aria-pressed="true"]' \
  --click '[data-code="KeyA"]' --expect '#console-log=key 42 up' --wait '[data-code="ShiftLeft"][aria-pressed="false"]' \
  --click '#console-input' --text status --key Enter \
  --expect '#console-log=Diagnostics.' \
  --pause 300 --screenshot "$OUT/2-input.png" \
  --expect '#wifi-banner=esp386dx-setup' --click '#wifi-banner-button' --wait '#wifi[open]' --expect '#wifi-details=30:ED:A0:12:34:56' \
  --expect '#wifi-networks=Garden "shed"' --click '#wifi-networks input[value="Workshop"]' \
  --click '#wifi-password' --text wrong-password --click '#wifi-join' \
  --expect '#wifi-state=Authentication failed' --screenshot "$OUT/3-wifi-refused.png" \
  --click '#wifi-password' --text correct-horse --click '#wifi-join' \
  --expect '#wifi-title=Workshop' --expect '#wifi-details=192.168.1.86' \
  --expect '#wifi-button=Workshop' --screenshot "$OUT/4-wifi-joined.png" \
  --click '#wifi-close' \
  --click '#tab-files' --expect '#crumbs=SD:' \
  --click '[data-name="docs"]' --click '#zip-button' --expect '#files-message=Zipped docs.' --expect '#files=docs.zip' \
  --select '#disc-select=/discs/GAMES' --expect '#files-message=GAMES is in the CD-ROM drive.' \
  --click '[aria-label="Open discs"]' --expect '#files=CD-ROM' \
  --click '[aria-label="Open GAMES"]' --wait '#files-note:not([hidden])' --wait '#upload-button:disabled' \
  --click '#disc-eject' --expect '#files-message=The CD-ROM drive is empty.' --wait '#upload-button:not(:disabled)' \
  --select '#disc-select=/discs/TOOLS.ISO' --expect '#files-message=TOOLS.ISO is in the CD-ROM drive.' \
  --click '#crumbs button:nth-of-type(2)' --expect '#files=CD-ROM' \
  --screenshot "$OUT/5-files.png" \
  --click '#image-button' --wait '#ask[open]' --click '#ask-ok' \
  --expect '#files=disk.img' \
  --select '#disk-select=disk.img' --expect '#files-message=disk.img starts with the next Guest restart.' \
  --expect '#files=C: NEXT RESTART' \
  --pause 300 --screenshot "$OUT/6-images.png" \
  --scheme dark --screenshot "$OUT/7-images-dark.png" \
  --click '#tab-desktop' --pause 300 --screenshot "$OUT/8-desktop-dark.png"
logged 'key 16 down'
head -c 3000000 /dev/urandom > "$OUT/large.bin"
python3 "$HERE/browser.py" "$BASE" --click '#tab-files' --expect '#crumbs=SD:' \
  --file "#upload-input=$OUT/large.bin" --expect '#files-message=Uploaded large.bin.' --screenshot "$OUT/9-uploaded.png"
cmp "$OUT/large.bin" "$OUT/storage/large.bin"
[ -d "$OUT/storage/temp/http/uploads" ] && [ -z "$(ls "$OUT/storage/temp/http/uploads")" ]
echo 'ok   a file of 3 MB uploaded on the page arrives identical'
curl -fsS "$API/wifi" | grep -q '"state":"joined","ssid":"Workshop"'
echo 'ok   the Device reports Workshop as joined'
logged '> status'
[ "$(cat "$OUT/storage/images/.active")" = disk.img ]
[ "$(wc -c < "$OUT/storage/images/disk.img" | tr -d ' ')" -eq 67108864 ]
echo 'ok   the new Disk image is 64 MiB and is the Active image'
logged "CD-ROM drive: $OUT/storage/discs/GAMES"
logged 'CD-ROM drive: empty'
curl -fsS "$API/status" | grep -q '"cdrom":"/discs/TOOLS.ISO"'
echo 'ok   the CD-ROM selector put a folder in the drive, emptied it and left TOOLS.ISO in it'
unzip -p "$OUT/storage/docs.zip" 'docs/Read me.txt' | cmp - "$OUT/storage/docs/Read me.txt"
echo 'ok   macOS reads the zip that the File explorer made'
