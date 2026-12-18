import argparse
import subprocess

from sim import Cpu, Elf


def verify(elf, check, module):
    image = Elf(elf)
    ram = 0x49000000
    state = 0x4B000000
    counts = [[], []]
    with subprocess.Popen([check, module, "--vectors"], stdout=subprocess.PIPE) as run:
        for i in range(32):
            before = run.stdout.read(124)
            memory = run.stdout.read(0x200000)
            after = run.stdout.read(124)
            expected = run.stdout.read(0x200000)
            if len(expected) != 0x200000:
                raise SystemExit("Incomplete x86 vectors")
            cpu = Cpu(image)
            cpu.add(state, 0x10000)
            cpu.add(ram, memory)
            cpu.at(state, 124)[0][:124] = before
            cpu.st(state + 136, 4, ram)
            cpu.st(state + 156, 4, 0xF990 + (i & 1) * 208)
            cpu.st(state + 160, 4, 0x21B60)
            cpu.r[10:12] = [state, 0]
            cpu.r[2] = state + 0xF000
            cpu.r[1] = 0xDEAD0000
            cpu.run(image.name["aot_f241"], {0xDEAD0000})
            if (
                cpu.r[10] != 1
                or cpu.at(state, 124)[0][:124] != after
                or cpu.at(ram, len(expected))[0] != expected
            ):
                raise SystemExit(f"{elf} vector {i} mismatch")
            counts[(i >> 1) & 1].append(sum(cpu.cnt.values()))
        run.stdout.read()
        if run.wait():
            raise SystemExit("Host check failed")
    print(
        elf,
        "32 blocks passed. RV instructions min/max by data placement",
        [(min(c), max(c)) for c in counts],
    )


if __name__ == "__main__":
    parser = argparse.ArgumentParser()
    parser.add_argument("check")
    parser.add_argument("module")
    parser.add_argument("elf", nargs="+")
    args = parser.parse_args()
    for path in args.elf:
        verify(path, args.check, args.module)
