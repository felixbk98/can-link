// Box-Alarm: Nach einem Zu ueber die HA-Kachel ist die Alarmanlage des Autos aus
// (zu_zwei). Die Box passt dann selbst auf und meldet an HA, wenn sich etwas oeffnet:
//   - eine Tuer (3D0/3D1/3CE/3CF Byte 0 Bit 0), die Heckklappe (582 Byte 0 = 04 oeffnet / 01 offen) oder die Zuendung.
// Scharf nach erfolgreichem Kachel-Zu, aus nach Kachel-Auf/Notentriegelung oder wenn der Besitzer selbst oeffnet:
//   - Besitzer = 593 Byte 6 Ausloeser (untere 6 Bit) 04 Funkschluessel, 05 Heckklappe Funk, 06 Kessy Griff, 0A Kessy
//     Heckklappe (Byte 6 Bit 7 auf, Bit 6 zu), oder 592 != 0 (Funkschluessel), jeweils bis 3 s vorher.
//     1B = Schlossknopf innen (9B auf, 5B zu) zaehlt NICHT als Besitzer.
//   - Fahrertuer-Verriegelung (3D0 Byte 0 Bit 1) faellt bei geschlossenen Tueren: Besitzer -> still aus, sonst ausgeloest.
//   - Heckklappe oeffnet: Besitzer -> still aus, sonst ausgeloest.
// Unabhaengig davon: Alarm der Alarmanlage des Autos = 366 Byte 1 Bit 7 (Blinken 1E im 400-ms-Takt; 19_ruhig,
// 24_griff) -> ausgeloest "Alarmanlage Auto". Ein Besitzer-Vorgang oder Kachel-Zu/-Auf setzt "ausgeloest" zurueck.
//   Oeffnen von innen (Tuer geht direkt von 02 auf 01) loest aus. Die Regeln sind aus den
//   Mitschnitten 19_ruhig/20_tests abgeleitet (Vermutung, am Auto zu pruefen).
// Zustand in NVS ("ba_scharf"), damit ein Neustart der Box den Alarm nicht abschaltet. Meldung retained auf
// THEMA/wert/box_alarm: "Aus" | "Scharf" | "Einbruch: <was>" | "Unbekannt" (HA: Entitaet "Alarmanlage"). Abschaltbar ueber
// befehl/boxalarm "an"/"aus" (cfg boxalarm).
// Eigenes Aufschliessen der Box zaehlt als Besitzer (boxalarm_eigen); Besitzer-Quellen 04-0A
// (alle Kessy-Griffe) und 15 (App); Besitzer-Auf schaltet immer ab; 582 = 00 (Platzhalter beim Aufwachen) wird nicht
// gemerkt; nach Neustart loest eine schon offene Tuer aus; Grund liegt im NVS ("ba_grund"); neu melden nach MQTT-
// Verbindung; "Unbekannt", solange 583 seit dem Start nicht gesehen wurde.
// Spiegel eingeklappt: 6AE Byte 1 zeigt nur die Bewegung (02 klappt ein; 06 -> 02 -> 01 klappt aus, 19_ruhig,
// 24_griff); der letzte Wert vor 00 sagt, wohin (01 = ausgeklappt, 02 = eingeklappt). Bit 23 ist nur der Regler.
#include "canlink.h"
#include <stdio.h>
#include <string.h>
#include "nvs.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"

static portMUX_TYPE s_mux = portMUX_INITIALIZER_UNLOCKED;
static volatile bool s_scharf;
static volatile bool s_speichern;           // NVS im Takt schreiben, nicht in der CAN-Aufgabe
static volatile int s_grund;                // 0 nichts, sonst Index in GRUND
static volatile int64_t s_besitzer_us;      // letzter Besitzer-Vorgang (593-Ausloeser Schluessel/Kessy, 592 != 0)
static uint8_t s_tuer[4] = {0xFF, 0xFF, 0xFF, 0xFF};
static uint8_t s_klappe = 0xFF;
static volatile bool s_neu_melden;          // nach MQTT-Verbindung
static uint8_t s_spiegel_lauf;              // letzter Wert != 0 von 6AE Byte 1
static volatile int s_spiegel = -1;         // -1 unbekannt, 0 ausgeklappt, 1 eingeklappt
static const char *const GRUND[] = {"", "Fahrertür", "Beifahrertür", "Tür hinten links", "Tür hinten rechts",
                                    "Heckklappe", "Zündung", "innen entriegelt", "Alarmanlage Auto"};
