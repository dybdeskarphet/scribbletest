#!/usr/bin/env python3
"""Stress Write's GPU rendering on an iOS device via UI automation (see ios_uidrive.py; `iproxy 5555 5555`),
written while looking for the 1.6.1 presentRenderbuffer abort (not reproduced on iPhone 12 / iOS 18.3).
usage: ios_stress.py strokes <seed> [n]   - n (150) random straight strokes on current page (mouse drags)
       ios_stress.py zoom <seed> [n]      - n (10) cycles of pinch zoom out/in w/ fast pans (touch)
Open a scratch document first (iOS document browser can't be automated); canvas area assumes a 390x844 pt
window (iPhone 12)."""
import random, socket, sys, time

def connect():
    s = socket.create_connection(('127.0.0.1', 5555), timeout=5)
    s.settimeout(120)
    return s

def cmd(s, line):
    """send one command and wait for its reply (ends w/ blank line after 'ok'/'error' + output)"""
    s.sendall((line + '\n').encode())
    buf = b''
    while True:
        chunk = s.recv(65536)
        if not chunk: raise ConnectionError('connection closed (app suspended or crashed?)')
        buf += chunk
        txt = buf.decode(errors='replace')
        lines = txt.split('\n')
        # reply: "> cmd", then "ok" or "error...", output, terminated by an empty line
        if len(lines) >= 3 and ('\nok' in txt or '\nerror' in txt) and txt.endswith('\n\n'):
            return txt

random.seed(int(sys.argv[2]) if len(sys.argv) > 2 else 1)
phase = sys.argv[1]
s = connect()
t0 = time.time()
X0, X1, Y0, Y1 = 30, 370, 130, 800  # canvas area (points)
if phase == 'strokes':
    n = int(sys.argv[3]) if len(sys.argv) > 3 else 150
    cmd(s, 'set pointer mouse')
    for i in range(n):
        x, y = random.uniform(X0, X1), random.uniform(Y0, Y1)
        x2, y2 = min(max(x + random.uniform(-150, 150), X0), X1), min(max(y + random.uniform(-120, 120), Y0), Y1)
        r = cmd(s, 'drag %d,%d %d,%d 0.15' % (x, y, x2, y2))
        if 'error' in r.split('\n')[1]: print(r); break
        if i % 25 == 0: print('stroke', i, '%.0fs' % (time.time() - t0), flush=True)
elif phase == 'zoom':
    n = int(sys.argv[3]) if len(sys.argv) > 3 else 10
    cmd(s, 'set pointer touch')
    for i in range(n):
        cmd(s, 'pinch 195,450 300 40 0.4')   # zoom out
        cmd(s, 'pinch 195,450 300 40 0.4')
        cmd(s, 'drag 100,300 300,700 0.2')   # fast pan
        cmd(s, 'pinch 195,450 40 300 0.4')   # zoom in
        cmd(s, 'pinch 195,450 40 300 0.4')
        cmd(s, 'pinch 195,450 40 300 0.4')
        cmd(s, 'drag 300,700 100,200 0.2')
        print('zoom cycle', i, '%.0fs' % (time.time() - t0), flush=True)
    cmd(s, 'set pointer mouse')
print('done %.0fs' % (time.time() - t0))
s.close()
