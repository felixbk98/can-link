# CAN-LINK: Software der Box

Wie der Quelltext aufgebaut ist und wie man ihn baut, aufspielt und prüft. Was die Anzeigen und Befehle tun, steht in [verhalten.md](../../verhalten.md), die Botschaften des Autos in [funde.md](../../auswertung/funde.md).

## Aufbau

Weg der Daten: CAN (`can.c`) → Tabelle (`tabelle.c`, `werte.c`) → MQTT (`mqtt.c`) → Home Assistant. Zurück: MQTT → `befehl.c` → `bap.c` oder feste Rahmen → CAN.

| Datei | Inhalt |
|---|---|
| `main/canlink.h` | Überblick über alle Teile, Anschlüsse, Version |
| `main/can.c` | CAN-Empfang, Senden mit Moduswechsel, Ausgabe für `dump on` |
| `main/tabelle.c`, `main/tabelle.h` | Tabelle lesen, Bits herausrechnen; Format und alle Optionen im Kopf von `tabelle.h` |
| `main/werte.c` | Änderungen melden, Entitäten anmelden (feste in der Liste `e[]`), Tabelle speichern |
| `main/bap.c`, `main/bap_lesen.c` | BAP: lesen für die Tabelle, Einzelrahmen senden (Positivliste); Rahmen auspacken, Service und Tempolimit |
| `main/befehl.c` | Befehle abarbeiten; Liste aller Themen und Befehlswörter im Kopf |
| `main/boxalarm.c` | Alarmanlage: Scharf, Einbruch, wer als Besitzer zählt; dazu „Spiegel eingeklappt“ |
| `main/ambiente.c` | Ambientelicht, Farbe je Fahrmodus, Aufblinken |
| `main/verbrauch.c`, `main/verbrauch_rechnen.c` | Verbrauch melden und sichern; Zähler, Fahrt, Bordcomputer |
| `main/unfall.c`, `main/unfall_lesen.c` | Unfall festhalten, melden, zurücksetzen, Probealarm; Botschaft des Airbag-Steuergeräts prüfen |
| `main/daten.c` | Datenvolumen der SIM |
| `main/roh.c` | Rohdaten-Mitschnitt |
| `main/ota.c` | Update mit Rückfall |
| `main/modem.c`, `main/gps.c` | Modem, Verbindung, Sparbetrieb, GPS |
| `main/mqtt.c` | Verbindung zum Server |
| `main/konsole.c`, `main/cfg.c`, `main/main.c` | Konsole, Einstellungen, Start |
| `tabelle/tabelle.csv` | Zuordnungstabelle; kommt über MQTT auf die Box, nicht ins Abbild eingebaut |
| `werkzeug/canlink.py` | Gegenstück auf dem Server (Python, `paho-mqtt`); Zugangsdatei und Aufrufe im Kopf der Datei |
| `werkzeug/starttabelle.py`, `werkzeug/dbc2tabelle.py` | Tabellenzeilen aus der DBC-Datei erzeugen |
| `test/` | Prüfprogramme für den PC (Attrappen statt ESP in `attrappen/`) |

Reine Rechenlogik (`tabelle.c`, `bap_lesen.c`, `verbrauch_rechnen.c`, `unfall_lesen.c`) steht getrennt von allem, was den ESP braucht, damit sie am PC prüfbar ist.

## Invarianten

