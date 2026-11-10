"""Global hotkeys for the oottools mod: work while the emulator (or any window) has focus.

python hotkeys.py            window with the bindings; click Rebind and press the new key (Esc cancels, Delete unbinds)
python hotkeys.py --list     print the actions and bindings

Keys are read with a low-level Windows keyboard hook, so no window needs focus. A bound key is swallowed (the emulator
does not see it) unless "Pass keys to the game" is ticked. Holding a key does not repeat the action, except for the
step actions. Bindings and saved positions live in hotkeys.json next to this script.
Numpad keys need NumLock on (with it off Windows reports them as arrows / Home / End ...).
"""
import ctypes
import json
import os
import queue
import sys
import threading
import time
from ctypes import wintypes

sys.path.insert(0, os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
from client import Game

HERE = os.path.dirname(os.path.abspath(__file__))
CONFIG = os.path.join(HERE, 'hotkeys.json')

ACTIONS = [
    ('pause', 'Pause / unpause'),
    ('step', 'Advance 1 frame (pauses first)'),
    ('step_n', 'Advance N frames'),
    ('tas_play', 'Play the TAS file'),
    ('tas_stop', 'Stop the TAS'),
    ('tas_reload', 'Pause, reload TAS file, play'),
    ('rec_toggle', 'Start / stop recording input to a file'),
    ('save_pos_1', 'Save position 1'), ('load_pos_1', 'Load position 1'),
    ('save_pos_2', 'Save position 2'), ('load_pos_2', 'Load position 2'),
    ('save_pos_3', 'Save position 3'), ('load_pos_3', 'Load position 3'),
    ('save_pos_4', 'Save position 4'), ('load_pos_4', 'Load position 4'),
    ('refill', 'Refill health'),
    ('menu', 'Open / close the mod menu'),
    ('freecam', 'Freecam on / off'),
    ('hover', 'Hover toggle'),
    ('hold_height', 'Hold height toggle'),
    ('no_void', 'No void-out toggle'),
    ('where', 'Log Link position'),
]
STEP_ACTIONS = {'step', 'step_n'}

DEFAULTS = {
    'bindings': {
        'pause': 'Numpad0', 'step': 'Decimal', 'step_n': 'Add', 'tas_play': 'Multiply', 'tas_stop': 'Subtract',
        'tas_reload': 'ctrl+Multiply', 'rec_toggle': 'Divide', 'refill': 'Numpad5', 'menu': 'Numpad9', 'where': 'Numpad7',
        'load_pos_1': 'Numpad1', 'load_pos_2': 'Numpad2', 'load_pos_3': 'Numpad3', 'load_pos_4': 'Numpad4',
        'save_pos_1': 'ctrl+Numpad1', 'save_pos_2': 'ctrl+Numpad2', 'save_pos_3': 'ctrl+Numpad3', 'save_pos_4': 'ctrl+Numpad4',
    },
    'pass_through': False,
    'step_n': 10,
    'tas_file': '',
    'rec_dir': HERE,
    'positions': {},
}

# Virtual-key names
VK = {**{chr(c): c for c in range(0x30, 0x3A)}, **{chr(c): c for c in range(0x41, 0x5B)},
      **{'F%d' % i: 0x6F + i for i in range(1, 25)}, **{'Numpad%d' % i: 0x60 + i for i in range(10)},
      'Multiply': 0x6A, 'Add': 0x6B, 'Subtract': 0x6D, 'Decimal': 0x6E, 'Divide': 0x6F,
      'Backspace': 0x08, 'Tab': 0x09, 'Enter': 0x0D, 'Pause': 0x13, 'CapsLock': 0x14, 'Esc': 0x1B, 'Space': 0x20,
      'PageUp': 0x21, 'PageDown': 0x22, 'End': 0x23, 'Home': 0x24, 'Left': 0x25, 'Up': 0x26, 'Right': 0x27,
      'Down': 0x28, 'Insert': 0x2D, 'Delete': 0x2E, 'ScrollLock': 0x91,
      ';': 0xBA, '=': 0xBB, ',': 0xBC, '-': 0xBD, '.': 0xBE, '/': 0xBF, '`': 0xC0, '[': 0xDB, '\\': 0xDC, ']': 0xDD,
      "'": 0xDE}
VK_NAME = {v: k for k, v in VK.items()}
MODS = {0x10: 'shift', 0xA0: 'shift', 0xA1: 'shift', 0x11: 'ctrl', 0xA2: 'ctrl', 0xA3: 'ctrl',
        0x12: 'alt', 0xA4: 'alt', 0xA5: 'alt'}
MOD_ORDER = ('ctrl', 'alt', 'shift')


def load_config():
    cfg = json.loads(json.dumps(DEFAULTS))
    try:
        cfg.update(json.load(open(CONFIG, encoding='utf8')))
    except (OSError, ValueError):
        pass
    return cfg


def save_config(cfg):
    json.dump(cfg, open(CONFIG, 'w', encoding='utf8'), indent=1)


def combo_name(vk, mods):
    return '+'.join([m for m in MOD_ORDER if m in mods] + [VK_NAME.get(vk, 'VK%02X' % vk)])


# Low-level keyboard hook
WH_KEYBOARD_LL, WM_KEYDOWN, WM_KEYUP, WM_SYSKEYDOWN, WM_SYSKEYUP = 13, 0x100, 0x101, 0x104, 0x105
LRESULT = ctypes.c_ssize_t


class KBDLLHOOKSTRUCT(ctypes.Structure):
    _fields_ = [('vkCode', wintypes.DWORD), ('scanCode', wintypes.DWORD), ('flags', wintypes.DWORD),
                ('time', wintypes.DWORD), ('dwExtraInfo', ctypes.c_size_t)]


HOOKPROC = ctypes.WINFUNCTYPE(LRESULT, ctypes.c_int, wintypes.WPARAM, wintypes.LPARAM)
user32 = ctypes.WinDLL('user32', use_last_error=True)
kernel32 = ctypes.WinDLL('kernel32', use_last_error=True)
user32.SetWindowsHookExW.argtypes = (ctypes.c_int, HOOKPROC, wintypes.HINSTANCE, wintypes.DWORD)
user32.SetWindowsHookExW.restype = wintypes.HHOOK
user32.CallNextHookEx.argtypes = (wintypes.HHOOK, ctypes.c_int, wintypes.WPARAM, wintypes.LPARAM)
user32.CallNextHookEx.restype = LRESULT
user32.UnhookWindowsHookEx.argtypes = (wintypes.HHOOK,)
user32.GetMessageW.argtypes = (ctypes.POINTER(wintypes.MSG), wintypes.HWND, wintypes.UINT, wintypes.UINT)
user32.PostThreadMessageW.argtypes = (wintypes.DWORD, wintypes.UINT, wintypes.WPARAM, wintypes.LPARAM)
kernel32.GetModuleHandleW.restype = wintypes.HMODULE


class KeyHook(threading.Thread):
    """Calls on_key(combo, repeat) for every key press (from the hook thread; must return fast).
    on_key returns True to swallow the key."""

    def __init__(self, on_key):
        super().__init__(daemon=True)
        self.on_key = on_key
        self.down = set()
        self.swallowed = set()
        self.thread_id = None
        self.proc = HOOKPROC(self._proc)

    def _proc(self, code, wparam, lparam):
        if code == 0:
            k = ctypes.cast(lparam, ctypes.POINTER(KBDLLHOOKSTRUCT)).contents
            vk = k.vkCode
            if wparam in (WM_KEYDOWN, WM_SYSKEYDOWN):
                repeat = vk in self.down
                self.down.add(vk)
                if vk not in MODS:
                    mods = {MODS[d] for d in self.down if d in MODS}
                    try:
                        if self.on_key(combo_name(vk, mods), repeat):
                            self.swallowed.add(vk)
                            return 1
                    except Exception:
                        pass
            elif wparam in (WM_KEYUP, WM_SYSKEYUP):
                self.down.discard(vk)
                if vk in self.swallowed:
                    self.swallowed.discard(vk)
                    return 1
        return user32.CallNextHookEx(None, code, wparam, lparam)

    def run(self):
        self.thread_id = kernel32.GetCurrentThreadId()
        hook = user32.SetWindowsHookExW(WH_KEYBOARD_LL, self.proc, kernel32.GetModuleHandleW(None), 0)
        if not hook:
            raise ctypes.WinError(ctypes.get_last_error())
        msg = wintypes.MSG()
        while user32.GetMessageW(ctypes.byref(msg), None, 0, 0) > 0:
            pass
        user32.UnhookWindowsHookEx(hook)

    def stop(self):
        if self.thread_id:
            user32.PostThreadMessageW(self.thread_id, 0x12, 0, 0)  # WM_QUIT


class Runner(threading.Thread):
    """Runs actions against the mod server one at a time, reconnecting when the game restarts."""

    def __init__(self, cfg, log):
        super().__init__(daemon=True)
        self.cfg, self.log = cfg, log
        self.q = queue.Queue()
        self.g = None
        self.toggles = {'hover': False, 'hold_height': False, 'no_void': False}

    def game(self):
        if self.g is None:
            self.g = Game(timeout=3.0)
        return self.g

    def run(self):
        while True:
            action = self.q.get()
            if self.q.qsize() > 20:  # drop a backlog of held step keys
                continue
            for attempt in range(2):
                try:
                    msg = self.do(action)
                    if msg:
                        self.log(msg)
                    break
                except (OSError, ConnectionError) as e:
                    self.g = None
                    if attempt:
                        self.log('%s: no connection to the mod (%s)' % (action, e))
                except Exception as e:
                    self.log('%s: %s' % (action, e))
                    break

    def teleport(self, g, pos):
        try:
            g.teleport(*pos)
            return
        except RuntimeError:
            pass
        # Physics records are scanned only while the game runs: unpause briefly if needed.
        paused = g.pause(None)
        if paused:
            g.pause(False)
        try:
            g.physics(True)
            end = time.time() + 3
            while time.time() < end and g.physics(False) <= 0:
                time.sleep(0.05)
            g.teleport(*pos)
        finally:
            if paused:
                g.pause(True)

    def do(self, a):
        g, cfg = self.game(), self.cfg
        if a == 'pause':
            return 'paused' if g.pause(not g.pause(None)) else 'running'
        if a in STEP_ACTIONS:
            if not g.pause(None):
                g.pause(True)
            g.step(1 if a == 'step' else int(cfg.get('step_n', 10)))
            return None
        if a in ('tas_play', 'tas_reload'):
            path = cfg.get('tas_file')
            if not path or not os.path.isfile(path):
                return 'no TAS file set (pick one in the window)'
            if a == 'tas_reload':
                g.tas_stop()
            n = g.tas_load(open(path, encoding='utf8').read())
            if n < 0:
                return 'TAS file did not parse'
            g.tas_play()
            if a == 'tas_reload' and g.pause(None):
                g.pause(False)
            return 'playing %s (%d lines)' % (os.path.basename(path), n)
        if a == 'tas_stop':
            g.tas_stop()
            return 'TAS stopped'
        if a == 'rec_toggle':
            if not getattr(self, 'recording', False):
                g.rec_start()
                self.recording = True
                return 'recording input'
            text = g.rec_stop()
            self.recording = False
            out = os.path.join(cfg.get('rec_dir') or HERE, time.strftime('rec_%Y%m%d_%H%M%S.txt'))
            open(out, 'w', newline='\n').write(text)
            return 'saved %s (%d lines)' % (out, len(text.splitlines()))
        if a.startswith('save_pos_'):
            li = g.link()
            if not li['valid']:
                return 'Link not found'
            cfg['positions'][a[-1]] = [round(v, 4) for v in li['pos']]
            save_config(cfg)
            return 'position %s = %.2f %.2f %.2f' % ((a[-1],) + tuple(li['pos']))
        if a.startswith('load_pos_'):
            pos = cfg['positions'].get(a[-1])
            if not pos:
                return 'position %s is empty' % a[-1]
            self.teleport(g, pos)
            return 'teleported to %s' % a[-1]
        if a == 'refill':
            hp, mx = g.health(True)
            return 'health %d/%d' % (hp, mx)
        if a == 'menu':
            g.menu()
            return None
        if a == 'freecam':
            on = not g.freecam(3)['active']
            g.freecam(1 if on else 0)
            return 'freecam ' + ('on' if on else 'off')
        if a in self.toggles:
            self.toggles[a] = not self.toggles[a]
            g.toggle({'hover': 0, 'hold_height': 1, 'no_void': 2}[a], self.toggles[a])
            return '%s %s' % (a, 'on' if self.toggles[a] else 'off')
        if a == 'where':
            li = g.link()
            return 'Link %.3f %.3f %.3f' % tuple(li['pos']) if li['valid'] else 'Link not found'
        return 'unknown action ' + a


def run_gui(cfg):
    import tkinter as tk
    from tkinter import filedialog, ttk

    ui = queue.Queue()
    log = lambda m: ui.put(('log', m))
    runner = Runner(cfg, log)
    runner.start()
    capture = {'action': None}

    def on_key(combo, repeat):
        if capture['action']:
            ui.put(('captured', combo))
            return True
        for action, key in cfg['bindings'].items():
            if key == combo:
                if repeat and action not in STEP_ACTIONS:
                    return not cfg.get('pass_through')
                runner.q.put(action)
                return not cfg.get('pass_through')
        return False

    hook = KeyHook(on_key)
    hook.start()

    root = tk.Tk()
    root.title('oottools hotkeys')
    root.geometry('560x720')
    top = ttk.Frame(root); top.pack(fill='x', padx=8, pady=6)
    tas_var = tk.StringVar(value=cfg.get('tas_file') or '(no TAS file)')
    ttk.Label(top, text='TAS:').pack(side='left')
    ttk.Label(top, textvariable=tas_var, width=48).pack(side='left', padx=4)

    def pick_tas():
        p = filedialog.askopenfilename(filetypes=[('TAS script', '*.txt'), ('All', '*.*')])
        if p:
            cfg['tas_file'] = p; tas_var.set(p); save_config(cfg)
    ttk.Button(top, text='Pick…', command=pick_tas).pack(side='left')

    opts = ttk.Frame(root); opts.pack(fill='x', padx=8)
    pass_var = tk.BooleanVar(value=cfg.get('pass_through', False))

    def set_pass():
        cfg['pass_through'] = pass_var.get(); save_config(cfg)
    ttk.Checkbutton(opts, text='Pass keys to the game', variable=pass_var, command=set_pass).pack(side='left')
    ttk.Label(opts, text='   N frames:').pack(side='left')
    n_var = tk.StringVar(value=str(cfg.get('step_n', 10)))

    def set_n(*_):
        try:
            cfg['step_n'] = max(1, int(n_var.get())); save_config(cfg)
        except ValueError:
            pass
    n_var.trace_add('write', set_n)
    ttk.Spinbox(opts, from_=1, to=600, textvariable=n_var, width=5).pack(side='left')

    tv = ttk.Treeview(root, columns=('action', 'key'), show='headings', height=len(ACTIONS))
    tv.heading('action', text='Action'); tv.heading('key', text='Key')
    tv.column('action', width=330); tv.column('key', width=160)
    tv.pack(fill='x', padx=8, pady=6)

    def fill():
        tv.delete(*tv.get_children())
        for a, label in ACTIONS:
            tv.insert('', 'end', iid=a, values=(label, cfg['bindings'].get(a, '')))
    fill()

    btns = ttk.Frame(root); btns.pack(fill='x', padx=8)
    status = tk.StringVar(value='Select an action, then Rebind (or double-click a row to run it)')

    def rebind():
        sel = tv.selection()
        if not sel:
            return
        capture['action'] = sel[0]
        status.set('Press the new key for "%s" (Esc cancels, Delete unbinds)' % dict(ACTIONS)[sel[0]])
    ttk.Button(btns, text='Rebind', command=rebind).pack(side='left')
    ttk.Button(btns, text='Run', command=lambda: [runner.q.put(a) for a in tv.selection()]).pack(side='left', padx=4)
    tv.bind('<Double-1>', lambda e: [runner.q.put(a) for a in tv.selection()])
    ttk.Label(root, textvariable=status, foreground='#555').pack(fill='x', padx=8, pady=4)
    logbox = tk.Text(root, height=12, state='disabled')
    logbox.pack(fill='both', expand=True, padx=8, pady=(0, 8))

    def pump():
        while not ui.empty():
            kind, v = ui.get()
            if kind == 'log':
                logbox.config(state='normal')
                logbox.insert('end', time.strftime('%H:%M:%S ') + v + '\n'); logbox.see('end')
                logbox.config(state='disabled')
            elif kind == 'captured' and capture['action']:
                a, capture['action'] = capture['action'], None
                if v == 'Esc':
                    status.set('Rebind cancelled')
                elif v == 'Delete':
                    cfg['bindings'].pop(a, None); status.set('%s unbound' % a)
                else:
                    for other, key in list(cfg['bindings'].items()):
                        if key == v and other != a:
                            del cfg['bindings'][other]
                            log('%s was on %s, now unbound' % (other, v))
                    cfg['bindings'][a] = v; status.set('%s = %s' % (a, v))
                save_config(cfg); fill()
        root.after(30, pump)
    pump()

    def close():
        hook.stop(); root.destroy()
    root.protocol('WM_DELETE_WINDOW', close)
    log('hook active: keys work while the emulator has focus')
    root.mainloop()


def main():
    cfg = load_config()
    if '--list' in sys.argv:
        for a, label in ACTIONS:
            print('%-12s %-14s %s' % (a, cfg['bindings'].get(a, '-'), label))
        return
    if not os.path.exists(CONFIG):
        save_config(cfg)
    run_gui(cfg)


if __name__ == '__main__':
    main()
