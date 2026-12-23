#!/usr/bin/env python3
"""Macht aus einer DBC-Datei eine Tabelle fuer die Box.
Aufruf: dbc2tabelle.py <datei.dbc> [kennungen.txt] > tabelle.csv
Mit kennungen.txt (Ausgabe von ids.py) kommen nur Nachrichten hinein, die das Auto wirklich sendet.
Pruefsummen und Zaehler werden weggelassen. Das Ergebnis ist ein Rohling zum Aussuchen."""
import re, sys
import cantools

db = cantools.database.load_file(sys.argv[1], strict=False)
gesehen = None
if len(sys.argv) > 2:
    gesehen = set()
    for l in open(sys.argv[2]):
        p = l.split()
        if len(p) >= 3 and re.fullmatch(r"[0-9A-Fa-f]{3}|[0-9A-Fa-f]{8}", p[0]):
            gesehen.add(p[0].upper())
namen = set()
print("# name;kennung;startbit;laenge;folge;vorzeichen;faktor;versatz;einheit;art;klasse;abstand_s;titel")
for m in sorted(db.messages, key=lambda m: m.frame_id):
    kennung = ("%08X" if m.is_extended_frame else "%03X") % m.frame_id
    if gesehen is not None and kennung not in gesehen:
        continue
    for s in m.signals:
        if re.search(r"CRC|_BZ$|CHECKSUM|COUNTER", s.name.upper()):
            continue
        name = re.sub(r"[^a-z0-9_]", "_", s.name.lower())[:39]
        if name in namen:
            name = (name[:30] + "_" + kennung.lower())[:39]
        namen.add(name)
        einheit = (s.unit or "").replace("Unit_", "")
        einheit = {"KiloMeterPerHour": "km/h", "DegreCelsi": "°C", "KiloMeter": "km", "Liter": "l", "PerCent": "%",
                   "Secon": "s", "Volt": "V", "Ohm": "Ω", "NewtoMeter": "Nm", "MilliLiter": "ml", "None": ""}.get(einheit, einheit)[:15]
        einheit = einheit.replace(";", ",")
        art = "b" if s.length == 1 else "s"
        print(";".join([name, kennung, str(s.start), str(s.length),
                        "le" if s.byte_order == "little_endian" else "be",
                        "s" if s.is_signed else "u",
                        repr(float(s.scale)), repr(float(s.offset)),
                        einheit, art, "", "0" if art == "b" else "2", s.name[:47].replace(";", ",")]))
