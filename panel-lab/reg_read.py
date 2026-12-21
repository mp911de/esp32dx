import argparse
import json
import pathlib

from bench import Board, Journal

SOURCE = "panel firmware e3b8-e3ca, display register read"
COMMAND = 0xD2
PAGES = 0x20
REGISTERS = 0xFF
TRIES = 4


class ReadError(Exception):
    pass


def read_once(ask, page, register):
    message = bytes([COMMAND, page, register]).hex()
    seen = b""
    for _ in range(TRIES):
        ask(f"i2cw addr=41 data={message} src={SOURCE}")
        seen = bytes.fromhex(ask("i2cr addr=41 len=2"))
        if seen[0] == COMMAND:
            return seen[1]
    raise ReadError(f"no valid answer for {page:02x}:{register:02x}, {seen.hex()}")


def read_page(ask, page):
    first, second = (
        [read_once(ask, page, register) for register in range(REGISTERS)]
        for _ in range(2)
    )
    unsteady = [f"{at:02x}" for at in range(REGISTERS) if first[at] != second[at]]
    return {f"{at:02x}": f"{value:02x}" for at, value in enumerate(second)}, unsteady


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("pages", type=lambda text: int(text, 16), nargs="+")
    parser.add_argument("--port", default="/dev/cu.usbmodem2101")
    parser.add_argument("--known", type=pathlib.Path, required=True)
    parser.add_argument("--out", type=pathlib.Path, required=True)
    args = parser.parse_args()
    if args.out.exists():
        raise SystemExit(f"already there: {args.out}")
    if not all(0 <= page < PAGES for page in args.pages):
        raise SystemExit(f"pages go from 00 to {PAGES - 1:02x}")
    known = json.loads(args.known.read_text())
    board = Board(Journal(args.out.with_suffix(".jsonl")), args.port)

    def ask(line):
        reply, _ = board.ask(line, keep=False)
        if reply["result"] != "ok":
            board.journal.add("stopped", line=line, reply=reply)
            raise ReadError(f"stopped at {line}: {reply}")
        return reply.get("data", "")

    found = {}
    try:
        for line in ("power state=off", "power state=on", "touchreset"):
            ask(line)
        board.listen(0.3)
        for page in args.pages:
            values, unsteady = read_page(ask, page)
            found[f"{page:02x}"] = values
            old = known.get(f"{page:02x}", {})
            differ = [
                f"{register}={old[register]}>{value}"
                for register, value in values.items()
                if register in old and old[register] != value
            ]
            filled = sum(value != "00" for value in values.values())
            print(
                f"page {page:02x}: {filled} not 00, {len(differ)} differ, "
                f"{len(unsteady)} unsteady",
                " ".join(differ[:12]),
                flush=True,
            )
    finally:
        args.out.write_text(json.dumps(found, indent=1) + "\n")
        reply, _ = board.ask("power state=off")
        print(f"panel off: {reply['result']}")


if __name__ == "__main__":
    main()
