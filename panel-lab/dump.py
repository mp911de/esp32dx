import argparse
import json
import pathlib
import sys

from bench import Board, Journal

PAGE_SELECT = 0xFF


def ask(board, line):
    reply, _ = board.ask(line, keep=False)
    if reply["result"] != "ok":
        raise SystemExit(f"{line}: {reply}")
    return reply


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--port", required=True)
    parser.add_argument("--out", type=pathlib.Path, required=True)
    parser.add_argument("--pages", type=lambda t: int(t, 16), default=0x20)
    parser.add_argument("--before", nargs="+", required=True)
    arguments = parser.parse_args()
    board = Board(Journal(arguments.out.with_suffix(".jsonl")), arguments.port)
    for line in arguments.before:
        ask(board, line)
    pages = {}
    for page in range(arguments.pages):
        ask(
            board,
            f"dsiw speed=lp cmd=ff data=5aa5{page:02x} src=page select, "
            "reads only",
        )
        values, missing = {}, 0
        for reg in range(PAGE_SELECT):
            reply, _ = board.ask(f"dsir speed=lp cmd={reg:02x} len=1", keep=False)
            if reply["result"] == "ok":
                values[f"{reg:02x}"] = reply["data"]
            else:
                missing += 1
                if missing == 5 and not values:
                    break
        pages[f"{page:02x}"] = values
        nonzero = sum(value != "00" for value in values.values())
        print(f"page {page:02x}: {len(values)} replies, {nonzero} not 00")
    ask(board, "dsiw speed=lp cmd=ff data=5aa500")
    arguments.out.write_text(json.dumps(pages, indent=1) + "\n", encoding="utf-8")


if __name__ == "__main__":
    sys.exit(main())
