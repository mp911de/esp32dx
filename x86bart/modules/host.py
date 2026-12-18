import argparse
import concurrent.futures
import subprocess
from pathlib import Path


def build(args):
    dest = args.path
    if not dest.match("b*.bin"):
        raise SystemExit("Use a b*.bin name")
    generated = args.generated.resolve()
    files = sorted(generated.glob("aot_hot*.c")) + sorted(generated.glob("aot_cold*.c"))
    files.extend([generated / "aot_tab.c", generated / "aot_rt.c"])
    files.extend(generated.glob("aot_extra.c"))
    dest.parent.mkdir(parents=True, exist_ok=True)
    objects = dest.with_suffix(".objects")
    objects.mkdir()

    def compile_source(source):
        obj = objects / source.with_suffix(".o").name
        subprocess.run(
            ["clang", "-O1", "-std=gnu17", "-w", "-c", source, "-o", obj], check=True
        )
        return obj

    with concurrent.futures.ThreadPoolExecutor(max_workers=6) as pool:
        compiled = list(pool.map(compile_source, files))
    subprocess.run(
        [
            "clang",
            "-dynamiclib",
            "-undefined",
            "dynamic_lookup",
            "-o",
            str(dest) + ".dylib",
            *compiled,
        ],
        check=True,
    )
    dest.write_bytes(bytes(80) + args.payload.read_bytes())


if __name__ == "__main__":
    parser = argparse.ArgumentParser()
    parser.add_argument("generated", type=Path)
    parser.add_argument("payload", type=Path)
    parser.add_argument("path", type=Path)
    build(parser.parse_args())
