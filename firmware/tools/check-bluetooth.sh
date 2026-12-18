#!/bin/bash
set -eu
HERE="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd -P)"
ROOT="$(dirname "$HERE")"
NATIVE="$ROOT/build/native"
OUT="$ROOT/build/bluetooth/gate"
LOG="$OUT/device.log"
SCRIPT="$OUT/radio.txt"
CHECK="$ROOT/native/bluetooth-check.py"
START="$(date +%s)"
. "$HERE/mac-process.sh"
finish() {
  status=$?
  [ -z "${WATCHER:-}" ] || kill "$WATCHER" 2> /dev/null || true
  mac_stop || status=1
  [ ! -e "$OUT/1-passkey.png" ] || python3 "$CHECK" ppm "$OUT/1-passkey.png" "$OUT/1-passkey.ppm" || status=1
  echo 'Radio: simulated radio, scripted through ESP386_RADIO. The Radio module and a Bluetooth link on the Device are not exercised.'
  python3 "$HERE/gate-proof.py" check-bluetooth "$status" "$START" "$OUT"
  exit "$status"
}
trap finish EXIT
trap 'exit 143' TERM

[ "$#" -eq 0 ] || { echo 'Usage: check-bluetooth.sh'; exit 2; }
cd "$ROOT"
rm -rf "$OUT"
mkdir -p "$OUT/storage"
"$NATIVE/pairing-test" > "$OUT/pairing-test.txt" || { cat "$OUT/pairing-test.txt"; exit 1; }
echo "ok   pairing model: $(grep -c '^ok' "$OUT/pairing-test.txt") transitions and sentences"

KEYBOARD='5C:F3:70:00:00:01'
MOUSE='5C:F3:70:00:00:02'
OLD='5C:F3:70:00:00:03'
NUMBER='5C:F3:70:00:00:07'
SPARE='5C:F3:70:00:00:0B'
SLOW='5C:F3:70:00:00:0C'
ACCENTED='Tastatur-für-Übersetzerinnen-äöü'
LONG='ABCDEFGHIJKLMNOPQRSTUVWXYZ012345'
devices() {
  {
    echo "device $KEYBOARD keyboard -48 passkey Travel keyboard"
    echo "device $MOUSE mouse -61 works Desk mouse"
    echo "device $OLD keyboard -70 pin Old keyboard"
    echo 'device 5C:F3:70:00:00:04 mouse -66 refuse Locked mouse'
    echo 'device 5C:F3:70:00:00:05 keyboard -80 timeout Far keyboard'
    echo 'device 5C:F3:70:00:00:06 mouse -75 gone Leaving mouse'
    echo "device $NUMBER keyboard -52 compare Number keyboard"
    echo "device 5C:F3:70:00:00:09 mouse -58 works $ACCENTED"
    echo "device 5C:F3:70:00:00:0A mouse -63 works $LONG"
    echo "descriptor $MOUSE $(python3 "$CHECK" mouse-descriptor)"
  } > "$SCRIPT"
}
say() { echo "$*" >> "$SCRIPT"; }
curl() { command curl --max-time 20 "$@"; }
radio() { curl -fsS "${MAC_BASE}api/v1/bluetooth"; }
radio_shows() {
  for _ in $(seq "${3:-100}"); do
    radio > "$OUT/bluetooth.json"
    grep -q "$1" "$OUT/bluetooth.json" && { echo "ok   $2"; return 0; }
    sleep 0.1
  done
  echo "FAIL $2"
  cat "$OUT/bluetooth.json"
  return 1
}
logged() {
  local remaining="${4:-100}"
  while :; do
    [ "$(grep -c "$1" "$LOG")" -ge "$2" ] && { echo "ok   $3"; return 0; }
    [ "$remaining" -gt 0 ] || break
    remaining=$((remaining - 1))
    sleep 0.1
  done
  echo "FAIL $3"
  return 1
}
advance() {
  local before
  before="$(grep -c '^Bluetooth clock ahead by ' "$LOG" || true)"
  say "advance $1"
  logged '^Bluetooth clock ahead by ' "$((before + 1))" "the radio clock moved $1 ms ahead"
}
code() { radio | sed -n 's/.*"code":"\([0-9]*\)".*/\1/p'; }
seen() {
  for _ in $(seq 300); do
    curl -fsS "${MAC_BASE}api/v1/screen.txt" > "$OUT/screen.txt"
    grep -q "$1" "$OUT/screen.txt" && { echo "ok   Guest screen shows: $2"; return 0; }
    sleep 0.3
  done
  echo "FAIL the Guest screen never showed: $2"
  cat "$OUT/screen.txt"
  return 1
}
open_section=(--wait '#bluetooth-button:not([hidden])' --click '#bluetooth-button' --wait '#bluetooth[open]')
page() { python3 "$HERE/browser.py" "$MAC_BASE" "${open_section[@]}" "$@"; }
keys() { say "keys $1 $(python3 "$CHECK" a-key "$2")"; }

