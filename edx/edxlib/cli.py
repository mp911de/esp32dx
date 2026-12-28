import argparse
import json
import os
import sys
import time
from pathlib import Path

from . import media
from . import scan as boards
from .media import Remote
from .service import Client, Error, Target


class Parser(argparse.ArgumentParser):
    def error(self, message):
        raise Error(f"{message}. See {self.prog} --help.")


def options():
    flags = Parser(add_help=False, allow_abbrev=False)
    flags.add_argument("--target", default=os.environ.get("EDX_TARGET"), metavar="HOST[:PORT]",
                       help="Device or Mac process. Defaults to EDX_TARGET.")
    flags.add_argument("--json", action="store_true", help="Write one JSON document and never prompt.")
    return flags


def parser():
    root = Parser(prog="edx", description="Operate ESP386DX.", parents=[options()], allow_abbrev=False)

    def group(parent):
        children = parent.add_subparsers(metavar="command")
        parent.set_defaults(help_page=parent)

        def command(name, summary, example=None, *args, run=None):
            leaf = children.add_parser(name, help=summary, description=summary,
                                       epilog=f"Example: {example}" if example else None,
                                       parents=[options()], allow_abbrev=False)
            leaf.set_defaults(help_page=None, run=run)
            for arg in args:
                key = arg.strip("[]")
                leaf.add_argument(key.lower(), metavar=key, nargs="?" if arg.startswith("[") else None)
            return leaf
        return command

    top = group(root)
    top("status", "Show the Guest and storage state.", "edx status --json", run=lambda client, args: media.status(client))
    top("scan", "List the boards on USB and the Devices that announce themselves.", "edx scan", run=scan)
    top("reset", "Reset the Guest, like the reset button.", "edx reset", run=lambda client, args: client.reset())
    top("ls", "List an attached drive folder.", "edx ls C:/DOS", "PATH", run=list_drive)
    cp = top("cp", "Read C:/ or D:/, or write D:/ by ejecting and remounting its folder. Use - for stdout.",
             "edx cp foo.txt d:/", "SOURCE", "DEST", run=copy)
    cp.add_argument("-r", "--recursive", action="store_true", help="Copy a host directory into an Exchange disc.")
    cp.add_argument("-f", "--force", action="store_true", help="Replace existing files on D:/.")
    hdd = group(top("hdd", "Manage whole Disk images and files inside them."))
    new = hdd("create", "Create a blank disk of SIZE MiB. Ask for a name in a terminal.",
              "edx hdd create 128 --name work.img", "SIZE", run=create)
    new.add_argument("--name", help="New .img filename.")
    new.add_argument("--fat", action="store_true", help="Create a nonbootable FAT16 data disk.")
    hdd("select", "Choose the disk for the next Guest reset.", "edx hdd select work.img", "IMAGE",
        run=lambda client, args: client.select(media.image_name(args.image)))
    gone = hdd("delete", "Delete one Disk image that is not attached.", "edx hdd delete old.img --yes", "IMAGE",
               run=delete_image)
    gone.add_argument("--yes", action="store_true", help="Confirm deletion without a prompt.")
    hdd("list", "Show available disks and the next boot choice.", "edx hdd list", run=lambda client, args: client.images())
    files = group(hdd("file", "Access files inside a named Disk image."))
    files("list", "List a Guest directory. Defaults to /.", "edx hdd file list work.img /DOS", "IMAGE", "[DIR]",
          run=lambda client, args: client.listing(Remote.guest(args.image, args.dir or "/")))
    cd = group(top("cdrom", "Manage ISO files and Exchange disc folders below /discs."))
    cd("list", "List a disc folder. Defaults to /discs.", "edx cdrom list", "[DIR]",
       run=lambda client, args: client.listing(Remote.disc((args.dir or "").rstrip("/"))))
    cd("mount", "Insert an ISO or folder and wait for confirmation.", "edx cdrom mount exchange", "PATH",
       run=lambda client, args: media.mount(client, Remote.disc(args.path).path))
    cd("eject", "Eject the disc and wait for confirmation.", "edx cdrom eject",
       run=lambda client, args: media.mount(client, ""))
    delete = cd("delete", "Delete one file or empty folder.", "edx cdrom delete test.iso", "PATH", run=delete_disc_file)
    delete.add_argument("--yes", action="store_true", help="Confirm deletion without a prompt.")
    storage = group(top("storage", "Access public files on the SD card."))
    storage("list", "List an SD folder. Defaults to /.", "edx storage list /setup", "[PATH]",
            run=lambda client, args: client.listing(Remote.storage(args.path or "/")))
    storage("mkdir", "Create one SD folder. Its parent must exist.", "edx storage mkdir /setup", "PATH",
            run=lambda client, args: client.make_folder(Remote.storage(args.path).path))
    floppy = group(top("floppy", "Change the medium in Drive A."))
    insert = floppy("mount", "Insert an SD image or folder in Drive A. Read-only by default.",
                    "edx floppy mount /setup/Disk1.img --fork --read-write", "PATH", run=mount_floppy)
    insert.add_argument("--read-write", action="store_true", help="Save Guest writes to the mounted image or folder.")
    insert.add_argument("--fork", action="store_true", help="Replace the sibling -fork copy and mount it.")
    floppy("eject", "Save changes and wait for an empty Drive A.", "edx floppy eject",
           run=lambda client, args: media.change_floppy(client, None))
    for command, scope, args, example in (
        (hdd, "hdd", (), "edx hdd {} work.img"),
        (files, "file", ("IMAGE",), "edx hdd file {} work.img /HELLO.TXT"),
        (cd, "cdrom", (), "edx cdrom {} demo.iso"),
        (storage, "storage", (), "edx storage {} Disk1.img"),
    ):
        for verb in ("upload", "download"):
            text = "Send a new file to" if verb == "upload" else "Get a file from"
            sample = example.format(verb)
            if verb == "upload":
                sample = sample.replace(" /", " ")
            help_text = f"{text} the target. Default destination is the source basename."
            help_text += " Replace a file only with --force." if verb == "upload" else " Never replace. Use - for stdout."
            leaf = command(verb, help_text, sample, *args, "SOURCE", "[DEST]",
                           run=upload if verb == "upload" else download)
            leaf.set_defaults(scope=scope, image=None, binary=verb == "download")
            if verb == "upload":
                leaf.add_argument("-f", "--force", action="store_true", help="Replace an existing file.")
    kvm = group(top("kvm", "Capture the screen and run input scripts."))
    shot = kvm("screenshot", "Save a JPEG without replacing an existing file.",
               "edx kvm screenshot -o boot.jpg", run=lambda client, args: client.screenshot(args.dest))
    shot.set_defaults(binary=True)
    shot.add_argument("-o", "--output", dest="dest", metavar="OUTPUT", default="screen.jpg",
                      help="Default screen.jpg. Use - for stdout.")
    kvm("text", "Print the Guest text screen.", "edx kvm text",
        run=lambda client, args: {"text": client.screen_text(None)})
    kvm("script", "Run a validated JSON script.", "edx kvm script boot.json", "FILE", run=script)
    return root


