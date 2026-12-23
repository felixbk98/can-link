// Auftraege aus MQTT. Die MQTT-Aufgabe reiht nur ein; abgearbeitet wird hier, damit lange Arbeiten
// (Tabelle speichern, Update schreiben) den Empfang nicht aufhalten.
//
//   THEMA/tabelle            ganze Zuordnungstabelle (gemerkt, siehe tabelle.h)
//   THEMA/befehl/status      Status sofort melden
//   THEMA/befehl/neustart    Box neu starten
//   THEMA/befehl/mitschnitt  "sekunden" oder "sekunden;3D0,3D1"; "0" beendet
//   THEMA/befehl/at          AT-Befehl ans Modem (Diagnose)
//   THEMA/befehl/modem       Mobilfunkverbindung neu aufbauen
//   THEMA/befehl/sparen      "1" oder "0": Sparbetrieb erlauben oder abschalten (gespeichert; "0" gilt bis zur naechsten Fahrt)
//   THEMA/update/...         siehe ota.c
// Befehle an das Auto (senden auf dem CAN-Bus, nur mit Freigabe, siehe bap.c):
//   THEMA/befehl/senden      "1" oder "0": Sendefreigabe (bleibt gespeichert, Standard 0)
//   THEMA/befehl/standheizung  "an" | "aus" | "laufzeit <10|20|30|40|50|60>" | "modus <1|2>" | "abfrage"
//   THEMA/befehl/klima       "links 21.5" | "rechts 21.5" (16-29.5 Grad, Schritt 0.5; das Auto uebernimmt sie nicht) | "umluft an|aus" | "auto" |
//                            "auto aus" | "ac an|aus" | "sync an|aus" | "frontscheibe an|aus" | "max an|aus" | "luft gesicht+fuesse+scheibe" | "geblaese 1-7" | "sitz_fahrer 0-3" | "sitz_beifahrer 0-3" | "lenkrad 0-3"
//   THEMA/befehl/ambiente    "farbe <werksfarbe>" (setzt Modus manuell) | "modus aus|manuell|automatisch" | "helligkeit 0-100"
//                            | "aufblinken" | "je_fahrmodus an|aus" | "fahrmodusfarbe <modus> <farbe>", siehe ambiente.c
//   THEMA/befehl/boxalarm    "an" | "aus": Box-Alarm nach Kachel-Zu (gespeichert), siehe boxalarm.c
//   THEMA/befehl/unfall      "zurueck" (Anzeige Unfall loeschen) | "probe" (Probealarm, siehe unfall.c)
//   THEMA/befehl/fahrer      "1".."4": Fahrerprofil waehlen (Fahrer 1, Fahrer 2, Fahrer 3, Gast)
//   THEMA/befehl/bap         "lsg;funktion;opcode;hexdaten[;absender]" (hex), z. B. "1;1B;2;6400"; LSG 01/03/08/0D/17,
//                            SetGet nur nach der Positivliste in bap.c; absender 00 (Infotainment, Standard) oder 01
//   THEMA/befehl/stichtag    "1".."28": Datenvolumen, erster Tag des Abrechnungszeitraums (gespeichert)
//   THEMA/befehl/datenvolumen "null": Zaehler des Datenvolumens auf 0 setzen (beim Zuruecksetzen von HA)
//   THEMA/befehl/zentralverriegelung  "verriegeln" | "entriegeln" | "notentriegeln": die HA-Schloss-Entitaet (Kachel)
//                            und der Knopf Notentriegelung. Verriegeln schliesst ueber 184 zu (ohne Alarm, ohne Tuer
//                            von innen gesperrt). Entriegeln oeffnet nur, wenn kein Alarm aktiv ist (583 frisch
//                            gelesen), sonst verweigert es. Notentriegeln oeffnet immer: ist
//                            der Alarm an, bleibt er an und loest beim Oeffnen einer Tuer aus.
#include "canlink.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/queue.h"
#include "esp_system.h"
#include "esp_timer.h"

typedef struct {
    char thema[96];
    uint8_t *daten;
    size_t n;
} auftrag_t;

static QueueHandle_t s_q;

void befehl_einreihen(const char *thema, uint8_t *daten, size_t n)
{
    auftrag_t a;
    snprintf(a.thema, sizeof a.thema, "%s", thema);
    a.daten = daten;
    a.n = n;
    // Ist die Schlange voll, wartet die MQTT-Aufgabe: so staut sich ein Update, statt Stuecke zu verlieren.
    if (!s_q || xQueueSend(s_q, &a, pdMS_TO_TICKS(30000)) != pdTRUE) free(daten);
}

// Standheizung ueber BAP (LSG 03), so wie das Infotainment sie bedient.
// Meldung fuer HA (Sensor "Standheizung Meldung"). Bei abgelehntem "an" wird zusaetzlich der bekannte
// Zustand neu gemeldet, damit der Schalter in HA sofort zurueckspringt.
volatile bool g_meldung_sh, g_meldung_zv;

// Nach einem HA-Reset sind die gemerkten Meldungen weg; ohne Meldung seit dem Start der Box "Bereit" statt "unbekannt".
void meldungen_start(void)
{
    if (!g_meldung_sh) mqtt_melden("wert/standheizung_meldung", "Bereit", 1, true);
    if (!g_meldung_zv) mqtt_melden("wert/zentralverriegelung_meldung", "Bereit", 1, true);
}

void sh_meldung(const char *text, bool zustand_neu)
{
    g_meldung_sh = true;
    mqtt_melden("wert/standheizung_meldung", text, 1, true);
    if (zustand_neu) {
        uint64_t r = 0;
        werte_roh("standheizung_ein", &r);
        mqtt_melden("wert/standheizung_ein", r ? "1" : "0", 1, true);
    }
}

