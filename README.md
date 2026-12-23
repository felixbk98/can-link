# CAN-LINK: eigene Telematik für den Škoda Superb III

**Deutsch** | [English](README.en.md)

![Die fertige Box](bilder/box.jpg)

CAN-LINK ist eine selbst gebaute Box mit Mobilfunk und GPS. Sie hängt am Komfort-CAN des Autos, liest ihn mit und bringt das Auto als Gerät nach Home Assistant. Von dort lässt es sich auch steuern. Hersteller-App, Abo und Cloud braucht es dafür nicht.

Gebaut und getestet an einem Superb III Kombi Facelift (2019, 2.0 TSI 4x4, MQB, Infotainment Columbus, Werks-Standheizung, Kessy). Andere Autos auf MQB-Basis sind ähnlich aufgebaut, aber nicht geprüft.

## Wie es zusammenhängt

```
Auto (Komfort-CAN) ── Transceiver ── ESP32 mit LTE und GPS
                                          │  MQTT über WebSocket und TLS, Port 443
                                          ▼
                       Reverse Proxy ── Mosquitto ── Home Assistant
```

- Die Box rechnet nur um, meldet und führt Befehle aus. Automationen laufen in Home Assistant, damit sie sich ohne neue Software ändern lassen.
- Welche Botschaft welcher Wert ist, steht in einer Tabelle, die über MQTT auf die Box kommt. Ein neuer Wert ist eine neue Zeile.
- Neue Software kommt über Mobilfunk. Bewährt sie sich nicht, kehrt die Box von selbst zur vorigen zurück.

| Ordner oder Datei | Inhalt |
|---|---|
| [hardware.md](hardware.md) | Bauteile, Verkabelung, Gehäuse, Einbau |
| [verhalten.md](verhalten.md) | Was Anzeigen und Befehle genau tun und warum |
| [firmware/canlink](firmware/canlink/README.md) | Software der Box: Aufbau, Bauen, Aufspielen, Prüfen |
| [auswertung/funde.md](auswertung/funde.md) | Welche Botschaft des Autos was bedeutet, Sendebefehle |
| `auswertung/` | Hilfsprogramme und Listen zur Auswertung von Mitschnitten, zwei kurze Beispiele |
| `gehaeuse/entwurf3/` | Gehäuse zum Drucken (STL), samt Quelltext |

## Was die Box liest

Türen, Fenster, Dach, Schloss und Alarmanlage; Zündung, Motor, Tempo, Gang, Temperaturen, Bordspannung; Tank, Kilometerstand, Verbrauch, Service; Licht, Wischer, Lenkung, Gurte, Assistenten; Klima, Sitz- und Lenkradheizung, Standheizung; Tempolimit, Warnlampen, Beschleunigung, Unfall; dazu Position und Zustand der Box selbst. Jede Zeile von `firmware/canlink/tabelle/tabelle.csv` ist eine Anzeige, außer den Zeilen der Art `i` (Zustand einer festen Entität); fest eingebaute stehen in der Liste `e[]` in `main/werte.c`.

Nicht auf dem Komfort-CAN gefunden: Handbremse, Parkpiepser, Sitzheizung hinten, Innenlicht, Bremsdruck, Reifendruck als Wert, Regenmenge.

## Was die Box steuert

Gesendet wird nur mit eingeschalteter „Box Sendefreigabe“. Die Befehle der Tabelle sind fest eingebaut und am Auto getestet. Daneben gibt es für Versuche `befehl/bap`: einzelne BAP-Rahmen, nur an die Steuergeräte und Funktionen der Positivliste in `main/bap.c`. Beliebige Botschaften nimmt die Box nicht an. Spalten: P geparkt, Z Zündung an, F Fahrt.

