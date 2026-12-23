#!/usr/bin/env python3
"""Gegenstueck zur Box auf der Server-Seite: spricht ueber MQTT mit CAN-LINK.

Zugang: Datei im INI-Format, Pfad in der Umgebungsvariable CANLINK_CONF (Standard ~/.canlink.ini):
    [mqtt]
    url = mqtt://localhost:1883        # oder wss://mqtt.example.org:443/mqtt
    user = werkzeug
    pass = ...

Aufrufe:
    canlink.py status                       Status anfordern und zeigen
    canlink.py lauschen [sekunden]          alles unter canlink/superb/# mitlesen (ohne roh)
    canlink.py tabelle <tabelle.csv>        Tabelle pruefen lassen und setzen (bleibt am Server gemerkt)
    canlink.py mitschnitt <sek> <aus.log> [kennungen]   Rohdaten holen, z. B. 60 fahrt.log 3D0,3D1
    canlink.py update <firmware.bin>        neue Software aufspielen (nur bei Zuendung aus), wartet auf die Bestaetigung
    canlink.py at "AT+CSQ"                  AT-Befehl ans Modem
    canlink.py neustart | modem
    canlink.py senden 0|1                   Sendefreigabe der Box (Standard 0)
    canlink.py sparen 0|1                   Sparbetrieb erlauben (0 gilt nur bis zur naechsten Fahrt)
    canlink.py standheizung an|aus|abfrage|"laufzeit 30"|"modus 1"
    canlink.py klima "links 21.5"|"rechts 20"  Solltemperatur (16-29.5; das Auto uebernimmt sie nicht)
    canlink.py zentralverriegelung verriegeln|entriegeln|notentriegeln   Kachel: Auf-/Zuschliessen (Sendefreigabe noetig;
                                           entriegeln nur ohne aktiven Alarm, notentriegeln immer)
    canlink.py datenvolumen null           Zaehler des Datenvolumens auf 0
    canlink.py stichtag 1-28               Datenvolumen: Beginn des Abrechnungszeitraums
    canlink.py klima "umluft an"           auch: umluft aus, auto, "auto aus", ac an|aus, sync an|aus, geblaese 1-7,
                                           frontscheibe an|aus, max an|aus, luft gesicht+fuesse+scheibe,
                                           sitz_fahrer 0-3, sitz_beifahrer 0-3, lenkrad 0-3
    canlink.py signal blinken|hupen        Blinken bzw. Hupen mit Blinken so oft wie eingestellt (nur bei Zuendung aus);
                                           signal "hupen 3" = 3-mal, "hupen 3s" = 3 s lang, "anzahl hupen 3" = einstellen
    canlink.py ambiente "farbe blau"       auch: modus aus|manuell|automatisch, helligkeit 0-100, aufblinken,
                                           je_fahrmodus an|aus, "fahrmodusfarbe eco gruen"
    canlink.py fahrer 1|2|3|4              Fahrerprofil waehlen (Fahrer 1, Fahrer 2, Fahrer 3, Gast)
    canlink.py boxalarm an|aus             Box-Alarm nach Kachel-Zu ein-/ausschalten
    canlink.py unfall zurueck|probe        Anzeige Unfall loeschen bzw. Probealarm (60 s, aktiv bleibt aus)
    canlink.py bap "lsg;funktion;opcode;hex"   BAP-Einzelrahmen (LSG 01/03/08/0D/17, optional ;absender 00|01), z. B. "1;1B;2;6400"
Braucht: pip install paho-mqtt (Version 2).
"""
import configparser
import hashlib
import json
import os
import queue
import ssl
import struct
import sys
import time
from urllib.parse import urlparse

import paho.mqtt.client as mqtt

THEMA = "canlink/superb"
STUECK = 4096


def verbinden():
    conf = configparser.ConfigParser()
    pfad = os.environ.get("CANLINK_CONF", os.path.expanduser("~/.canlink.ini"))
    if not conf.read(pfad):
        sys.exit(f"Zugangsdatei fehlt: {pfad}")
    m = conf["mqtt"]
    u = urlparse(m["url"])
    ws = u.scheme in ("ws", "wss")
    c = mqtt.Client(mqtt.CallbackAPIVersion.VERSION2, client_id=f"canlink-werkzeug-{os.getpid()}",
                    transport="websockets" if ws else "tcp")
    if ws:
        c.ws_set_options(path=u.path or "/mqtt")
    if u.scheme in ("wss", "mqtts"):
        c.tls_set_context(ssl.create_default_context())
    c.username_pw_set(m["user"], m["pass"])
    eingang = queue.Queue()
    c.on_message = lambda cl, ud, msg: eingang.put(msg)
    bereit = queue.Queue()
    c.on_connect = lambda cl, ud, flags, rc, props: bereit.put(rc)
    c.connect(u.hostname, u.port or (443 if u.scheme == "wss" else 8883 if u.scheme == "mqtts" else 1883), keepalive=30)
    c.loop_start()
    rc = bereit.get(timeout=20)
    if getattr(rc, "is_failure", False):
        sys.exit(f"Verbindung abgelehnt: {rc}")
    return c, eingang