// Ein BAP-Set an die Standheizung (LSG 03). false + Meldung, wenn es nicht hinausging.
static bool sh_set(int fct, uint8_t wert, char *r, size_t rn)
{
    uint8_t d[1] = {wert};
    return bap_senden(0x03, fct, 2, d, 1, r, rn);
}

// Wartet bis zu ms, bis die Heizung selbst (521) frisch gemeldet hat.
static bool sh_heizgeraet_wach(int ms)
{
    for (int t = 0; ; t += 100) {
        double w;
        uint32_t alter;
        if (werte_wert("standheizung_fehlerstatus", &w, &alter) && alter < 1500) return true;
        if (t >= ms) return false;
        vTaskDelay(pdMS_TO_TICKS(100));
    }
}

// Bus wecken (falls noetig) und die Bordspannung lesen, sobald 663 ueber 1 s stabil ist (werte_bordspannung).
// Der Bus bleibt nach dem Wecken per Abfrage nur etwa 12 s wach; schlaeft er ein, wird bis zu dreimal neu geweckt.
static bool spannung_lesen(double *v)
{
    char r[64];
    for (int versuch = 0; versuch < 3; versuch++) {
        if (!can_bus_aktiv()) {
            uint8_t leer[1];
            if (!bap_senden(0x03, 0x01, 1, leer, 0, r, sizeof r)) return false;   // GetAll weckt
            vTaskDelay(pdMS_TO_TICKS(500));
        }
        for (int t = 0; t < 12000 && can_bus_aktiv(); t += 250) {
            if (werte_bordspannung(v)) return true;
            vTaskDelay(pdMS_TO_TICKS(250));
        }
    }
    return false;
}

// Modus setzen und abwarten, bis das Bedienteil ihn uebernommen hat. Modus und Start im selben Augenblick
// gesendet -> Bedienteil startet noch im alten Modus (von Hand lagen 0,75 s dazwischen). Deshalb: Bestaetigung
// (FCT 1A) abwarten und mindestens 1,5 s nach dem Set, erst dann Start.
static bool sh_modus(uint8_t modus, char *r, size_t rn)
{
    if (!sh_set(0x1A, modus, r, rn)) return false;
    for (int t = 0; t <= 4000; t += 100) {
        double w;
        uint32_t alter;
        if (t >= 1500 && werte_wert("standheizung_modus", &w, &alter) && alter <= (uint32_t)t && (int)w == modus) return true;
        vTaskDelay(pdMS_TO_TICKS(100));
    }
    snprintf(r, rn, "Modus %u nicht bestaetigt", (unsigned)modus);
    return false;
}

// "an" als fester Ablauf: Heizen aus dem Schlaf scheitert, weil die Heizung nicht aufwacht.
// Lueften weckt sie. Deshalb bei schlafender Heizung: Lueften an, warten auf 521, aus, 8 s, Heizen an.
// In HA sichtbar ist nur: startet, dann heizt (g_sh_verbergen, ein Start im Zaehler).
static void standheizung_an(void)
{
    char r[64], m[120], vt[24] = "";
    uint64_t f;
    double v;
    if (werte_roh("standheizung_fehlerstatus", &f) && f) {
        snprintf(m, sizeof m, "Nicht gestartet: Fehlerstatus %u", (unsigned)f);
        sh_meldung(m, true);
        antwort("standheizung", false, "%s", m);
        return;
    }
    sh_meldung("Startet", false);
    if (spannung_lesen(&v)) {
        snprintf(vt, sizeof vt, ", Batterie %.2f V", v);
        for (char *c = vt; *c; c++) if (*c == '.') *c = ',';
    } else {
        snprintf(vt, sizeof vt, ", Batterie unbekannt");
    }
    uint64_t modus = 2;
    werte_roh("standheizung_modus", &modus);
    bool ok;
    if (modus == 1 || sh_heizgeraet_wach(0)) {
        ok = sh_set(0x1B, 1, r, sizeof r);                       // Lueften, oder Heizgeraet schon wach
    } else {
        g_sh_verbergen = true;
        bap_sh_ablauf(true);
        ok = sh_modus(1, r, sizeof r) && sh_set(0x1B, 1, r, sizeof r);
        if (ok && !sh_heizgeraet_wach(10000)) { snprintf(r, sizeof r, "Heizgeraet wacht nicht auf"); ok = false; }
        if (ok) ok = sh_set(0x1B, 0, r, sizeof r);
        if (ok) { vTaskDelay(pdMS_TO_TICKS(8000)); ok = sh_modus(2, r, sizeof r) && sh_set(0x1B, 1, r, sizeof r); }
        if (!ok) { char r2[64]; sh_set(0x1B, 0, r2, sizeof r2); sh_set(0x1A, 2, r2, sizeof r2); }
        vTaskDelay(pdMS_TO_TICKS(3000));                          // Endstand abwarten, dann melden
        bap_sh_ablauf(false);
        g_sh_verbergen = false;
    }
    if (ok) snprintf(m, sizeof m, "Start gesendet%s", vt);
    else snprintf(m, sizeof m, "Nicht gestartet: %s%s", r, vt);
    sh_meldung(m, !ok);
    antwort("standheizung", ok, "%s", m);
}

