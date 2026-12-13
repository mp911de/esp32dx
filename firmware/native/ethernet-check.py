import argparse
import struct
from pathlib import Path


def packets(path):
    data = path.read_bytes()
    if len(data) < 24 or struct.unpack_from('<IHHIIII', data) != (0xa1b2c3d4, 2, 4, 0, 0, 1514, 1):
        raise ValueError(f'{path.name}: invalid pcap header')
    offset = 24
    result = []
    while offset < len(data):
        seconds, micros, size, original = struct.unpack_from('<IIII', data, offset)
        offset += 16
        if size != original or not 14 <= size <= 1514 or offset + size > len(data):
            raise ValueError(f'{path.name}: invalid frame size')
        result.append((seconds * 1000000 + micros, data[offset:offset + size]))
        offset += size
    return result


def check(directory):
    wire = packets(directory / 'routing-wire-input.pcap')
    device = packets(directory / 'routing-device.pcap')
    guest = packets(directory / 'routing-guest.pcap')
    output = packets(directory / 'routing-wire-output.pcap')
    base = bytes.fromhex('246f28000001')
    guest_mac = bytes.fromhex('266f28000001')
    if len(wire) != 8:
        raise ValueError('Expected eight wire inputs')
    expected_device = [entry for entry in wire if entry[1][:6] == base or entry[1][0] & 1]
    expected_guest = [entry for entry in wire if entry[1][:6] == guest_mac or entry[1][0] & 1]
    if device != expected_device or guest != expected_guest:
        raise ValueError('Missing, extra, reordered or changed delivery')
    if len(device) != 4 or len(guest) != 6 or len(output) != 3:
        raise ValueError('Wrong station packet counts')
    if [frame[:6] for _, frame in output] != [base, guest_mac, b'\xff' * 6]:
        raise ValueError('Guest frames missing from wire')
    if any(frame[6:12] != guest_mac for _, frame in output):
        raise ValueError('Guest source changed on wire')
    for name in ('load-guest', 'load-wire'):
        frames = packets(directory / f'{name}.pcap')
        if len(frames) != 8 or any(time != index or frame[14:] != bytes([index]) * 46
                                   for index, (time, frame) in enumerate(frames)):
            raise ValueError(f'{name}: oldest frames were lost, changed or reordered')
    inputs = packets(directory / 'stations-wire-input.pcap')
    outputs = packets(directory / 'stations-wire-output.pcap')
    if len(inputs) != 2 or len(outputs) != 2:
        raise ValueError('Missing two-station ARP exchange')
    for index, (name, address) in enumerate((('device', base), ('guest', guest_mac))):
        received = packets(directory / f'stations-{name}.pcap')
        if received != [inputs[index]] or received[0][1][:6] != address:
            raise ValueError(f'{name}: ARP reply misdelivered')
        if outputs[index][1][6:12] != address or outputs[index][1][20:22] != b'\0\1':
            raise ValueError(f'{name}: invalid ARP request')
        if received[0][1][20:22] != b'\0\2' or received[0][0] != outputs[index][0] + 1000:
            raise ValueError(f'{name}: invalid ARP reply')
    print('Ethernet pcaps passed: exact station deliveries, no leaks, load keeps oldest eight')


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument('directory', type=Path)
    args = parser.parse_args()
    try:
        check(args.directory)
    except (ValueError, OSError, struct.error) as error:
        parser.exit(1, f'Ethernet pcap failed: {error}\n')


if __name__ == '__main__':
    main()
