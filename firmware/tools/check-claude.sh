#!/bin/bash
set -eu
HERE="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd -P)"
ROOT="$(dirname "$HERE")"
BUILD="$ROOT/build/native"
CLAUDE="$BUILD/claude"
[ "$#" -eq 0 ] || { echo 'Usage: check-claude.sh'; exit 2; }
PROOF_SINCE="$(date +%s)"
trap 'python3 "$ROOT/tools/gate-proof.py" check-claude $? "$PROOF_SINCE" "$CLAUDE"' EXIT
trap 'exit 143' TERM
cd "$ROOT"
"$BUILD/claude-chat-test"
"$BUILD/claude-session-test"
rm -f "$CLAUDE"/*.ppm "$CLAUDE"/*.ppm.txt "$CLAUDE"/chat000?.txt
for run in chat reopen nowinsock; do
  "$ROOT/native/claude-run.sh" "$BUILD" "$run"
done
python3 -I "$ROOT/native/claude-wire.py" "$CLAUDE/chat.pcap" | tee "$CLAUDE/chat-wire.txt"
python3 -I "$ROOT/native/claude-store.py" "$CLAUDE/reopen.img" "$CLAUDE" | tee "$CLAUDE/store.txt"
grep -q '^Stored chats: 2$' "$CLAUDE/store.txt"
cmp "$CLAUDE/chat-new.ppm" "$CLAUDE/chat-new-later.ppm"
python3 -I "$ROOT/native/claims.py" "$ROOT/native/claude.claims" "$CLAUDE" "$BUILD/read-text"
echo 'Claude for Windows 3.11 passed: host codec and session tests, five exchanges over Guest TCP with the canned gateway, stored turns after restart, failed sends stored nothing, steady caret, missing Winsock'
echo 'The real gateway path runs only in the Mac process. Its proof is manual: see the report.'