static void standheizung(const char *text)
{
    uint8_t d[2] = {0, 0};
    int fct, op = 2, n = 1;
    char r[64];
    int x;
    if (!strcmp(text, "an")) { standheizung_an(); return; }
    else if (!strcmp(text, "aus"))    { fct = 0x1B; d[0] = 0; }
    else if (!strcmp(text, "abfrage")) { fct = 0x01; op = 1; n = 0; }   // GetAll: Steuergeraet meldet alles
    else if (sscanf(text, "laufzeit %d", &x) == 1 && x >= 10 && x <= 60 && x % 10 == 0) { fct = 0x11; d[0] = (uint8_t)x; n = 2; }
    else if (sscanf(text, "modus %d", &x) == 1 && (x == 1 || x == 2)) { fct = 0x1A; d[0] = (uint8_t)x; }
    else { antwort("standheizung", false, "an | aus | laufzeit 10|20|..|60 | modus 1|2 | abfrage"); return; }
    bool ok = bap_senden(0x03, fct, op, d, n, r, sizeof r);
    antwort("standheizung", ok, "%s", r);
    if (fct == 0x1B) {
        char m[96];
        if (ok) snprintf(m, sizeof m, "Ausschalten gesendet");
        else snprintf(m, sizeof m, "Nicht gesendet: %s", r);
        sh_meldung(m, !ok);
    }
}

// Auf-/Zuschliessen ueber 184 (Befehl des Komfortsteuergeraets an die Tueren), nachgespielt aus Mitschnitten.
// Teile "id;hex;anzahl;abstand_ms", getrennt durch "|", hoechstens 40 Rahmen, nur 184 und 593.
// SCHLOSS_ZU_ZWEI = Kopie des Schluessel-Zu (3D0 Byte 0 = 0x06, kein 593, 583 bleibt 0x80 = kein Alarm) plus
// Doppeldruck-Nachschlag: 06 -> 02 (verriegelt, Tuer von innen zu oeffnen), Oeffnen von innen ohne
// Alarm. Die Kopie der App-Verriegelung taugt nicht: das Auto schaltet dabei seinen Alarm ein.
static const char *SCHLOSS_AUF      = "184;00A02A0001008C19;3;20|184;00A02A0000008C19;8;20";
static const char *SCHLOSS_ZU_ZWEI  = "184;0050150102008C19;1;20|184;0050550102008C19;2;20|184;0050550002008C19;8;20|184;0000200102008C19;3;20|184;0000200002008C19;8;20";

// Klartext-Meldung der Kachel (Sensor "Zentralverriegelung Meldung"), nur wenn ein Thema angegeben ist.
static void zv_melden(const char *thema, const char *text)
{
    g_meldung_zv = true;
    if (thema) mqtt_melden(thema, text, 1, true);
}

// Kern des Auf-/Zuschliessens: baut die Rahmen aus "folge", prueft Freigabe und Stillstand, weckt den Bus und sendet.
// Bei alarm_pruefen (Entriegeln und jeder Testbefehl) wird nach dem Wecken auf drei aufeinanderfolgende 583-Rahmen mit
// Byte 2 == 0x80 gewartet (juengster <= 1,5 s alt, hoechstens 3 s warten); nur dann wird gesendet. So loest das Oeffnen
// eines Autos mit aktivem Alarm keinen Alarm aus. meldung = Thema fuer die Klartext-Meldung der Kachel (oder NULL fuer
// den Testbefehl). erfolg/nicht = Grundform der Meldung ("Verriegelt"/"Entriegelt", "Nicht verriegelt"/"Nicht entriegelt").
static bool senden_vorbereiten(const char *name, bool alarm_pruefen, const char *meldung, const char *nicht, bool nur_aus, bool *geweckt_aus);

static bool schloss_senden(const char *folge, const char *name, bool alarm_pruefen,
                           const char *meldung, const char *erfolg, const char *nicht)
{
    char m[96];
    can_nachricht_t frames[40];
    int abstand[40], n = 0;
    const char *p = folge;
    while (*p) {
        unsigned id, anz, ab;
        char hex[17] = "";
        if (sscanf(p, "%x;%16[0-9A-Fa-f];%u;%u", &id, hex, &anz, &ab) != 4 || (id != 0x184 && id != 0x593)
            || strlen(hex) % 2 || !anz || anz > 40 || ab < 10 || ab > 1000 || n + (int)anz > 40) {
            antwort(name, false, "Folge ungueltig (nur 184/593, max 40 Rahmen)");
            return false;
        }
        can_nachricht_t r = {0};
        r.id = id;
        r.dlc = (uint8_t)(strlen(hex) / 2);
        for (int i = 0; i < r.dlc; i++) { unsigned b; sscanf(hex + 2 * i, "%2x", &b); r.d[i] = (uint8_t)b; }
        for (unsigned k = 0; k < anz; k++) { frames[n] = r; abstand[n] = (int)ab; n++; }
        p = strchr(p, '|');
        if (!p) break;
        p++;
    }
    if (!n) { antwort(name, false, "keine Rahmen"); return false; }
    bool geweckt = false;
    if (!senden_vorbereiten(name, alarm_pruefen, meldung, nicht, false, &geweckt)) return false;
    // Busfehler: Der Treiber wird beim Wechsel in den Normalbetrieb neu gestartet und zaehlt dann ab 0.
    uint32_t be0 = 0;
    if (can_sendet()) can_zaehler(&be0, NULL);
    uint32_t tx0 = g_can_tx, f0 = g_can_txfehler;
    int abgelehnt = 0;
    // Eigenes Aufschliessen: die Tueren entriegeln 60-100 ms nach dem ersten Rahmen (19_ruhig), lange bevor
    // der Aufrufer boxalarm_scharf(false) setzt -> vorher als Besitzer-Vorgang kennzeichnen (sonst "innen entriegelt").
    if (folge == SCHLOSS_AUF) boxalarm_eigen();
    for (int i = 0; i < n; i++) {
        if (i && folge == SCHLOSS_AUF) boxalarm_eigen();
        if (!can_senden(&frames[i])) abgelehnt++;
        vTaskDelay(pdMS_TO_TICKS(abstand[i]));
    }
    vTaskDelay(pdMS_TO_TICKS(300));
    uint32_t be1 = 0;
    can_zaehler(&be1, NULL);
    bool gesendet = abgelehnt == 0 && g_can_txfehler == f0;
    if (gesendet) zv_melden(meldung, erfolg);
    else { snprintf(m, sizeof m, "%s: Senden fehlgeschlagen", nicht); zv_melden(meldung, m); }
    antwort(name, gesendet, "%d Rahmen, gesendet %u, Fehler %u, abgelehnt %d, Busfehler %u%s",
            n, (unsigned)(g_can_tx - tx0), (unsigned)(g_can_txfehler - f0), abgelehnt,
            (unsigned)(be1 >= be0 ? be1 - be0 : be1), geweckt ? ", Bus geweckt" : "");
    return gesendet;
}

