#!/usr/bin/env python3

import os
import re
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
FOREIGN = ("firmware/build", "firmware/managed_components", ".git", ".idea", ".claude", ".worktrees")
MORE = ("docs/*.md", "docs/*.adoc", "docs/agents/*.md", "groma/**/*.md",
        ".claude/skills/backlog/**/*.md", ".claude/skills/verify-esp386dx/**/*.md",
        ".agents/skills/backlog/**/*.md", ".agents/skills/verify-esp386dx/**/*.md")
ENDINGS = (".md", ".adoc", ".py", ".sh", ".c", ".cpp", ".h", ".hpp", ".json", ".xml", ".cmake", ".txt", ".html", ".yml")
BUILT = ("build/", "~/")
MARKDOWN_LINK = re.compile(r"\]\(([^)\s#]+)(?:#[^)]*)?\)")
ASCIIDOC_LINK = re.compile(r"\b(?:link|xref):([^\s\[#]+)(?:#[^\s\[]*)?\[")
QUOTED = re.compile(r"`([^`\s]+)`")
PLACEHOLDER = re.compile(r"[<>*$|{}]|^-|^[A-Z_]+=|^https?:|^\.\.\.")


def documents():
    for directory, folders, files in os.walk(ROOT):
        here = Path(directory)
        folders[:] = [folder for folder in folders
                      if not (here / folder).relative_to(ROOT).as_posix().startswith(FOREIGN)]
        for name in ("README.md", "README.adoc", "AGENTS.md"):
            if name in files and not (here / name).is_symlink():
                yield here / name
    for pattern in MORE:
        yield from ROOT.glob(pattern)


def link_targets(text):
    for pattern in (MARKDOWN_LINK, ASCIIDOC_LINK):
        yield from (target for target in pattern.findall(text) if not PLACEHOLDER.search(target))


def quoted_paths(text):
    for quoted in QUOTED.findall(text):
        path = quoted.rstrip(".,:;")
        if "/" in path and path.endswith((*ENDINGS, "/")) and not PLACEHOLDER.search(path):
            yield path


def exists(path, document):
    path = path.replace("%20", " ")
    return any((base / path).exists() for base in (document.parent, ROOT, ROOT / "firmware"))


def main():
    findings = 0
    for document in sorted(set(documents())):
        text = document.read_text()
        for path in sorted({*link_targets(text), *quoted_paths(text)}):
            if not any(part in path for part in BUILT) and not exists(path, document):
                print(f"FAIL docs     {document.relative_to(ROOT)}  names {path}, which is not there")
                findings += 1
    return 1 if findings else 0


if __name__ == "__main__":
    sys.exit(main())
