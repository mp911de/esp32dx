#!/bin/bash
set -eu
HERE="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd -P)"
ROOT="$(dirname "$HERE")"
BUILD="$ROOT/build/native"
RUNS="$BUILD/input/runs"
CHECK="$ROOT/native/input-check.py"
PROOF_SINCE="$(date +%s)"
trap 'python3 "$ROOT/tools/gate-proof.py" check-input $? "$PROOF_SINCE" "$RUNS"' EXIT
trap 'exit 143' TERM

[ "$#" -eq 0 ] || { echo 'Usage: check-input.sh'; exit 2; }
cd "$ROOT"
mkdir -p build
rm -rf "$RUNS"
mkdir -p "$RUNS"
"$BUILD/input-test"
"$BUILD/lights-test"

german() { python3 "$CHECK" german-reports "$1"; }
key() { printf '%s,0000000000000000' "$1"; }
emulator() {
  local name="$1"
  shift
  local rc=0
  "$BUILD/esp386dx-native" --bios "$BUILD/bios.bin" --vga-bios "$BUILD/vgabios.bin" \
    --screenshot "$RUNS/$name-final.ppm" "$@" > "$RUNS/$name.log" 2>&1 || rc=$?
  sed -n '/^Guest text screen:/,/^MATCH\|^FAIL\|^RUN/p' "$RUNS/$name.log"
  return "$rc"
}

install -m 644 "$BUILD/input/probe.img" "$RUNS/keys.img"
emulator keys --floppy "$RUNS/keys.img" \
  --after-line READY --hid-keyboard "$(python3 "$CHECK" keyboard-reports)" --every-ms 20 \
  --at-ms 12000 --capture "$RUNS/keys.ppm" --run-for 13
python3 "$CHECK" keyboard-verify "$RUNS/keys.ppm.txt"

install -m 644 "$BUILD/input/probe.img" "$RUNS/mouse.img"
emulator mouse --floppy "$RUNS/mouse.img" \
  --hid-mouse-descriptor "$(python3 "$CHECK" mouse-descriptor)" \
  --after-line READY --hid-mouse "$(python3 "$CHECK" mouse-reports)" --every-ms 1 \
  --at-ms 8000 --capture "$RUNS/mouse.ppm" --run-for 9
python3 "$CHECK" mouse-verify "$RUNS/mouse.ppm.txt" "$RUNS/mouse.log"

TYPED="Zy@\\{[]}~#'*+/=?;:_-!\$%&()"
KEYPAD=0000530000000000,0000000000000000,$(german 'echo ')
for usage in 5F 60 61 54 5C 5D 5E 55 59 5A 5B 56 62 63 57 58 53; do
  KEYPAD="$KEYPAD,$(key "0000${usage}0000000000")"
done
install -m 644 "$BUILD/dos/msdos622.img" "$RUNS/dos.img"
install -m 644 "$BUILD/input/mouse.img" "$RUNS/ctmouse.img"
emulator dos --disk "$RUNS/dos.img" --floppy "$RUNS/ctmouse.img" --boot disk \
  --after-line 'C:\>' --hid-keyboard "$(german "echo $TYPED\\r")" --every-ms 20 \
  --after-line "$TYPED" --capture "$RUNS/typed.ppm" \
  --after-line "$TYPED" --hid-keyboard "$(german '<>|')" --every-ms 20 \
  --after-line 'C:\><>|' --capture "$RUNS/redirection-keys.ppm" \
  --after-line 'C:\><>|' --hid-keyboard "$(key 0000290000000000),$(german 'cls\r')" --every-ms 20 \
  --after-line 'C:\>' --hid-keyboard "$(german 'echo '),$(key 0000390000000000),$(german 'ab'),$(key 0200000000000000),$(german 'cd\r')" --every-ms 50 \
  --after-line ABcd --capture "$RUNS/caps.ppm" \
  --after-line ABcd --hid-keyboard "$KEYPAD" --every-ms 50 \
  --after-line '789/456*123-0,+' --capture "$RUNS/keypad.ppm" \
  --after-line '789/456*123-0,+' --hid-keyboard "$(german 'echo '),0000001B00000000*40,$(key 0000000000000000),$(german '\r')" \
  --after-line xxxxxxxxxxxxxxxxxx --capture "$RUNS/repeat.ppm" \
  --after-line xxxxxxxxxxxxxxxxxx --hid-keyboard "$(german 'cls\r'),0500000000000000,$(key 05004C0000000000),0000000000000000" --every-ms 50 \
  --after 'Starten von MS-DOS' --capture "$RUNS/restarted.ppm" \
  --after-line 'C:\>' --hid-keyboard "$(german 'a:\ctmouse\r')" --every-ms 20 \
  --after CuteMouse --hid-keyboard "$(german 'edit\r')" --every-ms 20 --delay-ms 2000 \
  --after 'Willkommen im MS-DOS-Editor' --hid-keyboard "$(key 0000290000000000)" --delay-ms 1000 \
  --after Unbenannt --hid-mouse '00818100*20,001C00,010000,000000' --every-ms 10 --delay-ms 1000 \
  --after Ausschneiden --capture "$RUNS/mouse-edit-menu.ppm" \
  --after Ausschneiden --hid-keyboard "$(key 0000290000000000)" \
  --after 'Hilfe  ' --hid-mouse '003800,010000,000000' --every-ms 10 --delay-ms 1000 \
  --after Bildschirmanzeige --capture "$RUNS/mouse-options-menu.ppm" \
  --expect Bildschirmanzeige --timeout 120
grep -Fqx "$TYPED" "$RUNS/dos.log"
grep -Fqx 'C:\><>|' "$RUNS/dos.log"
grep -qx ABcd "$RUNS/dos.log"
grep -Fqx '789/456*123-0,+' "$RUNS/dos.log"
grep -qx xxxxxxxxxxxxxxxxxx "$RUNS/dos.log"
leds="$(grep '^Keyboard LEDs:' "$RUNS/dos.log" | sed 's/ (.*//' | tr '\n' ';')"
wanted='Keyboard LEDs: PS/2 4, USB output report 02;Keyboard LEDs: PS/2 0, USB output report 00;Keyboard LEDs: PS/2 2, USB output report 01;Keyboard LEDs: PS/2 0, USB output report 00;'
[ "$leds" = "$wanted" ] || { echo "FAIL keyboard LEDs: $leds"; exit 1; }
echo 'ok   German layout with Shift and AltGr, keypad, Caps and Num Lock LEDs, typematic repeat'
echo 'ok   Ctrl+Alt+Del restarted MS-DOS: restarted.ppm'
echo 'ok   CuteMouse in MS-DOS EDIT: a move and click open Bearbeiten, another opens Optionen'
