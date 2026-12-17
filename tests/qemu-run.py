#!/usr/bin/env python3
"""Boot SX-Linux in QEMU and drive it from the HMP monitor.

usage: tests/qemu-run.py STEPS...
  steps: wait:S  keys:TEXT  shot:NAME (PNG in $QDIR)  mouse:DX,DY  btn:N  raw:HMP-COMMAND  print:HMP-COMMAND (shows its answer)
environment:
  IMG=out/sx-linux.img   the card to boot (default), or
  KERNEL=out/LINUX       boot this kernel directly (APPEND = its command line)
  QDIR=work/qemu         screenshots, serial.log, the monitor socket
  QEMU_EXTRA="..."       more QEMU options, e.g. "-icount shift=7" to run
                         the CPU at about a 386SX's speed
  SERMOUSE=1             add the touchpad (a Microsoft mouse on COM2); QEMU
                         then sends mouse events to it, not to the PS/2 mouse
"""
import os, socket, subprocess, sys, time

D = os.environ.get('QDIR', 'work/qemu')
os.makedirs(D, exist_ok=True)
KERNEL = os.environ.get('KERNEL')
IMG = os.environ.get('IMG', 'out/sx-linux.img')
mon = D + '/mon.sock'
try:
    os.unlink(mon)
except OSError:
    pass
args = ['qemu-system-i386', '-m', '16', '-cpu', '486', '-vga', 'cirrus',
        '-display', 'none'] + (['-kernel', KERNEL,
        '-append', os.environ.get('APPEND', 'root=/dev/sda2 rw console=tty0 console=ttyS0')] if KERNEL else []) + [
        '-drive', 'file=%s,format=raw,if=ide' % IMG,
        '-netdev', 'user,id=n0,hostfwd=tcp::2222-:22,hostfwd=tcp::2323-:23',
        '-device', 'ne2k_isa,netdev=n0,iobase=0x300,irq=9',
        ] + (['-chardev', 'msmouse,id=ms0', '-device', 'isa-serial,chardev=ms0,index=1'] if os.environ.get('SERMOUSE') else []) + [
        '-serial', 'file:%s/serial.log' % D,
        '-monitor', 'unix:%s,server,nowait' % mon, '-no-reboot'] + \
       os.environ.get('QEMU_EXTRA', '').split()
q = subprocess.Popen(args)
for _ in range(50):
    if os.path.exists(mon):
        break
    time.sleep(0.1)
s = socket.socket(socket.AF_UNIX)
s.connect(mon)
s.settimeout(0.02)

def cmd(c, pause=0.15):
    s.sendall((c + '\n').encode())
    time.sleep(pause)
    out = b''
    try:
        while True:
            b = s.recv(65536)
            if not b:
                break
            out += b
    except socket.timeout:
        pass
    return out.decode(errors='replace')

KEYMAP = {' ': 'spc', '\n': 'ret', '-': 'minus', '.': 'dot', '/': 'slash',
          '_': 'shift-minus', '=': 'equal', ',': 'comma', ':': 'shift-semicolon',
          ';': 'semicolon', '|': 'shift-backslash', '"': 'shift-apostrophe',
          "'": 'apostrophe', '>': 'shift-dot', '<': 'shift-comma', '&': 'shift-7',
          '$': 'shift-4', '*': 'shift-8', '~': 'shift-grave_accent',
          '(': 'shift-9', ')': 'shift-0', '#': 'shift-3', '!': 'shift-1',
          '[': 'bracket_left', ']': 'bracket_right', '+': 'shift-equal'}

def keys(t):
    for ch in t:
        if ch.isupper():
            k = 'shift-' + ch.lower()
        else:
            k = KEYMAP.get(ch, ch)
        cmd('sendkey ' + k)

t0 = time.time()
for step in sys.argv[1:]:
    kind, _, val = step.partition(':')
    if kind == 'wait':
        time.sleep(float(val))
    elif kind == 'keys':
        keys(val.replace('\\n', '\n'))
    elif kind == 'shot':
        cmd('screendump %s/%s.ppm' % (D, val))
        time.sleep(0.5)
        subprocess.run(['python3', '-c', 'from PIL import Image; Image.open("%s/%s.ppm").save("%s/%s.png")' % (D, val, D, val)])
    elif kind == 'mouse':
        dx, dy = val.split(',')
        cmd('mouse_move %s %s' % (dx, dy), 0.02)
    elif kind == 'btn':
        cmd('mouse_button ' + val)
    elif kind == 'raw':
        cmd(val)
    elif kind == 'print':
        print(cmd(val, 0.5))
cmd('quit')
q.wait(timeout=10)
print('done in %.0f s' % (time.time() - t0))