// Pruefungen vor jedem Senden auf 184/593 (nur_aus: auch bei Zuendung an ablehnen): Sendefreigabe, Stillstand bei stehendem Motor, Bus wecken, bei
// alarm_pruefen kein aktiver Alarm. false = verweigert (Meldung und Antwort sind dann schon raus).
static bool senden_vorbereiten(const char *name, bool alarm_pruefen, const char *meldung, const char *nicht, bool nur_aus, bool *geweckt_aus)
{
    char m[96];
    if (!g_cfg.senden) { zv_melden(meldung, "Nicht gesendet: Sendefreigabe aus"); antwort(name, false, "Sendefreigabe aus (befehl/senden 1)"); return false; }
    // Stillstand-Sperre: nur im Stand und bei stehendem Motor (Werte hoechstens 5 s alt gelten als frisch)
    {
        double w, tempo;
        uint32_t alter, t_alter;
        // Ist nicht zu erkennen, ob das Auto faehrt, wird nicht gesendet: Tabelle ohne die noetigen Zeilen, oder das Auto ist
        // laenger wach und die Zuendung (3C0, alle 100 ms) oder bei Zuendung an Tempo und Motor sind unbekannt. Bei Zuendung
        // aus kommen Tempo und Motor oft gar nicht, bei schlafendem Auto nichts davon: dann steht es.
        bool unklar = !werte_sperre_da();
        if (!unklar && can_wach_seit_ms() > 3000)
            unklar = !(werte_wert("zuendung_an", &w, &alter) && alter < 5000)
                     || (w >= 1 && !(werte_wert("fahrt_tempo", &tempo, &t_alter) && t_alter < 5000 && werte_wert("motor_laeuft", &tempo, NULL)));
        if (unklar) { zv_melden(meldung, "Nicht gesendet: unbekannt, ob das Auto fährt"); antwort(name, false, "Fahrzustand unbekannt"); return false; }
        if (werte_wert("fahrt_tempo", &w, &alter) && alter < 5000 && w > 0) { zv_melden(meldung, "Nicht gesendet: Auto fährt"); antwort(name, false, "Auto faehrt (%.1f km/h)", w); return false; }
        if (nur_aus && werte_wert("zuendung_an", &w, NULL) && w >= 1) { antwort(name, false, "Zuendung an"); return false; }
        if (werte_wert("motor_laeuft", &w, &alter) && w >= 1) { zv_melden(meldung, "Nicht gesendet: Motor läuft"); antwort(name, false, "Motor laeuft"); return false; }
    }
    bool geweckt = false;
    if (!can_bus_aktiv()) {
        char r[64];
        uint8_t leer[1];
        if (!bap_senden(0x03, 0x01, 1, leer, 0, r, sizeof r)) { zv_melden(meldung, "Nicht gesendet: Auto nicht erreichbar"); antwort(name, false, "Wecken: %s", r); return false; }
        for (int t = 0; t < 3000 && !can_bus_aktiv(); t += 100) vTaskDelay(pdMS_TO_TICKS(100));
        if (!can_bus_aktiv()) { zv_melden(meldung, "Nicht gesendet: Auto nicht erreichbar"); antwort(name, false, "Bus nicht wach geworden"); return false; }
        vTaskDelay(pdMS_TO_TICKS(1000));
        geweckt = true;
    }
    // Sicherung: erst senden, wenn drei aufeinanderfolgende 583-Rahmen mit Byte 2 == 0x80 (kein Alarm aktiv) frisch
    // gesehen wurden. Kommt dazwischen ein anderer Wert oder reicht die Wartezeit (3 s) nicht, wird verweigert.
    if (alarm_pruefen) {
        uint8_t b2 = 0;
        uint32_t alter = 0;
        bool ok3 = false, gesehen = false;
        // Zwei Runden: Schlaeft der Bus gerade ein (kein frischer 583), einmal neu wecken.
        for (int runde = 0; runde < 2 && !ok3 && !gesehen; runde++) {
            if (runde) {
                char r[64];
                uint8_t leer[1];
                if (!bap_senden(0x03, 0x01, 1, leer, 0, r, sizeof r)) break;
                for (int t = 0; t < 3000 && !can_bus_aktiv(); t += 100) vTaskDelay(pdMS_TO_TICKS(100));
                vTaskDelay(pdMS_TO_TICKS(1000));
                geweckt = true;
            }
            werte_alarm_folge_reset();
            for (int t = 0; t < 3000; t += 100) {
                if (werte_alarm(&b2, &alter) && alter < 1500) {
                    gesehen = true;
                    if (ALARM_FREI(b2) && werte_alarm_folge() >= 3) { ok3 = true; break; }
                }
                vTaskDelay(pdMS_TO_TICKS(100));
            }
        }
        if (!ok3) {
            if (gesehen && !ALARM_FREI(b2)) {
                const char *grund = b2 == 0x0A ? "Alarm bei Öffnen ist an"
                                  : b2 == 0x3A ? "Alarm bei Öffnen und bei Bewegung innen ist an" : "Alarm aktiv";
                snprintf(m, sizeof m, "%s: %s", nicht, grund);
                zv_melden(meldung, m);
                antwort(name, false, "Alarm aktiv (0x%02X), nicht gesendet", (unsigned)b2);
            } else {
                snprintf(m, sizeof m, "%s: Alarmzustand unbekannt", nicht);
                zv_melden(meldung, m);
                antwort(name, false, "Alarmzustand nicht gelesen, nicht gesendet");
            }
            return false;
        }
    }
    *geweckt_aus = geweckt;
    return true;
}

