import argparse
import importlib.util
import struct
import sys
from pathlib import Path

sys.dont_write_bytecode = True
spec = importlib.util.spec_from_file_location('net_check', Path(__file__).parents[1] / 'tools/net-check-pcap.py')
module = importlib.util.module_from_spec(spec)
spec.loader.exec_module(module)
require = module.require
ADDRESS = bytes([10, 0, 2, 15])
SERVER = bytes([10, 0, 2, 2])
BROADCAST = b'\xff' * 4
PEER = bytes.fromhex('020000000202')
GUEST = bytes.fromhex('266f28000001')


def options(data):
    result = {}
    offset = 240
    while offset < len(data):
        code = data[offset]
        offset += 1
        if code == 255:
            return result
        if code == 0:
            continue
        require(offset < len(data), 'Truncated DHCP option length')
        size = data[offset]
        offset += 1
        require(offset + size <= len(data) and code not in result, 'Truncated or duplicate DHCP option')
        result[code] = data[offset:offset + size]
        offset += size
    raise ValueError('Missing DHCP END option')


def dhcp(frame, guest):
    if len(frame) < 42 or frame[12:14] != b'\x08\x00' or frame[23] != 17:
        return None
    ip = frame[14:]
    ihl = (ip[0] & 15) * 4
    total = int.from_bytes(ip[2:4], 'big')
    require(ip[0] >> 4 == 4 and 20 <= ihl <= total <= len(ip), 'Invalid UDP IPv4 length')
    udp = ip[ihl:total]
    if len(udp) < 8 or udp[:4] not in (b'\x00\x44\x00\x43', b'\x00\x43\x00\x44'):
        return None
    require(module.checksum(ip[:ihl]) == 0 and int.from_bytes(ip[6:8], 'big') & 0x3fff == 0, 'Invalid DHCP IP checksum or fragment')
    require(int.from_bytes(udp[4:6], 'big') == len(udp), 'Invalid DHCP UDP length')
    pseudo = ip[12:20] + b'\x00\x11' + udp[4:6]
    require(udp[6:8] == b'\0\0' or module.checksum(pseudo + udp) == 0, 'Invalid DHCP UDP checksum')
    bootp = udp[8:]
    require(len(bootp) >= 240 and bootp[1:3] == b'\x01\x06' and bootp[28:34] == guest, 'Wrong DHCP Guest hardware address')
    require(bootp[236:240] == bytes([99, 130, 83, 99]), 'Invalid DHCP cookie')
    require(bootp[10:12] == b'\0\0', 'Expected Microsoft unicast DHCP flag')
    opts = options(bootp)
    require(53 in opts and len(opts[53]) == 1, 'Missing DHCP message type')
    kind = opts[53][0]
    if bootp[0] == 1:
        require(frame[6:12] == guest and kind in (1, 3, 7), 'Wrong DHCP client source or message')
        require(udp[:4] == b'\x00\x44\x00\x43' and ip[12:16] == bootp[12:16], 'Wrong DHCP client port or source IP')
        configured = bootp[12:16] == ADDRESS
        require(frame[:6] == (PEER if configured else b'\xff' * 6) and ip[16:20] == (SERVER if configured else BROADCAST), 'Wrong DHCP client destination')
    else:
        require(bootp[0] == 2 and frame[6:12] == PEER and kind in (2, 5), 'Wrong DHCP server source or message')
        require(udp[:4] == b'\x00\x43\x00\x44', 'Wrong DHCP server ports')
        require(opts.get(54) == SERVER and bootp[16:20] == ADDRESS and ip[12:16] == SERVER, 'Wrong DHCP server or offered address')
        require(opts.get(1) == bytes([255, 255, 255, 0]) and opts.get(3) == SERVER, 'Wrong DHCP subnet mask or router')
        lease = int.from_bytes(opts.get(51, b''), 'big')
        t1 = int.from_bytes(opts.get(58, b''), 'big')
        t2 = int.from_bytes(opts.get(59, b''), 'big')
        require(len(opts.get(51, b'')) == 4 and 0 < t1 < t2 < lease, 'Invalid DHCP lease timers')
        broadcast = bootp[10] & 128 and bootp[12:16] == b'\0' * 4
        require(frame[:6] == (b'\xff' * 6 if broadcast else guest), 'Wrong DHCP Ethernet destination')
        require(ip[16:20] == (BROADCAST if broadcast else ADDRESS), 'Wrong DHCP IPv4 destination')
    return kind, bootp[4:8], bootp[12:16], opts


