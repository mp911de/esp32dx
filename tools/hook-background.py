import json
import re
import sys

TOKENS = re.compile(r"""(?<!\S)\#.*|\\[\s\S]|'[^']*'|"(?:\\[\s\S]|[^"\\])*"|"""
                    r"""(?<!<)<<(-?)[ \t]*['"]?(\w+)['"]?|&&|&>>?|[<>|]&|;&|&|\n""")


def background(command):
    documents = []
    pos = 0
    while token := TOKENS.search(command, pos):
        pos = token.end()
        if token[2]:
            documents.append((token[1], token[2]))
        elif token[0] == "\n" and documents:
            for strip, name in documents:
                marker = re.compile((r"^\t*" if strip else "^") + re.escape(name) + "$", re.MULTILINE)
                end = marker.search(command, pos)
                if end:
                    pos = end.end()
            documents.clear()
        elif token[0] == "&":
            return True
    return False


data = json.load(sys.stdin)["tool_input"]
if data.get("run_in_background") or background(data["command"]):
    print("Use tools/guard.py start COMMAND ... for background work. "
          "Inspect progress with tools/guard.py ping ID before expiry.", file=sys.stderr)
    sys.exit(2)