// Kachel "Zentralverriegelung", zu: ueber 184 zuschliessen, ohne Alarm, ohne Tuer von innen gesperrt (keine Tuerpruefung).
static void verriegeln(void)
{
    if (schloss_senden(SCHLOSS_ZU_ZWEI, "zentralverriegelung", false, "wert/zentralverriegelung_meldung", "Verriegelt", "Nicht verriegelt"))
        boxalarm_scharf(true);
}

// Kachel "Zentralverriegelung", auf: oeffnet nur, wenn kein Alarm aktiv ist (sonst wuerde das Oeffnen Alarm ausloesen).
static void entriegeln(void)
{
    if (schloss_senden(SCHLOSS_AUF, "zentralverriegelung", true, "wert/zentralverriegelung_meldung", "Entriegelt", "Nicht entriegelt"))
        boxalarm_scharf(false);
}

// Blinken / Hupen mit Blinken wie aus der App: Die Kommunikationseinheit setzt in ihrer Botschaft 5A7 (sonst 1 Hz,
// alles 0) Byte 6 = 0x08 (Blinken) bzw. 0x10 (Hupen mit Blinken) und sendet sie 11 s lang alle 100 ms; keine
// Pruefsumme, kein Zaehler (Mitschnitt 30_app_signal). Das Auto blinkt/hupt, solange
// das Bit kommt. Nur bei Zuendung aus: Bei Zuendung an, mit und ohne
// laufenden Motor, reagiert das Auto nicht (am Auto getestet).
// Anzahl: Den Takt gibt das Auto vor. Blinken alle 0,8 s (366 im Mitschnitt), also 0,8 s je Mal. Hupen etwa alle 2,3 s
// (am Auto gemessen: 1 s = 1 Ton, 3 s = 2, der zweite kurz, 6 s = 3, 11 s = 5): einmal 1 s, sonst 2 s je Ton am Stueck.
// Zwei kurze Signale direkt hintereinander gaben 3 Toene, deshalb nie einzeln wiederholen.
static void signal_geben(const char *text)
{
    char art[12] = "", einheit = 0;
    int zahl = 0;
    if (!strncmp(text, "anzahl ", 7)) {         // "anzahl hupen 3": fuer die Knoepfe merken
        char name[16];
        int f = sscanf(text + 7, "%11s %d", art, &zahl);
        char w[12];
        snprintf(name, sizeof name, "%s_n", art);
        snprintf(w, sizeof w, "%d", zahl);
        if (f != 2 || (strcmp(art, "blinken") && strcmp(art, "hupen")) || !cfg_setzen(name, w)) { antwort("signal", false, "anzahl blinken|hupen 1-10"); return; }
        bool ok = cfg_speichern();
        static char s[700];
        status_json(s, sizeof s);
        mqtt_melden("status", s, 0, true);
        antwort("signal", ok, "%s%s", text, ok ? "" : ", NICHT gespeichert");
        return;
    }
    int felder = sscanf(text, "%11s %d%c", art, &zahl, &einheit);
    uint8_t bit = !strcmp(art, "blinken") ? 0x08 : !strcmp(art, "hupen") ? 0x10 : 0;
    int rahmen;                                 // je 100 ms
    if (felder == 3 && einheit == 's') rahmen = zahl >= 1 && zahl <= 30 ? zahl * 10 : 0;
    else {
        int n = felder >= 2 ? zahl : bit == 0x08 ? g_cfg.blinken_n : g_cfg.hupen_n;
        rahmen = n < 1 || n > 10 ? 0 : bit == 0x08 ? n * 8 : n == 1 ? 10 : n * 20;
    }
    if (felder < 1 || !bit || !rahmen) { antwort("signal", false, "blinken|hupen [Anzahl 1-10 | Sekunden 1-30 mit s]"); return; }
    bool geweckt = false;
    if (!senden_vorbereiten("signal", false, NULL, "", true, &geweckt)) return;
    uint32_t tx0 = g_can_tx, f0 = g_can_txfehler;
    int abgelehnt = 0;
    can_nachricht_t r = {0};
    r.id = 0x5A7;
    r.dlc = 8;
    r.d[6] = bit;
    for (int i = 0; i < rahmen; i++) {
        double w;
        if (werte_wert("zuendung_an", &w, NULL) && w >= 1) break;
        if (!can_senden(&r)) abgelehnt++;
        vTaskDelay(pdMS_TO_TICKS(100));
    }
    r.d[6] = 0;
    for (int i = 0; i < 3; i++) {
        if (!can_senden(&r)) abgelehnt++;
        vTaskDelay(pdMS_TO_TICKS(100));
    }
    vTaskDelay(pdMS_TO_TICKS(200));
    bool ok = abgelehnt == 0 && g_can_txfehler == f0;
    antwort("signal", ok, "%s: gesendet %u, Fehler %u, abgelehnt %d%s", text, (unsigned)(g_can_tx - tx0),
            (unsigned)(g_can_txfehler - f0), abgelehnt, geweckt ? ", Bus geweckt" : "");
}

