# USB-Stick (slcan, 500 kbit/s) oeffnen und je 10 s die Zahl der Nachrichten mit Uhrzeit notieren; Rohdaten daneben. Sendet nichts Eigenes.
import sys, time, serial
s = serial.Serial(sys.argv[1], 115200, timeout=0.2); secs = float(sys.argv[3])
for c in (b'C', b'S6', b'O'): s.write(c + b'\r'); time.sleep(0.1)
end = time.time() + secs; nxt = time.time() + 10; n = 0
with open(sys.argv[2], 'w') as f, open(sys.argv[2] + '.raw', 'wb') as r:
    while time.time() < end:
        d = s.read(65536)
        if d: n += d.count(b'\r'); r.write(b'[%.3f]' % time.time() + d)
        if time.time() >= nxt:
            f.write('%s %d\n' % (time.strftime('%H:%M:%S'), n)); f.flush(); n = 0; nxt += 10
s.write(b'C\r')