def senden(c, unterthema, daten=b"", qos=1, merken=False):
    info = c.publish(f"{THEMA}/{unterthema}", daten, qos=qos, retain=merken)
    info.wait_for_publish(30)


def warte_antwort(eingang, befehl, sekunden, zeigen=True):
    """Wartet auf die naechste Antwort zu diesem Befehl. Rueckgabe: dict oder None."""
    ende = time.time() + sekunden
    while time.time() < ende:
        try:
            msg = eingang.get(timeout=max(0.1, ende - time.time()))
        except queue.Empty:
            break
        if msg.topic != f"{THEMA}/antwort":
            continue
        a = json.loads(msg.payload)
        if zeigen:
            print(("OK  " if a["ok"] else "FEHLER  ") + a["befehl"] + ": " + a["text"])
        if a["befehl"] == befehl:
            return a
    return None


def paket_lesen(p):
    """Zerlegt ein Rohdaten-Paket der Box (Aufbau siehe main/roh.c).
    Rueckgabe: (nummer, uhr_gestellt, verloren, [(unix_s, kennung, lang, daten), ...])"""
    if len(p) < 20 or p[:2] != b"CL" or p[2] != 1:
        raise ValueError("kein Paket der Box")
    merker = p[3]
    nummer, basis_us, verloren = struct.unpack_from("<IQI", p, 4)
    pos, zeilen = 20, []
    while pos < len(p):
        if pos + 9 > len(p):
            raise ValueError("Paket abgeschnitten")
        dt, kennung, n = struct.unpack_from("<IIB", p, pos)
        pos += 9
        if n > 8 or pos + n > len(p):
            raise ValueError("Paket abgeschnitten")
        zeilen.append(((basis_us + dt) / 1e6, kennung & 0x1FFFFFFF, bool(kennung & 0x80000000), p[pos:pos + n]))
        pos += n
    return nummer, bool(merker & 1), verloren, zeilen


def zeile_text(t, kennung, lang, daten):
    """Gleiches Format wie die Mitschnitte vom Laptop: <unixzeit> (sek.µs) can0 ID#DATEN"""
    k = ("%08X" if lang else "%03X") % kennung
    return "%.3f (%.6f) can0 %s#%s" % (t, t, k, daten.hex().upper())


def cmd_mitschnitt(c, eingang, sek, ziel, kennungen=""):
    c.subscribe([(f"{THEMA}/antwort", 1), (f"{THEMA}/roh", 0)])
    time.sleep(0.5)
    senden(c, "befehl/mitschnitt", f"{sek};{kennungen}" if kennungen else str(sek))
    erwartet, anzahl, luecken, verloren, fertig = 0, 0, 0, 0, False
    ende = time.time() + sek + 30
    with open(ziel, "w") as f:
        while time.time() < ende and not fertig:
            try:
                msg = eingang.get(timeout=1)
            except queue.Empty:
                continue
            if msg.topic == f"{THEMA}/antwort":
                a = json.loads(msg.payload)
                print(("OK  " if a["ok"] else "FEHLER  ") + a["befehl"] + ": " + a["text"])
                if a["befehl"] == "mitschnitt" and (not a["ok"] or a["text"].startswith("beendet")):
                    fertig = True
                continue
            nummer, uhr, verloren, zeilen = paket_lesen(msg.payload)
            if nummer != erwartet:
                luecken += 1
            erwartet = nummer + 1
            for z in zeilen:
                f.write(zeile_text(*z) + "\n")
            anzahl += len(zeilen)
    print(f"{anzahl} Nachrichten nach {ziel}; Luecken zwischen Paketen: {luecken}; in der Box verloren: {verloren}")