// Klima-Bedienung ueber BAP LSG 01, Formate am Auto getestet (auswertung/funde.md, "Sendebefehle").
// Umluft an: erst 1E AUTO-Luftsteuerung aus, dann 10=01 (sonst setzt AUTO Umluft nach 1,5 s zurueck); aus: 10=00, 1E AUTO.
static bool klima_set(int fct, const uint8_t *d, int n, char *r, size_t rn)
{
    return bap_senden(0x01, fct, 2, d, n, r, rn);
}

static bool klima_extra(const char *text)
{
    char r[64] = "";
    int x;
    bool ok;
    static const uint8_t AUTO_LUFT[5] = {0, 0, 0, 0x03, 0}, OHNE_AUTO[5] = {0, 0, 0, 0x01, 0};
    if (!strcmp(text, "umluft an")) {
        uint8_t u = 1;
        ok = klima_set(0x1E, OHNE_AUTO, 5, r, sizeof r);
        if (ok) { vTaskDelay(pdMS_TO_TICKS(1000)); ok = klima_set(0x10, &u, 1, r, sizeof r); }   // ohne Pause setzt AUTO sie zurueck
    } else if (!strcmp(text, "umluft aus")) {
        uint8_t u = 0;
        ok = klima_set(0x10, &u, 1, r, sizeof r);
        if (ok) { vTaskDelay(pdMS_TO_TICKS(900)); ok = klima_set(0x1E, AUTO_LUFT, 5, r, sizeof r); }
    } else if (!strcmp(text, "auto")) {
        ok = klima_set(0x1E, AUTO_LUFT, 5, r, sizeof r);
    } else if (!strcmp(text, "auto aus")) {
        // Einen Aus-Befehl hat AUTO nicht: Wie am Auto schaltet das Stellen des Geblaeses sie ab. Die laufende Stufe noch
        // einmal zu stellen wirkt nicht, deshalb kurz auf die Nachbarstufe und zurueck (am Auto getestet).
        uint64_t g = 0, a = 1;
        if (werte_roh("klima_auto_bap", &a) && a == 0) { antwort("klima", true, "AUTO ist schon aus"); return true; }
        if (!werte_roh("klima_geblaese_bap", &g) || g < 1 || g > 7) { antwort("klima", false, "Gebläsestufe unbekannt"); return true; }
        uint8_t v = (uint8_t)g, neben = (uint8_t)(g > 1 ? g - 1 : g + 1);
        ok = klima_set(0x1C, &neben, 1, r, sizeof r);
        if (ok) { vTaskDelay(pdMS_TO_TICKS(500)); ok = klima_set(0x1C, &v, 1, r, sizeof r); }
    } else if (!strcmp(text, "ac an") || !strcmp(text, "ac aus")) {
        uint8_t v = strcmp(text, "ac an") ? 0xF0 : 0xF1;
        ok = klima_set(0x12, &v, 1, r, sizeof r);
    } else if (!strcmp(text, "sync an") || !strcmp(text, "sync aus")) {
        uint8_t v[2] = {0x01, 0x0F};
        if (strcmp(text, "sync an")) v[0] = v[1] = 0;
        ok = klima_set(0x15, v, 2, r, sizeof r);
    } else if (!strcmp(text, "frontscheibe an") || !strcmp(text, "frontscheibe aus")) {
        uint8_t v[2] = {(uint8_t)(strcmp(text, "frontscheibe an") ? 0x00 : 0x01), 0x01};   // 2D: 0101 an, 0001 aus
        ok = klima_set(0x2D, v, 2, r, sizeof r);
    } else if (!strcmp(text, "max an") || !strcmp(text, "max aus")) {
        uint8_t v = strcmp(text, "max an") ? 0x00 : 0x03;                                  // 2E: 03 an, 00 aus
        ok = klima_set(0x2E, &v, 1, r, sizeof r);
    } else if (!strncmp(text, "luft ", 5)) {
        // 1E: Byte 0 Scheibe, 1 Gesicht, 2 Fuesse (je 0C = an), Byte 3/4 00 (AUTO-Luft aus).
        const char *w = text + 5;
        uint8_t v[5] = {0, 0, 0, 0, 0};
        if (strstr(w, "scheibe")) v[0] = 0x0C;
        if (strstr(w, "gesicht")) v[1] = 0x0C;
        if (strstr(w, "fuesse")) v[2] = 0x0C;
        if (!v[0] && !v[1] && !v[2]) { antwort("klima", false, "luft gesicht|fuesse|scheibe (kombinierbar mit +)"); return true; }
        ok = klima_set(0x1E, v, 5, r, sizeof r);
    } else if (sscanf(text, "geblaese %d", &x) == 1 && x >= 1 && x <= 7) {
        uint8_t v = (uint8_t)x;
        ok = klima_set(0x1C, &v, 1, r, sizeof r);
    } else if (sscanf(text, "sitz_fahrer %d", &x) == 1 && x >= 0 && x <= 3) {
        uint8_t v = (uint8_t)x;
        ok = klima_set(0x1F, &v, 1, r, sizeof r);
    } else if (sscanf(text, "sitz_beifahrer %d", &x) == 1 && x >= 0 && x <= 3) {
        uint8_t v = (uint8_t)x;
        ok = klima_set(0x25, &v, 1, r, sizeof r);
    } else if (sscanf(text, "lenkrad %d", &x) == 1 && x >= 0 && x <= 3) {
        // 34: Byte 0 = Stufe im oberen Halbbyte, Byte 1 = 03 an / 02 aus. Aus behaelt die letzte Stufe.
        uint64_t roh = 0;
        int stufe = x;
        if (!x) { stufe = werte_roh("lenkradheizung_stufe", &roh) && roh >= 1 && roh <= 3 ? (int)roh : 3; }
        uint8_t v[3] = {(uint8_t)(stufe << 4), (uint8_t)(x ? 0x03 : 0x02), 0x00};
        ok = klima_set(0x34, v, 3, r, sizeof r);
    } else {
        return false;
    }
    antwort("klima", ok, "%s", r);
    return true;
}