def confirm(prompt, args):
    if args.json or not sys.stdin.isatty():
        raise Error(f"{prompt} Supply an explicit choice in non-interactive mode.")
    print(prompt, file=sys.stderr, end=" ", flush=True)
    return input().strip()


def scan(client, args):
    return boards.scan()


def list_drive(client, args):
    ref = media.drive(args.path)
    if not ref:
        raise Error("Specify a C:/ or D:/ path.")
    return client.listing(media.resolve(client, ref))


def create(client, args):
    if not args.size.isdecimal() or len(args.size) > 4:
        raise Error("Use a whole number of MiB.")
    name = args.name or confirm("Disk image name (.img)?", args)
    return media.create(client, name, int(args.size), args.fat)


def delete_image(client, args):
    path = Remote.disk(args.image).path
    if not args.yes and confirm(f"Delete {args.target}{path}? [y/N]", args).lower() not in ("y", "yes"):
        raise Error("Deletion cancelled.", 3)
    return client.delete(path)


def delete_disc_file(client, args):
    path = Remote.disc(args.path).path
    if path == "/discs":
        raise Error("Specify a file or folder inside /discs.")
    if not args.yes and confirm(f"Delete {args.target}{path}? [y/N]", args).lower() not in ("y", "yes"):
        raise Error("Deletion cancelled.", 3)
    return client.delete(path)


def mount_floppy(client, args):
    source = Remote.storage(args.path)
    if source.path == "/":
        raise Error("Specify an SD file or folder below the root.")
    return media.change_floppy(client, media.Mount(source, read_write=args.read_write, fork=args.fork))


def upload(client, args):
    local = Path(args.source)
    remote = media.transfer_path(args.scope, args.dest, args.image, local)
    return client.upload(remote, local, args.force)