mac_start "$LOG" ESP386_STORAGE="$OUT/storage"
curl -fsS "${MAC_BASE}api/v1/status" | grep -q '"radio":{"present":false}'
page --expect '#bluetooth-state=No Radio module is connected, so Bluetooth is off.' \
  --wait '#bluetooth-lists[hidden]' --wait '#bluetooth-scan[hidden]' --screenshot "$OUT/0-absent.png"
echo 'ok   without a Radio module the status says so and the section shows one sentence'
mac_stop

devices
say 'radio silent'
mac_start "$LOG" ESP386_STORAGE="$OUT/storage" ESP386_RADIO="$SCRIPT"
radio_shows '"state":"silent"' 'a Radio module that never answers is reported as silent'
mac_stop

devices
install -m 644 "$NATIVE/freedos.img" "$OUT/storage/freedos.img"
mac_start "$LOG" ESP386_STORAGE="$OUT/storage" ESP386_RADIO="$SCRIPT" \
  ESP386_BIOS="$NATIVE/bios.bin" ESP386_VGA_BIOS="$NATIVE/vgabios.bin" ESP386_FLOPPY="$OUT/storage/freedos.img"
mac_boot
curl -fsS "${MAC_BASE}api/v1/status" | grep -q '"radio":{"present":true}'
echo 'ok   status says a Radio module is present'
page --expect '#bluetooth-state=Search to find keyboards and mice nearby.' --expect '#bluetooth-paired=No device is paired.' \
  --click '#bluetooth-scan' --expect '#bluetooth-state=Searching. Put your keyboard or mouse in pairing mode.' \
  --expect '#bluetooth-found=Travel keyboardKeyboard, strong' --expect '#bluetooth-found=Leaving mouse' \
  --expect '#bluetooth-state=Search to find keyboards and mice nearby.' \
  --click '[aria-label="Pair Travel keyboard"]' \
  --expect '#bluetooth-state=Type this passkey on Travel keyboard, then press Enter.' \
  --wait '#bluetooth-code:not([hidden])' --screenshot "$OUT/1-passkey.png"
FIRST="$(code)"
[ "${#FIRST}" -eq 6 ]
echo "ok   scan listed nine devices and pairing shows passkey $FIRST"
radio > "$OUT/bluetooth.json"
python3 "$CHECK" names "$OUT/bluetooth.json" "$ACCENTED" "$LONG"
python3 "$HERE/browser.py" "$MAC_BASE" --size 360x740 "${open_section[@]}" \
  --expect "#bluetooth-found=$(python3 "$CHECK" cut "$ACCENTED")" --expect "#bluetooth-found=$LONG" \
  --inside '#bluetooth-lists button=#bluetooth' --inside '#bluetooth .dialog-actions button=#bluetooth' \
  --screenshot "$OUT/4-names.png"
