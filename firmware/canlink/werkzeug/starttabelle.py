#!/usr/bin/env python3
"""Baut die Starttabelle der Box aus der oeffentlichen VW-MQB-Tabelle (opendbc) und einer Auswahl.
Aufruf: starttabelle.py <vw_mqb.dbc> > rohling.csv
Das Ergebnis ist ein Rohling zum Abschauen: Die Namen weichen von tabelle/tabelle.csv ab, und die Box lehnt ihn ab, solange
fahrt_tempo, motor_laeuft und zuendung_an fehlen. Nie ueber die fertige Tabelle schreiben.
Neue Werte aus eigenen Mitschnitten kommen als weitere Zeilen von Hand dazu (Abschnitt unten in der CSV)."""
import sys
import cantools

# DBC-Signal: (name, titel, einheit, art, klasse, abstand_s)
AUSWAHL = {
    "KBI_Kilometerstand": ("kilometerstand", "Kilometerstand", "km", "s", "distance", 60),
    "KBI_Inhalt_Tank": ("tank_liter_grob", "Tankinhalt (grob)", "L", "s", "", 60),
    "KBI_Tankinhalt_hochaufl": ("tank_liter", "Tankinhalt", "L", "s", "", 60),
    "KBI_Tankfuellstand_Prozent": ("tank_prozent", "Tankfüllstand", "%", "s", "", 60),
    "KBI_Tankwarnung": ("tank_warnung", "Tankwarnung", "", "b", "problem", 0),
    "KBI_Aussen_Temp_gef": ("aussentemperatur", "Außentemperatur", "°C", "s", "temperature", 60),
    "KBI_angez_Geschw": ("tempo_anzeige", "Tempo (Anzeige)", "km/h", "s", "speed", 5),
    "KBI_Standzeit_02": ("standzeit", "Standzeit", "s", "s", "duration", 60),
    "ESP_v_Signal": ("tempo", "Tempo", "km/h", "s", "speed", 5),
    "ZAS_Kl_15": ("zuendung", "Zündung", "", "b", "power", 0),
    "ZAS_Kl_S": ("schluessel_kontakt", "Schlüssel erkannt (Kl. S)", "", "b", "", 0),
    "MO_Motor_laeuft": ("motor_laeuft", "Motor läuft", "", "b", "running", 0),
    "MO_Fahrer_bremst": ("bremse", "Bremse getreten", "", "b", "", 0),
    "MO_Kuehlmittel_Temp": ("kuehlmittel_temperatur", "Kühlmitteltemperatur", "°C", "s", "temperature", 30),
    "MO_Oel_Temp": ("oel_temperatur", "Öltemperatur", "°C", "s", "temperature", 30),
    "MO_Ansaugluft_Temp": ("ansaugluft_temperatur", "Ansauglufttemperatur", "°C", "s", "temperature", 60),
    "MO_Anzeigedrehz": ("drehzahl", "Drehzahl", "rpm", "s", "", 5),
    "MO_Ladedruck": ("ladedruck", "Ladedruck", "bar", "s", "pressure", 10),
    "WIV_Oelstand": ("oelstand", "Ölstand", "%", "s", "", 300),
    "MO_OBD2_Lampe": ("motorkontrollleuchte", "Motorkontrollleuchte", "", "b", "problem", 0),
    "WBA_Fahrstufe_02": ("fahrstufe", "Fahrstufe", "", "s", "", 0),
    "WBA_eing_Gang_02": ("gang", "Eingelegter Gang", "", "s", "", 1),
    "KL_Charisma_FahrPr": ("fahrmodus", "Fahrmodus", "", "s", "", 0),
    "KL_AC_Schalter": ("klima_ac", "Klima AC", "", "b", "", 0),
    "KL_Zustand": ("klima_an", "Klima an", "", "b", "", 0),
    "BCM1_Standlicht_Anf": ("standlicht", "Standlicht", "", "b", "light", 0),
    "BCM1_Abblendlicht_Anf": ("abblendlicht", "Abblendlicht", "", "b", "light", 0),
    "BCM_Rueckfahrlicht_Anf": ("rueckfahrlicht", "Rückfahrlicht", "", "b", "light", 0),
    "LH_Bremslicht_H_aktiv": ("bremslicht", "Bremslicht", "", "b", "light", 0),
    "Hazard_Switch": ("warnblinker", "Warnblinker", "", "b", "", 0),
    "Left_Turn_Exterior_Bulb_1": ("blinker_links", "Blinker links", "", "b", "", 1),
    "Right_Turn_Exterior_Bulb_1": ("blinker_rechts", "Blinker rechts", "", "b", "", 1),
    "BCM1_Warnblink_Taster": ("warnblink_taster", "Warnblink-Taster", "", "b", "", 0),
    "DI_Display_Nachtdesign": ("nachtdesign", "Anzeige Nachtdesign", "", "b", "", 0),
    "AB_Gurtschloss_FA": ("gurt_fahrer", "Gurtschloss Fahrer (roh)", "", "s", "", 0),
    "AB_Gurtschloss_BF": ("gurt_beifahrer", "Gurtschloss Beifahrer (roh)", "", "s", "", 0),
    "STH_Heizleistung": ("standheizung_leistung", "Standheizung Heizleistung (roh)", "", "s", "", 5),
    "STH_Wassertemp": ("standheizung_wassertemperatur", "Standheizung Wassertemperatur", "°C", "s", "temperature", 30),
    "STH_Pumpe_ein": ("standheizung_pumpe", "Standheizung Pumpe", "", "b", "running", 0),
    "STH_LED": ("standheizung_led", "Standheizung LED", "", "b", "", 0),
    "STH_Geblaese": ("standheizung_geblaese", "Standheizung Gebläse", "", "b", "", 0),
    "STH_Zusatzheizung": ("standheizung_zuheizer", "Zuheizer aktiv", "", "b", "", 0),
    "STH_Fehlerstatus": ("standheizung_fehlerstatus", "Standheizung Fehlerstatus (roh)", "", "s", "", 0),
}

db = cantools.database.load_file(sys.argv[1], strict=False)
print("# CAN-LINK Starttabelle (Superb III). Format: siehe firmware/canlink/main/tabelle.h")
print("# name;kennung;startbit;laenge;folge;vorzeichen;faktor;versatz;einheit;art;klasse;abstand_s;titel")
print("# --- aus opendbc vw_mqb.dbc (erzeugt von werkzeug/starttabelle.py) ---")
gefunden = set()
for m in sorted(db.messages, key=lambda m: m.frame_id):
    kennung = ("%08X" if m.is_extended_frame else "%03X") % m.frame_id
    for s in m.signals:
        if s.name not in AUSWAHL or s.name in gefunden:
            continue
        gefunden.add(s.name)
        name, titel, einheit, art, klasse, abstand = AUSWAHL[s.name]
        print(";".join([name, kennung, str(s.start), str(s.length),
                        "le" if s.byte_order == "little_endian" else "be", "s" if s.is_signed else "u",
                        "%.10g" % float(s.scale), "%.10g" % float(s.offset), einheit, art, klasse, str(abstand), titel]))
fehlt = set(AUSWAHL) - gefunden
if fehlt:
    sys.exit("nicht in der DBC: " + ", ".join(sorted(fehlt)))
print("# --- aus eigenen Mitschnitten (von Hand ergaenzen) ---")
