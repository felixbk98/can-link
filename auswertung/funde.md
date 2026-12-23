# Funde aus den Mitschnitten

Welche Botschaft auf dem Komfort-CAN was bedeutet. Bitnummern wie DBC und Tabelle (Byte*8+Bit, Intel); im Zweifel gilt die Tabelle `firmware/canlink/tabelle/tabelle.csv`. Grundlage sind Mitschnitte an einem Superb III und die Datei `vw_mqb.dbc` aus [opendbc](https://github.com/commaai/opendbc) (MIT).

## Werkzeuge (hier im Ordner)
- `bits.py <log> <maxn>`: seltene Bitwechsel; `z2.py <bits.txt> <maxn> <von> <bis>`: kompakte Zeitleiste (Rausch-Kennungen ausgeblendet); `bytes.py <log> <maxn> <von> <bis> [ids]`: Bytewechsel; `pruef.py <zeilen.csv> <log…>`: Tabellenzeilen gegen Mitschnitt prüfen.
- `ids.py <log>`, `sig.py <log>`: Kennungen und Signale eines Mitschnitts gegen die DBC (braucht cantools); Ergebnis für alle bekannten in `kennungen.txt`, `signale.txt` und `namen.txt`.

## Beispiele

In `beispiele/`, beide am stehenden Auto, Zeiten ab null, nur die genannten Kennungen:
- `lenken.log` (30 s): Lenkrad von Anschlag zu Anschlag, `3DA`; dazu `0FD` und `3C0`.
- `wischen.log` (20 s): Wischerhebel `3D4` und Wischermotor `6A6`, vom Intervall bis schnell; dazu `3C0`.

## Zuordnung
- Türsteuergeräte: 3D0 Fahrer, 3D1 Beifahrer, 3CE hinten links, 3CF hinten rechts. B0 bit0 Tür offen, bit1 verriegelt, bit2 Tür von innen gesperrt; B3 Fensterstellung (0 zu, ganz offen 194/193/195/195); B4 Motorrichtung; 3CE/3CF bit44 Kindersicherung; 3D0 bit15 Spiegelheizung (Vermutung).
- 583 (BCM, ZV-Zustand): B3 bit0–3 Türen offen, bit4 Heckklappe, bit7 kommt genau 30 s nach dem Zu (Scharfschalt-Verzögerung). B2 ist der Alarmzustand: bit7 entriegelt, bit3 Alarmanlage an (in jedem scharfen Zustand gesetzt: `08`, `0A`, `28`, `3A`), bit1 Alarm bei Öffnen, bit4/5 Alarm bei Bewegung innen, bit2 verriegelt ohne Alarm (`05` nach dem Selbstverriegeln beim Anfahren). `08` ist die erste Stufe jedes Zu durch das Auto, bleibt aber auch nach Öffnen von innen stehen; Türöffnen löst dann trotzdem Alarm aus.
- 582 B0 Heckklappe: `02` zu, `04` öffnet, `01` offen, `08` schließt, `00` Platzhalter nach dem Aufwachen.
- 366 B1 bit7: Alarmanlage des Autos hat ausgelöst.
- 592 (Funkschlüssel, Klappe) pulst auch beim Türöffnen.
- 29D `…2002`: Schlüssel im Innenraum erkannt (Vermutung, in allen neun Fällen passend).
- 65A BCM_01 bit31 Motorhaubenschalter (DBC). 3C7 bit53 bleibt nach Haube offen bis Motorstart gesetzt (Ölstand-Logik), nicht als Haube nehmen.
- 591: Kessy-Griffmulden (B0 0x01 FT, 0x04 BT, 0x10 HL, 0x40 HR).
- 593 (nur bei Aktion, sonst 0): B7 Bits 0–3 Aktion (1 entriegeln, 2 Auto-Verriegelung Fahrt, 3 verriegeln, 6 Heckklappe), B6 Bit 7 auf, Bit 6 zu, Bits 0–5 Auslöser: 04 Funk, 05 Funk Klappe, 06–09 Kessy Fahrer/Beifahrer/hinten links/hinten rechts, 0A Kessy Klappe, 0F Wiederverriegelt, 12 Selbstverriegeln beim Anfahren, 13 Türgriff innen, 15 App, 1B Knopf innen, 22 Taste Heckklappe innen. 593 ist der Bericht des Komfortsteuergeräts danach, nicht der Auslöser.
- 184: ZV-Befehl an die Türen (entriegeln `00A02A..008C19`, verriegeln `0050(15|55)..008C19`), Ruhe `0000000000000400`. Weder 184 noch 583 oder 593 tragen Prüfsumme oder Zähler.
- Nach Schlüssel-Auf ohne Türöffnen verriegelt das Auto nach 30 bis 45 s wieder, dann mit Alarm bei Öffnen; nach dem Auf der Box nicht.
- 366: B1 bit4/5 Blink-Quittung auf/zu; B2 bit4 Warnblinker, B2 bit7 und B3 bit0 Blinkerhebel links/rechts (stehen, solange geblinkt wird; bit25/26 wechseln im Takt der Lampe). Der Warnblinktaster 65A bit25 ist nur etwa 110 ms an und taugt nicht als Anzeige.
- Klima: 588 bit0 Frontscheibe, bit1 Heckscheibe, bits3–4 Sitzheizung Fahrer, bits6–7 Beifahrer (dieselben Stufen auch in 1A555590 B5); 668 bits0–1 Lenkradheizung (Stufe 1 und aus sind gleich, deshalb nimmt die Tabelle BAP), B3 und B5 Gebläse als gleitender Istwert ohne feste Stufen, B7 Umluftklappe (Vermutung), B0 bit3/5 Tastendruck-Impulse; 3B5 bit2 A/C.
- NICHT auf dem Bus (nur BAP 0x1733xxxx ans Display oder LIN): Solltemperatur, AUTO, Luftverteilung, Sync, Sitzheizung hinten, Leselicht/Innenlicht, Tankklappe (kein Sensor), Parkpiepser (keine Parkhilfe-Kennung gefunden), Bremsdruck (ESP_05, 106).
- Standheizung: Klimabedienteil fordert über 66E (Klima_03, 2 s Takt, bei Änderung sofort) an: B0 bit0 Lüften, bit1 Heizen, B1 bit0 Heizen-Anforderung; STH_01 (521) antwortet in 0,2–0,4 s (B0 0x08→0x18→0x38). Aus dem Schlaf weckt das Bedienteil zuerst mit NM 1B000046, dann 66E. Laufzeit und Modus-Einstellung nur per BAP (17330310).
- Fahrmodus 386 bits16–18 (0 Zündung aus, sonst wie BAP LSG 17); 3B5 Charisma zeigt nur Eco. Die Mode-Taste (65A B4 `02`, 150 ms) öffnet nur das Menü, die Wahl selbst läuft nicht über den Komfort-CAN; deshalb kann die Box den Modus nicht setzen. Danach ändern sich auch 324, 396, 395, 3D8, 3BE, 3C7, 2C2, 670 und 12DD546F.
- Fahrerprofil 16A9540A Bits 12–15 (1 bis 3 Fahrer, 4 Gast), auch BAP 0D/25; B3 `51` nach dem Aufschließen, `59` nach Wahl im Infotainment. Das Infotainment wechselt es mit BAP 0D/27 `24 0P 00 00` (belegt im Stand bei Zündung an, mit und ohne Motor); das Auto meldet das neue Profil nach 20 ms und quittiert nach 1 bis 7 s mit `24 0P 01 00`. In der Fahrt meldet es das neue Profil ebenso, stellt Sitz und Spiegel aber nicht um; bei Tempo 0 geht es auch auf D.
- Licht 3D5: bit17 Nebel, bit20/21 Nebelschluss, bit32 nur Fernlichtassistent an bzw. Hebel eingerastet, bit33 Fernlicht leuchtet (Dauerfernlicht, dann auch bit16, und Lichthupe); 658 B1 Lichtschalter-Stellung.
- 5E0 B1 Panoramadach: 0 zu, 1–100 Kippen in %, 128 + 1–100 Öffnen in % (beim Öffnen fährt es erst über das Kippen), B3 Rollo (0x80 zu, 0xE1 offen). 6AE: B2 bit5/bit7 ist nur die Stellung des Spiegelreglers; die Spiegel selbst zeigt B1, und nur in Bewegung (`02` klappt ein, `06` → `02` → `01` klappt aus; der letzte Wert vor `00` gilt).
- Hupe 3D4 bit29. 3D4 trägt Prüfsumme und Zähler und gehört einem anderen Steuergerät, die Lenkradhupe lässt sich also nur lesen.
- Nach Zündung aus bleiben Gurt (`3`) und ACC (`2`) auf dem Fahrwert stehen, die Fahrstufe fällt auf 0.

## BAP: Schema
- Kennung `1733LLxx`: LL = LSG (Steuergerät), xx = 00 Infotainment oder 01 Online-Steuergerät/Kombi sendet, 10 = das Steuergerät antwortet. Kopf 2 Byte: B0 = 0 | Opcode (3 Bit) | LSG oben (4 Bit), B1 = LSG unten (2 Bit) | Funktion (6 Bit). Opcode 0 Reset, 1 Get, 2 SetGet, 3 Heartbeat, 4 Status, 5 StatusAck, 6 Ack, 7 Error.
- Lange Rahmen: `8x LL` (LL = Länge) + 2 Byte Kopf + 4 Byte Daten, danach Folgerahmen `Cx` + 7 Byte; Kanal in Bit 4–5, laufende Nummer in Bit 0–3.
- Laut Katalog vorhanden, aber nicht geprüft: LSG 07 Reifendruck, 01/0D Klima an/aus, 03/15–19 Abfahrtszeiten, 09, 0C und 0E Einstellungen (Coming/Leaving Home, Wischer, Spiegel).
- Quelle des Schemas und der Funktionsnummern: github.com/MIGINC/BAP_RE.

## Standheizung, Bordspannung, Innenraum
- Umschalten des Modus im Lauf ändert nur die Voreinstellung, die Heizung macht im alten Modus weiter. Ablauf eines Heizstarts in 521: B0 `08`→`18`→`38`→`58`, Leistung (B5) steigt bis `FA`.
- **Wecken des Heizgeräts:** Heizen gelingt nur, wenn das Heizgerät schon wach ist (521 auf dem Bus). Beim Heizen wartet das Bedienteil nur etwa 3 s darauf und gibt dann auf; beim Lüften fordert es das Netz selbst an (`1B000046#4600480108` statt `4600010104`). Deshalb der Umweg der Box über Lüften. Danach bleibt das Heizgerät wach, die 8 s Pause ist fürs Wecken nicht nötig (kürzer nicht getestet). Die App braucht den Umweg nicht: Die Kommunikationseinheit weckt das Heizgerät mit (`1B000067#6700418414`, sonst `6700010104`) und schickt dann dieselben Befehle wie die Box, nur mit Absender 01.
- 66E B1 Bits 2–7 ist die eingestellte Laufzeit. Kalt läuft das Gebläse erst nach etwa 100 s an, warm sofort.
- **Der Bus schläft während des Heizens:** Live-Werte gibt es nur nach dem Start und beim Ausschalten. Nach dem Aus meldet 521 noch etwa 17 s, dann schläft der ganze Bus.
- **Restlaufzeit:** BAP LSG 03, Funktion 11, Byte 1 (Byte 0 = eingestellte Laufzeit).
- **Bordspannung:** 663 Byte 5, Volt = 5 + Rohwert × 0,05. Falle: Nach jedem Aufwachen (≥ 3 s Stille) kommen Startrahmen mit falschen Werten (5,0 V, 14,3 V, 17,75 V), danach läuft der Wert in etwa 3 s von 13,4 V herunter; die Tabellenoption `e15` verwirft die ersten 15 s. Gegen OBDeleven verglichen: höchstens 0,05 V Unterschied. Üblich sind 11,5 bis 12,3 V vor dem Start und 14,5 bis 14,7 V in der Fahrt.
- **Platzhalter nach dem Aufwachen** senden auch andere: 640 (Öl 20), 6B0 und 3C7 (0), 521 (Wasser 254/53). Ohne `eN` meldete der Innenraum einmal −35 °C, das Öl −40 °C.
- **Innenraumtemperatur:** 6B0 Bytes 2–3, × 0,1 − 35.
- 391 Byte 1 ist die Kühlwassertemperatur (OBD_Eng_Cool_Temp), nicht der Innenraum. BEM_05 (365) liegt nicht auf dem Komfort-CAN.

## Lenkwinkel, Wischer, ACC, Spurhalteassistent
- **Lenkwinkel (sicher):** 3DA (10 Hz, nicht in der DBC), Betrag Startbit 43, 13 Bit, × 0,1 ° am Lenkrad (0x1FFE = kein Wert), Richtung Bit 42 (0 links, 1 rechts). Anschläge 496° links, 487° rechts; geradeaus um 0, die Richtung passt in allen Kurven mit Blinker. 108 Bytes 2–4 ändern sich mit, 147 Bytes 5–6 nur in der Bewegung (Bedeutung offen). LWI_01 (086) kommt auf dem Bus nicht vor.
- **Wischerhebel (sicher):** 3D4 Byte 2: Bit 16 Tippwischen, 17 Intervall/Regensensor, 18 langsam, 19 schnell, 20 Waschanlage vorn; Bits 25–26 Empfindlichkeit (Stufe = roh + 1; Stufe 2 und 3 nur im Durchlauf gesehen).
- **Wischer läuft (sicher):** 6A6 (2 Byte): Bit 0 Motor läuft, Bit 1 Waschen, Bit 2 langsam, Bit 3 schnell, Bit 4 Parklage; Byte 1 Geschwindigkeit roh (1F langsam, 33 schnell; wahrscheinlich).
- **Regenmenge: nicht gefunden.** RLS_01 (5A0) ist auf dem Bus, ohne Signale in der DBC; Byte 0/1 sieht eher nach Helligkeit aus (Vermutung).
- **ACC (sicher, ACC_02 = 30C wie DBC):** Status Bit 61, 3 Bit (0 aus, 2 bereit, 3 aktiv, 4 übertreten); Wunschgeschwindigkeit Bit 12, 10 Bit, × 0,32 km/h (1023 = kein Wert); Zeitlücke Bit 37, 3 Bit (1–5). Tasten in 12B wie DBC. Nicht auf dem Bus: ACC_06, ACC_10, TSK_06, HCA_01, Motor_20, LH_EPS_03.
- **Begrenzer (wahrscheinlich, TSK_07 = 31E):** Status Bit 61, 3 Bit (0/2/3), Geschwindigkeit Bit 12, 10 Bit, × 0,32, Bit 55 Begrenzer gewählt.
- **Spurführung aktiv (sicher):** LDW_02 (397) Bit 62; nur innerhalb der ACC-Aktivphasen gesetzt, 0,24 s nach dem Bremsen aus. Spurhalteassistent eingeschaltet (sicher): 397 Byte 4 `50` an / `00` aus, also Bit 36 (und 38); Bits 37/39 kommen dazu, wenn Linien erkannt sind. Lenkmoment: nicht gefunden.

## Sendebefehle (BAP-Einzelrahmen `1733LL00#…`, alle am Auto getestet)
Kopf: Byte 0 = Opcode (2 SetGet, 1 Get) << 4 | LSG-Teil, Byte 1 = Funktion; die Box baut ihn selbst. Schläft das Steuergerät, geht ein Set verloren: erst GetAll (weckt), Antwort abwarten, 2,5 s, dann Set (macht `bap_senden`).
- **Standheizung (LSG 03):** 11 Laufzeit `MM 00` (10–60), 1A Modus `01` Lüften / `02` Heizen, 1B `01` an / `00` aus. Restlaufzeit in 11 Byte 1. Nach dem Modus-Set auf die Bestätigung und mindestens 1,5 s warten, sonst startet das Bedienteil im alten Modus.
- **Klima (LSG 01):** Umluft an: erst 1E `0000000100` (AUTO-Luftsteuerung aus), 1 s, dann 10 `01` (sonst setzt AUTO sie nach 1,5 s zurück); aus: 10 `00`, dann 1E `0000000300`. A/C 12 `F1`/`F0`. Gebläse 1C `0N` (schaltet AUTO aus, aber nur bei einer anderen Stufe als der laufenden). AUTO 1E `0000000300`. Sync 15 `010F`/`0000`. Luftverteilung 1E `SS GG FF 00 00` (Scheibe, Gesicht, Füße, je `0C` an; Byte 3 = 03 AUTO). Frontscheibenheizung 2D `0101`/`0001`. Scheibe Max 2E `03`/`00` (setzt Gebläse 7). Sitzheizung Fahrer 1F `0N`, Beifahrer 25 `0N`. Lenkradheizung 34 `S0 0E 00` (S Stufe 1–3 im oberen Halbbyte, E 03 an / 02 aus). Solltemperatur 1B links / 21 rechts `TT 00`, Grad = 10 + Rohwert / 10 (21,5 °C = `73`), nur bei Zündung an: Bei ausgeschalteter Zündung bestätigt das Bedienteil und fällt auf 20 °C zurück. Links zieht bei Sync rechts mit, rechts allein schaltet Sync aus.
- **Ambiente (LSG 08):** 11 Modus `00 00` aus / `01 00` manuell / `02 00` automatisch (2 Byte nötig; automatisch folgt dem Fahrmodus: Eco grün, Comfort blau, Normal und Sport rot, Individual gelbgrün). Nach dem Wechsel auf manuell nimmt das Auto erst nach etwa 1 s eine neue Farbe an. Lesbar sind auch 2A (Liste der zehn Werksfarben) und 15 (Helligkeit gesamt). 20 Farbe `RR GG BB 00`, nur Werksfarben und nur bei manuell; Ablehnung kommt als Status mit alter Farbe. 18 Türen, 19 Front, 17 Fußraum, 16 alle: Helligkeit `00`–`64`. Werksfarben: Weiß D9DDEB, Orange FFAC05, Dunkelorange FD6C37, Rot F20028, Pink FC74F0, Lila 844CDE, Blau 0066FF, Hellblau 01C0FF, Grün 00CC00, Gelbgrün B6FF39.
- **Fahrmodus (LSG 17, nur lesen):** 11 = 05 Eco, 01 Comfort, 02 Normal, 03 Sport, 07 Individual; SetGet wird ignoriert.
- **Zentralverriegelung (Kennung 184, kein BAP, 20 ms Abstand):** zu = `0050150102008C19` ×1, `0050550102008C19` ×2, `0050550002008C19` ×8, danach Doppeldruck `0000200102008C19` ×3, `0000200002008C19` ×8; auf = `00A02A0001008C19` ×3, `00A02A0000008C19` ×8. Alarmzustand: 583 oben.
  - Warum genau diese Folge: Die Kopie der App-Verriegelung hält das Komfortsteuergerät für sein eigenes Zu (593 `4102`) und schaltet den Alarm ein. Die Kopie des Schlüssels tut das nicht, sperrt aber die Türen von innen (3D0 `06`); der Doppeldruck danach hebt das auf (`02`).
  - Der Alarm lässt sich so weder ein- noch ausschalten: Die App nutzt dafür einen signierten, jedes Mal anderen Code auf 17330D02.
- **Wirkungslos, auch bei wachem Bus:** Komfortöffnen über 184 (`01540500…`) und Heckklappe über 184 (`0000800000000400`), 593 (`…A206`), die Taste 65A oder BAP 0D/1D. Beim echten Schlüssel laufen Begleitzustände mit, denen die Türen offenbar folgen: 1B00000E B3 `0A`, 583 B1 `30`, B4 `10` → `90`, B7 `08`, 593 `…8421`, dann `…0020` alle 200 ms; bei der Klappe 593 `…8526` und Pulse auf 592 alle 120 ms. Dazwischen schiebt das Komfortsteuergerät seinen Ruherahmen auf 184. BAP 0D/22 und 0D/23 (Hupen, Blinken) gibt es im Auto nicht.

## Blinken und Hupen aus der App
- Auslöser ist 5A7 (Kommunikationseinheit, sonst 1 Hz, alles 0): Byte 6 = `08` Blinken, `10` Hupen mit Blinken, jeweils alle 100 ms für 11 s, danach wieder 0. Wirkt nur bei Zündung aus. Keine Prüfsumme, kein Zähler, kein BAP.
- Das Auto blinkt, solange das Bit kommt (366 Byte 2/3 `40 1E` im 0,4-s-Takt, 14 Blinker je Durchgang). Die Lenkrad-Hupe (3D4 Bit 29) bleibt dabei 0.
- Beim Wecken durch die App meldet sich die Kommunikationseinheit im Netzmanagement mit `1B000067#6700018B84…`, beim Auslösen mit `…088780…` (Blinken) bzw. `…048B80…` (Hupen).
- Die Box ahmt das nach: Sie sendet 5A7 mit dem Bit alle 100 ms, die Kommunikationseinheit funkt jede Sekunde ihr 5A7 mit Nullen dazwischen; das Auto blinkt trotzdem durchgehend (14-mal) und hupt.

## Verbrauch und Bordcomputer
- **Motorzähler:** 107 (Motor_04) Bit 48, 15 Bit, in µl, alle 20 ms. Beginnt bei jedem Motorstart bei 0, läuft bei 32768 über (Leerlauf etwa alle 2 min, unter Last alle paar Sekunden), bleibt nach Motor aus stehen und fällt mit dem Einschlafen des Busses auf 0. Bit 63 = schon einmal übergelaufen. Größter echter Schritt 414 µl je 20 ms; daran unterscheidet die Box Überlauf und Neubeginn. Ob er bei Start-Stopp weiterläuft oder neu beginnt, ist unbekannt; die Rechnung verträgt beides.
- **Heizgerät:** 521 (STH_01) Bit 24, 13 Bit, in ml, Zähler je Heizlauf, etwa 0,7 l/h.
- **Bordcomputer:** BAP LSG 0F (`17330F10`), kommt in jeder Fahrt von selbst, auch ohne geöffnete Anzeige. Zahlen little endian, `FFFF` = kein Wert.
  - 15 momentan (Einzelrahmen, etwa 1,5-mal je Sekunde): 16 Bit × 0,1; Byte 2 = `00` l/100 km (in Fahrt, endet bei etwa 40,9), `02` l/h (Stand).
  - 18 ab Start, 19 Langzeit, 1A ab Tanken (lange Rahmen, 18 Byte): Byte 0–1 Verbrauch × 0,1 l/100 km, 6–9 Strecke × 0,1 km, 11–14 Fahrzeit in min, 15–16 Durchschnittstempo × 0,1 km/h.
  - 16 Restreichweite (Einzelrahmen): 16 Bit in km, in Schritten von 10, bei fast leerem Tank von 5. Kommt etwa 1 s nach Zündung an und bei jeder Änderung; ohne Zündung `FFFF`.
  - „ab Start“ läuft nach einer kurzen Pause weiter.
- **Weg:** Summe aus Tempo (0FD) mal Zeit, höchstens rund 1 % neben dem Kilometerstand.
- **Genauigkeit:** Motorzähler und Bordcomputer liegen in Mitschnitten ohne Funkloch weniger als 1 % auseinander. In Mitschnitten aus der Fahrt fehlen Pakete, auf der Box selbst nicht.

## Service, Tempolimit, Warnungen, Beschleunigung
- **Nächster Service (sicher):** BAP LSG 12 (`17331210`), Funktion 10 und 12 Restkilometer (Byte 1–2 little endian × 100 km), 11 und 13 Resttage (Byte 1–2). Zählt passend zu Kalender und Kilometerstand herunter. Welches Paar Inspektion und welches Ölwechsel ist, ist offen, beide sind gleich.
- **Tempolimit (sicher):** BAP LSG 21 (`17332110`), Funktion 10 (langer Rahmen), Byte 0 = `01`, Byte 1 = km/h (`1E` 30, `32` 50, `3C` 60); `0D 00` = kein Limit (Vermutung). Byte 4–5 vermutlich die Herkunft (Karte oder Kamera), weitere Bytes Zusatzzeichen. Im Vergleich mit OpenStreetMap stimmen abseits der Schilderwechsel 87 % der Strecke; auf einzelnen Straßen weicht das Auto ab (etwa 30 statt 50).
- **Warnlampen (sicher, leuchten beim Lampentest nach Zündung an):** 30B Bit 0 ABS, 1 ESP, 2 Bremse, 3 Airbag, 5 Lenkung.
- **Warnungen laut DBC, nie ausgelöst gesehen:** 65A Bit 12 Bremsbelag, 13 Bremsflüssigkeit, 15 Waschwasser, 16 Kühlmittel; 30B Bit 22 Öldruck; 3C7 Bit 13 Ölstand zu niedrig.
- **Beschleunigung (sicher):** ESP_02 (101) wie DBC. Längs: minus = Bremsen. Quer: plus = Linkskurve.
- **Unfall (Botschaft sicher, nie ausgelöst gesehen):** Airbag_01 (040), alle 50 ms, nur bei Zündung an. Byte 2: Bit 16 Front, 17 Heck, 18 Fahrerseite, 19 Beifahrerseite, 20 Überschlag, 21–23 Schwere (1 = Stufe 1, 2 und 3 = Stufe 2, 4, 5 und 7 = Stufe 3; Klartext in `vw_mlb.dbc` von opendbc, die Lage der Bits ist in `vw_mlb.dbc`, `vw_mqb.dbc` und `vw_mqbevo.dbc` gleich). Bit 24 Airbag-Lampe (Störung), 28 Diagnose, 29 Stellgliedtest, 39 Multikollisionsbremse freigeschaltet. Byte 0 Prüfsumme (CRC-8, Polynom 2F, Kennzahl 40), Byte 1 untere vier Bit Zähler.
  - Beleg: In 306.685 Botschaften aus allen Mitschnitten (24-mal Zündung an) stimmt die Prüfsumme immer, und Byte 2 ist immer 00. Gurtwarnung (Bit 32) passt zu 520, die Airbag-Lampe (Bit 24) zu 30B Bit 3, bis auf Bruchteile einer Sekunde beim Umschalten.
- **Navigation (ohne Entität):** BAP LSG 32 (`17333210`/`11`), Funktion 13 Name der Straße, auf der das Auto gerade fährt, 1D Ziel.
- **Position:** 486, Breite ab Bit 0 (27 Bit), Länge ab Bit 28 (28 Bit), je × 0,000001 Grad.
- **Handbremse:** nicht gefunden, die DBC-Bits (30B Bit 23, 3DC Bit 53) bleiben auch bei angezogener Bremse 0.
