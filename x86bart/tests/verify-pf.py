import os
import re
import shutil
import struct
import subprocess
from pathlib import Path

from legacy_capture import prepare


def offsets(listing):
    origin = int(re.search(r"\borg (0x[0-9a-f]+)", listing)[1], 0)

    def locate(label):
        (address,) = re.findall(r"^\s*\d+ ([0-9A-F]{8}) .*?\s" + label, listing, re.MULTILINE)
        return origin + int(address, 16)

    return [locate(label) for label in (r"\.dd:\s+int 0x61", "results:", "nlog:", "log:")]


def snapshot(folder, layout):
    data = (folder / "pf-end.bin").read_bytes()
    end, results, nlog, log = layout
    base, = struct.unpack_from("<I", data)
    ram = data[4:]
    if len(ram) != 65536 or ram[end:end + 2] != b"\xcd\x61":
        raise ValueError("Missing final INT 61h")
    count, = struct.unpack_from("<I", ram, nlog)
    if not 0 < count < 16:
        raise ValueError(f"Empty or saturated PFTEST log at {base:x}")
    print(folder.name, hex(base), "records", count)
    return struct.unpack_from("<17H", ram, results), [
        struct.unpack_from("<8I", ram, log + i * 32) for i in range(count)
    ]


def compare(expected, actual):
    for name, left, right in zip(("word", "record"), expected, actual, strict=True):
        if len(left) != len(right):
            raise ValueError(f"Different {name} counts")
        for i, (a, b) in enumerate(zip(left, right, strict=True), 1):
            if a != b:
                raise ValueError(f"{name} {i} differs, {a} versus {b}")


def check(work, layout):
    reference = snapshot(work / "run/reference", layout)
    replay = snapshot(work / "run/replay", layout)
    compare(reference, replay)
    err = (work / "run/replay/err").read_text()
    summary = re.search(r"good ([1-9]\d*) bad 0 functions used (\d+) faults same ([1-9]\d*) faults different 0", err)
    if not summary or "VERIFY-LIMIT" in err:
        raise ValueError("No complete exact replay with translated faults")
    faults = [tuple(int(v, base) for v, base in zip(row, (10, 16, 16), strict=True))
              for row in re.findall(r"NFAULT .*?native #(\d+) err ([0-9a-f]+) cr2 ([0-9a-f]+)", err)]
    if not faults or len(faults) != int(summary[3]):
        raise ValueError("Missing translated fault evidence")
    remaining = iter(reference[1])
    for fault in faults:
        if not any(record[:3] == fault for record in remaining):
            raise ValueError(f"Unmatched translated fault {fault}")
    words, records = replay
    other = next(i for i, record in enumerate(records) if record != records[0])
    swapped = records.copy()
    swapped[0], swapped[other] = swapped[other], swapped[0]
    for changed, reason in (((words[:-1] + (words[-1] ^ 1,), records), "word 17"),
                            ((words, swapped), "record 1")):
        try:
            compare(reference, changed)
        except ValueError as error:
            if not str(error).startswith(reason + " differs"):
                raise
            print("Rejected", reason)
        else:
            raise ValueError(f"Accepted corrupt {reason}")
    print(summary[0], "17 words and all ordered records match")


def main():
    here, media, work, _ = prepare("wolf", "wolf-fd.img", "g")
    bart = here.parent
    qgen = bart / "qgen"
    tiny = work / "exact-core"
    shutil.copytree(Path(os.environ["NATIVE"]) / "_deps/tiny386-src", tiny)
    patches = bart / "firmware-patches"
    for patch in (next(patches.glob("0048-*")), next(patches.glob("0036-*")), here / "pf/exact.patch"):
        result = subprocess.run(["patch", "-p1", "-F0", "-i", patch], cwd=tiny, text=True,
                                stdout=subprocess.PIPE, check=True)
        if "offset" in result.stdout or "fuzz" in result.stdout:
            raise ValueError(result.stdout)
    env = dict(os.environ, WORK=str(work), BIOS=str(media), WOLF_IMG=str(media / "plain.img"),
               T386=str(tiny), PF_GENERATE_ONLY="1", AOTDIR=str(work / "outpf"))
    for name in ("AOT_VERIFY_CALLS", "AOT_VERIFY_FROM_CYCLE", "AOTFLAGS", "AOTOBJS", "VGAFLAGS"):
        env.pop(name, None)

    def run(script, *args):
        subprocess.run([qgen / script, *args], env=env, check=True)

    run("pfbuild.sh")
    layout = offsets((work / "pf/pf.lst").read_text())
    flag = f"-DPF_END={layout[0]}"
    env["AOTFLAGS"] = flag
    run("native.sh", "reference")
    run("pf.sh", "reference", "reference", "--fpu", "off")
    run("aot.sh", "replay", "-DAOT_VERIFY", "-DAOT_VERIFY_EXACT", "-DAOT_V86", flag)
    run("pf.sh", "replay", "replay", "--fpu", "off")
    check(work, layout)


if __name__ == "__main__":
    main()