- Die Box hört nur mit (listen-only). Für einen Sendeauftrag wechselt `can.c` kurz in den Normalbetrieb und danach zurück; ohne Sendefreigabe geht nichts hinaus. So bestätigt sie im Ruhezustand nichts und hält den Bus nicht wach.
- Gesendet werden nur fest eingebaute Befehle. `befehl/bap` nimmt nur Get und SetGet nach der Positivliste in `bap.c`; bei Klima (LSG 01) und Standheizung (LSG 03) sind darin alle Funktionen frei.
- Vor jedem Set an ein Steuergerät weckt `bap_senden` es, wenn es gerade nichts sendet: Ein Set an ein schlafendes Bedienteil geht verloren.
- Neue Software gilt erst, wenn sie `PROBE_STABIL_S` (`ota.c`) am Stück mit dem Server verbunden war; schafft sie das nicht bis `PROBE_ENDE_S` oder startet die Box vorher neu, nimmt der Bootloader wieder die alte. Eine einzelne kurze Verbindung reicht bewusst nicht: Eine Fassung kann sich verbinden und trotzdem ständig abreißen. Erst das macht den Laptop am Auto entbehrlich, auch bei einer Fassung, die erst nach dem Verbinden abstürzt.
- Die Sperren gegen Senden in der Fahrt brauchen die Tabellenzeilen `fahrt_tempo`, `motor_laeuft` und `zuendung_an`. Eine Tabelle ohne sie lehnt `werte.c` ab, und ist der Fahrzustand bei wachem Auto unbekannt, sendet die Box nichts an Schloss, Blinker und Hupe. Das Fahrerprofil sperrt sie nur bei Tempo über 0.
- Nach dem Abmelden entfernter Tabellenzeilen werden die festen Entitäten neu angemeldet, sonst verschwände eine gleichnamige aus Home Assistant.

## Warum

- **ESP-IDF statt Arduino:** Mobilfunk als normale Netzverbindung (PPP), MQTT über WebSocket und Update mit Rückfall sind dort Standard. Die 5.5-Linie statt 6.x, weil dort die CAN- und MQTT-Bausteine umgezogen sind.
- **CMUX am Modem:** Daten und AT-Befehle laufen gleichzeitig, sonst gäbe es während der Verbindung weder GPS noch Signalstärke.
- **Tabelle statt festem Code:** Ein neuer Wert ist eine neue Zeile, ohne die Software neu aufzuspielen. Der Preis: Eine ältere Box lehnt eine Tabelle mit unbekannter Option ganz ab.
- **Eigener Wiederaufbau der Verbindung** (`mqtt_pflegen`) statt des automatischen von esp-mqtt: Bei wachem Auto sofort, bei schlafendem Auto ohne Server in wachsenden Abständen, damit die Suche die Batterie nicht leert. Hält lange keine Verbindung wenigstens `STABIL_S` (`main.c`) am Stück, startet die Box bei schlafendem Auto einmal neu und danach nur noch täglich.
- **Sparbetrieb** (`modem.c`): Schläft der Bus einige Minuten, gehen GPS und LED des ESP32 aus und der Takt sinkt; die Verbindung bleibt, damit Befehle sofort wirken. Stündlich prüft die Box kurz die Position und meldet `wert/bewegt`, wenn das Auto ohne Bus weit weg ist (Abschleppen). Tiefschlaf mit ausgeschaltetem Modem ist verworfen, weil Befehle sofort wirken sollen. Geschätzt 25 bis 35 mA bei 12 V statt 100 bis 150 mA, nie gemessen. Kein Leichtschlaf (bräuchte DTR/RI an GPIO32/33, mit CMUX ungeprüft); darüber erst nach einer Strommessung entscheiden.
- **`befehl/sparen 0` gilt nur bis zur nächsten Fahrt:** Dann schaltet die Box ihn selbst wieder ein, damit Vergessen die Batterie nicht leert. Dauerhaft aus geht nur mit einer Softwareänderung.
- **Zeiten in Home Assistant sind Ankunftszeiten**, bei schlechtem Netz und je nach Meldeabstand um Sekunden bis eine Minute versetzt. Nur der GPS-Punkt trägt die Zeit des Geschehens (Feld `zeit`). Genauere Zeiten bräuchten einen Zwischenspeicher in der Box, das ist verworfen.

## Fallen

