import argparse
import pathlib

from bench import Board, Journal

SOURCE = "ilitek_v3_flash.c 146-187 working memory read, address only"
OPEN = "25621018"
CLOSE = "1b621018"
BLOCK = 96
REGIONS = ((0x00000, 0x20000), (0x20000, 0x30000))
ID_ADDRESS = 0x4009C
ID_BYTES = "000a00f0"


def address(at):
    return "25" + at.to_bytes(3, "little").hex()


def write(data, source):
    return f"i2cw addr=41 data={data}" + (f" src={source}" if source else "")


def read(size):
    return f"i2cr addr=41 len={size}"


def opening():
    return ["power state=off", "power state=on", "touchreset",
            write("1010", ""), write(OPEN, "")]


def closing():
    return [write(CLOSE, "ilitek_v3_ic.c 629 leave debug access"),
            "touchreset", "power state=off"]


def blocks():
    for start, end in REGIONS:
        for at in range(start, end, BLOCK):
            yield at, min(BLOCK, end - at)


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--run", action="store_true")
    parser.add_argument("--port", default="/dev/cu.usbmodem2101")
    parser.add_argument("--out", type=pathlib.Path)
    args = parser.parse_args()
    identity = [write(address(ID_ADDRESS), ""), read(4)]
    plan = list(blocks())
    if not args.run:
        print("\n".join(opening() + identity))
        for at, size in plan[:2] + plan[-1:]:
            print(write(address(at), SOURCE))
            print(read(size))
        print("\n".join(closing()))
        writes = {address(at) for at, _ in plan}
        assert all(len(w) == 8 for w in writes)
        print(f"{len(plan)} address writes, all 4 bytes, "
              f"highest {plan[-1][0] + plan[-1][1] - 1:05x}")
        return
    board = Board(Journal(args.out.with_suffix(".jsonl")), args.port)

    def ask(line):
        reply, _ = board.ask(line, keep=False)
        if reply["result"] != "ok":
            raise SystemExit(f"stopped at {line}: {reply}")
        return reply.get("data", "")

    memory = bytearray()
    try:
        for line in opening():
            ask(line)
        ask(identity[0])
        found = ask(identity[1])
        if found != ID_BYTES:
            raise SystemExit(f"stopped, ID reads {found}")
        for at, size in plan:
            ask(write(address(at), SOURCE))
            memory += bytes.fromhex(ask(read(size)))
        ask(identity[0])
        print("ID after", ask(identity[1]))
    finally:
        args.out.write_bytes(memory)
        for line in closing():
            board.ask(line)
        print(f"{len(memory)} bytes")


main()