#define N_GRUND ((int)(sizeof GRUND / sizeof *GRUND))

static void scharf_setzen(bool an)
{
    s_scharf = an;
    if (an) s_grund = 0;
    s_speichern = true;
}

void boxalarm_scharf(bool an)
{
    if (an && !g_cfg.boxalarm) return;
    portENTER_CRITICAL(&s_mux);
    scharf_setzen(an);
    if (!an) s_grund = 0;
    portEXIT_CRITICAL(&s_mux);
}

bool boxalarm_ist_scharf(void) { return s_scharf; }

// Die Box schliesst gleich selbst auf (befehl.c): gilt 3 s lang wie ein Besitzer-Vorgang
void boxalarm_eigen(void)
{
    portENTER_CRITICAL(&s_mux);
    s_besitzer_us = esp_timer_get_time();
    portEXIT_CRITICAL(&s_mux);
}

void boxalarm_verbunden(void) { s_neu_melden = true; }

void boxalarm_laden(void)
{
    nvs_handle_t h;
    if (nvs_open("canlink", NVS_READONLY, &h) != ESP_OK) return;
    uint8_t v = 0;
    if (nvs_get_u8(h, "ba_scharf", &v) == ESP_OK) s_scharf = v && g_cfg.boxalarm;
    if (nvs_get_u8(h, "ba_grund", &v) == ESP_OK && v < N_GRUND) s_grund = v;
    nvs_close(h);
}

static void ausloesen(int grund)
{
    if (s_grund == 0) { s_grund = grund; s_speichern = true; }
}

// aus der CAN-Aufgabe (werte_nachricht): nur Merker setzen
void boxalarm_nachricht(const can_nachricht_t *m)
{
    int tuer = m->id == 0x3D0 ? 0 : m->id == 0x3D1 ? 1 : m->id == 0x3CE ? 2 : m->id == 0x3CF ? 3 : -1;
    portENTER_CRITICAL(&s_mux);
    bool besitzer = s_besitzer_us && m->t_us - s_besitzer_us < 3000000;
    if (m->id == 0x592 && m->dlc >= 8) {
        bool null = true;
        for (int i = 0; i < 8; i++) if (m->d[i]) { null = false; break; }
        if (!null) s_besitzer_us = m->t_us;
    } else if (m->id == 0x593 && m->dlc >= 7) {
        uint8_t q = m->d[6] & 0x3F;
        // 04 Funk, 05 Funk Heckklappe, 06-09 Kessy an den vier Tueren, 0A Kessy Heckklappe, 15 App
        if ((m->d[6] & 0xC0) && ((q >= 0x04 && q <= 0x0A) || q == 0x15)) {
            s_besitzer_us = m->t_us;
            if (s_grund) { s_grund = 0; s_speichern = true; }   // Besitzer da: Ausloesung zuruecksetzen
            if ((m->d[6] & 0x80) && s_scharf) scharf_setzen(false);   // Besitzer schliesst auf: immer aus
        }
    } else if (m->id == 0x366 && m->dlc >= 2) {
        if ((m->d[1] & 0x80) && !besitzer) ausloesen(8);   // Alarmanlage des Autos (auch ohne Box scharf); nach Besitzer-Auf 3 s Nachlauf ignorieren
    } else if (tuer >= 0 && m->dlc >= 1) {
        uint8_t b = m->d[0], alt = s_tuer[tuer];
        s_tuer[tuer] = b;
        if (s_scharf && s_grund == 0 && alt == 0xFF) {
            // erster Rahmen nach dem Start der Box: eine offene Tuer loest aus (weckt die Tuer den Bus, traegt schon
            // der erste Rahmen Bit 0, 26_boxalarm)
            if ((b & 0x01) && !besitzer) ausloesen(1 + tuer);
        } else if (s_scharf && s_grund == 0) {
            bool offen = b & 0x01, war_offen = alt & 0x01;
            if (offen && !war_offen) { if (besitzer) scharf_setzen(false); else ausloesen(1 + tuer); }
            // Fahrertuer entriegelt bei geschlossenen Tueren: Besitzer -> still aus, sonst (Knopf innen) ausgeloest
            else if (tuer == 0 && !offen && (alt & 0x02) && !(b & 0x02)) { if (besitzer) scharf_setzen(false); else ausloesen(7); }
        }
    } else if (m->id == 0x582 && m->dlc >= 1) {
        uint8_t b = m->d[0], alt = s_klappe;
        if (b == 0x00) { portEXIT_CRITICAL(&s_mux); return; }   // Platzhalter nach dem Aufwachen (24_griff)
        s_klappe = b;
        bool auf = b == 0x04 || b == 0x01, war_auf = alt == 0x04 || alt == 0x01;
        if (s_scharf && s_grund == 0 && alt != 0xFF && auf && !war_auf) {
            if (besitzer) scharf_setzen(false);
            else ausloesen(5);
        }
    }
    else if (m->id == 0x6AE && m->dlc >= 2) {
        uint8_t b = m->d[1];
        if (b) s_spiegel_lauf = b;
        else if (s_spiegel_lauf == 0x01) { s_spiegel = 0; s_spiegel_lauf = 0; }
        else if (s_spiegel_lauf == 0x02) { s_spiegel = 1; s_spiegel_lauf = 0; }
    }
    portEXIT_CRITICAL(&s_mux);
}

