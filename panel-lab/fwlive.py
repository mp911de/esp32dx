import argparse
import json
import pathlib
import time

import mode_check
from bench import Board, Journal
from fast_test import Bench

OPEN_RUNNING = "1f621018"
OPEN_SOURCE = "ilitek_v3_ic.c 663 debug access with the processor running"
CLOSE = "1b621018"
CLOSE_SOURCE = "ilitek_v3_ic.c 629 leave debug access"
READ_SOURCE = "ilitek_v3_flash.c 146-187 working memory read, address only"
BLOCK = 96
DATA_MEMORY = (0x20000, 0x30000)
ID_ADDRESS = 0x4009C
ID_BYTES = "000a00f0"
STATUS = {"48008": 0x48008, "48088": 0x48088, "4502c": 0x4502C, "71060": 0x71060}
SETTLE_S = 5


def address(at):
    return "25" + at.to_bytes(3, "little").hex()


def plan():
    yield "picture", f"60 Hz RGB565 grid, touch started as by the Pi driver, wait {SETTLE_S} s"
    yield "open", f"i2cw addr=41 data={OPEN_RUNNING}, no 10 10"
    yield "status", "words " + ", ".join(STATUS)
    yield "memory", f"{DATA_MEMORY[0]:05x} to {DATA_MEMORY[1] - 1:05x}, twice"
    yield "status", "words again"
    yield "close", f"i2cw addr=41 data={CLOSE}, no touch reset, picture and touch stay on"


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--run", action="store_true")
    parser.add_argument("--port", default="/dev/cu.usbmodem2101")
    parser.add_argument("--out", type=pathlib.Path, required=True)
    args = parser.parse_args()
    if not args.run:
        for step, text in plan():
            print(f"{step:8} {text}")
        blocks = (DATA_MEMORY[1] - DATA_MEMORY[0] + BLOCK - 1) // BLOCK
        print(f"{2 * blocks} memory reads of {BLOCK} bytes, writes on 0x41: "
              f"{OPEN_RUNNING}, 25+address, {CLOSE}")
        return
    board = Board(Journal(args.out.with_suffix(".jsonl")), args.port)
    bench = Bench(board)

    def ask(line):
        reply, _ = board.ask(line, keep=False)
        if reply["result"] != "ok":
            raise SystemExit(f"stopped at {line}: {reply}")
        return reply.get("data", "")

    def word(at):
        ask(f"i2cw addr=41 data={address(at)} src={READ_SOURCE}")
        return ask("i2cr addr=41 len=4")

    def memory():
        data = bytearray()
        for at in range(*DATA_MEMORY, BLOCK):
            size = min(BLOCK, DATA_MEMORY[1] - at)
            ask(f"i2cw addr=41 data={address(at)} src={READ_SOURCE}")
            data += bytes.fromhex(ask(f"i2cr addr=41 len={size}"))
        return data

    found = {}
    opened = False
    try:
        mode_check.show(bench, mode_check.PICK[0], with_touch=True)
        time.sleep(SETTLE_S)
        ask(f"i2cw addr=41 data={OPEN_RUNNING} src={OPEN_SOURCE}")
        opened = True
        found["id"] = word(ID_ADDRESS)
        if found["id"] != ID_BYTES:
            raise SystemExit(f"stopped, ID reads {found['id']}")
        found["status before"] = {name: word(at) for name, at in STATUS.items()}
        first, second = memory(), memory()
        found["status after"] = {name: word(at) for name, at in STATUS.items()}
        args.out.with_suffix(".a.bin").write_bytes(first)
        args.out.with_suffix(".b.bin").write_bytes(second)
        found["memory bytes that changed"] = sum(x != y for x, y in zip(first, second))
        found["22c08"] = f"{first[0x2C08]:02x} {second[0x2C08]:02x}"
        ask(f"i2cw addr=41 data={CLOSE} src={CLOSE_SOURCE}")
        opened = False
    finally:
        if opened:
            board.ask(f"i2cw addr=41 data={CLOSE} src={CLOSE_SOURCE}")
        args.out.with_suffix(".json").write_text(json.dumps(found, indent=1) + "\n")
        print(json.dumps(found, indent=1))


if __name__ == "__main__":
    main()
