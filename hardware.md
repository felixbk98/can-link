# Hardware

> [!WARNING]
> **Nie „USB“ (Stromversorgung) und „TTL“ (Laptop) zugleich mit Strom versorgen.** Die 5-V-Leitungen beider Buchsen liegen laut Hersteller-Schaltplan ohne Diode zusammen, die Quellen speisen sich gegenseitig und können die Box beschädigen. Bevor der Laptop an „TTL“ kommt: Typ-C-Stecker des Hardwire-Kits aus „USB“ ziehen oder am Kit die Plus-Seite trennen (Gelb und Rot, Schwarz darf dranbleiben). Nur die Masse zu trennen reicht nicht. „CAN“ darf jederzeit an den Laptop.

## Bauteile

| Teil | Was | Rolle | Gekauft bei |
|---|---|---|---|
| Y-Adapter | MQB-J533-Verlängerung (Golf 7 / Passat B8), Y-Kabel mit drei verdrillten Abzweigen | Abgriff des Komfort-CAN am Gateway | eBay |
| USB-Stick | [CANable 2.0](https://github.com/makerbase-mks/CANable-MKS) (MKS, STM32G431, slcan), Schraubklemme L/H/G | Klemm-Verteiler und Mitschneiden am Laptop, bleibt stromlos passiv am Bus. Jumper **120R und BOOT offen** | Fruugo |
| Transceiver | WCMCU-230 mit [SN65HVD230](https://www.ti.com/product/SN65HVD230), Abschlusswiderstand **R2 (120 Ω) entfernt** | CAN zum LTE-Modul | eBay |
| LTE-Modul | [LilyGO T-SIM7600E-L1](https://github.com/Xinyuan-LilyGO/T-SIM7600X) (ESP32-WROVER-E, SIM7600E-L1C) | Rechner, LTE, GPS | openelab |
| Hardwire-Kit | Dashcam-Kit 12 V auf 5 V USB-C, schaltet bei 11,6 V ab | Stromversorgung an „USB“ | Amazon |
| Kleinteile | Dupont-Kabel, Schrumpfschlauch, M3-Schrauben und Einschmelzgewinde | | BerryBase |
| SIM | Mobilfunk mit Daten, PIN abgeschaltet | | |

Links ohne Gewähr. Die Händler sind nur Beispiele, gesucht wird nach der Bezeichnung in der zweiten Spalte.

Kein Akku in der Box, der Halter bleibt leer (Hitze im Auto).

## Warum am Gateway

- Die OBD-Buchse reicht nicht: Dort liegt nur der Diagnose-CAN, das Gateway filtert, und geparkt schläft er.
- Hinter dem Gateway J533 (Fahrerfußraum oben, „GW MQB High“) liegt der Komfort-CAN mit den meisten Fahrzeugdaten; auch Nachrichten vom Antrieb kommen dort vorbei.
- Die Kommunikationseinheit des Autos auf einen eigenen Server umzuleiten geht nicht: feste Gegenstelle, Zertifikate und APN des Herstellers. Sie bleibt für den eCall eingebaut.

## Y-Adapter

- Komfort-CAN ist der Abzweig **orange/grün** (Kontakt 15, CAN-High) und **orange/braun** (Kontakt 5, CAN-Low). Sein Steckergehäuse ist abgezogen, die Stifte sind mit einem grünen und einem braunen Dupont-Kabel verlängert.
- Die beiden anderen Abzweige bleiben ungenutzt.
- Stecker T20e am J533 (nach dem [openpilot-Wiki](https://github.com/commaai/openpilot/wiki/Volkswagen)): 5/15 Komfort-CAN L/H, 6/16 Antrieb, 7/17 Extended, 8/18 Fahrwerk, 9/19 Diagnose, 10/20 Infotainment, 1/2 Kl. 30, 11/12 Kl. 31, 14 Kl. 15. Der Fahrzeugstecker kann schwarz statt rot sein.

## Verkabelung

| Von | Kabel | Nach |
|---|---|---|
| Y-Adapter orange/grün | grün (Verlängerung) | USB-Stick **H** |
| Y-Adapter orange/braun | braun (Verlängerung) | USB-Stick **L** |
| USB-Stick **H** | grün | Transceiver **CANH** |
| USB-Stick **L** | braun | Transceiver **CANL** |
| USB-Stick **G** | blau | Transceiver **GND** |
| USB-Stick **G** | schwarz | LTE-Modul **GND** (rechte Reihe, 4. Loch) |
| Transceiver **3V3** | gelb | LTE-Modul **3V3** (rechte Reihe, 3. Loch) |
| Transceiver **CTX** | orange | LTE-Modul **GPIO22** (rechte Reihe, 5. Loch) |
| Transceiver **CRX** | rot | LTE-Modul **GPIO21** (rechte Reihe, 6. Loch) |

- Je Klemme zwei Stifte, als Paar eingeschrumpft. Die Masse von Transceiver und LTE-Modul läuft über Klemme G zusammen.
- LTE-Modul, rechte Stiftreihe vom Antennenende her: TX, RX, 3V3, GND, 22, 21, 23, 19, 18, 5, 39, 0, RST, GND, VBUS. Gelötet sind nur 3V3, GND, 22, 21 und das untere GND (nur als Halt).
- Antennen: GPS-Patch an **GPS**, LTE-Folienantenne an **MAIN**, **AUX** frei. Die GPS-Antenne klebt am Deckel, also Deckel nach oben und nicht direkt unter Blech.

## Buchsen

| Beschriftung | Führt zu | Rechner erkennt |
|---|---|---|
| **USB** | Stromversorgung, direkt zum LTE-Modem | |
| **TTL** | ESP32: Programmieren und Konsole | CH9102 (1a86:55d4), `/dev/ttyACM*` |
| **CAN** | USB-Stick, nur zum Mitschneiden | 16d0:117e slcan, 1d50:606f candleLight |

- „TTL“ braucht ein Kabel Typ-C auf Typ-A; mit Typ-C auf Typ-C bekommt die Box keinen Strom. Am USB-Stick geht beides.
- Der Schaltplan des Herstellers zeigt einen CP2104, verbaut ist ein CH9102.
- Den TTL-Port zu öffnen startet den ESP32 manchmal neu (DTR/RTS). `stty -F <port> -hupcl` mindert das, verhindert es nicht immer.

## Gehäuse

![Alle Teile des Gehäuses](bilder/box-explosion.jpg)

| Teil | Datei in `gehaeuse/entwurf3/` |
|---|---|
| Unterteil | `gehaeuse_unterteil.stl` |
| Deckel | `gehaeuse_deckel.stl` |
| SIM-Klappe mit Gravur | `sim_klappe_gravur.stl` (ohne Gravur: `gehaeuse_sim_klappe.stl`) |
| Bodenplatte mit Ösen und Gravur | `bodenplatte_can-link.stl` (ohne Gravur: `bodenplatte_oesen.stl`) |

Alle Maße und die Kollisionsprüfung stehen in `gehaeuse_v3.py`; Bodenplatte und Gravuren haben je ihr eigenes Python-Skript. Die Bodenplatte wird unter das Unterteil geklebt.

- Material ASA, kein PLA (Hitze). Alles ist ohne Stützen druckbar, der Deckel mit der Oberseite aufs Druckbett.
- Die Platinen sind nur gesteckt; Deckel und Klappe halten mit M3 in Einschmelzgewinden.
- Die Ösen laufen gerade in die Bodenplatte, damit am Ansatz keine Sollbruchstelle entsteht.
- Die Gravur ist gespiegelt angelegt, weil die sichtbare Unterseite der Box beim Druck oben liegt. Aufruf: `NAME="CAN-LINK" LINK=0 python bodenplatte_gravur.py bild.png datei.stl` (braucht trimesh, shapely, manifold3d, mapbox_earcut, matplotlib).

![Unterseite mit Ösen und Gravur](bilder/box-unten.jpg)

## Einbau

- Strom: Gelb (B+) auf einen Sicherungsplatz mit Dauerplus und eigener Sicherung, Rot (ACC) auf Zündungsplus, Schwarz (GND) an Masse. Dauerplus, weil die Box auch geparkt erreichbar sein muss; das Kit schützt die Batterie.
- LTE und GPS haben auch im Fußraum Empfang. Der erste GPS-Fix nach einem Kaltstart kann mehrere Minuten dauern.
- Sobald Strom an „USB“ liegt, starten ESP32 und Modem von selbst, nach gut einer halben Minute ist die Box im Netz.
- Das Auto schläft mit der Box normal ein: 1 bis 2 Minuten nach dem Abschließen, ohne Warnlampen und ohne Fehlereintrag.
- Komfort-CAN: 500 kbit/s, rund 1.300 Nachrichten je Sekunde bei laufendem Motor. Am Tisch ohne Abschlusswiderstand läuft die Kette nur bis 125 kbit/s fehlerfrei; das ist kein Fehler der Verdrahtung.

## Mitschneiden am USB-Stick

`stty -F /dev/ttyACM0 raw -echo`, `printf 'C\rS6\rO\r' > /dev/ttyACM0`, `slcand /dev/ttyACM0 can0`, `ip link set can0 up`, dann `candump -L can0 | sed -E 's/^\(([0-9.]+)\)/\1 &/' > x.log` (die vorangestellte Zeit brauchen die Scripts in `auswertung/`).

**Der Mithör-Modus wirkt nicht**, weder `M1` der slcan-Firmware noch `listen-only on` mit candleLight: Sobald der Stick per USB geöffnet ist, bestätigt er Nachrichten. Deshalb nur mit der richtigen Geschwindigkeit öffnen. Ohne USB-Kabel ist er passiv.