echo 'ok   a cut non-ASCII name and a 32-character name wrap and leave every button inside the dialog'
say "typed $KEYBOARD wrong"
page --expect '#bluetooth-state=Travel keyboard did not accept the passkey. Pair again for a new one.' \
  --click '[aria-label="Pair Travel keyboard"]' --expect '#bluetooth-state=Type this passkey on Travel keyboard'
echo 'ok   a wrong passkey shows its sentence and pairing again asks anew'
say "typed $KEYBOARD $(code)"
page --expect '#bluetooth-state=Travel keyboard is paired.' --expect '#bluetooth-paired=Travel keyboardKeyboard, connected'
echo 'ok   the right passkey pairs the keyboard'

page --click '[aria-label="Pair Locked mouse"]' --expect '#bluetooth-state=Locked mouse refused to pair.' \
  --click '[aria-label="Pair Leaving mouse"]' --expect '#bluetooth-state=Leaving mouse went away. Bring it closer and pair again.' \
  --click '[aria-label="Pair Old keyboard"]' --expect '#bluetooth-state=Type this PIN on Old keyboard, then press Enter.' \
  --wait '#bluetooth-code:not([hidden])'
say "typed $OLD wrong"
page --expect '#bluetooth-state=Old keyboard did not accept the PIN. Pair again for a new one.'
echo 'ok   refused, gone, PIN and wrong PIN each show their sentence in the page'
page --click '[aria-label="Pair Number keyboard"]' --expect '#bluetooth-state=Choose Same if Number keyboard shows this number too.' \
  --wait '#bluetooth-compare:not([hidden])' --wait '#bluetooth-code:not([hidden])' --screenshot "$OUT/5-compare.png" \
  --click '#bluetooth-different' --expect '#bluetooth-state=Number keyboard showed a different number, so it is not paired.'
radio > "$OUT/bluetooth.json"
python3 "$CHECK" unpaired "$OUT/bluetooth.json" "$NUMBER"
logged "^Bluetooth rejected $NUMBER$" 1 'Different sends the rejection for the number'
page --click '[aria-label="Pair Number keyboard"]' --wait '#bluetooth-compare:not([hidden])' --click '#bluetooth-close' \
  --click '#bluetooth-button' --wait '#bluetooth[open]' --wait '#bluetooth-compare[hidden]'
logged "^Bluetooth rejected $NUMBER$" 2 'closing the dialog during a comparison sends the rejection'
page --click '[aria-label="Pair Number keyboard"]' --wait '#bluetooth-compare:not([hidden])' --click '#bluetooth-same' \
  --expect '#bluetooth-state=Number keyboard is paired.' --expect '#bluetooth-paired=Number keyboardKeyboard, connected'
echo 'ok   numeric comparison shows the number, Different refuses and Same pairs'
say 'radio silent'
advance 7000
page --click '#bluetooth-scan' --expect '#bluetooth-state=The Radio module does not answer.' --screenshot "$OUT/2-silent.png"
say 'radio answers'
echo 'ok   a Radio module that stops answering shows its sentence'
radio_shows '"state":"idle"' 'the Radio module answers again'

seen 'Do you want to proceed' 'the FreeDOS question after its boot'
say "keys $KEYBOARD $(python3 "$CHECK" german-reports 'n\r')"
seen '^A:\\>' 'the prompt, after N and Enter typed on the Bluetooth keyboard'
say "keys $KEYBOARD $(python3 "$CHECK" german-reports 'echo hallo\r')"
seen '^hallo$' 'the output of echo hallo, typed on the Bluetooth keyboard'
say "keys $KEYBOARD $(python3 "$CHECK" caps-reports)"
logged "^Bluetooth LEDs $KEYBOARD: output report 02$" 1 'Caps Lock in the Guest lights the Caps Lock LED of the Bluetooth keyboard' 50
say "keys $KEYBOARD $(python3 "$CHECK" caps-reports)"

