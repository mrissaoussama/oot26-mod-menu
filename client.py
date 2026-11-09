"""Client for the oottools in-game server (TCP 7331).

Usage:
  python client.py status
  python client.py pad
  python client.py read 0x80488000 64        (absolute address)
  python client.py readm 0x4C7E740 8         (offset into main)
  python client.py tas path/to/script.txt    (load and play)
  python client.py stop
  python client.py link | overlay | menu
  python client.py play sd:/oottools/tas/rec1.txt
  python client.py rec out.txt               (record real input until Enter)
  python client.py tp X Y Z | physics [rescan] | health [refill]
  python client.py freeze | unfreeze | advance [N] | pause [on|off]
"""
import socket
import struct
import sys

PORTS = range(7331, 7341)
CMD = {'ping': 1, 'read': 2, 'write': 3, 'status': 4, 'tas_load': 5, 'tas_play': 6, 'tas_stop': 7, 'pad': 8,
       'batch': 9, 'scan': 10, 'rec_start': 11, 'rec_stop': 12, 'play_file': 13, 'menu': 14, 'overlay': 15, 'link': 16,
       'teleport': 17, 'physics': 18, 'health': 19, 'pause': 20, 'step': 21, 'pattern_search': 22, 'air': 23, 'physics_list': 24, 'freecam': 25, 'spawn': 26, 'toggle': 27, 'tickwrite': 28, 'anchor_probe': 29, 'void_map': 30}
SCAN_KINDS = {'u32': 0, 'u64': 1, 'f32': 2, 'f64': 3}
RESULT = {0: 'ok', 1: 'bad command', 2: 'bad args', 3: 'bad address'}
TAS_STATES = {0: 'idle', 1: 'loaded', 2: 'playing'}


