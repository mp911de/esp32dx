import importlib.util
import struct
import sys
from pathlib import Path

sys.dont_write_bytecode = True
spec = importlib.util.spec_from_file_location('net_check', Path(__file__).parents[1] / 'tools/net-check-pcap.py')
module = importlib.util.module_from_spec(spec)
spec.loader.exec_module(module)
require = module.require
GUEST = bytes([10, 0, 2, 15])
GATEWAY = bytes([10, 0, 2, 2])
PORT = 8080
FIN, SYN, RST, ACK = 1, 2, 4, 16


def segments(path):
    data = path.read_bytes()
    offset = 24
    while offset < len(data):
        size = struct.unpack_from('<I', data, offset + 8)[0]
        frame = data[offset + 16:offset + 16 + size]
        offset += 16 + size
        if frame[12:14] != b'\x08\x00' or frame[23] != 6:
            continue
        ip = frame[14:]
        ihl = (ip[0] & 15) * 4
        total = int.from_bytes(ip[2:4], 'big')
        require(ihl == 20 and total <= len(ip) and module.checksum(ip[:20]) == 0, 'Invalid TCP IPv4 header')
        tcp = ip[20:total]
        pseudo = ip[12:20] + b'\x00\x06' + len(tcp).to_bytes(2, 'big')
        require(module.checksum(pseudo + tcp) == 0, 'Invalid TCP checksum')
        header = (tcp[12] >> 4) * 4
        source, target, seq, ack = struct.unpack_from('!HHII', tcp)
        yield {'from_guest': ip[12:16] == GUEST, 'src': ip[12:16], 'dst': ip[16:20], 'sport': source, 'dport': target,
               'seq': seq, 'ack': ack, 'flags': tcp[13], 'window': int.from_bytes(tcp[14:16], 'big'),
               'options': tcp[20:header], 'data': tcp[header:]}


def mss(options):
    require(options == b'' or (len(options) == 4 and options[:2] == b'\x02\x04'), 'Unexpected TCP options: ' + options.hex())
    return int.from_bytes(options[2:4], 'big') if options else 536


class Side:
    def __init__(self, segment):
        self.next = segment['seq'] + 1
        self.mss = mss(segment['options'])
        self.window = segment['window']
        self.stream = bytearray()
        self.fin = False
        self.done = False


def check(path):
    connections = {}
    finished = []
    for s in segments(path):
        guest_port = s['sport'] if s['from_guest'] else s['dport']
        require({s['src'], s['dst']} == {GUEST, GATEWAY}, 'TCP outside the Guest and the gateway')
        if s['from_guest'] and s['dport'] != PORT:
            continue
        if not s['from_guest'] and s['sport'] != PORT:
            continue
        c = connections.get(guest_port)
        flags = s['flags']
        if c is None:
            require(s['from_guest'] and flags == SYN, 'Connection does not start with a Guest SYN')
            connections[guest_port] = {'guest': Side(s), 'peer': None}
            continue
        mine = c['guest'] if s['from_guest'] else c['peer']
        theirs = c['peer'] if s['from_guest'] else c['guest']
        if flags & SYN:
            if s['from_guest']:
                require(flags == SYN and s['seq'] + 1 == c['guest'].next, 'Changed Guest SYN')
                continue
            require(flags == SYN | ACK and s['ack'] == c['guest'].next, 'SYN-ACK does not acknowledge the SYN')
            if c['peer'] is None:
                c['peer'] = Side(s)
            require(s['seq'] + 1 == c['peer'].next, 'Changed SYN-ACK')
            continue
        require(c['peer'] is not None, 'Segment before the SYN-ACK')
        require(flags & ACK, 'Segment without ACK')
        if flags & RST:
            require(s['seq'] == mine.next, 'RST outside the window')
            connections.pop(guest_port)
            continue
        require((theirs.next - s['ack']) % 2 ** 32 <= len(theirs.stream) + 1, 'Acknowledgement beyond sent data')
        if theirs.fin and s['ack'] == theirs.next:
            theirs.done = True
        mine.window = s['window']
        data = s['data']
        if s['seq'] != mine.next:
            require((mine.next - s['seq']) % 2 ** 32 <= len(mine.stream) + 1, 'Sequence gap')
            continue
        require(len(data) <= theirs.mss, 'Segment larger than the receiver MSS')
        require(len(data) <= theirs.window, 'Segment beyond the receiver window')
        require(not mine.fin or not data, 'Data after FIN')
        mine.stream += data
        mine.next = (mine.next + len(data) + (1 if flags & FIN else 0)) % 2 ** 32
        if flags & FIN:
            mine.fin = True
        if c['guest'].done and c['peer'].done:
            finished.append(c)
            connections.pop(guest_port)
    require(not connections, 'A connection was not closed')
    return finished


def main():
    finished = check(Path(sys.argv[1]))
    for c in finished:
        request = bytes(c['guest'].stream)
        response = bytes(c['peer'].stream)
        print('TCP', request.split(b'\r\n', 1)[0].decode('latin-1'), '->', response.split(b'\r\n', 1)[0].decode('latin-1'),
              'mss', c['guest'].mss, 'window', c['guest'].window, 'bytes', len(request), len(response))
    print('TCP connections closed in order:', len(finished))


if __name__ == '__main__':
    main()