| Funktion | In Home Assistant | P | Z | F |
|---|---|---|---|---|
| Zentralverriegelung zu/auf | Kachel „Zentralverriegelung“, Knopf „Notentriegelung“ | ja | ja, Motor aus | gesperrt |
| Standheizung an/aus, Laufzeit 10 bis 60 min, Heizen/Lüften | Schalter, zwei Auswahlen, „Standheizung Meldung“ | ja | ja | bedienbar, nicht erprobt |
| Solltemperatur links und rechts (16 bis 29,5 °C), Umluft, A/C, AUTO, Sync, Gebläse 1 bis 7, Luftverteilung, Frontscheibenheizung, Scheibe Max | Schalter, Zahl, Auswahl | - | ja | ja |
| Sitzheizung Fahrer/Beifahrer, Lenkradheizung (0 bis 3) | Auswahlen | - | ja | ja |
| Ambientelicht: Farbe, Modus, Helligkeit, Farbe je Fahrmodus, Aufblinken | Auswahlen, Zahl, Knopf, Schalter | ja, Aufblinken nur bei wachem Auto | ja | ja |
| Fahrerprofil (stellt Sitz, Spiegel, Klima und Ambientelicht um) | Auswahl „Fahrerprofil“ | ohne Nutzen, das Aufschließen wählt neu | ja, auch bei laufendem Motor und auf D | gesperrt, solange es rollt |
| Blinken, Hupen mit Blinken, je 1- bis 10-mal | Knöpfe „Signal …“, Zahlen „Signal … Anzahl“ | ja | gesperrt | gesperrt |

**Nicht möglich** (geprüft): Fenster, Panoramadach und Rollo bewegen, Heckklappe, Blinker einzeln, Hupe ohne Blinken, Fahrmodus setzen, Heckscheiben- und Spiegelheizung, Alarmanlage des Autos schalten (signierter Kanal), Kindersicherung.

## Sicherheit

- Der Umbau greift in ein Fahrzeug ein. Wer ihn nachbaut, tut das auf eigene Gefahr.
- Die Box codiert nichts, flasht keine Steuergeräte und schreibt nichts über die Diagnose. Am Auto wird nichts dauerhaft verändert: Ohne Y-Adapter und Hardwire-Kit ist es wieder im Ursprung.
- Sie hört nur mit und bestätigt im Ruhezustand nichts, damit das Auto einschlafen kann.
- Schloss, Blinker, Hupe und Fahrerprofil sperrt die Box in der Fahrt selbst, unabhängig von Home Assistant.
- Eine neue Botschaft wird zum ersten Mal nur im Stand gesendet, mit jemandem am Auto.
- Der eCall des Autos bleibt unangetastet. Die Unfallmeldung der Box ist eine Ergänzung, kein Ersatz.
- Die Box kann das Auto aufschließen. Den MQTT-Server entsprechend absichern: Wer dort senden darf, kann die Türen öffnen.

## Nachbauen

1. Teile besorgen, verkabeln, Gehäuse drucken: [hardware.md](hardware.md).
2. Server vorbereiten: ein MQTT-Broker mit WebSocket-Zugang (hier Mosquitto) hinter einem Reverse Proxy mit gültigem Zertifikat, von außen nur Port 443 (Portfreigabe im Router). Kein anonymer Zugang, ein eigener Benutzer nur für die Box mit langem Zufallspasswort, Rechte nur auf `canlink/superb/#` und `homeassistant/+/canlink_superb/#`.
3. In Home Assistant die MQTT-Integration einrichten; das Auto meldet sich von selbst an (Discovery).
4. Software bauen, über „TTL“ aufspielen und Server, Passwort und APN setzen: [firmware/canlink](firmware/canlink/README.md#aufspielen-über-ttl).
5. Für das Werkzeug `canlink.py` auf dem Server einen zweiten MQTT-Benutzer mit denselben Rechten und die Zugangsdatei `~/.canlink.ini` anlegen (Aufbau im Kopf des Scripts). Dann die Tabelle schicken: `canlink.py tabelle tabelle.csv`. Erst nur lesen und die Werte am Auto vergleichen, dann die Sendefreigabe einschalten.

## Lizenz

[MIT](LICENSE). `auswertung/vw_mqb.dbc` stammt aus [opendbc](https://github.com/commaai/opendbc) (MIT, [Lizenztext](auswertung/vw_mqb.LICENSE)), das Schema der BAP-Botschaften aus [BAP_RE](https://github.com/MIGINC/BAP_RE) (MIT).

Ein privates Projekt ohne Verbindung zu Škoda oder Volkswagen.