def lease_check(messages, no_lease):
    kinds = [entry[0] for entry in messages]
    if no_lease:
        require(1 in kinds and not any(kind in (2, 5) for kind in kinds), 'Expected unanswered DHCPDISCOVER')
        print(f'No lease control passed: DHCP messages {kinds}')
        return
    require(kinds[:4] == [1, 2, 3, 5], f'Missing DHCP DISCOVER/OFFER/REQUEST/ACK: {kinds}')
    require(messages[1][1] == messages[0][1] and messages[3][1] == messages[2][1], 'DHCP reply does not echo its request transaction')
    require(messages[2][3].get(50) == ADDRESS and messages[2][3].get(54) == SERVER, 'Client selected wrong DHCP address/server')
    renewals = 0
    last_ack = messages[3]
    for index, entry in enumerate(messages[4:], 4):
        if entry[0] == 3 and entry[2] == ADDRESS:
            require(50 not in entry[3] and 54 not in entry[3], 'Renewal includes selecting-only options')
            require(index + 1 < len(messages) and messages[index + 1][:2] == (5, entry[1]), 'Missing renewal ACK')
            elapsed = entry[4] - last_ack[4]
            require(int.from_bytes(last_ack[3][58], 'big') * 1000000 <= elapsed < int.from_bytes(last_ack[3][51], 'big') * 1000000, 'Windows renewal outside T1/lease interval')
            last_ack = messages[index + 1]
            renewals += 1
    require(renewals > 0, 'Missing Windows DHCP renewal')
    print(f'DHCP passed: DISCOVER/OFFER/REQUEST/ACK, {renewals} renewal ACK, Guest MAC and RFC 2131/2132 options')


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument('capture', type=Path)
    parser.add_argument('--no-lease', action='store_true')
    args = parser.parse_args()
    selected = bytearray()
    messages = []
    try:
        data = args.capture.read_bytes()
        require(len(data) >= 24 and struct.unpack_from('<IHHIIII', data) == (0xa1b2c3d4, 2, 4, 0, 0, 1514, 1), 'Expected classic Ethernet pcap')
        selected.extend(data[:24])
        offset = 24
        previous = -1
        while offset < len(data):
            require(offset + 16 <= len(data), 'Truncated packet header')
            seconds, micros, size, original = struct.unpack_from('<IIII', data, offset)
            end = offset + 16 + size
            now = seconds * 1000000 + micros
            require(micros < 1000000 and now >= previous, 'Invalid packet time')
            previous = now
            require(size == original and end <= len(data) and 14 <= size <= 1514, 'Invalid packet size')
            frame = data[offset + 16:end]
            message = dhcp(frame, GUEST)
            if message is not None:
                messages.append((*message, now))
            kind = frame[12:14]
            keep = kind == b'\x08\x06' and len(frame) >= 42 and frame[38:42] == SERVER
            keep |= kind == b'\x08\x06' and len(frame) >= 42 and frame[20:22] == b'\x00\x02'
            keep |= kind == b'\x08\x00' and len(frame) >= 34 and frame[23] == 1
            if keep:
                selected.extend(data[offset:end])
            offset = end
        lease_check(messages, args.no_lease)
        if not args.no_lease:
            filtered = args.capture.with_suffix('.icmp.pcap')
            filtered.write_bytes(selected)
            module.check(filtered, module.mac('24:6f:28:00:00:01'), GUEST, 4)
    except (ValueError, OSError, struct.error) as error:
        parser.exit(1, f'Windows pcap failed: {error}\n')


if __name__ == '__main__':
    main()