static void klima(const char *text)
{
    char seite[8];
    float grad;
    char r[64];
    // Klima, Sitz- und Lenkradheizung wirken nur bei Zuendung an: sonst das Auto gar nicht erst wecken
    {
        double z;
        uint32_t alter;
        if (!(can_bus_aktiv() && werte_wert("zuendung_an", &z, &alter) && z >= 1)) { antwort("klima", false, "Zuendung aus, nicht gesendet"); return; }
    }
    if (klima_extra(text)) return;
    if (sscanf(text, "%7s %f", seite, &grad) != 2 || (strcmp(seite, "links") && strcmp(seite, "rechts"))
        || grad < 16.0f || grad > 29.5f) {
        antwort("klima", false, "links|rechts 16-29.5");
        return;
    }
    int roh = (int)((grad - 10.0f) * 10.0f + 0.5f);
    roh = (roh / 5) * 5;                               // halbe Grad
    uint8_t d[2] = {(uint8_t)roh, 0};
    bool ok = bap_senden(0x01, strcmp(seite, "links") ? 0x21 : 0x1B, 2, d, 2, r, sizeof r);
    antwort("klima", ok, "%s", r);
}

// Fahrerprofil waehlen wie das Infotainment (BAP 0D/27, Mitschnitt 10_tests: Zuendung an, Motor aus und
// an, im Stand). Das Auto meldet das neue Profil dort nach 20 ms (16A9540A, Zeile fahrer_profil); daran erkennt die Box,
// ob es angenommen hat.
static void fahrer(const char *text)
{
    char r[64], rest;
    int p;
    uint64_t ist = 0;
    if (sscanf(text, "%d%c", &p, &rest) != 1 || p < 1 || p > 4) { antwort("fahrer", false, "1-4"); return; }
    double tempo;
    uint32_t alter;
    if (werte_wert("fahrt_tempo", &tempo, &alter) && alter < 5000 && tempo > 0) { antwort("fahrer", false, "Auto faehrt (%.1f km/h)", tempo); return; }
    uint8_t d[4] = {0x24, (uint8_t)p, 0, 0};
    if (!bap_senden(0x0D, 0x27, 2, d, 4, r, sizeof r)) { antwort("fahrer", false, "%s", r); return; }
    bool ok = false;
    for (int t = 0; t < 3000 && !ok; t += 100) {
        vTaskDelay(pdMS_TO_TICKS(100));
        ok = werte_roh("fahrer_profil", &ist) && (int)ist == p;
    }
    antwort("fahrer", ok, "%s: Profil %d %s, Auto meldet %d", r, p, ok ? "gewaehlt" : "nicht angenommen", (int)ist);
}