def cmd_update(c, eingang, datei):
    daten = open(datei, "rb").read()
    summe = hashlib.sha256(daten).hexdigest()
    c.subscribe(f"{THEMA}/antwort", 1)
    time.sleep(0.5)
    senden(c, "update/anfang", f"{len(daten)};{summe};")
    a = warte_antwort(eingang, "update", 60)
    if not a or not a["ok"]:
        sys.exit("Box nimmt das Update nicht an")
    for pos in range(0, len(daten), STUECK):
        senden(c, "update/daten", struct.pack(">I", pos) + daten[pos:pos + STUECK])
        # Fehlermeldungen der Box sofort beachten
        while not eingang.empty():
            msg = eingang.get()
            if msg.topic == f"{THEMA}/antwort":
                a = json.loads(msg.payload)
                print(("OK  " if a["ok"] else "FEHLER  ") + a["befehl"] + ": " + a["text"])
                if a["befehl"] == "update" and not a["ok"]:
                    sys.exit("Update abgebrochen")
    senden(c, "update/ende")
    a = warte_antwort(eingang, "update", 120)
    while a and a["ok"] and not a["text"].startswith("fertig"):
        a = warte_antwort(eingang, "update", 120)
    if not a or not a["ok"]:
        sys.exit("Update nicht bestaetigt")
    print("Box startet neu. Die neue Software gilt erst, wenn sie 10 Minuten am Stueck verbunden war; bis dahin nicht neu starten.")
    a = warte_antwort(eingang, "update", 4500)
    while a and a["ok"] and "bestaetigt" not in a["text"]:      # eine spaete Zwischenmeldung "stand=..." zaehlt nicht
        a = warte_antwort(eingang, "update", 4500)
    if not a or not a["ok"]:
        sys.exit("Neue Software hat sich nicht bestaetigt, vermutlich laeuft wieder die alte (canlink.py status)")


def main():
    if len(sys.argv) < 2:
        sys.exit(__doc__)
    befehl, arg = sys.argv[1], sys.argv[2:]
    c, eingang = verbinden()
    if befehl == "lauschen":
        c.subscribe([(f"{THEMA}/online", 1), (f"{THEMA}/status", 0), (f"{THEMA}/antwort", 1),
                     (f"{THEMA}/gps", 0), (f"{THEMA}/wert/#", 0)])
        ende = time.time() + (float(arg[0]) if arg else 1e9)
        while time.time() < ende:
            try:
                msg = eingang.get(timeout=1)
            except queue.Empty:
                continue
            print(time.strftime("%H:%M:%S"), msg.topic[len(THEMA) + 1:], msg.payload.decode("utf-8", "replace"))
    elif befehl == "status":
        c.subscribe([(f"{THEMA}/status", 0), (f"{THEMA}/online", 1)])
        time.sleep(0.5)
        senden(c, "befehl/status")
        ende = time.time() + 15
        while time.time() < ende:
            try:
                msg = eingang.get(timeout=1)
            except queue.Empty:
                continue
            print(msg.topic[len(THEMA) + 1:], msg.payload.decode("utf-8", "replace"))
    elif befehl == "tabelle":
        c.subscribe(f"{THEMA}/antwort", 1)
        time.sleep(0.5)
        senden(c, "tabelle", open(arg[0], "rb").read(), merken=True)
        if not warte_antwort(eingang, "tabelle", 30):
            print("keine Antwort (Box offline oder Tabelle unveraendert); die Tabelle ist am Server gemerkt")
    elif befehl == "mitschnitt":
        cmd_mitschnitt(c, eingang, int(arg[0]), arg[1], arg[2] if len(arg) > 2 else "")
    elif befehl == "update":
        cmd_update(c, eingang, arg[0])
    elif befehl == "at":
        c.subscribe(f"{THEMA}/antwort", 1)
        time.sleep(0.5)
        senden(c, "befehl/at", arg[0])
        warte_antwort(eingang, "at", 20)
    elif befehl in ("senden", "sparen", "standheizung", "klima", "bap", "zentralverriegelung", "datenvolumen", "stichtag", "ambiente", "boxalarm", "signal", "unfall", "fahrer"):
        c.subscribe(f"{THEMA}/antwort", 1)
        time.sleep(0.5)
        senden(c, f"befehl/{befehl}", arg[0])
        warte_antwort(eingang, befehl, 60 if befehl == "standheizung" else 45 if befehl == "signal" else 15)   # "standheizung an" braucht 30-40 s, "signal" seine Dauer plus Wecken
    elif befehl in ("neustart", "modem"):
        c.subscribe(f"{THEMA}/antwort", 1)
        time.sleep(0.5)
        senden(c, f"befehl/{befehl}")
        warte_antwort(eingang, befehl, 15)
    else:
        sys.exit(__doc__)
    c.loop_stop()
    c.disconnect()


if __name__ == "__main__":
    main()
