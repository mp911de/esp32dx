import argparse
import ipaddress
import struct
from pathlib import Path


def require(condition, message):
    if not condition:
        raise ValueError(message)


def checksum(data):
    data += b'\0' * (len(data) % 2)
    total = sum(struct.unpack('!' + 'H' * (len(data) // 2), data))
    while total >> 16:
        total = (total & 65535) + (total >> 16)
    return (~total) & 65535


def mac(text):
    value = bytes.fromhex(text.replace(':', ''))
    require(len(value) == 6, 'MAC must have six octets')
    return value


def check(path, base, expected, count):
    guest = bytearray(base)
    guest[0] = (guest[0] | 2) & 254
    if guest[0] == base[0]:
        guest[5] ^= 1
    guest = bytes(guest) if expected is None else expected
    require(guest != base and guest[0] & 3 == 2, 'Guest MAC rule violated')
    peer = bytes.fromhex('020000000202')
    address = ipaddress.IPv4Address('10.0.2.15').packed
    gateway = ipaddress.IPv4Address('10.0.2.2').packed
    remote = ipaddress.IPv4Address('1.1.1.1').packed
    data = path.read_bytes()
    require(len(data) >= 24, 'Missing pcap header')
    require(struct.unpack_from('<IHHIIII', data) == (0xa1b2c3d4, 2, 4, 0, 0, 1514, 1), 'Expected classic Ethernet pcap')
    offset = 24
    previous = -1
    requests = {}
    replies = set()
    arp_request = arp_reply = False
    frames = 0
    while offset < len(data):
        require(offset + 16 <= len(data), 'Truncated packet header')
        seconds, micros, size, original = struct.unpack_from('<IIII', data, offset)
        offset += 16
        require(size == original and 14 <= size <= 1514 and offset + size <= len(data), 'Invalid frame length')
        now = seconds * 1000000 + micros
        require(micros < 1000000 and now >= previous, 'Invalid packet time')
        previous = now
        frame = data[offset:offset + size]
        offset += size
        frames += 1
        dst, src, kind = frame[:6], frame[6:12], frame[12:14]
        require(src in (guest, peer), 'Unexpected source MAC ' + src.hex(':'))
        if kind == b'\x08\x06':
            require(len(frame) >= 42, 'Short ARP')
            arp = frame[14:42]
            require(arp[:6] == b'\x00\x01\x08\x00\x06\x04', 'Invalid Ethernet/IPv4 ARP')
            op = struct.unpack_from('!H', arp, 6)[0]
            if op == 1 and arp[14:18] == address and arp[24:28] == gateway:
                require(src == guest and dst == b'\xff' * 6 and arp[8:14] == guest, 'Wrong gateway ARP request')
                arp_request = True
            elif op == 2:
                require(src == peer and dst == guest and arp[8:14] == peer and arp[14:18] == gateway and arp[18:24] == guest and arp[24:28] == address, 'Wrong gateway ARP reply')
                arp_reply = True
            continue
        require(kind == b'\x08\x00' and len(frame) >= 42, 'Unexpected non-IP frame')
        ip = frame[14:]
        ihl = (ip[0] & 15) * 4
        total = struct.unpack_from('!H', ip, 2)[0]
        require(ip[0] >> 4 == 4 and 20 <= ihl <= total <= len(ip), 'Invalid IPv4 length')
        require(checksum(ip[:ihl]) == 0, 'Invalid IP checksum')
        require(struct.unpack_from('!H', ip, 6)[0] & 0x3fff == 0 and ip[9] == 1, 'Expected unfragmented ICMP')
        icmp = ip[ihl:total]
        require(len(icmp) == 8 + 32, 'Expected 32-byte echo payload')
        require(checksum(icmp) == 0 and icmp[1] == 0, 'Invalid ICMP checksum/code')
        key = icmp[4:8]
        if icmp[0] == 8:
            require(src == guest and dst == peer and ip[12:16] == address and ip[16:20] == remote and ip[8] > 1, 'Wrong routed echo request')
            require(key not in requests, 'Duplicate echo request')
            requests[key] = (icmp[8:], now)
        elif icmp[0] == 0:
            require(src == peer and dst == guest and ip[12:16] == remote and ip[16:20] == address and ip[8] == 63, 'Wrong routed echo reply or TTL')
            require(key in requests and key not in replies and requests[key][0] == icmp[8:] and now > requests[key][1], 'Reply does not match request')
            replies.add(key)
        else:
            raise ValueError('Unexpected ICMP type')
    require(arp_request and arp_reply, 'Missing gateway ARP exchange')
    require(len(requests) == count and len(replies) == count, f'Expected {count} echo pairs, found {len(requests)}/{len(replies)}')
    print(f'pcap passed: {frames} frames, {len(replies)} routed echo pairs, Guest MAC {guest.hex(":")}')


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument('capture', type=Path)
    parser.add_argument('--base-mac', type=mac, default=mac('24:6f:28:00:00:01'))
    parser.add_argument('--count', type=int, default=3)
    args = parser.parse_args()
    try:
        check(args.capture, args.base_mac, None, args.count)
    except (ValueError, OSError, struct.error) as error:
        parser.exit(1, f'pcap failed: {error}\n')


if __name__ == '__main__':
    main()