curl -fsS -X POST "${MAC_BASE}api/v1/bluetooth/scan" > /dev/null
radio_shows '"state":"idle"' 'a search after the Radio module answers again'
curl -fsS -X POST "${MAC_BASE}api/v1/bluetooth?address=$MOUSE" > /dev/null
radio_shows '"name":"Desk mouse","kind":"mouse","connected":true' 'a mouse that pairs at once is paired and connected'
page --click '[aria-label="Ignore Desk mouse"]' --expect '#bluetooth-paired=Travel keyboard' \
  --wait '#bluetooth-paired:not(:has([aria-label="Ignore Desk mouse"]))'
radio > "$OUT/bluetooth.json"
if grep -q 'Desk mouse","kind":"mouse","connected' "$OUT/bluetooth.json"; then echo 'FAIL the mouse is still paired'; exit 1; fi
echo 'ok   Forget removes the mouse from the paired list'
say "off $KEYBOARD"
radio_shows '"name":"Travel keyboard","kind":"keyboard","connected":false' 'a keyboard switched off stays paired'
mac_stop

devices
install -m 644 "$NATIVE/input/probe.img" "$OUT/storage/probe.img"
mac_start "$LOG" ESP386_STORAGE="$OUT/storage" ESP386_RADIO="$SCRIPT" \
  ESP386_BIOS="$NATIVE/bios.bin" ESP386_VGA_BIOS="$NATIVE/vgabios.bin" ESP386_FLOPPY="$OUT/storage/probe.img"
mac_boot
page --expect '#bluetooth-paired=Travel keyboardKeyboard, not connected' --screenshot "$OUT/3-restarted.png"
radio > "$OUT/bluetooth.json"
if grep -q 'Desk mouse","kind":"mouse","connected' "$OUT/bluetooth.json"; then echo 'FAIL the mouse is still paired'; exit 1; fi
echo 'ok   a restart keeps the paired keyboard and not the forgotten mouse'
say "on $KEYBOARD"
radio_shows '"name":"Travel keyboard","kind":"keyboard","connected":true' 'the paired keyboard reconnects after its power cycle'
seen '^READY' 'the input probe is ready'
curl -fsS -X POST "${MAC_BASE}api/v1/bluetooth/scan" > /dev/null
radio_shows "\"address\":\"$MOUSE\"" 'a forgotten mouse is found again'
radio_shows '"state":"idle"' 'the search ended'
curl -fsS -X POST "${MAC_BASE}api/v1/bluetooth?address=$MOUSE" > /dev/null
radio_shows '"name":"Desk mouse","kind":"mouse","connected":true' 'the mouse pairs again'
say "mouse $MOUSE $(python3 "$CHECK" mouse-reports)"
for _ in $(seq 50); do
  curl -fsS "${MAC_BASE}api/v1/screen.txt" > "$OUT/probe.txt"
  python3 "$CHECK" mouse-verify "$OUT/probe.txt" > /dev/null 2>&1 && break
  sleep 0.2
done
python3 "$CHECK" mouse-verify "$OUT/probe.txt"
mac_stop

SCRIPT="$OUT/radio-full.txt"
: > "$SCRIPT"
for index in 1 2 3 4 5 6 7 8 9; do say "device 5C:F3:70:00:01:0$index mouse -60 works Mouse $index"; done
mkdir -p "$OUT/storage-full"
mac_start "$LOG" ESP386_STORAGE="$OUT/storage-full" ESP386_RADIO="$SCRIPT"
curl -fsS -X POST "${MAC_BASE}api/v1/bluetooth/scan" > /dev/null
radio_shows '"name":"Mouse 9"' 'the search finds the ninth mouse'
radio_shows '"state":"idle"' 'the search ended'
for index in 1 2 3 4 5 6 7 8; do
  curl -fsS -X POST "${MAC_BASE}api/v1/bluetooth?address=5C:F3:70:00:01:0$index" > /dev/null
  radio_shows "\"name\":\"Mouse $index\",\"kind\":\"mouse\",\"connected\":true" "mouse $index pairs"
  say "off 5C:F3:70:00:01:0$index"
