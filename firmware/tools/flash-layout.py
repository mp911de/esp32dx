import sys
from pathlib import Path


def layout(script):
    local = " ".join(
        f"*lib{name}.a"
        for name in (
            "main",
            "debug_console",
            "display",
            "framebuffer",
            "guest",
            "i2c",
            "input",
            "machine",
            "media",
            "network",
            "openrazer",
            "preboot",
            "recovery",
            "runtime",
            "service",
            "sound",
            "storage",
            "trace",
        )
    )
    for section, patterns in (
        ("text", ".literal .literal.* .text .text.*"),
        ("rodata", ".rodata .rodata.* .sdata2 .sdata2.* .srodata .srodata.*"),
    ):
        start = script.index(f".flash.{section} :")
        first = script.index("*(EXCLUDE_FILE(", start)
        end = script.index("\n", first)
        rule = script[first:end]
        if not rule.endswith(patterns.split()[-1] + ")"):
            raise ValueError(f"Unexpected ESP-IDF {section} rule")
        fixed = ""
        if section == "text":
            fixed = "KEEP(*(.esp386.entries))\n . = ALIGN(4096);\n "
        stable = rule.replace("EXCLUDE_FILE(", f"EXCLUDE_FILE({local} ")
        late = rule.replace("EXCLUDE_FILE(", "EXCLUDE_FILE(*libmachine.a ")
        anchor = "    *(.irom0.text)" if section == "text" else "    *(.got .got.plt)"
        boundary = script.index(anchor, end)
        script = (
            script[:first]
            + fixed
            + stable
            + script[end:boundary]
            + " . = ALIGN(4096);\n "
            + late
            + "\n"
            " . = ALIGN(4096);\n *libmachine.a:(" + patterns + ")\n" + script[boundary:]
        )
    for before, after in (
        (".flash.text :", ".flash.text : ALIGN(16)"),
        (". = ALIGN(128);\n    _text_end", ". = ALIGN(4096);\n    _text_end"),
    ):
        if script.count(before) != 1:
            raise ValueError(f"Unexpected ESP-IDF linker script near {before}")
        script = script.replace(before, after)
    return script


if __name__ == "__main__":
    Path(sys.argv[2]).write_text(layout(Path(sys.argv[1]).read_text()))
