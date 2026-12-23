# USB-Stick (slcan) kurz mit 500 kbit/s oeffnen, mitzaehlen, wieder schliessen. Sendet keine eigenen Nachrichten.
import sys, time, serial, collections
s = serial.Serial(sys.argv[1], 115200, timeout=0.2); secs = float(sys.argv[2])
def cmd(c):
    s.write(c + b'\r'); time.sleep(0.1)
cmd(b'C'); s.reset_input_buffer(); cmd(b'V'); print('V:', repr(s.read(64)))
cmd(b'S6'); cmd(b'O')
end = time.time() + secs; buf = b''
while time.time() < end: buf += s.read(65536)
cmd(b'C'); cmd(b'F'); time.sleep(0.2); tail = s.read(4096)
fr = [x for x in buf.split(b'\r') if x[:1] in b'tT']
ids = collections.Counter(x[1:4] if x[:1] == b't' else x[1:9] for x in fr)
print('frames', len(fr), 'ids', len(ids), 'bytes', len(buf)); print('bsp', fr[:5]); print('nach C/F:', repr(tail[-80:]))