done
page --click '[aria-label="Pair Mouse 9"]' --expect '#bluetooth-state=The Device keeps 8 paired devices. Forget one to pair Mouse 9.' \
  --screenshot "$OUT/6-full.png"
radio > "$OUT/bluetooth.json"
python3 "$CHECK" unpaired "$OUT/bluetooth.json" '5C:F3:70:00:01:09'
if grep -q '^Bluetooth pair 5C:F3:70:00:01:09' "$LOG"; then echo 'FAIL the ninth pairing reached the radio'; exit 1; fi
echo 'ok   the ninth pairing is refused with its sentence before anything is opened'

page --expect '#bluetooth-state=The Device keeps 8 paired devices.' --pause 9000 \
  --expect '#bluetooth-state=Searching. Put your keyboard or mouse in pairing mode.' > "$OUT/watcher.log" 2>&1 &
WATCHER=$!
sleep 2
PORT="${MAC_BASE##*:}"
mac_stop
sleep 6
mac_start "$LOG" ESP386_PORT="${PORT%/}" ESP386_STORAGE="$OUT/storage-full" ESP386_RADIO="$SCRIPT"
curl -fsS -X POST "${MAC_BASE}api/v1/bluetooth/scan" > /dev/null
wait "$WATCHER" || { cat "$OUT/watcher.log"; exit 1; }
WATCHER=''
echo 'ok   the page keeps polling through six seconds without answers and shows the next state'
radio_shows '"state":"idle"' 'the search after the restart ended'
say 'scan endless'
STOPS="$(grep -c '^Bluetooth scan stopped after ' "$LOG" || true)"
curl -fsS -X POST "${MAC_BASE}api/v1/bluetooth/scan" > /dev/null
radio_shows '"state":"scanning"' 'a search the radio never ends is open'
advance 15000
radio_shows '"state":"scanning"' 'a search the radio never ends is still open 15 s later'
logged '^Bluetooth scan stopped after ' "$((STOPS + 1))" 'the expiry tells the radio to stop the search'
ENDED="$(sed -n 's/^Bluetooth scan stopped after \([0-9]*\) ms$/\1/p' "$LOG" | tail -1)"
[ "$ENDED" -ge 15900 ] && [ "$ENDED" -le 16300 ] || { echo "FAIL the search ended after $ENDED ms, not 16000 within -100 and +300 ms"; exit 1; }
echo "ok   the search ended after $ENDED ms, at the 16 s deadline"
radio_shows '"state":"idle"' 'the search is idle after the expiry'
page --expect '#bluetooth-state=Search to find keyboards and mice nearby.' --screenshot "$OUT/9-search-expired.png"
echo 'ok   the page shows the idle sentence after the expiry'
mac_stop

SCRIPT="$OUT/radio-probe.txt"
EARLY='5C:F3:70:00:00:0D'
PLAIN='5C:F3:70:00:00:0E'
FN='5C:F3:70:00:00:0F'
{
  echo "device $KEYBOARD keyboard -48 passkey Travel keyboard"
  echo "device $NUMBER keyboard -52 compare Number keyboard"
  echo "device $SPARE keyboard -50 works Spare keyboard"
  echo "device $SLOW keyboard -69 late Slow keyboard"
  echo "device $EARLY keyboard -55 unauth Early keyboard"
  echo "device $PLAIN keyboard -57 works Plain keyboard"
  echo "noboot $PLAIN"
  echo "device $FN keyboard -49 works Fn keyboard"
  echo "descriptor $FN $(python3 "$CHECK" fn-descriptor)"
} > "$SCRIPT"
mkdir -p "$OUT/storage-probe"
install -m 644 "$NATIVE/input/probe.img" "$OUT/storage-probe/probe.img"
mac_start "$LOG" ESP386_STORAGE="$OUT/storage-probe" ESP386_RADIO="$SCRIPT" \
  ESP386_BIOS="$NATIVE/bios.bin" ESP386_VGA_BIOS="$NATIVE/vgabios.bin" ESP386_FLOPPY="$OUT/storage-probe/probe.img"