class Game:
    def __init__(self, host='127.0.0.1', port=None, timeout=5.0):
        """Connects to the first port that answers a ping (a stale socket from an earlier game
        run can hold 7331 without answering)."""
        last = None
        for p in ([port] if port else PORTS):
            try:
                self.s = socket.create_connection((host, p), timeout=1.5)
                self.s.settimeout(1.5)
                self.ping()
                self.s.settimeout(timeout)
                self.port = p
                return
            except (OSError, ConnectionError) as e:
                last = e
                try:
                    self.s.close()
                except Exception:
                    pass
        raise ConnectionError('no oottools server on ports %s: %s' % (list(PORTS), last))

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

    def batch(self, items):
        """items: list of (addr, size). Returns a list of bytes or None per item."""
        payload = struct.pack('<I', len(items)) + b''.join(struct.pack('<QI', a, n) for a, n in items)
        b = self.call('batch', payload)
        out, i = [], 0
        for _, n in items:
            ok = b[i]; i += 1
            out.append(b[i:i + n] if ok else None)
            if ok:
                i += n
        return out

    def scan(self, kind, lo, hi, align=None, max_results=0x2000, start=0, end=0):
        """Finds values in [lo, hi] (heap by default). kind: u32/u64/f32/f64."""
        k = SCAN_KINDS[kind]
        if kind == 'f32':
            lo, hi = (struct.unpack('<I', struct.pack('<f', v))[0] for v in (lo, hi))
        elif kind == 'f64':
            lo, hi = (struct.unpack('<Q', struct.pack('<d', v))[0] for v in (lo, hi))
        align = align or (8 if kind in ('u64', 'f64') else 4)
        b = self.call('scan', struct.pack('<BBHIQQQQ', k, align, 0, max_results, lo, hi, start, end))
        return list(struct.unpack('<%dQ' % (len(b) // 8), b))

    def rec_start(self):
        self.call('rec_start')

    def rec_stop(self):
        return self.call('rec_stop').decode()

    def play_file(self, path):
        return struct.unpack('<i', self.call('play_file', path.encode()))[0]

    def menu(self):
        self.call('menu')

    def overlay(self):
        v = struct.unpack('<8I', self.call('overlay'))
        return dict(zip(('state', 'fail_step', 'textures', 'format', 'width', 'height', 'scale', 'presents'), v))

    def link(self):
        b = self.call('link')
        valid, obj = struct.unpack_from('<?7xQ', b, 0)
        pos = struct.unpack_from('<3f', b, 16)
        vel = struct.unpack_from('<3f', b, 28)
        state = b[40]
        disp = struct.unpack_from('<3f', b, 44)
        return {'valid': valid, 'obj': obj, 'pos': pos, 'vel': vel, 'state': state, 'display': disp}

    def teleport(self, x, y, z):
        self.call('teleport', struct.pack('<3f', x, y, z))

    def physics(self, rescan=False):
        return struct.unpack('<i', self.call('physics', bytes([1 if rescan else 0])))[0]

    def health(self, refill=False):
        return struct.unpack('<2i', self.call('health', bytes([1 if refill else 0])))

    def pause(self, paused=None):
        return bool(self.call('pause', b'' if paused is None else bytes([1 if paused else 0]))[0])

    def step(self, frames=1):
        self.call('step', struct.pack('<I', frames))

    def pattern_search(self, pairs, mode='u8', stride=1, max_mismatch=8, align=4):
        """pairs: [(index, value)]. Finds heap bases where element[index] == value. mode: u8/bits/u32/u16."""
        m = {'u8': 0, 'bits': 1, 'u32': 2, 'u16': 3}[mode]
        payload = struct.pack('<5I', m, stride, max_mismatch, align, len(pairs)) + b''.join(struct.pack('<II', i, v) for i, v in pairs)
        b = self.call('pattern_search', payload)
        return [struct.unpack_from('<QI', b, i)[:2] for i in range(0, len(b), 16)]

    def air(self, air_jump=True, steer=True, launch=6.5, gravity=0.93, steer_speed=4.0):
        self.call('air', struct.pack('<BBHfff', air_jump, steer, 0, launch, gravity, steer_speed))

    def physics_list(self):
        b = self.call('physics_list')
        return list(struct.unpack('<%dQ' % (len(b) // 8), b))

    def freecam(self, op=3, move=None):
        """op 0 off, 1 on, 2 move (dx, dy, dz, yaw, pitch), 3 status."""
        payload = struct.pack('<B', op) + (struct.pack('<5f', *move) if op == 2 else b'')
        b = self.call('freecam', payload)
        active, link, calls, matches = struct.unpack_from('<BBxxII', b, 0)
        eye, fwd = struct.unpack_from('<3f', b, 12), struct.unpack_from('<3f', b, 24)
        cam = struct.unpack_from('<Q', b, 40)[0]
        return dict(active=active, link=link, calls=calls, matches=matches, eye=eye, fwd=fwd, camera=hex(cam))

    def spawn(self, name):
        """Spawns an actor 3 units in front of Link; returns the position."""
        return struct.unpack('<3f', self.call('spawn', name.encode()))

    def toggle(self, which, on):
        """which: 0 hover boots, 1 hold height, 2 no void-out."""
        self.call('toggle', struct.pack('<BB', which, on))

    def void_map_start(self, center, half=30.0, step=2.0, rays_per_frame=128):
        """Runs the game's 64-ray void probe at grid points around center (plane y = center[1])."""
        self.call('void_map', struct.pack('<B5fI', 0, center[0], center[1], center[2], half, step, rays_per_frame))

    def void_map_plane(self, origin, u, v, nu, nv, rays_per_frame=384):
        """Probe at origin + i*u + j*v (i < nu, j < nv, nu*nv <= 4096), e.g. a vertical slice; fetch with void_map_fetch."""
        self.call('void_map', struct.pack('<B9f3I', 6, *origin, *u, *v, nu, nv, rays_per_frame))

    def void_map_stop(self):
        self.call('void_map', b'')

    def void_map_fetch(self):
        """Returns (head, samples): head has status (0 idle, 1 running, 2 done), done, total, side, center, half,
        step; each sample is (pos, sideways, distance3d, hit) with sideways < 0 when no ray hit anything."""
        samples, head = [], None
        while True:
            b = self.call('void_map', struct.pack('<BI', 2, len(samples)))
            st, done, total, side, cx, cy, cz, half, step, count = struct.unpack_from('<4I5fI', b)
            head = {'status': st, 'done': done, 'total': total, 'side': side, 'center': (cx, cy, cz), 'half': half, 'step': step}
            for i in range(count):
                v = struct.unpack_from('<8f', b, 40 + 32 * i)
                samples.append((v[0:3], v[3], v[4], v[5:8]))
            if not count or len(samples) >= done: return head, samples

    def void_map_voxels(self):
        """Solid 1-unit cubes the void map's rays hit, as (x, y, z) cell corners."""
        out = []
        while True:
            b = self.call('void_map', struct.pack('<BI', 3, len(out)))
            total, count = struct.unpack_from('<II', b)
            out += [struct.unpack_from('<3h', b, 8 + 8 * i) for i in range(count)]
            if not count or len(out) >= total: return out

    def ground_test(self, points, rays_per_frame=256, progress=None):
        """Casts the void probe's ray straight down from 2 above each (x, y, z) on the game thread; returns the hit
        height for each point (None = no hit). progress(done, total) is called while it runs."""
        import math, time
        points = list(points)[:32768]
        for i in range(0, max(len(points), 1), 4096):
            chunk = points[i:i + 4096]
            self.call('void_map', struct.pack('<BIII', 4, i, rays_per_frame, 0) + b''.join(struct.pack('<3f', *q) for q in chunk))
        out = []
        while len(out) < len(points):
            b = self.call('void_map', struct.pack('<BI', 5, len(out)))
            total, done, count = struct.unpack_from('<III', b)
            out += [None if math.isnan(v) else v for v in struct.unpack_from('<%df' % count, b, 12)]
            if progress: progress(len(out), len(points))
            if not count: time.sleep(0.2)
        return out

    def tickwrite(self, entries):
        """entries: [(addr, u32 value, frames)], written on the game thread every game frame."""
        self.call('tickwrite', b''.join(struct.pack('<QII', a, v, n) for a, v, n in entries))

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
    elif cmd == 'link':
        print(g.link())
    elif cmd == 'pause':
        print('paused', g.pause(None if len(argv) < 3 else argv[2] in ('1', 'on')))
    elif cmd == 'freeze':
        print('paused', g.pause(True))
    elif cmd in ('unfreeze', 'unpause'):
        print('paused', g.pause(False))
    elif cmd in ('step', 'advance'):
        g.step(int(argv[2]) if len(argv) > 2 else 1)
    elif cmd == 'tp':
        g.teleport(*(float(v) for v in argv[2:5]))
    elif cmd == 'physics':
        print('records', g.physics(len(argv) > 2 and argv[2] == 'rescan'))
    elif cmd == 'health':
        print('hp, max', g.health(len(argv) > 2 and argv[2] == 'refill'))
    elif cmd == 'overlay':
        print(g.overlay())
    elif cmd == 'menu':
        g.menu()
    elif cmd == 'play':
        print('lines', g.play_file(argv[2]))
    elif cmd == 'rec':
        g.rec_start()
        input('recording, press Enter to stop ')
        text = g.rec_stop()
        open(argv[2], 'w', newline='\n').write(text)
        print('saved', argv[2], len(text.splitlines()), 'lines')
    else:
        print(__doc__)
    g.close()


if __name__ == '__main__':
    main(sys.argv)
