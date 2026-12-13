#!/usr/bin/env python3

import argparse
import csv
import fcntl
import fnmatch
import hashlib
import importlib.util
import io
import json
import os
import re
import shutil
import struct
import subprocess
import sys
import time
import wave
import zipfile
from pathlib import Path

sys.dont_write_bytecode = True
HERE = Path(__file__).resolve().parent
spec = importlib.util.spec_from_file_location('net_fat', HERE / 'net-fat.py')
net_fat = importlib.util.module_from_spec(spec)
spec.loader.exec_module(net_fat)
EPOCH = 946684800


def digest(path):
    result = hashlib.sha256()
    with path.open('rb') as source:
        for block in iter(lambda: source.read(1024 * 1024), b''):
            result.update(block)
    return result.hexdigest()


def patch_ini(text, changes):
    lines = text.splitlines()
    for section, values in changes.items():
        start = next((i for i, line in enumerate(lines) if line.lower() == f'[{section}]'.lower()), None)
        if start is None:
            lines.extend(['', f'[{section}]'])
            start = len(lines) - 1
        end = next((i for i in range(start + 1, len(lines)) if lines[i].startswith('[')), len(lines))
        for key, value in values.items():
            if value is None:
                for i in range(end - 1, start, -1):
                    if lines[i].partition('=')[0].strip().lower() == key.lower():
                        del lines[i]
                        end -= 1
                continue
            if isinstance(value, list):
                for child in value:
                    line = f'{key}={child}'
                    if line.lower() not in {line.lower() for line in lines[start + 1:end]}:
                        lines.insert(end, line)
                        end += 1
                continue
            indices = [i for i in range(start + 1, end) if lines[i].partition('=')[0].strip().lower() == key.lower()]
            if indices:
                lines[indices[0]] = f'{key}={value}'
            else:
                lines.insert(end, f'{key}={value}')
                end += 1
    return '\r\n'.join(lines) + '\r\n'


def high_drivers(output):
    for name in ('UDVD2', 'CTMOUSE', 'MSCDEX'):
        row = re.search(r'^\s*' + name + r'\s+([\d.]+)\s+\([^)]*\)\s+([\d.]+)\s+\([^)]*\)\s+([\d.]+)', output, re.MULTILINE)
        if not row or row[2] != '0' or row[1] != row[3]:
            return False
    return True


