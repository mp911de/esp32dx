import argparse
import pathlib

from bench import Board, Journal

SOURCE = "ilitek_v3_flash.c 849-861 CMD_GET_FLASH_DATA, read only"
COMMAND = 0x41
HEADER = 6
BLOCK = 80
FLASH_SIZE = 0x80000
KNOWN_AT = 0x3DC00
KNOWN_SIZE = 80
MEMORY_AT = 0x20000
READ_TRIES = 5


class ReadError(Exception):
    pass


def checksum(data):
    return -sum(data) & 0xFF


def request(at, size):
    if not (0 < size <= BLOCK and 0 <= at and at + size <= FLASH_SIZE):
        raise ReadError(f"{size} bytes at {at:05x} is outside the flash")
    body = bytes([COMMAND]) + size.to_bytes(2, "little") + at.to_bytes(3, "little")
    return body + bytes([checksum(body)])


def read_block(ask, at, size):
    message = request(at, size)
    ask(f"i2cw addr=41 data={message.hex()} src={SOURCE}")
    seen = b""
    for _ in range(READ_TRIES):
        seen = bytes.fromhex(ask(f"i2cr addr=41 len={HEADER + size + 1}"))
        if seen[:HEADER] == message[:HEADER] and sum(seen) & 0xFF == 0:
            return seen[HEADER:-1]
    raise ReadError(f"no valid answer at {at:05x}, last was {seen.hex()}")


def read_range(ask, start, end):
    return b"".join(
        read_block(ask, at, min(BLOCK, end - at)) for at in range(start, end, BLOCK)
    )


def check_known(ask, memory):
    found = read_block(ask, KNOWN_AT, KNOWN_SIZE)
    wanted = memory[MEMORY_AT : MEMORY_AT + KNOWN_SIZE]
    print(f"flash  {found.hex()}\nmemory {wanted.hex()}")
    if found != wanted:
        raise ReadError("the known block differs from the saved memory")


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("part", choices=("known", "all"))
    parser.add_argument("--port", default="/dev/cu.usbmodem2101")
    parser.add_argument("--memory", type=pathlib.Path, required=True)
    parser.add_argument("--out", type=pathlib.Path, required=True)
    args = parser.parse_args()
    files = [args.out.with_name(f"{args.out.name}-{name}.bin") for name in "ab"]
    if any(file.exists() for file in files):
        raise SystemExit(f"already there, choose another --out: {args.out}")
    memory = args.memory.read_bytes()
    board = Board(Journal(args.out.with_suffix(".jsonl")), args.port)

    def ask(line):
        reply, _ = board.ask(line, keep=False)
        if reply["result"] != "ok":
            board.journal.add("stopped", line=line, reply=reply)
            raise ReadError(f"stopped at {line}: {reply}")
        return reply.get("data", "")

    try:
        for line in ("power state=off", "power state=on", "touchreset"):
            ask(line)
        board.listen(0.3)
        check_known(ask, memory)
        if args.part == "all":
            passes = []
            for file in files:
                passes.append(read_range(ask, 0, FLASH_SIZE))
                file.write_bytes(passes[-1])
                print(f"saved {file}", flush=True)
            differ = sum(a != b for a, b in zip(*passes, strict=True))
            print(f"{FLASH_SIZE} bytes read twice, {differ} differ")
    finally:
        reply, _ = board.ask("power state=off")
        print(f"panel off: {reply['result']}")


if __name__ == "__main__":
    main()
