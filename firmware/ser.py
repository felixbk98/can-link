# Zeilen an ein serielles Geraet schicken und Antwort lesen, ohne die Platine neu zu starten.
# Aufruf: ser.py <port> <baud> <sekunden> [zeile ...]   (Zeile "~2" = 2 s warten)
import sys, time, serial
port, baud, secs = sys.argv[1], int(sys.argv[2]), float(sys.argv[3])
s = serial.Serial(); s.port = port; s.baudrate = baud; s.timeout = 0.1; s.dtr = False; s.rts = False; s.open()
def pump(t):
    end = time.time() + t
    while time.time() < end:
        d = s.read(4096)
        if d: sys.stdout.write(d.decode('latin1').replace('\r', '\n' if port.endswith('ACM1') else '')); sys.stdout.flush()
for l in sys.argv[4:]:
    if l.startswith('~'): pump(float(l[1:])); continue
    s.write(l.encode() + b'\r'); pump(0.4)
pump(secs)
