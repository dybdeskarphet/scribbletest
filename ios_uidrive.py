#!/usr/bin/env python3
"""Send UI automation commands to Write on an iOS device and print replies (iOS counterpart of uidrive.sh;
see HANDOFF.md "Driving the app on iOS"): Write iOS builds w/ automation listen on tcp:5555, forwarded over USB
w/ `iproxy 5555 5555`.
usage: ios_uidrive.py 'cmd1' ['cmd2' ...]   (each arg is one command line, e.g. 'click "button:OK"')
env: WD_PORT (default 5555), WD_IDLE (secs of silence that ends a reply, default 1.5), WD_TIMEOUT (max secs per
  command, default 60)
"""
import os, socket, sys, time

idle = float(os.environ.get('WD_IDLE', '1.5'))
tmax = float(os.environ.get('WD_TIMEOUT', '60'))
s = socket.create_connection(('127.0.0.1', int(os.environ.get('WD_PORT', '5555'))), timeout=5)
for cmd in sys.argv[1:]:
    s.sendall((cmd + '\n').encode())
    buf, t0, last = b'', time.time(), time.time()
    s.settimeout(0.2)
    # replies start w/ "> cmd" echo then "ok"/"error ..." and output; wait/sleep commands reply when done
    while time.time() - t0 < tmax:
        try:
            chunk = s.recv(65536)
            if not chunk: break
            buf += chunk; last = time.time()
        except socket.timeout:
            if buf and time.time() - last > idle: break
    sys.stdout.write(buf.decode(errors='replace'))
    sys.stdout.flush()
s.close()
