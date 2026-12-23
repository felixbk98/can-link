# Mitschnitt der Box ueber TTL: Zeilen mit Wanduhrzeit in eine Datei. Aufruf: canlog.py <datei> <sekunden>
import sys, time, serial, os
out, secs = sys.argv[1], float(sys.argv[2])
s = serial.Serial(); s.port = '/dev/ttyACM0'; s.baudrate = 115200; s.timeout = 0.2; s.dtr = False; s.rts = False; s.open()
time.sleep(3); s.reset_input_buffer(); s.write(b'dump on\r')
end = time.time() + secs; buf = b''
with open(out, 'w') as f:
    while time.time() < end and not os.path.exists('/tmp/canstop'):
        d = s.read(65536)
        if not d: continue
        buf += d; lines = buf.split(b'\n'); buf = lines.pop()
        t = time.time()
        for l in lines:
            l = l.strip()
            if l.startswith(b'('): f.write('%.3f %s\n' % (t, l.decode('latin1')))
s.write(b'dump off\r'); time.sleep(0.3); s.write(b'can stat\r'); time.sleep(0.5)
open(out + '.stat', 'w').write(s.read(4096).decode('latin1'))