- Neue Themen der Box gehören unter `canlink/superb/wert/`. Andere verwirft Mosquitto still, wenn seine Zugriffsliste (`acl`) sie nicht nennt.
- Einbuchung über CEREG/CGREG/CREG lesen, nicht über „Online“ in CPSI: Das steht dort auch ohne Netz.
- Nach einem Neustart nur des ESP32 (auch durch das Öffnen des TTL-Ports) steckt das Modem noch im CMUX-Betrieb; die Box holt es mit einem eigenen Schließ-Rahmen zurück, sonst schaltet sie es aus und ein. Das dauert etwa eine Minute.
- Die Netz-LED des Modems lässt sich nicht abschalten (`AT+CNETLIGHT` gibt ERROR).
- Der Zwischenstand eines Updates wird aus der Hauptschleife gemeldet, sonst könnten sich zwei Aufgaben gegenseitig blockieren.
- TLS braucht den Zusatzspeicher (`CONFIG_MBEDTLS_EXTERNAL_MEM_ALLOC`), sonst scheitert die Zertifikatskette des Servers mit `-0x2880`.
- Der interne Speicher ist knapp, der Zusatzspeicher fast leer. Das Netz braucht ihn zwingend; ist er voll, reißt die Verbindung mit `errno=12` ab. Deshalb nimmt `malloc` zuerst den Zusatzspeicher (`CONFIG_SPIRAM_MALLOC_ALWAYSINTERNAL=0`), große Schlangen kommen mit `xQueueCreateWithCaps` ausdrücklich dorthin, und die Anmeldungen für Home Assistant warten nach dem Verbinden auf die Bestätigungen des Servers (`platz_abwarten`). Der kleinste freie Stand seit dem Start steht im Status als `speicher_intern_min`.
- `sdkconfig.defaults` wirkt erst, wenn `sdkconfig.box` vor dem Bauen gelöscht wird.
- Werte mit dem Kennwert „Init“ (alle Bits 1 bis auf das letzte, ab 8 Bit, ohne Vorzeichen) verwirft die Box.
- `eN` zählt ab der eigenen Pause der Kennung, nicht ab dem Wecken des Busses: Manche Steuergeräte senden erst Minuten nach dem Aufwachen und beginnen mit Platzhaltern ([funde.md](../../auswertung/funde.md)).
- Die Stillstand-Sperre lässt einen Befehl durch, wenn Tempo und Motor bei Zündung aus oder schlafendem Bus unbekannt sind: Bei Zündung aus sendet das Auto beide oft gar nicht, die Kachel wäre sonst gesperrt.
- Die Texte einer Zeile (`tR=…`) dürfen zusammen höchstens 191 Byte haben.

## Bauen

Im Ordner `firmware/canlink`. `/var/tmp/piowerk` ist nur die Werkzeugkette und darf jederzeit weg, dann die ersten zwei Zeilen wiederholen; der erste Bau lädt alles nach. Nicht über einen Verweis nach `/tmp` bauen, das scheitert.
```
python3 -m venv /var/tmp/piowerk/venv
/var/tmp/piowerk/venv/bin/pip install platformio ziglang
HOME=/var/tmp/piowerk/home PLATFORMIO_CORE_DIR=/var/tmp/piowerk/core /var/tmp/piowerk/venv/bin/pio run
```
Ergebnis in `.pio/build/box/`. Die Version steht in `main/canlink.h`. Software, Tabelle und `canlink.py` gehören zusammen, also gemeinsam aufheben.

## Prüfen am PC

`PY` ist `/var/tmp/piowerk/venv/bin/python`.
```
$PY -m ziglang cc -std=c11 -D_GNU_SOURCE -O2 -o /tmp/test_tabelle test/test_tabelle.c main/tabelle.c -lm
/tmp/test_tabelle                                   # Selbsttest
/tmp/test_tabelle tabelle/tabelle.csv <mitschnitt>  # Tabelle gegen einen Mitschnitt
```
- `test/test_werte.c` spielt einen Mitschnitt durch Tabelle und BAP und zeigt Meldungen und Anmeldungen für Home Assistant, `test/test_verbrauch.c` und `test/test_melden.c` den Verbrauch (auch mit Funkloch), `test/test_unfall.c` den Unfall, auch in eine echte Fahrt eingesetzt. Bauen und Aufruf jeweils im Kopf der Datei.
- `test/test_sperre.c` prüft an einem nachgestellten Auto die Sperren gegen Senden in der Fahrt, das Ablehnen unvollständiger Tabellen, die Wahl des Fahrerprofils und die Solltemperatur.
- `test/vergleich.py` hält die Tabellenrechnung gegen cantools; über eine ganze Fahrt stimmen alle Intel-Signale der DBC überein.