class Builder:
    def __init__(self, build, recipe, fresh):
        self.build = build.resolve()
        if not self.build.is_relative_to((HERE.parent / 'build').resolve()):
            raise ValueError('Guest media must stay under firmware/build')
        self.recipe = recipe.resolve()
        self.data = json.loads(recipe.read_text())
        self.settings = self.data['settings']
        self.fresh = fresh
        self.manifest_path = HERE.parent / 'cmake/dependencies.json'
        self.manifest = json.loads(self.manifest_path.read_text())
        self.folder = self.output_path('baseline')
        self.folder.mkdir(parents=True, exist_ok=True)
        self.sources = {}
        self.image = None
        self.work = None
        self.environment = dict(os.environ, SOURCE_DATE_EPOCH=str(EPOCH), TZ='UTC')
        self.dirs = set()
        self.files = set()
        self.metrics = []
        self.dos_expand_commands = ''
        self.validate()

    def output_path(self, path):
        result = (self.build / path).resolve()
        if result == self.build or not result.is_relative_to(self.build):
            raise ValueError('Output leaves the build folder: ' + str(path))
        return result

    def validate(self):
        subprocess.run([sys.executable, '-I', str(HERE.parent / 'tests/host/rules.py'), 'baseline', str(HERE.parent), str(self.recipe)], check=True)
        names = []
        for layer in self.data['layers']:
            if not re.fullmatch(r'[a-z][a-z0-9-]*', layer['name']):
                raise ValueError('Invalid layer name: ' + layer['name'])
            self.output_path(layer['output'])
            if layer['name'] in names:
                raise ValueError('Duplicate layer: ' + layer['name'])
            names.append(layer['name'])
            for step in layer['steps']:
                kind, value = next(iter(step.items()))
                if kind in ('run', 'unattended') and not all(value.get(key) for key in ('command', 'marker', 'timeout')):
                    raise ValueError('Run needs a command, end marker and timeout')
                if kind == 'unattended' and not value.get('answer'):
                    raise ValueError('Unattended installer needs an answer file')
                if value.get('log'):
                    self.output_path(value['log'])
        if self.settings['games']:
            raise ValueError('Games are separate media, Baseline games must be false')
        if self.settings['windows_display'] != '640x480x16':
            raise ValueError('Only the supplied VGA profile is verified')
        if self.settings['address_mode'] not in ('static', 'dhcp'):
            raise ValueError('address_mode must be static or dhcp')

    def render(self, value):
        settings = dict(self.settings)
        settings.update(zip(('ip_address', 'ip_mask', 'ip_gateway'), settings['static_address'].split(), strict=True))
        settings['windows_start_command'] = 'WIN' if settings['windows_autostart'] else ''
        settings['dos_expand_commands'] = self.dos_expand_commands
        sound = {token[0]: token[1:] for token in settings['sound_blaster'].split()}
        settings.update(sound_port=sound['A'], sound_irq=sound['I'], sound_dma=sound['D'])
        return value.format_map(settings)

    def ini_value(self, value):
        if isinstance(value, dict):
            value = value[self.settings['address_mode']]
        if isinstance(value, list):
            return [self.render(str(item)) for item in value]
        return None if value is None else self.render(str(value))

    def media(self, name):
        if name not in self.sources:
            if name == 'freedos_cdrom':
                path = self.build / 'freedos-cdrom.img'
            else:
                item = self.manifest[name]
                path = (self.manifest_path.parent / item['local'] / item['file']).resolve()
                if not path.exists():
                    raise ValueError(f"Missing local input {item['file']}. Place the original media in {path.parent}")
                if digest(path) != item['sha256']:
                    raise ValueError(f"SHA-256 mismatch for {item['file']} in {path.parent}")
            self.sources[name] = path.read_bytes()
        return self.sources[name]

    def members(self, name, archive=None):
        data = self.media(name)
        if zipfile.is_zipfile(io.BytesIO(data)):
            with zipfile.ZipFile(io.BytesIO(data)) as source:
                return {name.upper(): source.read(name) for name in source.namelist() if not name.endswith('/')}
        fat = net_fat.Fat(data)
        if archive:
            with zipfile.ZipFile(io.BytesIO(fat.read(archive))) as source:
                return {name.upper(): source.read(name) for name in source.namelist() if not name.endswith('/')}
        return {name: fat.read(name) for name in fat.files()}

    def diskview(self, *args, read=False):
        result = subprocess.run([str(self.build / 'diskview-tool'), str(self.image), *args], env=self.environment, check=True, stdout=subprocess.PIPE, stderr=subprocess.PIPE)
        return result.stdout if read else None

    def write_file(self, path, data):
        path = self.render(path).replace('\\', '/').strip('/')
        parts = path.split('/')[:-1]
        for i in range(1, len(parts) + 1):
            directory = '/'.join(parts[:i])
            if directory.upper() not in self.dirs:
                self.diskview('mkdir', directory)
                self.dirs.add(directory.upper())
        source = self.work / 'write.tmp'
        source.write_bytes(data)
        os.utime(source, (EPOCH, EPOCH))
        if path.upper() in self.files:
            self.diskview('delete', path)
        self.diskview('write', path, str(source))
        self.files.add(path.upper())

    def blank_disk(self, value):
        if value['size'] != 64 * 1024 * 1024:
            raise ValueError('Only the verified 64 MiB disk geometry is supported')
        disk = bytearray(value['size'])
        start, sectors, fat_sectors = 63, 129969, 127
        struct.pack_into('<BBBBBBBBII', disk, 446, 128, 1, 1, 0, 6, 15, 63, 128, start, sectors)
        disk[510:512] = b'\x55\xaa'
        source = net_fat.Fat(self.media(value['source']))
        boot = bytearray(source.data[:512])
        struct.pack_into('<BHBHHBHHHII', boot, 13, 4, 1, 2, 512, 0, 248, fat_sectors, 63, 16, start, sectors)
        boot[36] = 128
        struct.pack_into('<I', boot, 39, 0x20000101)
        boot[43:62] = b'MS-DOS_6   FAT16   '
        base = start * 512
        disk[base:base + 512] = boot
        for offset in (base + 512, base + (1 + fat_sectors) * 512):
            disk[offset:offset + 4] = b'\xf8\xff\xff\xff'
        fat = net_fat.Fat(disk)
        for name in ('IO.SYS', 'MSDOS.SYS', 'COMMAND.COM'):
            fat.add(name, source.read(name))
        self.image.write_bytes(fat.data)
        self.files.update(('IO.SYS', 'MSDOS.SYS', 'COMMAND.COM'))

    def write(self, value):
        if 'disk' in value:
            self.blank_disk(value['disk'])
        elif 'msdos' in value:
            distribution = value['msdos']
            if distribution['version'] != '6.22':
                raise ValueError('Only MS-DOS 6.22 is supported')
            disks = [self.members(name) for name in distribution['disks']]
            ini = disks[0]['DOSSETUP.INI']
            targets = {name.decode('ascii').upper() for name in ini.split(b'\0') if re.fullmatch(rb'[a-z0-9_]+\.[a-z0-9_]{1,3}', name)}
            commands = []
            for disk in disks:
                for name in sorted(disk, key=lambda name: name.endswith('_')):
                    data = disk[name]
                    if name in ('IO.SYS', 'MSDOS.SYS', 'AUTOEXEC.BAT', 'CONFIG.SYS'):
                        continue
                    matches = [target for target in targets if target == name or (name.endswith('_') and target[:-1] == name[:-1])]
                    if not matches:
                        if name.endswith('_'):
                            raise ValueError('DOSSETUP.INI has no target for ' + name)
                        continue
                    if len(matches) != 1:
                        raise ValueError('Ambiguous DOSSETUP.INI target: ' + name)
                    target = matches[0]
                    path = target if target == 'WINA20.386' else distribution['directory'] + '/' + target
                    if name.endswith('_'):
                        if not data.startswith((b'KWAJ\x88\xf0\x27\xd1', b'SZDD\x88\xf0\x27\x33')):
                            raise ValueError('Unknown compressed DOS file: ' + name)
                        self.write_file('BASESRC/' + name, data)
                        commands.append('C:\\DOS\\EXPAND.EXE C:\\BASESRC\\' + name + ' C:\\' + path.replace('/', '\\'))
                    else:
                        self.write_file(path, data)
            self.dos_expand_commands = '\n'.join(commands)
        elif 'source' in value:
            source = self.members(value['source'], value.get('archive'))
            files = value.get('files', '*')
            if isinstance(files, str):
                files = {name: value.get('directory', '').rstrip('/') + '/' + name for name in sorted(source) if fnmatch.fnmatchcase(name, files) and name not in value.get('exclude', [])}
            for name, path in files.items():
                self.write_file(path, source[name.upper()])
        elif 'text' in value:
            self.write_file(value['path'], self.render(value['text']).replace('\r\n', '\n').replace('\n', '\r\n').encode('cp850'))
        elif 'ini' in value:
            text = self.diskview('read', value['path'], read=True).decode('cp850')
            changes = {section: {key: self.ini_value(child) for key, child in values.items()} for section, values in value['ini'].items()}
            self.write_file(value['path'], patch_ini(text, changes).encode('cp850'))
        elif 'lines' in value:
            text = self.diskview('read', value['path'], read=True).decode('cp850')
            extra = [self.render(line) for line in value['lines'] if self.render(line) and self.render(line).lower() not in {line.lower() for line in text.splitlines()}]
            lines = extra + text.splitlines() if value.get('position') == 'prepend' else text.splitlines() + extra
            self.write_file(value['path'], ('\r\n'.join(lines) + '\r\n').encode('cp850'))
        elif 'delete' in value:
            for pattern in value['delete']:
                paths = sorted(path for path in self.files | self.dirs if fnmatch.fnmatchcase(path, pattern))
                for path in paths:
                    self.diskview('delete', path)
                    self.files.discard(path)
                    self.dirs.discard(path)
        else:
            raise ValueError('Unknown Write operation')

    def run(self, value, name):
        marker = value['marker']
        command = self.render(value['command'])
        commands = '\r\n'.join(line + '\r\nif errorlevel 1 goto failed' for line in command.splitlines())
        batch = '@echo off\r\n' + commands + f'\r\necho {marker}\r\ngoto end\r\n:failed\r\necho BASELINE_FAILED\r\n:end\r\n'
        args = [str(self.build / 'esp386dx-native'), '--bios', str(self.build / 'bios.bin'), '--vga-bios', str(self.build / 'vgabios.bin'), '--disk', str(self.image)]
        if value.get('floppy'):
            floppy = self.work / 'boot.img'
            floppy.write_bytes(self.media(value['floppy']))
            self.write_file('BASE.BAT', batch.encode('cp850'))
            subprocess.run([str(self.build / 'diskview-tool'), str(floppy), 'delete', 'AUTOEXEC.BAT'], check=True, stdout=subprocess.DEVNULL)
            source = self.work / 'boot.bat'
            source.write_bytes(b'@echo off\r\nprompt $p$g\r\n')
            subprocess.run([str(self.build / 'diskview-tool'), str(floppy), 'write', 'AUTOEXEC.BAT', str(source)], env=self.environment, check=True, stdout=subprocess.DEVNULL)
            args += ['--floppy', str(floppy), '--after-line', 'A:\\>', '--type', 'C:\\BASE.BAT\r']
        else:
            self.write_file('BASE.BAT', batch.encode('cp850'))
            args += ['--keyboard', 'de', '--after-line', 'C:\\>', '--type', 'C:\\BASE.BAT\r']
        args += ['--expect-line', marker, '--timeout', str(value['timeout']), '--screenshot', str(self.work / (name + '.ppm'))]
        started = time.monotonic()
        with (self.work / (name + '.log')).open('wb') as log:
            result = subprocess.run(args, stdout=log, stderr=subprocess.STDOUT)
        output = (self.work / (name + '.log')).read_text(errors='replace')
        match = re.search(r'MATCH: .* \(([\d.]+) Guest seconds\)', output)
        metric = {'step': name, 'wall_seconds': round(time.monotonic() - started, 6), 'guest_seconds': float(match[1]) if match else None, 'exit': result.returncode}
        self.metrics.append(metric)
        print(json.dumps(metric), flush=True)
        if result.returncode:
            print(output[-4000:], file=sys.stderr)
            raise RuntimeError('Guest Run failed: ' + name)
        if value.get('log'):
            target = self.output_path(value['log'])
            target.parent.mkdir(parents=True, exist_ok=True)
            shutil.copyfile(self.work / (name + '.log'), target)
            for suffix in ('.ppm', '.ppm.txt'):
                shutil.copyfile(self.work / (name + suffix), target.with_suffix(suffix))

    def build_layers(self, through):
        previous = None
        for layer in self.data['layers']:
            output = self.output_path(layer['output'])
            output.parent.mkdir(parents=True, exist_ok=True)
            keyfile = output.with_suffix('.key')
            payload = {'layer': layer, 'settings': {key: self.settings[key] for key in layer.get('settings', [])}, 'previous': digest(previous) if previous else None, 'tool': digest(Path(__file__)), 'diskview': digest(self.build / 'diskview-tool'), 'fat': digest(HERE / 'net-fat.py')}
            for name in layer.get('inputs', []):
                payload[name] = hashlib.sha256(self.media(name)).hexdigest()
            if any(next(iter(step)) != 'write' for step in layer['steps']):
                for name in ('esp386dx-native', 'bios.bin', 'vgabios.bin'):
                    payload[name] = digest(self.build / name)
            key = hashlib.sha256(json.dumps(payload).encode()).hexdigest()
            cached = None
            if output.exists() and keyfile.exists() and not self.fresh:
                try:
                    cached = json.loads(keyfile.read_text())
                except ValueError:
                    pass
            if cached and cached.get('key') == key and cached.get('sha256') == digest(output):
                print('Cached Baseline layer:', layer['name'], output, flush=True)
            else:
                keyfile.unlink(missing_ok=True)
                self.work = self.output_path('baseline/' + layer['name'])
                self.work.mkdir(parents=True, exist_ok=True)
                self.image = self.work / 'building.img'
                self.dirs = set()
                self.files = set()
                if previous:
                    shutil.copyfile(previous, self.image)
                    fat = net_fat.Fat(self.image.read_bytes())
                    for path in fat.files():
                        self.files.add(path.upper())
                        parts = path.split('/')[:-1]
                        self.dirs.update('/'.join(parts[:i]).upper() for i in range(1, len(parts) + 1))
                for i, step in enumerate(layer['steps']):
                    kind, value = next(iter(step.items()))
                    if kind == 'write':
                        self.write(value)
                    else:
                        self.run(value, f'{layer["name"]}-{i}')
                os.replace(self.image, output)
                keyfile.write_text(json.dumps({'key': key, 'sha256': digest(output)}, sort_keys=True) + '\n')
                print('Built Baseline layer:', layer['name'], output, flush=True)
            previous = output
            if layer['name'] == through:
                break
        else:
            if through != self.data['layers'][-1]['name']:
                raise ValueError('Unknown Baseline layer: ' + through)
        for i in range(1, 10):
            name = f'mswfw_disk{i}'
            if name in self.sources:
                path = self.build / f'windows/disk{i}.img'
                path.parent.mkdir(parents=True, exist_ok=True)
                path.write_bytes(self.sources[name])
        if self.metrics:
            (self.folder / 'metrics.json').write_text(json.dumps(self.metrics, indent=2) + '\n')
        print('Baseline:', previous, 'bytes:', previous.stat().st_size, 'sha256:', digest(previous))

    def verify(self):
        self.work = self.folder
        self.image = self.folder / 'check.img'
        shutil.copyfile(self.folder / 'baseline.img', self.image)
        volume = net_fat.Fat(self.image.read_bytes())
        self.files = set(volume.files())
        self.dirs = {path.rpartition('/')[0] for path in self.files if '/' in path}
        if self.settings['windows_autostart']:
            text = self.diskview('read', 'AUTOEXEC.BAT', read=True).decode('cp850')
            self.write_file('AUTOEXEC.BAT', ('\r\n'.join(line for line in text.splitlines() if line.strip().upper() != 'WIN') + '\r\n').encode('cp850'))
        self.write_file('BASEPROB.COM', (self.folder / 'BASEPROB.COM').read_bytes())
        letter = self.settings['cdrom_letter']
        batch = '@echo off\ncls\nver\nC:\\BASEPROB.COM\nif errorlevel 1 goto failed\necho BLASTER=%BLASTER%\necho BASE_DEVICES_READY\ngoto end\n:failed\necho BASELINE_GUEST_FAILED\n:end\n'
        self.write_file('BASECHK.BAT', batch.replace('\n', '\r\n').encode('ascii'))
        self.write_file('CDCHK.BAT', f'@echo off\r\ncls\r\ntype {letter}:\\ALPHA.TXT\r\necho.\r\necho CDROM_READ_OK\r\n'.encode('ascii'))
        self.write_file('MEMCHK.BAT', b'@echo off\r\ncls\r\nMEM /C\r\necho BASELINE_GUEST_OK\r\n')
        args = [str(self.build / 'esp386dx-native'), '--bios', str(self.build / 'bios.bin'), '--vga-bios', str(self.build / 'vgabios.bin'), '--disk', str(self.image), '--cdrom', str(self.build / 'cdrom/first.iso'), '--network', 'peer', '--keyboard', 'de', '--after-line', 'C:\\>', '--capture', str(self.folder / 'boot.ppm'), '--after-line', 'C:\\>', '--type', 'C:\\BASECHK.BAT\r', '--after-line', 'BASE_DEVICES_READY', '--capture', str(self.folder / 'devices.ppm'), '--after-line', 'BASE_DEVICES_READY', '--type', 'C:\\CDCHK.BAT\r', '--after-line', 'CDROM_READ_OK', '--capture', str(self.folder / 'cdrom.ppm'), '--after-line', 'CDROM_READ_OK', '--type', 'C:\\MEMCHK.BAT\r', '--expect-line', 'BASELINE_GUEST_OK', '--timeout', '120', '--screenshot', str(self.folder / 'checked.ppm')]
        with (self.folder / 'check.log').open('wb') as log:
            result = subprocess.run(args, stdout=log, stderr=subprocess.STDOUT)
        output = (self.folder / 'check.log').read_text(errors='replace')
        print(output[output.find('Guest text screen:'):])
        result.check_returncode()
        required = ('MS-DOS Version 6.22', 'MOUSE_INT33=FFFF', 'SB_DSP=04.05', f'BLASTER={self.settings["sound_blaster"]}', 'First Exchange disc', 'CDROM_READ_OK', 'Konventioneller', 'BASELINE_GUEST_OK')
        for expected in required:
            if expected not in output:
                raise RuntimeError('Guest did not report: ' + expected)
        if not high_drivers(output):
            raise RuntimeError('Guest drivers did not load into upper memory')
        self.image = self.folder / 'check.img'
        network_image = self.image if self.settings['windows_autostart'] else self.folder / 'baseline.img'
        subprocess.run([str(HERE / 'winnet-run.sh'), str(self.build), str(self.folder), str(network_image), 'baseline', 'peer', '512'], check=True)
        subprocess.run([sys.executable, '-I', str(HERE / 'winnet-check.py'), str(self.folder / 'baseline.pcap')], check=True)
        self.image = self.folder / 'windows-exit.img'
        shutil.copyfile(self.folder / 'baseline.img', self.image)
        args = [str(self.build / 'esp386dx-native'), '--bios', str(self.build / 'bios.bin'), '--vga-bios', str(self.build / 'vgabios.bin'), '--disk', str(self.image), '--keyboard', 'de', '--network', 'peer', '--slice-us', '512', '--wav', str(self.folder / 'windows-sound.wav'), '--after-line', 'C:\\>', '--type', 'WIN\r', '--at-ms', '58000', '--capture', str(self.folder / 'windows-running.ppm'), '--at-ms', '60000', '--key-events', '42,62,-62,-42', '--at-ms', '62000', '--key-events', '56,62,-62,-56', '--at-ms', '64000', '--key-events', '28,-28', '--after-line', 'C:\\>', '--type', 'echo WINDOWS_EXITED\r', '--expect-line', 'WINDOWS_EXITED', '--timeout', '100', '--screenshot', str(self.folder / 'windows-exited.ppm')]
        args.extend(['--sound-trace', str(self.folder / 'windows-sound.csv')])
        if self.settings['windows_autostart']:
            start = args.index('--after-line')
            del args[start:start + 4]
        with (self.folder / 'windows-exit.log').open('wb') as log:
            subprocess.run(args, stdout=log, stderr=subprocess.STDOUT, check=True)
        print('Windows started and exited:', self.folder / 'windows-exit.log')
        self.verify_windows_sound(volume.read('WINDOWS/XYLOPHON.WAV'))
        if not re.search(r'^Speaker: active_samples=0 ', (self.folder / 'windows-exit.log').read_text(), re.MULTILINE):
            raise RuntimeError('Windows wave proof contains PC speaker output')
        print('Windows start and exit match XYLOPHON.WAV, PC speaker silent')
        self.verify_audio()

    def verify_windows_sound(self, source):
        with wave.open(io.BytesIO(source)) as sound:
            pcm = sound.readframes(sound.getnframes())
        starts = []
        rate = None
        with (self.folder / 'windows-sound.csv').open() as trace:
            for row in csv.DictReader(trace):
                if row['kind'] == 'dsp-arg' and int(row['reg']) == 0x40:
                    rate = 1_000_000 // (256 - int(row['value']))
                if row['kind'] == 'dsp' and int(row['value']) == 0x1c:
                    if rate is None:
                        raise RuntimeError('Missing Windows DSP time constant')
                    starts.append((int(row['time_ns']), rate))
                    rate = None
        if len(starts) != 2:
            raise RuntimeError(f'Expected Windows start and exit, got DMA starts {starts}')
        with wave.open(str(self.folder / 'windows-sound.wav'), 'rb') as recording:
            actual = recording.readframes(recording.getnframes())
        expected = bytearray(len(actual))
        for start, rate in starts:
            first = start * 44100 // 10**9
            for frame in range(first, len(actual) // 4):
                elapsed = (frame + 1) * 10**9 - start * 44100
                index = elapsed * rate // (44100 * 10**9) - 1
                if index >= len(pcm):
                    break
                if index >= 0:
                    level = (pcm[index] - 128) * 256
                    struct.pack_into('<hh', expected, frame * 4, level, level)
            else:
                raise RuntimeError('Truncated Windows recording')
        if actual != expected:
            offset = next(i for i, (a, b) in enumerate(zip(actual, expected)) if a != b)
            raise RuntimeError(f'Windows sound differs from XYLOPHON.WAV at frame {offset // 4}')

    def verify_audio(self):
        self.image = self.folder / 'audio-midi.img'
        shutil.copyfile(self.folder / 'baseline.img', self.image)
        self.files = set(net_fat.Fat(self.image.read_bytes()).files())
        self.dirs = {path.rpartition('/')[0] for path in self.files if '/' in path}
        text = self.diskview('read', 'AUTOEXEC.BAT', read=True).decode('cp850')
        self.write_file('AUTOEXEC.BAT', ('\r\n'.join(line for line in text.splitlines() if line.strip().upper() != 'WIN') + '\r\n').encode('cp850'))
        text = self.diskview('read', 'WINDOWS/WIN.INI', read=True).decode('cp850')
        self.write_file('WINDOWS/WIN.INI', patch_ini(text, {'Sounds': {'SystemStart': '', 'SystemExit': ''}}).encode('cp850'))
        self.write_file('BASEAUD.EXE', (self.folder / 'BASEAUD.EXE').read_bytes())
        self.write_file('AUDCHK.BAT', b'@echo off\r\nwin C:\\BASEAUD.EXE\r\ntype C:\\BASEAUD.TXT\r\necho AUDIO_CHECKED\r\n')
        args = [str(self.build / 'esp386dx-native'), '--bios', str(self.build / 'bios.bin'), '--vga-bios', str(self.build / 'vgabios.bin'), '--disk', str(self.image), '--keyboard', 'de', '--network', 'peer', '--slice-us', '512', '--wav', str(self.folder / 'audio-midi.wav'), '--after-line', 'C:\\>', '--type', 'C:\\AUDCHK.BAT\r', '--after-line', 'AUDIO_CHECKED', '--capture', str(self.folder / 'audio-checked.ppm'), '--expect-line', 'C:\\>', '--timeout', '100', '--screenshot', str(self.folder / 'audio-midi.ppm')]
        with (self.folder / 'audio-midi.log').open('wb') as log:
            subprocess.run(args, stdout=log, stderr=subprocess.STDOUT, check=True)
        output = (self.folder / 'audio-midi.log').read_text()
        for expected in ('WAVE_CAPS=0', 'WAVE_16BIT_FORMATS=0', 'WAVE16_OPEN=32', 'MIDI_OPEN=0', 'MIDI_PROGRAM=0', 'MIDI_NOTE_ON=0', 'MIDI_NOTE_OFF=0'):
            if not re.search('^' + re.escape(expected) + '$', output, re.MULTILINE):
                raise RuntimeError('Win16 audio probe did not report: ' + expected)
        if not re.search(r'^Speaker: active_samples=0 ', output, re.MULTILINE):
            raise RuntimeError('MIDI proof contains PC speaker output')
        with wave.open(str(self.folder / 'audio-midi.wav'), 'rb') as recording:
            if not any(recording.readframes(recording.getnframes())):
                raise RuntimeError('Windows MIDI note produced no sound')
        print('Windows MIDI note recorded. Supplied wave driver rejects 16-bit PCM with WAVERR_BADFORMAT=32.')

    def media_image(self, component, output, source_folder, directory, base):
        output = self.output_path(output.resolve())
        output.parent.mkdir(parents=True, exist_ok=True)
        if source_folder:
            files = {path.name.upper(): path.read_bytes() for path in sorted(source_folder.iterdir()) if path.is_file() and not path.name.startswith('.')}
        elif component == 'alleycat':
            files = {'CAT.EXE': self.media('alleycat')}
        elif component == 'exchange':
            files = {'BIG.TXT': (output.parent / 'one/BIG.TXT').read_bytes()}
        elif component == 'floppy_probe':
            files = {'FLOPPY.COM': (self.build / 'windows/FLOPPY.COM').read_bytes()}
        elif component == 'udvd2':
            files = {'UDVD2.SYS': self.members('freedos_cdrom')['FREEDOS/BIN/UDVD2.SYS']}
        elif component == 'mouse':
            files = {'CTMOUSE.EXE': net_fat.Fat((self.build / 'baseline/mouse.img').read_bytes()).read('DOS/CTMOUSE.EXE')}
        elif component == 'tcpip':
            files = self.members('winnet_tcp32b')
        else:
            raise ValueError('Unknown media component: ' + component)
        payload = {'files': {name: hashlib.sha256(data).hexdigest() for name, data in files.items()}, 'directory': directory, 'base': digest(base) if base else None, 'tool': digest(Path(__file__)), 'diskview': digest(self.build / 'diskview-tool')}
        mouse = None
        if component == 'game' and base:
            source = net_fat.Fat((self.build / 'baseline/mouse.img').read_bytes())
            mouse = source.read('DOS/CTMOUSE.EXE')
            mouse_command = next(line for line in source.read('AUTOEXEC.BAT').splitlines() if b'CTMOUSE.EXE' in line)
            payload['mouse'] = hashlib.sha256(mouse + mouse_command).hexdigest()
        key = hashlib.sha256(json.dumps(payload).encode()).hexdigest()
        keyfile = Path(str(output) + '.key')
        if output.exists() and keyfile.exists() and keyfile.read_text() == key:
            return
        self.work = output.parent
        self.image = output.with_suffix('.building.img')
        self.files = set()
        self.dirs = set()
        if base:
            shutil.copyfile(base, self.image)
            self.files = set(net_fat.Fat(self.image.read_bytes()).files())
            self.dirs = {path.rpartition('/')[0] for path in self.files if '/' in path}
        else:
            data = bytearray(1474560)
            boot = (self.build / 'freedos.img').read_bytes()[:512]
            data[:512] = boot
            data[39:43] = struct.pack('<I', 0x20000101)
            data[43:54] = b'EXCHANGE   '
            volume = net_fat.Fat(data)
            for i in range(volume.fats):
                offset = volume.fat + i * volume.fat_sectors * volume.sector
                data[offset:offset + 3] = b'\xf0\xff\xff'
            self.image.write_bytes(data)
        for name, data in files.items():
            self.write_file('/'.join(part for part in (directory, name) if part), data)
        if mouse is not None:
            self.write_file('DOS/CTMOUSE.EXE', mouse)
            self.write_file('AUTOEXEC.BAT', self.diskview('read', 'AUTOEXEC.BAT', read=True) + mouse_command + b'\r\n')
        os.replace(self.image, output)
        keyfile.write_text(key)


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument('build', type=Path)
    parser.add_argument('--file', type=Path, default=HERE / 'baseline.json')
    parser.add_argument('--through', default='sound')
    parser.add_argument('--fresh', action='store_true')
    parser.add_argument('--verify', action='store_true')
    parser.add_argument('--media-component')
    parser.add_argument('--output', type=Path)
    parser.add_argument('--source-folder', type=Path)
    parser.add_argument('--directory', default='')
    parser.add_argument('--base-image', type=Path)
    args = parser.parse_args()
    builder = Builder(args.build, args.file, args.fresh)
    if args.media_component:
        if not args.output:
            parser.error('--media-component needs --output')
        builder.media_image(args.media_component, args.output, args.source_folder, args.directory, args.base_image)
        return
    if args.verify:
        builder.verify()
        return
    with (builder.folder / 'build.lock').open('w') as lock:
        fcntl.flock(lock, fcntl.LOCK_EX)
        builder.build_layers(args.through)


if __name__ == '__main__':
    main()
