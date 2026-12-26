# Verhalten: Anzeigen und Befehle

Was die Anzeigen und Befehle tun und warum gerade so. Die Botschaften dazu stehen in [funde.md](auswertung/funde.md), der Aufbau der Software in [firmware/canlink](firmware/canlink/README.md), eine Übersicht der Befehle in der [README](README.md#was-die-box-steuert).

## Regeln für alle Anzeigen

- **Im Schlaf:** Was sich am geparkten Auto ändern kann (Temperaturen, Spannung, alles vom Heizgerät, Motorwerte), zeigt „nicht verfügbar“ (Tabellenoption `l`). Was sich nicht ändern kann (Türen, Schloss, Fenster, Licht, Tank, Ölstand, Kilometer, Klima-Bedienung, Lenkung, Wischer, Fahrmodus), behält den letzten Wert.
- **Bei Zündung aus** behauptet keine Anzeige etwas, das nicht sein kann. Manche Werte lässt das Auto beim Abstellen auf dem Fahrwert stehen; dafür gibt es die Option `zR` (Gurte „Nicht angelegt“, „ACC Status“ „Aus“, „ACC Wunschgeschwindigkeit“ „unbekannt“). Die Fahrstufe trägt `h` und bleibt auf P, weil das Auto einen Leerwert nachschiebt.
- **Warnungen** zeigen Ja/Nein, auch „Motor Kontrollleuchte“ und „Tank Reserve“; neue ebenso anlegen (Art `s` mit `t0=Nein/1=Ja`). Die Lampen tragen `m10`, die Motorkontrollleuchte `m5`: Sie leuchten bei jedem Einschalten der Zündung zur Probe und zählen erst, wenn der Motor so viele Sekunden läuft.
- **Namen:** „Bereich Teil Eigenschaft“, Kennung `<art>.superb_<name>`. Eine feste Entität darf nie so heißen wie eine Tabellenzeile, die noch auf einer Box gespeichert sein kann, sonst nimmt das Abmelden der alten Zeile sie mit.
- **Bedienbares** ist grau, solange die Box nicht verbunden ist, weil ein Befehl dann verfiele. Das gilt auch für jeden neuen Eintrag.
- **Nach einem Reset** von Home Assistant steht alles auf „unbekannt“, bis das Auto den Wert zum ersten Mal sendet. Knöpfe zeigen immer „unbekannt“, bis sie einmal gedrückt wurden.

## Bedingungen für Befehle

- Klima, Sitz- und Lenkradheizung nur bei Zündung an (`wert/bedienbar_zuendung`). Sonst lehnt auch die Box ab, statt das Auto zu wecken.
- Zentralverriegelung und Notentriegelung nur im Stand bei stehendem Motor (`wert/bedienbar_stand`), Blinken und Hupen nur bei Zündung aus.
- „Ambientefarbe je Fahrmodus“ nur im Modus manuell, „Ambiente aufblinken“ nur bei wachem Auto.
- Ambientefarbe, Modus und Helligkeit gehen auch aus dem Schlaf: Das Auto wacht auf, bestätigt den Wert und bleibt dabei dunkel.
- Die Standheizung hat außer der Verbindung keine Bedingung und geht auch bei schlafendem Auto.

## Zentralverriegelung und Alarmanlage

- Begriffe, nur diese: **Auto abgeschlossen**, **Tür von innen gesperrt**, **Alarm bei Öffnen**, **Alarm bei Bewegung innen**.
- **Kachel zu** verriegelt wie der Schlüssel mit Doppeldruck: kein Alarm des Autos, Türen von innen zu öffnen, Spiegel klappen an. Das Auto selbst weiß davon nichts: Die Schlosstaste innen bleibt dunkel, ihr erster Druck heißt „zu“, erst der zweite entriegelt.
- **Kachel auf** entriegelt nur, wenn die Alarmanlage des Autos aus ist; das prüft die Box frisch, auch aus dem Schlaf. Nach dem Abschließen mit Schlüssel, Kessy oder App ist sie an und die Kachel „nicht verfügbar“ (Home Assistant kann nicht „verriegelt“ zeigen und zugleich sperren). Ob abgeschlossen ist, zeigt dann „Auto abgeschlossen“. Faustregel: über Home Assistant nur aufschließen, was darüber abgeschlossen wurde.
- **Notentriegelung** öffnet immer. Ist die Alarmanlage an, geht beim Öffnen einer Tür der Alarm los; die Auf-Taste am Schlüssel beendet ihn.
- Selbstverriegeln beim Anfahren und die Schlosstaste innen schalten keinen Alarm ein, danach geht die Kachel normal.
- **„Alarmanlage“** zeigt „Aus“, „Scharf“, „Einbruch: <Grund>“ oder „Unbekannt“ (seit dem Start der Box noch nichts vom Auto gehört). Scharf ist sie, wenn die Alarmanlage des Autos an ist oder nach Kachel zu; dann passt die Box selbst auf. Tür, Heckklappe, Zündung oder Entriegeln von innen gelten als Einbruch, außer der Besitzer öffnet (Funkschlüssel, Kessy, App, Kachel). Der Grund übersteht einen Neustart. Regeln im Einzelnen: Kopf von `main/boxalarm.c`.
- Nach einem Neustart der Box sind Alarmanlage, „Schloss letzte Aktion/Auslöser“ und „Spiegel eingeklappt“ unbekannt, bis das Auto aufwacht bzw. das Ereignis wieder vorkommt.

## Standheizung

- „An“ ist ein fester Ablauf von 30 bis 40 s: Fehlerstatus prüfen (ungleich 0: kein Start), Auto wecken, Bordspannung messen. Schläft das Heizgerät und ist Heizen gewählt, schaltet die Box kurz Lüften ein (das weckt es), aus und nach 8 s Heizen ein. Home Assistant zeigt „Startet“, dann den Endstand samt Spannung.
- Die Hersteller-App weckt das Heizgerät ohne diesen Umweg. Das nachzubauen hieße, ein fremdes Steuergerät nachzuahmen.
- Beim Heizen schläft der Bus: Werte gibt es nur nach dem Start und beim Ausschalten. Die Box weckt dafür nicht (Batterie), rechnet das Ende selbst aus und stellt den Schalter auf aus. Meldet das Auto etwas anderes, gilt das Auto. Nach höchstens 60 min schaltet es selbst ab.
- Starts seit der letzten Fahrt werden gezählt, auch die am Auto. Eine Höchstzahl oder Spannungssperre hat die Box nicht. Keine kurzen An-Aus-Versuche beim Heizen.
- Lüften startet bei laufendem Motor nicht, Heizen schon. Das Display im Auto zeigt einen Start aus der Ferne nie an.
- „Standheizung Pumpe“ geht bei Kälte auch in der Fahrt an: Das Heizgerät heizt bei laufendem Motor von selbst mit.

## Klima

- **Solltemperatur:** in halben Schritten wie am Drehregler. Ist Sync an, stellt der linke Regler beide Seiten; der rechte allein schaltet Sync aus.
- „Klima AUTO“ hat im Auto keinen Aus-Befehl. „Aus“ stellt das Gebläse deshalb kurz auf die Nachbarstufe und zurück, das schaltet die Automatik ab wie von Hand. Dieselbe Stufe noch einmal zu stellen wirkt nicht.

## Ambientelicht

- Es gehen nur die zehn Werksfarben, und nur im Modus manuell; vor dem Setzen einer Farbe schaltet die Box selbst dorthin. Der Modus hängt am Fahrerprofil.
- **Farbe je Fahrmodus:** Die Zuordnung liegt auf der Box und geht ohne Home Assistant. Gesetzt wird bei jedem Wechsel des Fahrmodus und beim Aufschließen (dann die Farbe für Normal, darin startet das Auto immer). Eine im Infotainment gewählte Farbe hält deshalb nur bis dahin. Im Infotainment sollte „manuell“ eingestellt sein, sonst blitzt beim Wechsel die Werksfarbe auf; steht das Licht auf aus oder automatisch, ändert die Box nichts.
- **Aufblinken:** Türen und Front gehen auf 0, 0,7 s dunkel, dann zurück; der Fußraum bleibt. Mehrfach heißt Knopf mehrfach, mit gut 2 s Abstand.
- „Orange“ (FFAC05) ist im Auto die zweite Farbe von links und sieht gelb aus (`auswertung/ambiente-farben-foto.jpg`).

## Blinken und Hupen

- Den Takt gibt das Auto vor, solange das Signal kommt: Blinken alle 0,8 s, Hupen etwa alle 2,3 s. Die Box rechnet die Anzahl in Sendedauer um. Eigene Rhythmen gehen nicht: Zwei kurze Hupsignale hintereinander gaben drei Töne.
- „Hupe am Lenkrad“ zeigt nur die Hupe am Lenkrad, nicht die Signale der Box. Die Option `k` reicht jeden Wechsel einzeln nach, sonst verschmelzen zwei kurze Stöße.

## Fahrerprofil

- Das Auto hält Ambientelicht, Klima, Sitz und Spiegel, Assistenten und den Fahrmodus Individual je Profil und stellt sie beim Einsteigen nach dem Schlüssel um; die Anzeigen wechseln mit. Bei schwacher 12-V-Batterie fährt der Sitz manchmal nicht.
- Die Auswahl „Fahrerprofil“ ist zugleich die Anzeige und folgt auch einem Wechsel im Infotainment. In der Fahrt wird sie nicht grau, sonst wäre der Fahrer nicht zu sehen; die Box lehnt den Wechsel dann ab. Das Auto nähme das Profil zwar an, stellte Sitz und Spiegel aber nicht um.
- Die Farben je Fahrmodus gelten für alle Fahrer.

## Verbrauch und Fahrwerte

- **„Letzte Fahrt“** rechnet die Box aus dem Zähler des Motors. Der Wert „ab Start“ des Autos zieht Fahrten mit kurzer Pause zusammen und endet bei 40,9 l/100 km. Eine Pause unter 2 min zählt zur selben Fahrt. Der Sprit der Standheizung fehlt, weil der Bus beim Heizen schläft.
- **Beschleunigung:** gemeldet wird der Spitzenwert seit der letzten Meldung (Option `gN`), sonst ginge ein kurzes starkes Bremsen verloren.
- **Lenkung:** „Lenkung Winkel“ trägt die Richtung im Vorzeichen, Minus ist links (Option `v42`, die Botschaft sendet Betrag und Richtung getrennt). Gemeldet wird der größte Ausschlag seit der letzten Meldung (`g5`), damit die Spitze einer Kurve nicht verloren geht; unter 0,5° gilt als geradeaus. Eine eigene Anzeige für die Richtung gibt es nicht: Sie spränge bei Geradeausfahrt im Sekundentakt.
- **ACC:** Die Wunschgeschwindigkeit behält in der Fahrt den letzten Wert, solange das Auto keinen meldet.
- **Kilometerstand:** ein Zähler (Option `c`), damit die Statistik in Home Assistant die gefahrenen Kilometer je Zeitraum zeigt statt eines Mittelwerts.
- **Service:** Das Auto führt zwei Fälligkeiten (vermutlich Inspektion und Ölwechsel), gezeigt wird die frühere.
- **ESP:** „Ja“ für wenige Sekunden heißt Eingriff, dauerhaft „Ja“ heißt Störung. Die ABS-Lampe leuchtet nur bei einer Störung.
- Öldruck, Ölstand, Bremsbelag, Bremsflüssigkeit, Wischwasser und Kühlmittel stammen aus der DBC-Datei und haben noch nie ausgelöst.
- **Fernlicht** zeigt, ob es wirklich leuchtet, nicht ob der Assistent gewählt ist. Blendet der Assistent selbst auf, fehlt die Anzeige vermutlich.

## Position und Abschleppen

In der Fahrt meldet die Box die Position alle paar Sekunden, im Stand nur die letzte. Im Schlaf prüft sie stündlich und meldet unter `wert/bewegt` die Meter seit dem Parkplatz, wenn das Auto ohne wachen Bus weggekommen ist; dann verfolgt sie es.

## Unfall

- „Superb Unfall“ springt nur auf „Ja“, wenn das Airbag-Steuergerät einen Aufprall meldet, nicht bei der Airbag-Lampe. Nötig sind drei gültige Botschaften in Folge; Diagnose und Stellgliedtest zählen nicht.
- Die Anzeige bleibt nach Funkloch, Zündung aus und Neustart stehen, bis „Unfall zurücksetzen“ sie löscht oder das Steuergerät frühestens nach 24 Stunden wieder „kein Unfall“ sendet.
- `canlink.py unfall probe` geht durch dieselbe Auswertung, „Superb Unfall“ bleibt dabei aus. Eine echte Auslösung lässt sich nicht erproben.
- Grenzen: Leichte Rempler und alles bei Zündung aus erkennt das Auto nicht. Reißt der Aufprall die Stromversorgung sofort ab, kommt keine Meldung.
- Der eigene Notruf des Autos hängt am 2G-Netz und fällt mit dessen Abschaltung bei diesem Baujahr voraussichtlich weg.
