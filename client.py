"""Client for the oottools in-game server (TCP 7331).

Usage:
  python client.py status
  python client.py pad
  python client.py read 0x80488000 64        (absolute address)
  python client.py readm 0x4C7E740 8         (offset into main)
  python client.py tas path/to/script.txt    (load and play)
  python client.py stop
"""
import socket
import struct
import sys

PORT = 7331
CMD = {'ping': 1, 'read': 2, 'write': 3, 'status': 4, 'tas_load': 5, 'tas_play': 6, 'tas_stop': 7, 'pad': 8}
RESULT = {0: 'ok', 1: 'bad command', 2: 'bad args', 3: 'bad address'}
TAS_STATES = {0: 'idle', 1: 'loaded', 2: 'playing'}


class Game:
    def __init__(self, host='127.0.0.1', port=PORT, timeout=5.0):
        self.s = socket.create_connection((host, port), timeout=timeout)

    def close(self):
        self.s.close()

    def _recv(self, n):
        b = b''
        while len(b) < n:
            c = self.s.recv(n - len(b))
            if not c:
                raise ConnectionError('server closed the connection')
            b += c
        return b

    def call(self, cmd, payload=b''):
        self.s.sendall(struct.pack('<IB', len(payload) + 1, CMD[cmd]) + payload)
        n, = struct.unpack('<I', self._recv(4))
        body = self._recv(n)
        if body[0] != 0:
            raise RuntimeError('%s: %s' % (cmd, RESULT.get(body[0], body[0])))
        return body[1:]

    def ping(self):
        return self.call('ping').decode()

    def status(self):
        v = struct.unpack('<6Q4I', self.call('status'))
        keys = ('main_base', 'main_size', 'heap_base', 'heap_size', 'frames', 'polls',
                'tas_state', 'tas_frame', 'tas_length', 'layout_ok')
        return dict(zip(keys, v))

    def read(self, addr, size):
        out = b''
        while size > 0:
            n = min(size, 0x10000)
            out += self.call('read', struct.pack('<QI', addr, n))
            addr += n
            size -= n
        return out

    def write(self, addr, data):
        self.call('write', struct.pack('<Q', addr) + data)

    def main_base(self):
        return self.status()['main_base']

    def tas_load(self, text):
        return struct.unpack('<i', self.call('tas_load', text.encode()))[0]

    def tas_play(self):
        self.call('tas_play')

    def tas_stop(self):
        self.call('tas_stop')

    def pad(self):
        b = self.call('pad')
        return [struct.unpack_from('<qQ4i2I', b, i) for i in range(0, len(b), 0x28)]


def main(argv):
    g = Game()
    cmd = argv[1] if len(argv) > 1 else 'status'
    if cmd == 'ping':
        print(g.ping())
    elif cmd == 'status':
        s = g.status()
        for k, v in s.items():
            if k == 'tas_state':
                v = TAS_STATES.get(v, v)
            print('%-11s %s' % (k, hex(v) if k.endswith(('base', 'size')) else v))
    elif cmd == 'pad':
        for st in g.pad():
            print('sampling %d buttons %#x L(%d,%d) R(%d,%d) attr %#x' % st[:7])
    elif cmd in ('read', 'readm'):
        addr = int(argv[2], 0) + (g.main_base() if cmd == 'readm' else 0)
        data = g.read(addr, int(argv[3], 0) if len(argv) > 3 else 64)
        for i in range(0, len(data), 16):
            print('%x: %s' % (addr + i, data[i:i + 16].hex(' ')))
    elif cmd == 'tas':
        n = g.tas_load(open(argv[2]).read())
        print('loaded %d lines' % n)
        g.tas_play()
        print('playing')
    elif cmd == 'stop':
        g.tas_stop()
    else:
        print(__doc__)
    g.close()


if __name__ == '__main__':
    main(sys.argv)
