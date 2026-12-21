import json
import re
import sys

LABELS = ("Closed", "Untested, I can run", "Needs Mark", "Next experiment")
MARKER = re.compile(r"^[#*\s]*STOP REQUEST[*\s]*$", re.MULTILINE)
LINE = r"^[-*\s]*{}:\**[ \t]*(.*)$"


def field(text, label):
    found = re.search(LINE.format(re.escape(label)), text, re.MULTILINE)
    return None if not found else found[1].strip(" .*").lower()


def verdict(text):
    fields = {label: field(text, label) for label in LABELS}
    marked = bool(MARKER.search(text))
    if not marked:
        if fields["Untested, I can run"] is not None:
            return "The ledger belongs to a stop request only. Remove it, or start the reply with the line STOP REQUEST."
        return None
    missing = [label for label, value in fields.items() if value is None]
    if missing:
        return "Stop request without " + ", ".join(missing) + "."
    if fields["Untested, I can run"] != "none":
        return "Stop request while experiments you can run remain. Run the cheapest one instead."
    if not fields["Closed"] or not fields["Needs Mark"]:
        return "Stop request with an empty Closed or Needs Mark line."
    return None


def last_reply(path):
    text = ""
    with open(path, errors="replace") as lines:
        for line in lines:
            try:
                entry = json.loads(line)
            except ValueError:
                continue
            if entry.get("type") == "assistant" and not entry.get("isSidechain"):
                parts = entry["message"]["content"]
                if isinstance(parts, list):
                    text = "\n".join(p.get("text", "") for p in parts if p.get("type") == "text") or text
    return text


if __name__ == "__main__":
    data = json.load(sys.stdin)
    text = data.get("last_assistant_message")
    reason = verdict(text if isinstance(text, str) else last_reply(data["transcript_path"]))
    if reason:
        print(reason, file=sys.stderr)
        sys.exit(2)