def binary_output(args):
    if getattr(args, "dest", None) != "-":
        return False
    return getattr(args, "binary", False) or (args.run is copy and media.drive(args.source) is not None)


def download(client, args):
    remote = media.transfer_path(args.scope, args.source, args.image)
    return media.download(client, remote, args.dest)


def copy(client, args):
    return media.copy(client, args.source, args.dest, args.recursive, args.force)


def script(client, args):
    from .player import Player, play
    return play(Player(client), Path(args.file))


def display_floppy(state):
    if not state:
        print("floppy       unknown")
        return
    source = state["source"]
    if source is None:
        desc = "external"
    elif source == "":
        desc = "empty"
    else:
        desc = source
        if state["fork"]:
            desc += f" -> {state['backing']}"
        desc += " (read-write)" if state["read_write"] else " (read-only)"
    if state["pending"]:
        desc += " (change pending)"
    elif state["outcome"] == "failed":
        desc += f" (last change failed: {state['error']})"
    print(f"floppy       {desc}")


def display_devices(devices):
    if not devices:
        print("No board on USB, no Device announced.")
        return
    header = {"ip": "IP", "display": "Display", "radio": "Radio", "chip": "Chip", "serial": "Serial", "port": "Port"}
    lines = (("ip", "display", "radio"), ("chip", "serial", "port"))
    widths = [max(len(row[line[column]]) for row in [header] + devices for line in lines) for column in range(3)]
    for row in [header] + devices:
        for line in lines:
            if any(row[key] for key in line):
                print("  ".join(row[key].ljust(width) for key, width in zip(line, widths)).rstrip())
        print("  ".join("-" * width for width in widths) if row is header else "")


def display(result):
    if "devices" in result:
        display_devices(result["devices"])
        return
    if "floppy" in result:
        display_floppy(result["floppy"])
        return
    if "system" in result:
        system = result["system"]
        for key in ("name", "state", "speed", "fpu", "attached", "cdrom"):
            value = system.get(key)
            if value is None:
                value = "unknown"
            print(f"{key:12} {'none' if value == '' else value}")
        display_floppy(system.get("floppy"))
        print(f"selected     {result['selected'] if result['selected'] is not None else 'unknown'}")
        print(f"uptime_ms    {result.get('uptime_ms', 'unknown')}")
        print(f"reset        {result.get('reset', 'unknown')}")
        return
    if set(result) == {"text"}:
        print(result["text"], end="" if result["text"].endswith("\n") else "\n")
        return
    if "images" in result or "entries" in result:
        if "selected" in result:
            print("Next boot:", result["selected"] or "none")
        if "writable" in result:
            print("Writable" if result["writable"] else "Read-only")
        for entry in result.get("images", result.get("entries")):
            print(f"{entry.get('size', '<DIR>'):>12}  {entry['name']}")
        return
    for key, value in result.items():
        print(f"{key}  {value}")


def main(argv=None):
    argv = sys.argv[1:] if argv is None else argv
    target = None
    formatted = "--json" in argv
    last = 0

    def progress(count):
        nonlocal last
        if time.monotonic() - last >= 0.5:
            print(f"{count:,} bytes transferred", file=sys.stderr)
            last = time.monotonic()

    try:
        flags, remaining = options().parse_known_args(argv)
        target = flags.target
        args = parser().parse_args(remaining)
        if args.help_page:
            args.help_page.print_help()
            return 0
        args.target = target
        args.json = formatted
        binary = binary_output(args)
        if binary:
            if formatted:
                raise Error("Cannot combine --json and binary stdout.")
            args.dest = sys.stdout.buffer
        client = args.run is not scan and Client(
            Target.parse(target), progress if sys.stderr.isatty() and not formatted else None,
            None if formatted else lambda text: print(text, file=sys.stderr))
        result = args.run(client, args)
        if formatted:
            print(json.dumps({"target": target, "result": result}))
        elif not binary:
            display(result)
        return 0
    except (Error, KeyboardInterrupt, EOFError, OSError, KeyError) as exc:
        if not isinstance(exc, Error):
            exc = Error(str(exc) or "Interrupted.", 130 if isinstance(exc, (KeyboardInterrupt, EOFError)) else 4)
        kinds = {1: "unexpected", 2: "usage", 3: "conflict", 4: "transfer", 5: "timeout", 130: "interrupted"}
        if formatted:
            print(json.dumps({"target": target, "error": {"kind": kinds[exc.code], "message": str(exc), **exc.details}}))
        else:
            print(f"edx: {exc}", file=sys.stderr)
        return exc.code