mac_boot
seen '^READY' 'the input probe is ready'
curl -fsS -X POST "${MAC_BASE}api/v1/bluetooth/scan" > /dev/null
radio_shows '"name":"Plain keyboard"' 'the search finds every probe keyboard'
radio_shows '"state":"idle"' 'the search ended'
curl -fsS -X POST "${MAC_BASE}api/v1/bluetooth?address=$SPARE" > /dev/null
radio_shows '"name":"Spare keyboard","kind":"keyboard","connected":true' 'the spare keyboard pairs'
curl -fsS -X POST "${MAC_BASE}api/v1/bluetooth?address=$KEYBOARD" > /dev/null
radio_shows '"prompt":"passkey"' 'the travel keyboard asks for its passkey'
say "typed $KEYBOARD $(code)"
radio_shows '"name":"Travel keyboard","kind":"keyboard","connected":true' 'the travel keyboard pairs'

curl -fsS -X POST "${MAC_BASE}api/v1/bluetooth?address=$EARLY" > /dev/null
radio_shows '"sentence":"Early keyboard refused to pair."' 'a connection opened before authentication failed ends refused'
radio > "$OUT/bluetooth.json"
python3 "$CHECK" unpaired "$OUT/bluetooth.json" "$EARLY"
curl -fsS -X POST "${MAC_BASE}api/v1/bluetooth?address=$PLAIN" > /dev/null
radio_shows '"name":"Plain keyboard","kind":"keyboard","connected":true,"unreadable":true' 'a keyboard that refuses Boot protocol is shown as keys not readable'
page --expect '#bluetooth-paired=Keyboard, connected, keys not readable'

curl -fsS -X POST "${MAC_BASE}api/v1/bluetooth?address=$SLOW" > /dev/null
radio_shows '"state":"pairing"' 'the slow keyboard is pairing'
advance 50000
radio_shows '"state":"pairing"' 'a pairing without any answer is still open 50 s later'
advance 11000
radio_shows '"sentence":"Slow keyboard did not answer. Put it in pairing mode and pair again."' \
  'a pairing without any answer has ended 61 s later'
logged "^Bluetooth closed $SLOW: connection not accepted$" 1 'the connect after the expiry is closed'
radio > "$OUT/bluetooth.json"
python3 "$CHECK" unpaired "$OUT/bluetooth.json" "$SLOW"
curl -fsS -X POST "${MAC_BASE}api/v1/bluetooth?address=$NUMBER" > /dev/null
radio_shows '"prompt":"compare"' 'numeric comparison is shown'
advance 50000
radio_shows '"prompt":"compare"' 'an unanswered comparison is still open 50 s later'
advance 11000
radio_shows '"sentence":"Number keyboard did not answer. Put it in pairing mode and pair again."' \
  'an unanswered comparison has expired 61 s later'
logged "^Bluetooth rejected $NUMBER$" 1 'the expiry sends the rejection for the number'

keys "$SLOW" down
keys "$SLOW" up
keys "$EARLY" down
keys "$EARLY" up
keys "$PLAIN" down
keys "$PLAIN" up
keys "$KEYBOARD" down
keys "$SPARE" down
keys "$SPARE" up
python3 "$CHECK" codes "$MAC_BASE" "$OUT/probe-keys.txt" 1E
keys "$KEYBOARD" up
python3 "$CHECK" codes "$MAC_BASE" "$OUT/probe-keys.txt" 1E 9E
echo 'ok   late, refused and unreadable keyboards type nothing, and a key held on two keyboards is released once'