## Aufspielen aus der Ferne

`canlink.py update firmware.bin`, nur bei Zündung aus, sonst lehnt die Box ab. Das Werkzeug wartet auf die Bestätigung; bis dahin nicht neu starten (Invariante oben). Braucht eine neue Tabelle eine neue Option, erst die Software, dann `canlink.py tabelle tabelle.csv`. Die letzten Verbindungsabrisse meldet die Box unter `wert/abriss`.

## Aufspielen über „TTL“

Nur bei einer neuen Box oder wenn sie nicht mehr startet. **Vorher das Hardwire-Kit stromlos machen** ([hardware.md](../../hardware.md)). Komplett, auch die Speicheraufteilung:
```
esptool --chip esp32 -p /dev/ttyACM0 -b 460800 write_flash -z --flash_mode dio --flash_freq 40m --flash_size 4MB \
  0x1000 bootloader.bin 0x8000 partitions.bin 0xe000 ota_data_initial.bin 0x10000 firmware.bin 0x1D0000 firmware.bin
```
Das beschreibt beide Programmplätze; Einstellungen und Tabelle bleiben. Der erste Start nach dem Kabel hat keine Probezeit.

Konsole mit 115200 Baud (mit `CONFIG_PM_ENABLE` lässt IDF höchstens 1.000.000 zu), Befehle im Kopf von `main/konsole.c`. Befehle erst nach dem Start schicken, weil das Öffnen des Ports den ESP32 zurücksetzt. Eine neue Box braucht einmal ihre Zugangsdaten; was schon voreingestellt ist, zeigt `show` (Vorgaben in `main/cfg.c`):
```
set url wss://<server>:443/mqtt
set apn <APN des Mobilfunkanbieters>
set pass <Passwort des MQTT-Benutzers canlink>
save
reboot
```

Erster Start einer neuen Box: `BOX v<version> bereit`, `CAN ON`, `TABELLE zeilen=0` (kommt erst vom Server), dann `MODEM im Netz`, `NETZ IP …`, `MQTT verbunden`. Kommt keine IP: `set cmux 0`, `save`, `reboot`; dann gehen Daten, aber kein GPS und Signal. Notfalls `set baud 115200`.

## Mitschneiden und Hilfsprogramme

- Über die Box: `canlink.py mitschnitt <sek> <datei> [kennungen]`. Im Stand verlustfrei; in der Fahrt gehen ungefiltert viele Pakete im Mobilfunk verloren, dann Kennungen angeben. Bricht nach einem Neustart des Servers oder einem Update still ab.
- Am Laptop über den USB-Stick: [hardware.md](../../hardware.md#mitschneiden-am-usb-stick). Ohne can-utils: `../stick.py` (kurz mitzählen), `../stickwatch.py` (dauerhaft mit Rohdaten).
- Über die Konsole: `../ser.py` schickt einzelne Zeilen, `../canlog.py` schneidet `dump on` mit. Die Konsole schafft nur einen Bruchteil des Busses, für vollständige Mitschnitte taugt sie nicht.
- Format je Zeile: `<sekunden> (<sekunden>) can0 ID#DATEN`, so erwarten es auch die Scripts in `auswertung/`. Ohne die erste Spalte (`cut -d" " -f2-`) ist es das Format von `candump -L` für can-utils und SavvyCAN.
- Namen wie `19_ruhig` in Kommentaren und Tests meinen eigene Mitschnitte, die nicht veröffentlicht sind.
- **Mitschnitte verraten viel:** Position (`486`), Fahrgestellnummer (`6B4`), Namen befahrener Straßen und des Ziels (`17333210`, `17333211`), Datum und Kilometerstand (`6B2`, `6B7`). Nur ausgewählte Kennungen weitergeben und die Zeiten bei null beginnen lassen, wie in `auswertung/beispiele/`.