static void ausfuehren(const auftrag_t *a)
{
    const char *t = a->thema + strlen(THEMA) + 1;      // Teil hinter "canlink/superb/"
    const char *text = (const char *)a->daten;          // ist mit 0 abgeschlossen
    if (!strcmp(t, "tabelle")) {
        char f[100];
        bool ok = werte_tabelle_setzen(text, a->n, f, sizeof f);
        if (!ok || strcmp(f, "unveraendert")) antwort("tabelle", ok, "%s", f);
    } else if (!strcmp(t, "update/anfang")) {
        ota_anfang(text);
    } else if (!strcmp(t, "update/daten")) {
        ota_daten(a->daten, a->n);
    } else if (!strcmp(t, "update/ende")) {
        ota_ende();
    } else if (!strcmp(t, "befehl/status")) {
        static char s[700];
        status_json(s, sizeof s);
        mqtt_melden("status", s, 0, true);
    } else if (!strcmp(t, "befehl/neustart")) {
        antwort("neustart", true, "starte neu");
        vTaskDelay(pdMS_TO_TICKS(2000));
        esp_restart();
    } else if (!strcmp(t, "befehl/mitschnitt")) {
        int sek = atoi(text);
        const char *filter = strchr(text, ';');
        if (sek == 0) { roh_beenden(); return; }
        if (roh_beginnen(sek, filter ? filter + 1 : "")) antwort("mitschnitt", true, "laeuft %d s", sek);
        else antwort("mitschnitt", false, "Angabe ungueltig (sekunden 1-3600, Kennungen 3 oder 8 Stellen)");
    } else if (!strcmp(t, "befehl/at")) {
        static char r[512];
        if (strncasecmp(text, "AT", 2) || a->n > 120) { antwort("at", false, "kein AT-Befehl"); return; }
        bool ok = modem_at(text, r, sizeof r, 8000);
        antwort("at", ok, "%s", r);
    } else if (!strcmp(t, "befehl/modem")) {
        antwort("modem", true, "baue Verbindung neu auf");
        vTaskDelay(pdMS_TO_TICKS(1000));
        modem_neu();
    } else if (!strcmp(t, "befehl/sparen")) {
        if (!cfg_setzen("sparen", text)) { antwort("sparen", false, "Angabe 0 oder 1"); return; }
        bool ok = cfg_speichern();
        antwort("sparen", ok, "sparen=%d%s", g_cfg.sparen, ok ? "" : ", NICHT gespeichert");
    } else if (!strcmp(t, "befehl/senden")) {
        if (!cfg_setzen("senden", text)) { antwort("senden", false, "Angabe 0 oder 1"); return; }
        bool ok = cfg_speichern();
        // Status sofort melden: die Kachel Zentralverriegelung haengt ueber die availability-Liste am
        // naechsten /status; ohne das bliebe sie bis zum naechsten Takt grau (bis 1 min, im Sparbetrieb bis 30 min).
        static char s[700];
        status_json(s, sizeof s);
        mqtt_melden("status", s, 0, true);
        antwort("senden", ok, "senden=%d%s", g_cfg.senden, ok ? "" : ", NICHT gespeichert");
    } else if (!strcmp(t, "befehl/boxalarm")) {        // Box-Alarm nach Kachel-Zu ein-/ausschalten (gespeichert)
        bool an = !strcmp(text, "an") || !strcmp(text, "1"), aus = !strcmp(text, "aus") || !strcmp(text, "0");
        if (!an && !aus) { antwort("boxalarm", false, "an | aus"); return; }
        cfg_setzen("boxalarm", an ? "1" : "0");
        bool ok = cfg_speichern();
        if (aus) boxalarm_scharf(false);
        static char st[700];
        status_json(st, sizeof st);
        mqtt_melden("status", st, 0, true);
        antwort("boxalarm", ok, "boxalarm=%d%s", g_cfg.boxalarm, ok ? "" : ", NICHT gespeichert");
    } else if (!strcmp(t, "befehl/stichtag")) {        // Datenvolumen: Beginn des Abrechnungszeitraums (1-28)
        if (!cfg_setzen("stichtag", text)) { antwort("stichtag", false, "Angabe 1-28"); return; }
        bool ok = cfg_speichern();
        daten_stichtag_neu();
        static char s[700];
        status_json(s, sizeof s);
        mqtt_melden("status", s, 0, true);
        antwort("stichtag", ok, "stichtag=%d%s", g_cfg.stichtag, ok ? "" : ", NICHT gespeichert");
    } else if (!strcmp(t, "befehl/ambiente")) {
        ambiente_befehl(text);
    } else if (!strcmp(t, "befehl/klima")) {
        klima(text);
    } else if (!strcmp(t, "befehl/zentralverriegelung")) {   // HA-Schloss-Entitaet (Kachel)
        if (!strcmp(text, "verriegeln")) verriegeln();
        else if (!strcmp(text, "entriegeln")) entriegeln();
        else if (!strcmp(text, "notentriegeln")) {  // Knopf Notentriegelung: ohne Alarmpruefung, Alarm kann ausloesen
            if (schloss_senden(SCHLOSS_AUF, "zentralverriegelung", false, "wert/zentralverriegelung_meldung",
                               "Notentriegelt (Alarm bleibt, falls an)", "Nicht entriegelt"))
                boxalarm_scharf(false);
        }
        else antwort("zentralverriegelung", false, "verriegeln | entriegeln | notentriegeln");
    } else if (!strcmp(t, "befehl/unfall")) {          // Anzeige Unfall loeschen oder Probealarm
        bool ok = unfall_befehl(text);
        antwort("unfall", ok, "%s", ok ? text : "zurueck | probe (nicht bei gemeldetem Unfall)");
    } else if (!strcmp(t, "befehl/signal")) {          // Blinken / Hupen mit Blinken (5A7)
        signal_geben(text);
    } else if (!strcmp(t, "befehl/datenvolumen")) {    // Zaehler auf 0 (HA-Reset)
        if (strcmp(text, "null")) { antwort("datenvolumen", false, "null"); return; }
        daten_null();
        static char s[700];
        status_json(s, sizeof s);
        mqtt_melden("status", s, 0, true);
        antwort("datenvolumen", true, "Zaehler auf 0");
    } else if (!strcmp(t, "befehl/fahrer")) {          // Fahrerprofil waehlen
        fahrer(text);
    } else if (!strcmp(t, "befehl/standheizung")) {
        standheizung(text);
    } else if (!strcmp(t, "befehl/bap")) {
        unsigned lsg, fct, op;
        char hex[16] = "";
        uint8_t d[6];
        int n = 0;
        char r[64];
        unsigned von = 0;
        char *semi;
        if (sscanf(text, "%x;%x;%x;%15s", &lsg, &fct, &op, hex) == 4 && (semi = strchr(hex, ';'))) {
            *semi = 0;
            if (sscanf(semi + 1, "%x", &von) != 1) { antwort("bap", false, "absender 00 oder 01"); return; }
        }
        if (sscanf(text, "%x;%x;%x", &lsg, &fct, &op) < 3 || strlen(hex) % 2 || strlen(hex) > 12) {
            antwort("bap", false, "Angabe lsg;funktion;opcode;hexdaten");
            return;
        }
        for (; hex[2 * n]; n++) {
            unsigned b;
            if (sscanf(hex + 2 * n, "%2x", &b) != 1) { antwort("bap", false, "hexdaten ungueltig"); return; }
            d[n] = (uint8_t)b;
        }
        bool ok = bap_senden_von((int)von, (int)lsg, (int)fct, (int)op, d, n, r, sizeof r);
        antwort("bap", ok, "%s", r);
    } else {
        antwort("unbekannt", false, "%s", t);
    }
}

static void befehl_aufgabe(void *arg)
{
    auftrag_t a;
    for (;;) {
        if (xQueueReceive(s_q, &a, pdMS_TO_TICKS(1000)) == pdTRUE) {
            if (!strncmp(a.thema, THEMA "/", strlen(THEMA) + 1)) ausfuehren(&a);
            free(a.daten);
        }
        ota_takt();
        bap_takt();
    }
}

void befehl_start(void)
{
    s_q = xQueueCreate(32, sizeof(auftrag_t));
    xTaskCreate(befehl_aufgabe, "befehl", 8192, NULL, 5, NULL);
}
