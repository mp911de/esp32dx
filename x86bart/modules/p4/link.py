import json
import os
import shlex
import shutil
import subprocess as sp
import sys
from pathlib import Path

L = Path(sys.argv[1]).resolve()
machine = Path(sys.argv[2]).resolve()
assert (L / "public.h").exists()
shutil.copyfile(Path(__file__).with_name("loader.c"), L / "loader.c")
cmd = (
    sp.check_output(["ninja", "-t", "commands", "esp386dx.elf"], text=True)
    .splitlines()[-1]
    .split(" && ")[1]
)
args = shlex.split(cmd)
assert args[args.index("-o") + 1] == "esp386dx.elf"
commands = json.loads(Path("compile_commands.json").read_text())
idf = Path(os.environ["IDF_PATH"]) / "components"
base = L / "test"
for lib, source in [
    ("main", "main.c"),
    ("esp_hw_support", "cpu_region_protect.c"),
    ("debug_console", "debug-console.c"),
]:
    c = next(
        v
        for v in commands
        if v["file"].endswith("/" + source) and "/" + lib + "/" in v["file"]
    )
    f = Path(c["file"])
    b = shlex.split(c["command"])
    if lib == "main":
        crypto = next(
            x for x in commands if "mbedtls/tf-psa-crypto/include" in x["command"]
        )
        b.extend(
            a
            for a in shlex.split(crypto["command"])
            if a.startswith(
                ("-I", "-DMBEDTLS_CONFIG_FILE", "-DTF_PSA_CRYPTO_USER_CONFIG_FILE")
            )
            and a not in b
        )
        b.append("-I" + str(idf / "esp_mm/include"))
    s = f.read_text()
    if lib == "esp_hw_support":
        pos = s.rindex(
            "size_t available_psram_heap = esp_psram_get_heap_size_to_protect();"
        )
        end = s.index("#else", pos)
        s = (
            s[:pos]
            + """PMP_ENTRY_CFG_RESET(10);
    PMP_ENTRY_SET(10, 0x4a000000u, PMP_TOR | RW);
"""
            + s[end:]
        )
        pos = s.rindex("extern int _rtc_text_start;")
        end = s.index("#else\n    const uint32_t pmpaddr11", pos)
        s = (
            s[:pos]
            + """PMP_ENTRY_CFG_RESET(11);
    PMP_ENTRY_CFG_RESET(12);
    PMP_ENTRY_CFG_RESET(13);
    PMP_ENTRY_CFG_RESET(14);
    PMP_ENTRY_SET(11, PMPADDR_NAPOT(0x4a000000u,0x4a400000u), PMP_NAPOT | RX);
    PMP_ENTRY_SET(12, PMPADDR_NAPOT(0x8a000000u,0x8a400000u), PMP_NAPOT | NONE);
    PMP_ENTRY_SET(13, SOC_RTC_IRAM_LOW, NONE);
    PMP_ENTRY_SET(14, SOC_RTC_IRAM_HIGH, PMP_TOR | RW);
"""
            + s[end:]
        )
    elif lib == "main":
        if "--stress" in sys.argv[3:]:
            b.append("-DBART_STRESS")
        if "--timing" in sys.argv[3:]:
            s += '\n#include "esp_timer.h"\n'
            s += Path(__file__).with_name("timing.h").read_text()
            args.extend(
                "-Wl,--wrap=" + symbol
                for symbol in (
                    "vga_refresh",
                    "mixer_callback",
                    "cpui386_step",
                    "psram_budget",
                )
            )
        assert "Bridge* network = NULL;" in s
        s = s.replace(
            "Bridge* network = NULL;",
            "extern void bart_start(void); if(storage==ESP_OK) bart_start();\n Bridge* network = NULL;",
        )
        s += '\n#include "loader.c"\n'
    else:
        s = s.replace(
            "static const Command commands[] = {",
            'extern void bart_refresh(void);\nstatic const Command commands[] = {\n {"bart", .run = bart_refresh},',
        )
        assert "bart_refresh" in s
        s = s.replace(
            "extern void bart_refresh(void);",
            """extern void bart_refresh(void);
extern void bart_optimize(int);
static void enable_bart_opt(void) { bart_optimize(1); }
static void disable_bart_opt(void) { bart_optimize(0); }""",
        ).replace(
            '{"bart",',
            '{"barton", .run = enable_bart_opt}, {"bartoff", .run = disable_bart_opt}, {"bart",',
        )
    q = L / source
    q.write_text(s)
    o = L / (source + ".obj")
    b[b.index("-o") + 1] = str(o)
    b[b.index(str(f))] = str(q)
    sp.run(
        b + ["-I" + str(f.parent), "-I" + str(idf / "esp_timer/include")], check=True
    )
    orig = f"esp-idf/{lib}/lib{lib}.a"
    assert orig in args
    a = L / Path(orig).name
    shutil.copyfile(orig, a)
    assert (
        o.name
        in sp.check_output(["riscv32-esp-elf-ar", "t", str(a)], text=True).splitlines()
    )
    sp.run(["riscv32-esp-elf-ar", "r", str(a), str(o)], check=True)
    args = [str(a) if v == orig else v for v in args]
args = [
    str(base) + ".elf"
    if t == "esp386dx.elf"
    else "-Wl,--Map=" + str(base) + ".map"
    if t.startswith("-Wl,--Map=")
    else t
    for t in args
]
assert "esp-idf/machine/libmachine.a" in args
if not machine.exists():
    sys.exit("waiting for archive")
args = [str(machine) if a == "esp-idf/machine/libmachine.a" else a for a in args]
sp.run(args, check=True)
nm = sp.check_output(["riscv32-esp-elf-nm", str(base) + ".elf"], text=True)
assert [
    line.split()[0]
    for line in nm.splitlines()
    if line.endswith(("_rtc_text_start", "_rtc_text_end"))
] == ["50108080"] * 2
assert all(" T " + name in nm for name in ["bart_bind", "bart_refresh", "bart_load"])
sp.run(
    [
        sys.executable,
        "-m",
        "esptool",
        "--chip",
        "esp32p4",
        "elf2image",
        "--flash-mode",
        "dio",
        "--flash-freq",
        "80m",
        "--flash-size",
        "16MB",
        "--elf-sha256-offset",
        "0xb0",
        "--flash-mmu-page-size",
        "64KB",
        "--min-rev-full",
        "1",
        "--max-rev-full",
        "199",
        "-o",
        str(base) + ".bin",
        str(base) + ".elf",
    ],
    check=True,
)
base.with_suffix(".args").write_text(
    Path("app-flash_args").read_text().replace("esp386dx.bin", str(base) + ".bin")
)
