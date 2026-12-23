#!/usr/bin/env python3
"""Gegenprobe zu test_tabelle: rechnet dieselbe Tabelle mit cantools ueber denselben Mitschnitt
und gibt dasselbe Format aus (name, Aenderungen, letzter Wert). Aufruf: vergleich.py dbc tabelle.csv log"""
import sys
import cantools

db = cantools.database.load_file(sys.argv[1], strict=False)
zeilen = {}
for l in open(sys.argv[2], encoding="utf-8"):
    if l.startswith("#") or not l.strip():
        continue
    f = l.rstrip("\n").split(";")
    zeilen.setdefault(f[1].upper(), []).append((f[0], f[12], f[9]))
msgs = {}
for m in db.messages:
    k = ("%08X" if m.is_extended_frame else "%03X") % m.frame_id
    msgs[k] = m
stand = {}
for l in open(sys.argv[3]):
    p = l.split()
    if len(p) < 4 or "#" not in p[3]:
        continue
    k, d = p[3].split("#", 1)
    if k not in zeilen:
        continue
    m = msgs[k]
    daten = bytes.fromhex(d)
    for name, sig, art in zeilen[k]:
        s = m.get_signal_by_name(sig)
        if s.start + s.length > len(daten) * 8:      # nur le in dieser Tabelle
            continue
        roh = (int.from_bytes(daten, "little") >> s.start) & ((1 << s.length) - 1)
        if s.is_signed and roh >> (s.length - 1):
            roh -= 1 << s.length
        alt = stand.get(name)
        if alt is None or alt[0] != roh:
            stand[name] = [roh, (alt[1] if alt else 0) + 1, s, art]
for k in zeilen:
    for name, sig, art in zeilen[k]:
        if name not in stand:
            print(f"{name}\t0\t-")
            continue
        roh, n, s, art = stand[name]
        if art == "b":
            t = "ON" if roh else "OFF"
        else:
            t = "%.10g" % (roh * float(s.scale) + float(s.offset))
        print(f"{name}\t{n}\t{t}")