keys "$KEYBOARD" down
python3 "$CHECK" codes "$MAC_BASE" "$OUT/probe-keys.txt" 1E 9E 1E
say 'radio silent'
advance 7000
radio_shows '"state":"silent"' 'a Radio module that stops answering while a key is held is seen by the watchdog'
python3 "$CHECK" codes "$MAC_BASE" "$OUT/probe-keys.txt" 1E 9E 1E 9E
say 'radio answers'
radio_shows '"state":"idle"' 'the Radio module answers again'
keys "$KEYBOARD" down
keys "$KEYBOARD" up
python3 "$CHECK" codes "$MAC_BASE" "$OUT/probe-keys.txt" 1E 9E 1E 9E 1E 9E
radio_shows '"name":"Travel keyboard","kind":"keyboard","connected":true' 'the keyboard types again after the silence'

say 'radio silent'
curl -fsS -X POST "${MAC_BASE}api/v1/bluetooth/scan" > /dev/null
advance 7000
page --expect '#bluetooth-state=The Radio module does not answer.' --screenshot "$OUT/7-silent-scan.png"
say 'radio answers'
radio_shows '"state":"idle"' 'a Radio module silent while searching is reported and recovers'

python3 "$CHECK" hold "$MAC_BASE" 42
python3 "$CHECK" codes "$MAC_BASE" "$OUT/probe-keys.txt" 1E 9E 1E 9E 1E 9E 2A AA
echo 'ok   a browser that vanishes holding Shift releases it'
python3 "$CHECK" lease "$MAC_BASE" "$OUT/probe-keys.txt" 42 2A 1E 9E 1E 9E 1E 9E 2A AA

curl -fsS -X POST "${MAC_BASE}api/v1/bluetooth/scan" > /dev/null
radio_shows '"state":"idle"' 'the next search ends'
curl -fsS -X POST "${MAC_BASE}api/v1/bluetooth?address=$FN" > /dev/null
radio_shows '"name":"Fn keyboard","kind":"keyboard","connected":true' 'a keyboard with an Fn key pairs'
say "keys $FN $(python3 "$CHECK" fn-reports)"
python3 "$CHECK" codes "$MAC_BASE" "$OUT/probe-keys.txt" 1E 9E 1E 9E 1E 9E 2A AA 2A AA 3B BB
echo 'ok   Fn+F1 stays away from the Guest, F1 alone reaches it'

curl -fsS -X POST "${MAC_BASE}api/v1/bluetooth?address=$NUMBER" > /dev/null
radio_shows '"prompt":"compare"' 'numeric comparison is shown again'
keys "$KEYBOARD" down
python3 "$CHECK" codes "$MAC_BASE" "$OUT/probe-keys.txt" 1E 9E 1E 9E 1E 9E 2A AA 2A AA 3B BB 1E
say 'radio lost'
page --expect '#bluetooth-state=The Radio module stopped working. Restart the Device to use Bluetooth again.' \
  --wait '#bluetooth-compare[hidden]' --wait '#bluetooth-code[hidden]' --screenshot "$OUT/8-lost.png"
python3 "$CHECK" codes "$MAC_BASE" "$OUT/probe-keys.txt" 1E 9E 1E 9E 1E 9E 2A AA 2A AA 3B BB 1E 9E
curl -fsS -X POST "${MAC_BASE}api/v1/input/keys?codes=30,-30" > /dev/null
python3 "$CHECK" codes "$MAC_BASE" "$OUT/probe-keys.txt" 1E 9E 1E 9E 1E 9E 2A AA 2A AA 3B BB 1E 9E 1E 9E
say 'radio answers'
radio_shows '"state":"lost"' 'a lost Radio module stays lost, other input keeps working'