// jede Sekunde aus main.c
void boxalarm_takt(void)
{
    static int gemeldet = -2;      // -1 unbekannt, 0 aus, 1 scharf, 2+grund ausgeloest
    static int spiegel_gemeldet = -1;
    static bool alt_scharf_gespeichert;
    static int alt_grund_gespeichert = -1;
    if (s_neu_melden) { s_neu_melden = false; gemeldet = -2; spiegel_gemeldet = -1; }
    static bool erstes = true;
    double w;
    uint32_t alter;
    if (s_scharf && s_grund == 0 && werte_wert("zuendung_an", &w, &alter) && alter < 5000 && w >= 1) {
        portENTER_CRITICAL(&s_mux);
        ausloesen(6);
        portEXIT_CRITICAL(&s_mux);
    }
    if (s_speichern || erstes) {
        s_speichern = false;
        bool sch = s_scharf;
        int gr = s_grund;
        if (erstes || sch != alt_scharf_gespeichert || gr != alt_grund_gespeichert) {
            nvs_handle_t h;
            if (nvs_open("canlink", NVS_READWRITE, &h) == ESP_OK) {
                if (nvs_set_u8(h, "ba_scharf", sch ? 1 : 0) == ESP_OK && nvs_set_u8(h, "ba_grund", (uint8_t)gr) == ESP_OK
                    && nvs_commit(h) == ESP_OK) { alt_scharf_gespeichert = sch; alt_grund_gespeichert = gr; }
                else s_speichern = true;       // naechste Sekunde noch einmal
                nvs_close(h);
            } else s_speichern = true;
        }
        erstes = false;
    }
    // "scharf" auch, wenn die Alarmanlage des Autos an ist (583 Byte 2 mit Alarm-Bit)
    uint8_t b2;
    bool bekannt = werte_alarm(&b2, NULL);
    bool auto_scharf = bekannt && !ALARM_FREI(b2) && (b2 & 0x3A);
    int grund = s_grund;
    // "Einbruch" auch ohne scharf (Alarmanlage Auto); ohne 583 seit dem Start ist der Zustand des Autos unbekannt
    int z = grund ? 2 + grund : (s_scharf || auto_scharf) ? 1 : bekannt ? 0 : -1;
    if (z != gemeldet && mqtt_verbunden()) {
        char t[48];
        if (z >= 2) snprintf(t, sizeof t, "Einbruch: %s", GRUND[z - 2]);
        else snprintf(t, sizeof t, "%s", z == 1 ? "Scharf" : z == 0 ? "Aus" : "Unbekannt");
        if (mqtt_melden("wert/box_alarm", t, 1, true) >= 0) gemeldet = z;
    }
    int sp = s_spiegel;
    if (sp >= 0 && sp != spiegel_gemeldet && mqtt_verbunden()
        && mqtt_melden("wert/spiegel_eingeklappt", sp ? "ON" : "OFF", 1, true) >= 0) spiegel_gemeldet = sp;
}

