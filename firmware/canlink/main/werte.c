// Werte: wendet die Tabelle auf jede CAN-Nachricht an und meldet Aenderungen ueber MQTT.
// Meldet jede Zeile der Tabelle als Entitaet bei Home Assistant an (MQTT-Discovery).
#include "canlink.h"
#include "tabelle.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/semphr.h"
#include "esp_timer.h"

#define TAB_DATEI "/daten/tabelle.csv"
#define JE_RUNDE 30

static SemaphoreHandle_t s_sperre;          // schuetzt s_z, s_n
static tab_zeile_t *s_z;
static int s_n;
static uint32_t s_crc;
static volatile bool s_alles_neu;           // nach (Wieder-)Verbindung alle Werte melden
static volatile int s_anmelden_ab = -1;     // naechste Zeile fuer die Anmeldung bei HA, -1 = fertig
static volatile bool s_fest_anmelden;       // die eingebauten Entitaeten anmelden

volatile bool g_sh_verbergen;

// Waehrend des Ablaufs "Heizen an" (befehl.c) bleiben diese Werte stehen; gemeldet wird erst der Endstand.
static bool verborgen(const char *name)
{
    static const char *const n[] = {"standheizung_ein", "standheizung_modus"};
    if (!g_sh_verbergen) return false;
    for (unsigned i = 0; i < sizeof n / sizeof *n; i++) if (!strcmp(name, n[i])) return true;
    return false;
}

bool werte_wert(const char *name, double *wert, uint32_t *alter_ms)
{
    bool ok = false;
    if (xSemaphoreTake(s_sperre, pdMS_TO_TICKS(100)) != pdTRUE) return false;
    for (int i = 0; i < s_n; i++)
        if (!strcmp(s_z[i].name, name)) {
            ok = s_z[i].gueltig;
            if (ok) {
                *wert = tab_wert(&s_z[i], s_z[i].roh);
                if (alter_ms) *alter_ms = (uint32_t)((esp_timer_get_time() - s_z[i].zuletzt_us) / 1000);
            }
            break;
        }
    xSemaphoreGive(s_sperre);
    return ok;
}

int werte_zeilen(void) { return s_n; }

// An diesen Zeilen haengen die Sperren gegen Senden in der Fahrt (befehl.c). Ohne sie wird keine Tabelle angenommen.
static const char *pflicht_fehlt(const tab_zeile_t *z, int n)
{
    static const char *const p[] = {"fahrt_tempo", "motor_laeuft", "zuendung_an"};
    for (unsigned i = 0; i < sizeof p / sizeof *p; i++) {
        int j = 0;
        while (j < n && strcmp(z[j].name, p[i])) j++;
        if (j == n) return p[i];
    }
    return NULL;
}

bool werte_sperre_da(void)
{
    if (xSemaphoreTake(s_sperre, pdMS_TO_TICKS(100)) != pdTRUE) return false;
    bool da = !pflicht_fehlt(s_z, s_n);
    xSemaphoreGive(s_sperre);
    return da;
}

bool werte_roh(const char *name, uint64_t *roh)
{
    bool ok = false;
    if (xSemaphoreTake(s_sperre, pdMS_TO_TICKS(100)) != pdTRUE) return false;
    for (int i = 0; i < s_n; i++)
        if (!strcmp(s_z[i].name, name)) { ok = s_z[i].gueltig; if (ok) *roh = s_z[i].roh; break; }
    xSemaphoreGive(s_sperre);
    return ok;
}
// Vergisst den Wert einer Zeile: der naechste Rahmen vom Auto wird gemeldet, auch wenn er gleich ist.
void werte_vergessen(const char *name)
{
    if (xSemaphoreTake(s_sperre, pdMS_TO_TICKS(100)) != pdTRUE) return;
    for (int i = 0; i < s_n; i++)
        if (!strcmp(s_z[i].name, name)) { s_z[i].gueltig = false; break; }
    xSemaphoreGive(s_sperre);
}
uint32_t werte_pruefsumme(void) { return s_crc; }

// Bordspannung fuer den Standheizungs-Start, unabhaengig von der Tabelle (dort e15, das bei kurzem
// Wecken nie erreicht wird). Startrahmen nach dem Aufwachen (Byte 3 != 0x0E oder Byte 5 = 0x00/0xFF)
// zaehlen nicht (Abstand 300 ms; bei 10 Hz sah man sonst nur 0,8 s). Gueltig: mindestens 3 Rahmen aus den letzten 3 s, ueber mindestens 1 s, Spanne <= 0,1 V.
#define SP_N 8
static struct { int64_t t_us; uint8_t roh; } s_sp[SP_N];
static int s_sp_i;
static portMUX_TYPE s_sp_mux = portMUX_INITIALIZER_UNLOCKED;

static void spannung_merken(const can_nachricht_t *m)
{
    if (m->id != 0x663 || m->dlc < 6) return;
    if (m->d[3] != 0x0E || m->d[5] == 0x00 || m->d[5] == 0xFF) return;
    portENTER_CRITICAL(&s_sp_mux);
    // 663 kommt bis zu 10x je Sekunde: nur alle 300 ms merken, damit 8 Plaetze gut 2 s abdecken
    int vor = (s_sp_i + SP_N - 1) % SP_N;
    if (s_sp[vor].t_us && m->t_us - s_sp[vor].t_us < 300000) { portEXIT_CRITICAL(&s_sp_mux); return; }
    s_sp[s_sp_i].t_us = m->t_us;
    s_sp[s_sp_i].roh = m->d[5];
    s_sp_i = (s_sp_i + 1) % SP_N;
    portEXIT_CRITICAL(&s_sp_mux);
}

bool werte_bordspannung(double *v)
{
    int64_t jetzt = esp_timer_get_time(), alt = jetzt, neu = 0;
    int n = 0, lo = 255, hi = 0, letzter = 0;
    portENTER_CRITICAL(&s_sp_mux);
    for (int i = 0; i < SP_N; i++) {
        if (!s_sp[i].t_us || jetzt - s_sp[i].t_us > 3000000) continue;
        n++;
        if (s_sp[i].roh < lo) lo = s_sp[i].roh;
        if (s_sp[i].roh > hi) hi = s_sp[i].roh;
        if (s_sp[i].t_us < alt) alt = s_sp[i].t_us;
        if (s_sp[i].t_us > neu) { neu = s_sp[i].t_us; letzter = s_sp[i].roh; }
    }
    portEXIT_CRITICAL(&s_sp_mux);
    if (n < 3 || neu - alt < 1000000 || hi - lo > 2) return false;
    *v = 5.0 + letzter * 0.05;
    return true;
}

// Alarmzustand aus 583 Byte 2 (Bits 16-23), unabhaengig von der Tabelle, fuer die Sicherung beim Entriegeln (befehl.c).
// 0x80 = kein Alarm aktiv (offen), 0x08 = Alarmanlage an (erste Stufe beim Zu, auch nach Oeffnen von innen), 0x0A = Alarm bei Oeffnen, 0x3A = Alarm bei Oeffnen und bei Bewegung innen, 0x28 kurz beim Aktivieren.
static volatile uint8_t s_alarm_roh;
static volatile int64_t s_alarm_us;
static volatile uint16_t s_alarm_folge;      // aufeinanderfolgende 583 mit Byte 2 == 0x80 (reset bei anderem Wert)
static portMUX_TYPE s_alarm_mux = portMUX_INITIALIZER_UNLOCKED;

static void alarm_merken(const can_nachricht_t *m)
{
    if (m->id != 0x583 || m->dlc < 3) return;
    portENTER_CRITICAL(&s_alarm_mux);
    s_alarm_roh = m->d[2];
    s_alarm_us = m->t_us;
    if (ALARM_FREI(m->d[2])) { if (s_alarm_folge < 1000) s_alarm_folge++; } else s_alarm_folge = 0;
    portEXIT_CRITICAL(&s_alarm_mux);
}

bool werte_alarm(uint8_t *byte2, uint32_t *alter_ms)
{
    portENTER_CRITICAL(&s_alarm_mux);
    int64_t t = s_alarm_us;
    uint8_t r = s_alarm_roh;
    portEXIT_CRITICAL(&s_alarm_mux);
    if (!t) return false;
    if (byte2) *byte2 = r;
    if (alter_ms) *alter_ms = (uint32_t)((esp_timer_get_time() - t) / 1000);
    return true;
}

// Zahl der zuletzt ununterbrochen gesehenen 583-Rahmen mit Byte 2 == 0x80 (kein Alarm aktiv). 0 nach jedem anderen Wert.
uint16_t werte_alarm_folge(void)
{
    portENTER_CRITICAL(&s_alarm_mux);
    uint16_t f = s_alarm_folge;
    portEXIT_CRITICAL(&s_alarm_mux);
    return f;
}

// Zaehler zuruecksetzen, um nach einem Befehl frische aufeinanderfolgende 0x80-Rahmen zu zaehlen.
void werte_alarm_folge_reset(void)
{
    portENTER_CRITICAL(&s_alarm_mux);
    s_alarm_folge = 0;
    portEXIT_CRITICAL(&s_alarm_mux);
}

// Schlosszustand aus 3D0 Byte 0, unabhaengig von der Tabelle, fuer die HA-Schloss-Entitaet.
// Bit1 (0x02) = verriegelt. 0x06 = verriegelt + Tuer von innen gesperrt, 0x02 = verriegelt, 0x00 = offen.
static volatile uint8_t s_schloss_roh;
static volatile int64_t s_schloss_us;
static portMUX_TYPE s_schloss_mux = portMUX_INITIALIZER_UNLOCKED;

static void schloss_merken(const can_nachricht_t *m)
{
    if (m->id != 0x3D0 || m->dlc < 1) return;
    portENTER_CRITICAL(&s_schloss_mux);
    s_schloss_roh = m->d[0];
    s_schloss_us = m->t_us;
    portEXIT_CRITICAL(&s_schloss_mux);
}

static bool werte_schloss(uint8_t *byte0)
{
    portENTER_CRITICAL(&s_schloss_mux);
    int64_t t = s_schloss_us;
    uint8_t r = s_schloss_roh;
    portEXIT_CRITICAL(&s_schloss_mux);
    if (!t) return false;
    if (byte0) *byte0 = r;
    return true;
}

// Seit wann der Motor laeuft (0 = laeuft nicht), fuer die Tabellenoption mN. Gefuehrt in werte_nachricht.
static int64_t s_motor_seit_us;
// Zuendung laut Zeile zuendung_an (-1 = seit dem Start der Box nicht gesehen), fuer die Tabellenoption zR.
static int s_zuendung = -1;

void werte_nachricht(const can_nachricht_t *m)
{
    spannung_merken(m);
    alarm_merken(m);
    schloss_merken(m);
    boxalarm_nachricht(m);
    ambiente_nachricht(m);
    if (xSemaphoreTake(s_sperre, pdMS_TO_TICKS(20)) != pdTRUE) return;
    int i = tab_erste(s_z, s_n, m->id);
    if (i >= 0) {
        for (; i < s_n && s_z[i].id == m->id; i++) {
            uint64_t r;
            if (!tab_roh(&s_z[i], m->d, m->dlc, &r)) continue;
            if (s_z[i].halte_null && r == 0) continue;   // Option h: 0 haelt den letzten Wert (593 faellt ~1 s nach dem Ereignis auf 0)
            // Einschwingen: die ersten Rahmen einer Kennung nach einer Pause sind Platzhalter (Mitschnitte 05/07/09:
            // 640 Oel 20, 6B0 alles 0, 3C7 Oelstand 0, 521 Wasser 254/53). Gemessen ab der eigenen Luecke der
            // Kennung, nicht ab dem Wecken des Busses (Steuergeraete laufen teils erst Minuten spaeter an).
            if (m->t_us - s_z[i].gesehen_us > 3000000) s_z[i].wieder_us = m->t_us;
            s_z[i].gesehen_us = m->t_us;
            if (s_z[i].einschwing_s && m->t_us - s_z[i].wieder_us < (int64_t)s_z[i].einschwing_s * 1000000) continue;
            s_z[i].zuletzt_us = m->t_us;
            // Kennwert "Init" (alle Bits 1 bis auf das letzte), z. B. Kilometerstand gleich nach dem Aufwachen
            uint64_t betrag = s_z[i].hat_vz ? r & ~TAB_MINUS : r;
            if (!s_z[i].vorzeichen && s_z[i].laenge >= 8 && s_z[i].laenge < 64 && betrag == (1ULL << s_z[i].laenge) - 2) continue;
            if (s_z[i].hat_ungueltig && betrag == s_z[i].ungueltig) continue;   // Option x: Kennwert "kein Wert"
            if (!strcmp(s_z[i].name, "motor_laeuft")) {
                if (!r) s_motor_seit_us = 0;
                else if (!s_motor_seit_us) s_motor_seit_us = m->t_us ? m->t_us : 1;
            }
            if (!strcmp(s_z[i].name, "zuendung_an")) {
                int zu = r ? 1 : 0;
                // Option zR: Mit "Zuendung aus" gilt sofort der Ruhewert, auch wenn die Kennung der Zeile nicht mehr sendet
                // (Gurt und ACC bleiben nach dem Abstellen auf dem Fahrwert stehen).
                if (!zu && s_zuendung != 0)
                    for (int j = 0; j < s_n; j++)
                        if (s_z[j].hat_ruhe && (!s_z[j].gueltig || s_z[j].roh != s_z[j].ruhe)) {
                            s_z[j].roh = s_z[j].ruhe;
                            s_z[j].sp_da = false;
                            s_z[j].gueltig = true;
                            s_z[j].neu = true;
                        }
                s_zuendung = zu;
            }
            if (s_z[i].hat_ruhe && s_zuendung == 0) r = s_z[i].ruhe;
            // Option mN: Warnlampe zaehlt erst, wenn der Motor N s laeuft (Lampentest bei Zuendung an)
            if (s_z[i].motor_s && r && !(s_motor_seit_us && m->t_us - s_motor_seit_us >= (int64_t)s_z[i].motor_s * 1000000)) r = 0;
            if (s_z[i].spitze) r = tab_spitze(&s_z[i], r);   // Option gN: groesster Betrag seit der letzten Meldung
            if (!s_z[i].gueltig || s_z[i].roh != r) {
                // Option k: Wechsel zaehlen, die Werte-Aufgabe reicht sie einzeln nach (Hupe: Stoesse unter 250 ms)
                if (s_z[i].kurz && s_z[i].gueltig && s_z[i].wechsel < TAB_WECHSEL_MAX) s_z[i].wechsel++;
                s_z[i].roh = r;
                s_z[i].gueltig = true;
                s_z[i].neu = true;
            }
        }
    }
    xSemaphoreGive(s_sperre);
}

// Schreibt s als JSON-Zeichenkette (mit Anfuehrungszeichen) nach buf. Rueckgabe: Laenge.
static int json_text(char *buf, size_t platz, const char *s)
{
    size_t n = 0;
    if (platz < 3) return 0;
    buf[n++] = '"';
    for (; *s && n + 8 < platz; s++) {
        unsigned char c = (unsigned char)*s;
        if (c == '"' || c == '\\') { buf[n++] = '\\'; buf[n++] = (char)c; }
        else if (c < 0x20) n += (size_t)snprintf(buf + n, platz - n, "\\u%04x", c);
        else buf[n++] = (char)c;
    }
    buf[n++] = '"';
    buf[n] = 0;
    return (int)n;
}

// Namensmuster: Anzeigename "Bereich Teil Eigenschaft" (Tuer Fahrer, Licht Fernlicht), Kennung in HA
// <domain>.superb_<name>. HA zeigt das Geraet "Superb" davor.
static const char GERAET[] =
    "\"device\":{\"identifiers\":[\"" GERAET_ID "\"],\"name\":\"Superb\","
    "\"manufacturer\":\"Eigenbau\",\"model\":\"LilyGO T-SIM7600E\",\"sw_version\":\"" FW_VERSION "\"}";

static void anmelden(const tab_zeile_t *z)
{
    char thema[128], p[900], t[160];
    if (z->art == 'i') return;
    snprintf(thema, sizeof thema, "homeassistant/%s/" GERAET_ID "/%s/config",
             z->art == 'b' ? "binary_sensor" : "sensor", z->name);
    int n = snprintf(p, sizeof p, "{\"name\":");
    n += json_text(p + n, sizeof p - (size_t)n, z->titel[0] ? z->titel : z->name);
    n += snprintf(p + n, sizeof p - (size_t)n,
                  ",\"unique_id\":\"" GERAET_ID "_%s\",\"default_entity_id\":\"%s.superb_%s\",\"state_topic\":\"" THEMA "/wert/%s\"",
                  z->name, z->art == 'b' ? "binary_sensor" : "sensor", z->name, z->name);
    if (z->einheit[0] && z->art == 's' && !z->texte[0]) {
        json_text(t, sizeof t, z->einheit);
        n += snprintf(p + n, sizeof p - (size_t)n, ",\"unit_of_measurement\":%s,\"state_class\":\"%s\"", t,
                      z->zaehler ? "total_increasing" : "measurement");
    }
    if (z->klasse[0]) {
        json_text(t, sizeof t, z->klasse);
        n += snprintf(p + n, sizeof p - (size_t)n, ",\"device_class\":%s", t);
    }
    if (!strncmp(z->name, "warnung_", 8)) n += snprintf(p + n, sizeof p - (size_t)n, ",\"icon\":\"mdi:alert-outline\"");
    if (z->diagnose) n += snprintf(p + n, sizeof p - (size_t)n, ",\"entity_category\":\"diagnostic\"");
    if (z->stellen >= 0 && z->art == 's') n += snprintf(p + n, sizeof p - (size_t)n, ",\"suggested_display_precision\":%d", z->stellen);
    if (z->live)    // nur bei wachem Bus aktuell: sonst "nicht verfuegbar" statt eines alten Werts
        n += snprintf(p + n, sizeof p - (size_t)n,
                      ",\"availability_topic\":\"" THEMA "/wert/bus\",\"payload_available\":\"wach\",\"payload_not_available\":\"schlaeft\"");
    n += snprintf(p + n, sizeof p - (size_t)n, ",%s}", GERAET);
    if (n > 0 && (size_t)n < sizeof p) mqtt_senden(thema, p, n, 1, true);
}

// Vor jeder Anmeldung: warten, bis der Server die vorigen bestaetigt hat. Alle Anmeldungen auf einmal (rund
// 90 KB) lasten die Funkstrecke aus und brauchen dabei internen Speicher, der knapp ist. Nur aus werte_aufgabe aufrufen.
#define UNBESTAETIGT_MAX 6000
static void platz_abwarten(void)
{
    for (int i = 0; i < 600 && mqtt_verbunden() && mqtt_unbestaetigt() > UNBESTAETIGT_MAX; i++) {
        vTaskDelay(pdMS_TO_TICKS(50));
        unfall_takt();
    }
}

static void abmelden(const tab_zeile_t *z)
{
    char thema[128];
    snprintf(thema, sizeof thema, "homeassistant/%s/" GERAET_ID "/%s/config",
             z->art == 'b' ? "binary_sensor" : "sensor", z->name);
    mqtt_senden(thema, "", 0, 1, true);
    snprintf(thema, sizeof thema, THEMA "/wert/%s", z->name);
    mqtt_senden(thema, "", 0, 1, true);
}

// Verfuegbarkeit der steuernden Entitaeten nach Zustand des Autos (zusaetzlich zu online und Sendefreigabe):
// V_ZUENDUNG = Zuendung an (Klima, Sitz-/Lenkradheizung wirken nur dann), V_AUS = Zuendung aus (Blinken, Hupen), V_STAND = steht und
// Motor aus (Schloss, Notentriegelung), befehl.c lehnt sonst ab, V_WACH = Bus wach (Aufblinken),
// V_MANUELL = Ambiente Modus manuell (nur dann setzt die Box Farben je Fahrmodus).
#define V_JA_NEIN ",\"payload_available\":\"ja\",\"payload_not_available\":\"nein\"}"
#define V_ONLINE "{\"topic\":\"" THEMA "/online\",\"payload_available\":\"online\",\"payload_not_available\":\"offline\"}"
#define V_SENDEN "{\"topic\":\"" THEMA "/status\",\"value_template\":\"{{ 'an' if value_json.senden else 'aus' }}\",\"payload_available\":\"an\",\"payload_not_available\":\"aus\"}"
#define NUR_ONLINE ",\"availability\":[" V_ONLINE "]"                                             // Einstellungen der Box
#define NUR_SENDEN ",\"availability_mode\":\"all\",\"availability\":[" V_ONLINE "," V_SENDEN "]"   // sendet ans Auto
#define V_ZUENDUNG "{\"topic\":\"" THEMA "/wert/bedienbar_zuendung\"" V_JA_NEIN
#define V_AUS "{\"topic\":\"" THEMA "/wert/bedienbar_zuendung\",\"payload_available\":\"nein\",\"payload_not_available\":\"ja\"}"   // Zuendung aus
#define V_STAND "{\"topic\":\"" THEMA "/wert/bedienbar_stand\"" V_JA_NEIN
#define V_WACH "{\"topic\":\"" THEMA "/wert/bus\",\"payload_available\":\"wach\",\"payload_not_available\":\"schlaeft\"}"
#define V_MANUELL "{\"topic\":\"" THEMA "/wert/ambiente_modus\",\"value_template\":\"{{ 'ja' if value | int(-1) == 1 else 'nein' }}\"" V_JA_NEIN

// Eingebaute Entitaeten: Zustand der Box selbst und die Position.
// Anzeigen haengen nicht an der Erreichbarkeit der Box: der letzte Stand (Tank, Kilometer, Position) bleibt in
// Home Assistant sichtbar. Alles Bedienbare (command_topic) ist ohne Box "nicht verfuegbar", weil ein Befehl verfiele.
static void fest_anmelden(void)
{
    static const struct { const char *art, *name, *titel, *rest; } e[] = {
        // rssi ist der CSQ-Wert des Modems (0..31, 99 = unbekannt): dBm = -113 + 2 * CSQ
        {"sensor", "box_signal", "Box Signal",
         "\"state_topic\":\"" THEMA "/status\",\"value_template\":\"{{ (-113 + 2 * value_json.rssi) if value_json.rssi | int(99) < 99 else None }}\",\"unit_of_measurement\":\"dBm\",\"device_class\":\"signal_strength\",\"state_class\":\"measurement\",\"entity_category\":\"diagnostic\""},
        {"sensor", "box_software", "Box Software",
         "\"state_topic\":\"" THEMA "/status\",\"value_template\":\"{{ value_json.version }}\",\"entity_category\":\"diagnostic\""},
        {"binary_sensor", "box_online", "Box online",
         "\"state_topic\":\"" THEMA "/online\",\"payload_on\":\"online\",\"payload_off\":\"offline\",\"device_class\":\"connectivity\",\"entity_category\":\"diagnostic\""},
        {"binary_sensor", "box_bus_aktiv", "Auto wach",
         "\"state_topic\":\"" THEMA "/status\",\"value_template\":\"{{ 'ON' if value_json.bus_aktiv else 'OFF' }}\",\"entity_category\":\"diagnostic\""},
        {"binary_sensor", "box_sparbetrieb", "Box Sparbetrieb",
         "\"state_topic\":\"" THEMA "/status\",\"value_template\":\"{{ 'ON' if value_json.sparen else 'OFF' }}\",\"entity_category\":\"diagnostic\""},
        {"sensor", "box_datenvolumen", "Box Datenvolumen Monat",
         "\"state_topic\":\"" THEMA "/status\",\"value_template\":\"{{ value_json.daten_mb }}\",\"unit_of_measurement\":\"MB\",\"device_class\":\"data_size\",\"state_class\":\"total_increasing\",\"suggested_display_precision\":1,\"icon\":\"mdi:swap-vertical\""},
        {"number", "box_stichtag", "Box Datenvolumen Stichtag",
         "\"state_topic\":\"" THEMA "/status\",\"value_template\":\"{{ value_json.stichtag }}\",\"command_topic\":\"" THEMA "/befehl/stichtag\",\"min\":1,\"max\":28,\"step\":1,\"mode\":\"box\",\"entity_category\":\"config\",\"icon\":\"mdi:calendar-start\"" NUR_ONLINE},
        {"switch", "box_sendefreigabe", "Box Sendefreigabe",
         "\"state_topic\":\"" THEMA "/status\",\"value_template\":\"{{ '1' if value_json.senden else '0' }}\",\"command_topic\":\"" THEMA "/befehl/senden\",\"payload_on\":\"1\",\"payload_off\":\"0\",\"entity_category\":\"config\",\"icon\":\"mdi:transmission-tower-export\"" NUR_ONLINE},
        {"device_tracker", "position", "Position",
         "\"json_attributes_topic\":\"" THEMA "/gps\",\"source_type\":\"gps\""},
        {"switch", "standheizung", "Standheizung",
         "\"state_topic\":\"" THEMA "/wert/standheizung_ein\",\"state_on\":\"1\",\"state_off\":\"0\",\"command_topic\":\"" THEMA "/befehl/standheizung\",\"payload_on\":\"an\",\"payload_off\":\"aus\",\"icon\":\"mdi:radiator\"" NUR_SENDEN},
        // Laufzeit nur in festen Stufen, wie am Bedienteil im Auto (10..60 min in 10er-Schritten)
        {"select", "standheizung_laufzeit", "Standheizung Laufzeit",
         "\"state_topic\":\"" THEMA "/wert/standheizung_laufzeit\",\"value_template\":\"{{ (value | int(0)) ~ ' min' if (value | int(0)) in [10,20,30,40,50,60] else None }}\",\"options\":[\"10 min\",\"20 min\",\"30 min\",\"40 min\",\"50 min\",\"60 min\"],\"command_topic\":\"" THEMA "/befehl/standheizung\",\"command_template\":\"laufzeit {{ value | replace(' min', '') }}\",\"icon\":\"mdi:timer-outline\"" NUR_SENDEN},
        {"select", "standheizung_modus", "Standheizung Modus",
         "\"state_topic\":\"" THEMA "/wert/standheizung_modus\",\"value_template\":\"{{ 'Lüften' if value == '1' else 'Heizen' if value == '2' else None }}\",\"options\":[\"Heizen\",\"Lüften\"],\"command_topic\":\"" THEMA "/befehl/standheizung\",\"command_template\":\"modus {{ 1 if value == 'Lüften' else 2 }}\",\"icon\":\"mdi:fan\"" NUR_SENDEN},
        {"sensor", "standheizung_meldung", "Standheizung Meldung",
         "\"state_topic\":\"" THEMA "/wert/standheizung_meldung\",\"icon\":\"mdi:message-alert-outline\""},
        {"sensor", "standheizung_starts", "Standheizung Starts seit Fahrt",
         "\"state_topic\":\"" THEMA "/status\",\"value_template\":\"{{ value_json.sh_starts }}\",\"icon\":\"mdi:counter\""},
        // Notentriegelung: entriegelt immer, auch bei aktivem Alarm (der dann beim Oeffnen
        // ausloest); bedienbar bei Box online und Sendefreigabe an
        {"button", "notentriegelung", "Notentriegelung",
         "\"command_topic\":\"" THEMA "/befehl/zentralverriegelung\",\"payload_press\":\"notentriegeln\",\"icon\":\"mdi:car-emergency\"," "\"availability_mode\":\"all\",\"availability\":[" "{\"topic\":\"" THEMA "/online\",\"payload_available\":\"online\",\"payload_not_available\":\"offline\"}," "{\"topic\":\"" THEMA "/status\",\"value_template\":\"{{ 'an' if value_json.senden else 'aus' }}\",\"payload_available\":\"an\",\"payload_not_available\":\"aus\"}," V_STAND "]"},
        // Klima und Ambiente ueber BAP (befehl.c klima_extra/ambiente), Zustand aus den i-Zeilen der Tabelle
        {"switch", "klima_umluft", "Klima Umluft",
         "\"state_topic\":\"" THEMA "/wert/klima_umluft_bap\",\"value_template\":\"{{ 'an' if value | int(0) else 'aus' }}\",\"state_on\":\"an\",\"state_off\":\"aus\",\"command_topic\":\"" THEMA "/befehl/klima\",\"payload_on\":\"umluft an\",\"payload_off\":\"umluft aus\",\"icon\":\"mdi:car-defrost-rear\"," "\"availability_mode\":\"all\",\"availability\":[" "{\"topic\":\"" THEMA "/online\",\"payload_available\":\"online\",\"payload_not_available\":\"offline\"}," "{\"topic\":\"" THEMA "/status\",\"value_template\":\"{{ 'an' if value_json.senden else 'aus' }}\",\"payload_available\":\"an\",\"payload_not_available\":\"aus\"}," V_ZUENDUNG "]"},
        {"switch", "klima_ac_schalter", "Klima A/C",
         "\"state_topic\":\"" THEMA "/wert/klima_ac_bap\",\"value_template\":\"{{ 'an' if value | int(0) else 'aus' }}\",\"state_on\":\"an\",\"state_off\":\"aus\",\"command_topic\":\"" THEMA "/befehl/klima\",\"payload_on\":\"ac an\",\"payload_off\":\"ac aus\",\"icon\":\"mdi:snowflake\"," "\"availability_mode\":\"all\",\"availability\":[" "{\"topic\":\"" THEMA "/online\",\"payload_available\":\"online\",\"payload_not_available\":\"offline\"}," "{\"topic\":\"" THEMA "/status\",\"value_template\":\"{{ 'an' if value_json.senden else 'aus' }}\",\"payload_available\":\"an\",\"payload_not_available\":\"aus\"}," V_ZUENDUNG "]"},
        {"switch", "klima_sync", "Klima Sync",
         "\"state_topic\":\"" THEMA "/wert/klima_sync_bap\",\"value_template\":\"{{ 'an' if value | int(0) else 'aus' }}\",\"state_on\":\"an\",\"state_off\":\"aus\",\"command_topic\":\"" THEMA "/befehl/klima\",\"payload_on\":\"sync an\",\"payload_off\":\"sync aus\",\"icon\":\"mdi:sync\"," "\"availability_mode\":\"all\",\"availability\":[" "{\"topic\":\"" THEMA "/online\",\"payload_available\":\"online\",\"payload_not_available\":\"offline\"}," "{\"topic\":\"" THEMA "/status\",\"value_template\":\"{{ 'an' if value_json.senden else 'aus' }}\",\"payload_available\":\"an\",\"payload_not_available\":\"aus\"}," V_ZUENDUNG "]"},
        {"switch", "klima_frontscheibe", "Klima Frontscheibenheizung",
         "\"state_topic\":\"" THEMA "/wert/klima_frontscheibe_bap\",\"value_template\":\"{{ 'an' if value | int(0) else 'aus' }}\",\"state_on\":\"an\",\"state_off\":\"aus\",\"command_topic\":\"" THEMA "/befehl/klima\",\"payload_on\":\"frontscheibe an\",\"payload_off\":\"frontscheibe aus\",\"icon\":\"mdi:car-defrost-front\"," "\"availability_mode\":\"all\",\"availability\":[" "{\"topic\":\"" THEMA "/online\",\"payload_available\":\"online\",\"payload_not_available\":\"offline\"}," "{\"topic\":\"" THEMA "/status\",\"value_template\":\"{{ 'an' if value_json.senden else 'aus' }}\",\"payload_available\":\"an\",\"payload_not_available\":\"aus\"}," V_ZUENDUNG "]"},
        {"switch", "klima_max", "Klima Scheibe Max",
         "\"state_topic\":\"" THEMA "/wert/klima_max_bap\",\"value_template\":\"{{ 'an' if value | int(0) else 'aus' }}\",\"state_on\":\"an\",\"state_off\":\"aus\",\"command_topic\":\"" THEMA "/befehl/klima\",\"payload_on\":\"max an\",\"payload_off\":\"max aus\",\"icon\":\"mdi:car-defrost-front\"," "\"availability_mode\":\"all\",\"availability\":[" "{\"topic\":\"" THEMA "/online\",\"payload_available\":\"online\",\"payload_not_available\":\"offline\"}," "{\"topic\":\"" THEMA "/status\",\"value_template\":\"{{ 'an' if value_json.senden else 'aus' }}\",\"payload_available\":\"an\",\"payload_not_available\":\"aus\"}," V_ZUENDUNG "]"},
        {"select", "klima_luftverteilung", "Klima Luftverteilung",
         "\"state_topic\":\"" THEMA "/wert/klima_luft_bap\",\"value_template\":\"{% set v = value | int(0) %}{% set s = (v % 256) > 0 %}{% set g = ((v // 256) % 256) > 0 %}{% set f = ((v // 65536) % 256) > 0 %}{% set a = (v // 16777216) % 256 %}{{ ('AUTO' if a == 3 else '') if not (s or g or f) else 'Alle' if s and g and f else 'Gesicht + Füße' if g and f else 'Füße + Scheibe' if f and s else 'Gesicht + Scheibe' if g and s else 'Gesicht' if g else 'Füße' if f else 'Scheibe' }}\",\"options\":[\"Gesicht\",\"Füße\",\"Scheibe\",\"Gesicht + Füße\",\"Füße + Scheibe\",\"Gesicht + Scheibe\",\"Alle\",\"AUTO\"],\"command_topic\":\"" THEMA "/befehl/klima\",\"command_template\":\"{{ 'luft ' ~ ({'Gesicht':'gesicht','Füße':'fuesse','Scheibe':'scheibe','Gesicht + Füße':'gesicht+fuesse','Füße + Scheibe':'fuesse+scheibe','Gesicht + Scheibe':'gesicht+scheibe','Alle':'gesicht+fuesse+scheibe'}[value]) if value != 'AUTO' else 'auto' }}\",\"icon\":\"mdi:air-filter\"," "\"availability_mode\":\"all\",\"availability\":[" "{\"topic\":\"" THEMA "/online\",\"payload_available\":\"online\",\"payload_not_available\":\"offline\"}," "{\"topic\":\"" THEMA "/status\",\"value_template\":\"{{ 'an' if value_json.senden else 'aus' }}\",\"payload_available\":\"an\",\"payload_not_available\":\"aus\"}," V_ZUENDUNG "]"},
        // AUTO: Funktion 1D traegt die Geblaesestufe der Automatik, 0 = Automatik aus (Mitschnitt 20_tests)
        {"switch", "klima_auto", "Klima AUTO",
         "\"state_topic\":\"" THEMA "/wert/klima_auto_bap\",\"value_template\":\"{{ 'an' if value | int(0) else 'aus' }}\",\"state_on\":\"an\",\"state_off\":\"aus\",\"command_topic\":\"" THEMA "/befehl/klima\",\"payload_on\":\"auto\",\"payload_off\":\"auto aus\",\"icon\":\"mdi:fan-auto\"," "\"availability_mode\":\"all\",\"availability\":[" "{\"topic\":\"" THEMA "/online\",\"payload_available\":\"online\",\"payload_not_available\":\"offline\"}," "{\"topic\":\"" THEMA "/status\",\"value_template\":\"{{ 'an' if value_json.senden else 'aus' }}\",\"payload_available\":\"an\",\"payload_not_available\":\"aus\"}," V_ZUENDUNG "]"},
        // Solltemperatur: links stellt bei eingeschaltetem Sync beide Seiten, rechts allein schaltet Sync aus (wie der Drehregler)
        {"number", "klima_solltemperatur_links", "Klima Solltemperatur links",
         "\"state_topic\":\"" THEMA "/wert/klima_solltemperatur_links\",\"value_template\":\"{{ value if 16 <= value | float(0) <= 29.5 else None }}\",\"command_topic\":\"" THEMA "/befehl/klima\",\"command_template\":\"links {{ value }}\",\"min\":16,\"max\":29.5,\"step\":0.5,\"mode\":\"slider\",\"device_class\":\"temperature\",\"unit_of_measurement\":\"°C\"," "\"availability_mode\":\"all\",\"availability\":[" V_ONLINE "," V_SENDEN "," V_ZUENDUNG "]"},
        {"number", "klima_solltemperatur_rechts", "Klima Solltemperatur rechts",
         "\"state_topic\":\"" THEMA "/wert/klima_solltemperatur_rechts\",\"value_template\":\"{{ value if 16 <= value | float(0) <= 29.5 else None }}\",\"command_topic\":\"" THEMA "/befehl/klima\",\"command_template\":\"rechts {{ value }}\",\"min\":16,\"max\":29.5,\"step\":0.5,\"mode\":\"slider\",\"device_class\":\"temperature\",\"unit_of_measurement\":\"°C\"," "\"availability_mode\":\"all\",\"availability\":[" V_ONLINE "," V_SENDEN "," V_ZUENDUNG "]"},
        {"number", "klima_geblaese_stufe", "Klima Gebläsestufe",
         "\"state_topic\":\"" THEMA "/wert/klima_geblaese_bap\",\"command_topic\":\"" THEMA "/befehl/klima\",\"command_template\":\"geblaese {{ value | int }}\",\"min\":0,\"max\":7,\"step\":1,\"mode\":\"slider\",\"icon\":\"mdi:fan\"," "\"availability_mode\":\"all\",\"availability\":[" "{\"topic\":\"" THEMA "/online\",\"payload_available\":\"online\",\"payload_not_available\":\"offline\"}," "{\"topic\":\"" THEMA "/status\",\"value_template\":\"{{ 'an' if value_json.senden else 'aus' }}\",\"payload_available\":\"an\",\"payload_not_available\":\"aus\"}," V_ZUENDUNG "]"},
        {"select", "sitzheizung_fahrer_stufe", "Sitzheizung Fahrer",
         "\"state_topic\":\"" THEMA "/wert/sitzheizung_fahrer\",\"value_template\":\"{{ ['Aus','Stufe 1','Stufe 2','Stufe 3'][value | int(0)] if (value | int(-1)) in [0,1,2,3] else None }}\",\"options\":[\"Aus\",\"Stufe 1\",\"Stufe 2\",\"Stufe 3\"],\"command_topic\":\"" THEMA "/befehl/klima\",\"command_template\":\"sitz_fahrer {{ 0 if value == 'Aus' else value[-1] }}\",\"icon\":\"mdi:car-seat-heater\"," "\"availability_mode\":\"all\",\"availability\":[" "{\"topic\":\"" THEMA "/online\",\"payload_available\":\"online\",\"payload_not_available\":\"offline\"}," "{\"topic\":\"" THEMA "/status\",\"value_template\":\"{{ 'an' if value_json.senden else 'aus' }}\",\"payload_available\":\"an\",\"payload_not_available\":\"aus\"}," V_ZUENDUNG "]"},
        {"select", "sitzheizung_beifahrer_stufe", "Sitzheizung Beifahrer",
         "\"state_topic\":\"" THEMA "/wert/sitzheizung_beifahrer\",\"value_template\":\"{{ ['Aus','Stufe 1','Stufe 2','Stufe 3'][value | int(0)] if (value | int(-1)) in [0,1,2,3] else None }}\",\"options\":[\"Aus\",\"Stufe 1\",\"Stufe 2\",\"Stufe 3\"],\"command_topic\":\"" THEMA "/befehl/klima\",\"command_template\":\"sitz_beifahrer {{ 0 if value == 'Aus' else value[-1] }}\",\"icon\":\"mdi:car-seat-heater\"," "\"availability_mode\":\"all\",\"availability\":[" "{\"topic\":\"" THEMA "/online\",\"payload_available\":\"online\",\"payload_not_available\":\"offline\"}," "{\"topic\":\"" THEMA "/status\",\"value_template\":\"{{ 'an' if value_json.senden else 'aus' }}\",\"payload_available\":\"an\",\"payload_not_available\":\"aus\"}," V_ZUENDUNG "]"},
        {"select", "lenkradheizung", "Lenkradheizung",
         "\"state_topic\":\"" THEMA "/wert/lenkradheizung\",\"value_template\":\"{% set v = value | int(0) %}{{ 'Stufe ' ~ (v % 16) if v >= 16 and (v % 16) in [1,2,3] else 'Aus' }}\",\"options\":[\"Aus\",\"Stufe 1\",\"Stufe 2\",\"Stufe 3\"],\"command_topic\":\"" THEMA "/befehl/klima\",\"command_template\":\"lenkrad {{ 0 if value == 'Aus' else value[-1] }}\",\"icon\":\"mdi:steering\"," "\"availability_mode\":\"all\",\"availability\":[" "{\"topic\":\"" THEMA "/online\",\"payload_available\":\"online\",\"payload_not_available\":\"offline\"}," "{\"topic\":\"" THEMA "/status\",\"value_template\":\"{{ 'an' if value_json.senden else 'aus' }}\",\"payload_available\":\"an\",\"payload_not_available\":\"aus\"}," V_ZUENDUNG "]"},
        {"select", "ambiente_farbe_auswahl", "Ambiente Farbe",
         "\"state_topic\":\"" THEMA "/wert/ambiente_farbe\",\"value_template\":\"{{ {15457753:'Weiß',371967:'Orange',3632381:'Dunkelorange',2621682:'Rot',15758588:'Pink',14568580:'Lila',16737792:'Blau',16760833:'Hellblau',52224:'Grün',3801014:'Gelbgrün'}.get(value | int(-1)) }}\",\"options\":[\"Weiß\",\"Orange\",\"Dunkelorange\",\"Rot\",\"Pink\",\"Lila\",\"Blau\",\"Hellblau\",\"Grün\",\"Gelbgrün\"],\"command_topic\":\"" THEMA "/befehl/ambiente\",\"command_template\":\"farbe {{ value }}\",\"icon\":\"mdi:palette\"," "\"availability_mode\":\"all\",\"availability\":[" "{\"topic\":\"" THEMA "/online\",\"payload_available\":\"online\",\"payload_not_available\":\"offline\"}," "{\"topic\":\"" THEMA "/status\",\"value_template\":\"{{ 'an' if value_json.senden else 'aus' }}\",\"payload_available\":\"an\",\"payload_not_available\":\"aus\"}]"},
        {"select", "ambiente_modus_auswahl", "Ambiente Modus",
         "\"state_topic\":\"" THEMA "/wert/ambiente_modus\",\"value_template\":\"{{ ['Aus','Manuell','Automatisch'][value | int(0)] if (value | int(-1)) in [0,1,2] else None }}\",\"options\":[\"Aus\",\"Manuell\",\"Automatisch\"],\"command_topic\":\"" THEMA "/befehl/ambiente\",\"command_template\":\"modus {{ value | lower }}\",\"icon\":\"mdi:lightbulb-auto\"," "\"availability_mode\":\"all\",\"availability\":[" "{\"topic\":\"" THEMA "/online\",\"payload_available\":\"online\",\"payload_not_available\":\"offline\"}," "{\"topic\":\"" THEMA "/status\",\"value_template\":\"{{ 'an' if value_json.senden else 'aus' }}\",\"payload_available\":\"an\",\"payload_not_available\":\"aus\"}]"},
        {"switch", "ambiente_je_fahrmodus", "Ambientefarbe je Fahrmodus",
         "\"state_topic\":\"" THEMA "/wert/ambiente_je_fahrmodus\",\"state_on\":\"an\",\"state_off\":\"aus\",\"command_topic\":\"" THEMA "/befehl/ambiente\",\"payload_on\":\"je_fahrmodus an\",\"payload_off\":\"je_fahrmodus aus\",\"icon\":\"mdi:palette-swatch\",\"availability_mode\":\"all\",\"availability\":[" V_ONLINE "," V_MANUELL "]"},
        {"select", "ambiente_farbe_eco", "Ambientefarbe Eco",
         "\"state_topic\":\"" THEMA "/wert/ambiente_eco\",\"options\":[\"Weiß\",\"Orange\",\"Dunkelorange\",\"Rot\",\"Pink\",\"Lila\",\"Blau\",\"Hellblau\",\"Grün\",\"Gelbgrün\"],\"command_topic\":\"" THEMA "/befehl/ambiente\",\"command_template\":\"fahrmodusfarbe eco {{ value }}\",\"entity_category\":\"config\",\"icon\":\"mdi:palette\"" NUR_ONLINE},
        {"select", "ambiente_farbe_comfort", "Ambientefarbe Comfort",
         "\"state_topic\":\"" THEMA "/wert/ambiente_comfort\",\"options\":[\"Weiß\",\"Orange\",\"Dunkelorange\",\"Rot\",\"Pink\",\"Lila\",\"Blau\",\"Hellblau\",\"Grün\",\"Gelbgrün\"],\"command_topic\":\"" THEMA "/befehl/ambiente\",\"command_template\":\"fahrmodusfarbe comfort {{ value }}\",\"entity_category\":\"config\",\"icon\":\"mdi:palette\"" NUR_ONLINE},
        {"select", "ambiente_farbe_normal", "Ambientefarbe Normal",
         "\"state_topic\":\"" THEMA "/wert/ambiente_normal\",\"options\":[\"Weiß\",\"Orange\",\"Dunkelorange\",\"Rot\",\"Pink\",\"Lila\",\"Blau\",\"Hellblau\",\"Grün\",\"Gelbgrün\"],\"command_topic\":\"" THEMA "/befehl/ambiente\",\"command_template\":\"fahrmodusfarbe normal {{ value }}\",\"entity_category\":\"config\",\"icon\":\"mdi:palette\"" NUR_ONLINE},
        {"select", "ambiente_farbe_sport", "Ambientefarbe Sport",
         "\"state_topic\":\"" THEMA "/wert/ambiente_sport\",\"options\":[\"Weiß\",\"Orange\",\"Dunkelorange\",\"Rot\",\"Pink\",\"Lila\",\"Blau\",\"Hellblau\",\"Grün\",\"Gelbgrün\"],\"command_topic\":\"" THEMA "/befehl/ambiente\",\"command_template\":\"fahrmodusfarbe sport {{ value }}\",\"entity_category\":\"config\",\"icon\":\"mdi:palette\"" NUR_ONLINE},
        {"select", "ambiente_farbe_individual", "Ambientefarbe Individual",
         "\"state_topic\":\"" THEMA "/wert/ambiente_individual\",\"options\":[\"Weiß\",\"Orange\",\"Dunkelorange\",\"Rot\",\"Pink\",\"Lila\",\"Blau\",\"Hellblau\",\"Grün\",\"Gelbgrün\"],\"command_topic\":\"" THEMA "/befehl/ambiente\",\"command_template\":\"fahrmodusfarbe individual {{ value }}\",\"entity_category\":\"config\",\"icon\":\"mdi:palette\"" NUR_ONLINE},
        // Fahrerprofil (befehl.c fahrer): Zustand aus derselben Meldung des Autos wie die Tabellenzeile fahrer_profil
        {"select", "fahrer_profil", "Fahrerprofil",
         "\"state_topic\":\"" THEMA "/wert/fahrer_profil\",\"value_template\":\"{{ {'1':'Fahrer 1','2':'Fahrer 2','3':'Fahrer 3','4':'Gast'}.get(value) }}\",\"options\":[\"Fahrer 1\",\"Fahrer 2\",\"Fahrer 3\",\"Gast\"],\"command_topic\":\"" THEMA "/befehl/fahrer\",\"command_template\":\"{{ {'Fahrer 1':1,'Fahrer 2':2,'Fahrer 3':3,'Gast':4}[value] }}\",\"icon\":\"mdi:account-switch\"" NUR_SENDEN},
        {"button", "signal_blinken", "Signal Blinken",
         "\"command_topic\":\"" THEMA "/befehl/signal\",\"payload_press\":\"blinken\",\"icon\":\"mdi:car-light-alert\"," "\"availability_mode\":\"all\",\"availability\":[" "{\"topic\":\"" THEMA "/online\",\"payload_available\":\"online\",\"payload_not_available\":\"offline\"}," "{\"topic\":\"" THEMA "/status\",\"value_template\":\"{{ 'an' if value_json.senden else 'aus' }}\",\"payload_available\":\"an\",\"payload_not_available\":\"aus\"}," V_AUS "]"},
        {"button", "signal_hupen", "Signal Hupen",
         "\"command_topic\":\"" THEMA "/befehl/signal\",\"payload_press\":\"hupen\",\"icon\":\"mdi:bullhorn\"," "\"availability_mode\":\"all\",\"availability\":[" "{\"topic\":\"" THEMA "/online\",\"payload_available\":\"online\",\"payload_not_available\":\"offline\"}," "{\"topic\":\"" THEMA "/status\",\"value_template\":\"{{ 'an' if value_json.senden else 'aus' }}\",\"payload_available\":\"an\",\"payload_not_available\":\"aus\"}," V_AUS "]"},
        {"number", "signal_blinken_anzahl", "Signal Blinken Anzahl",
         "\"state_topic\":\"" THEMA "/status\",\"value_template\":\"{{ value_json.blinken_n }}\",\"command_topic\":\"" THEMA "/befehl/signal\",\"command_template\":\"anzahl blinken {{ value | int }}\",\"min\":1,\"max\":10,\"step\":1,\"mode\":\"box\",\"icon\":\"mdi:counter\"" NUR_ONLINE},
        {"number", "signal_hupen_anzahl", "Signal Hupen Anzahl",
         "\"state_topic\":\"" THEMA "/status\",\"value_template\":\"{{ value_json.hupen_n }}\",\"command_topic\":\"" THEMA "/befehl/signal\",\"command_template\":\"anzahl hupen {{ value | int }}\",\"min\":1,\"max\":10,\"step\":1,\"mode\":\"box\",\"icon\":\"mdi:counter\"" NUR_ONLINE},
        {"button", "ambiente_aufblinken", "Ambiente aufblinken",
         "\"command_topic\":\"" THEMA "/befehl/ambiente\",\"payload_press\":\"aufblinken\",\"icon\":\"mdi:lightbulb-on-outline\"," "\"availability_mode\":\"all\",\"availability\":[" "{\"topic\":\"" THEMA "/online\",\"payload_available\":\"online\",\"payload_not_available\":\"offline\"}," "{\"topic\":\"" THEMA "/status\",\"value_template\":\"{{ 'an' if value_json.senden else 'aus' }}\",\"payload_available\":\"an\",\"payload_not_available\":\"aus\"}," V_WACH "]"},
        {"number", "ambiente_helligkeit", "Ambiente Helligkeit",
         "\"state_topic\":\"" THEMA "/wert/ambiente_hell_tuer\",\"command_topic\":\"" THEMA "/befehl/ambiente\",\"command_template\":\"helligkeit {{ value | int }}\",\"min\":0,\"max\":100,\"step\":10,\"unit_of_measurement\":\"%\",\"mode\":\"slider\",\"icon\":\"mdi:brightness-6\"," "\"availability_mode\":\"all\",\"availability\":[" "{\"topic\":\"" THEMA "/online\",\"payload_available\":\"online\",\"payload_not_available\":\"offline\"}," "{\"topic\":\"" THEMA "/status\",\"value_template\":\"{{ 'an' if value_json.senden else 'aus' }}\",\"payload_available\":\"an\",\"payload_not_available\":\"aus\"}]"},
        // Verbrauch (verbrauch.c). Aktuell und pro Stunde nur bei wachem Bus; letzte Fahrt: ein Punkt je Fahrt im Verlauf
        {"sensor", "verbrauch_aktuell", "Verbrauch aktuell",
         "\"state_topic\":\"" THEMA "/wert/verbrauch_aktuell\",\"unit_of_measurement\":\"L/100 km\",\"state_class\":\"measurement\",\"suggested_display_precision\":1,\"icon\":\"mdi:gas-station\",\"availability_topic\":\"" THEMA "/wert/bus\",\"payload_available\":\"wach\",\"payload_not_available\":\"schlaeft\""},
        {"sensor", "verbrauch_pro_stunde", "Verbrauch pro Stunde",
         "\"state_topic\":\"" THEMA "/wert/verbrauch_pro_stunde\",\"unit_of_measurement\":\"L/h\",\"state_class\":\"measurement\",\"suggested_display_precision\":1,\"icon\":\"mdi:gas-station-outline\",\"availability_topic\":\"" THEMA "/wert/bus\",\"payload_available\":\"wach\",\"payload_not_available\":\"schlaeft\""},
        {"sensor", "verbrauch_letzte_fahrt", "Verbrauch letzte Fahrt",
         "\"state_topic\":\"" THEMA "/wert/verbrauch_letzte_fahrt\",\"unit_of_measurement\":\"L/100 km\",\"state_class\":\"measurement\",\"suggested_display_precision\":1,\"icon\":\"mdi:gas-station\",\"force_update\":true"},
        {"sensor", "letzte_fahrt_sprit", "Letzte Fahrt Sprit",
         "\"state_topic\":\"" THEMA "/wert/letzte_fahrt_sprit\",\"unit_of_measurement\":\"L\",\"state_class\":\"measurement\",\"suggested_display_precision\":2,\"icon\":\"mdi:fuel\",\"force_update\":true"},
        {"sensor", "letzte_fahrt_strecke", "Letzte Fahrt Strecke",
         "\"state_topic\":\"" THEMA "/wert/letzte_fahrt_strecke\",\"unit_of_measurement\":\"km\",\"state_class\":\"measurement\",\"device_class\":\"distance\",\"suggested_display_precision\":1,\"icon\":\"mdi:map-marker-distance\",\"force_update\":true"},
        {"sensor", "verbrauch_ab_tanken", "Verbrauch ab Tanken",
         "\"state_topic\":\"" THEMA "/wert/verbrauch_ab_tanken\",\"unit_of_measurement\":\"L/100 km\",\"state_class\":\"measurement\",\"suggested_display_precision\":1,\"icon\":\"mdi:gas-station\""},
        {"sensor", "verbrauch_langzeit", "Verbrauch Langzeit",
         "\"state_topic\":\"" THEMA "/wert/verbrauch_langzeit\",\"unit_of_measurement\":\"L/100 km\",\"state_class\":\"measurement\",\"suggested_display_precision\":1,\"icon\":\"mdi:gas-station\""},
        {"sensor", "restreichweite", "Restreichweite",
         "\"state_topic\":\"" THEMA "/wert/restreichweite\",\"unit_of_measurement\":\"km\",\"device_class\":\"distance\",\"state_class\":\"measurement\",\"suggested_display_precision\":0,\"icon\":\"mdi:map-marker-distance\""},
        {"sensor", "sprit_gesamt", "Sprit gesamt",
         "\"state_topic\":\"" THEMA "/wert/sprit_gesamt\",\"unit_of_measurement\":\"L\",\"device_class\":\"volume\",\"state_class\":\"total_increasing\",\"suggested_display_precision\":1,\"icon\":\"mdi:fuel\""},
        // Panoramadach (5E0 Byte 1): 0 zu, 1-100 Kippen in Prozent, 128-228 Oeffnen in Prozent + 128
        {"sensor", "dach_panoramadach", "Dach Panoramadach Öffnung",
         "\"state_topic\":\"" THEMA "/wert/dach_panoramadach_bus\",\"value_template\":\"{{ [value | int(0) - 128, 0] | max }}\",\"unit_of_measurement\":\"%\",\"state_class\":\"measurement\",\"suggested_display_precision\":0,\"icon\":\"mdi:car-select\""},
        {"sensor", "dach_panoramadach_stellung", "Dach Panoramadach",
         "\"state_topic\":\"" THEMA "/wert/dach_panoramadach_bus\",\"value_template\":\"{% set r = value | int(0) %}{{ 'Zu' if r == 0 else 'Gekippt' if r <= 100 else 'Offen' }}\",\"icon\":\"mdi:car-select\""},
        // Unfall (unfall.c)
        {"sensor", "unfall", "Unfall",
         "\"state_topic\":\"" THEMA "/wert/unfall\",\"value_template\":\"{{ 'Ja' if value_json.aktiv else 'Nein' }}\",\"json_attributes_topic\":\"" THEMA "/wert/unfall\",\"icon\":\"mdi:car-emergency\""},
        {"sensor", "unfall_meldung", "Unfall Meldung",
         "\"state_topic\":\"" THEMA "/wert/unfall\",\"value_template\":\"{{ value_json.text }}\",\"json_attributes_topic\":\"" THEMA "/wert/unfall\",\"icon\":\"mdi:car-emergency\""},
        {"button", "unfall_zuruecksetzen", "Unfall zurücksetzen",
         "\"command_topic\":\"" THEMA "/befehl/unfall\",\"payload_press\":\"zurueck\",\"entity_category\":\"config\",\"icon\":\"mdi:restore\",\"availability_topic\":\"" THEMA "/online\",\"payload_available\":\"online\",\"payload_not_available\":\"offline\""},
        // Box-Alarm (boxalarm.c): Zustand und Schalter
        {"sensor", "alarm", "Alarmanlage",
         "\"state_topic\":\"" THEMA "/wert/box_alarm\",\"icon\":\"mdi:shield-car\""},
        // Spiegel: aus der letzten Klappbewegung hergeleitet (boxalarm.c)
        {"binary_sensor", "spiegel_eingeklappt", "Spiegel eingeklappt",
         "\"state_topic\":\"" THEMA "/wert/spiegel_eingeklappt\",\"icon\":\"mdi:car-side\""},
        {"sensor", "zentralverriegelung_meldung", "Zentralverriegelung Meldung",
         "\"state_topic\":\"" THEMA "/wert/zentralverriegelung_meldung\",\"icon\":\"mdi:car-door-lock\""},
        // Schloss-Entitaet: ein Umschalter. Istzustand aus 3D0 (schloss_zustand), zu = Verriegeln (ohne Alarm,
        // ohne Tuer von innen gesperrt), auf = Entriegeln (befehl.c prueft vorher, dass kein Alarm aktiv ist).
        // Bedienbar nur, wenn alle drei gelten: Box online, Sendefreigabe an, kein Alarm aktiv (availability-Liste,
        // Modus "all"). Command ueber befehl/zentralverriegelung (verriegeln | entriegeln).
        {"lock", "schloss", "Zentralverriegelung",
         "\"state_topic\":\"" THEMA "/schloss_zustand\",\"state_locked\":\"LOCKED\",\"state_unlocked\":\"UNLOCKED\","
         "\"command_topic\":\"" THEMA "/befehl/zentralverriegelung\",\"payload_lock\":\"verriegeln\",\"payload_unlock\":\"entriegeln\","
         "\"availability_mode\":\"all\",\"availability\":["
         "{\"topic\":\"" THEMA "/online\",\"payload_available\":\"online\",\"payload_not_available\":\"offline\"},"
         "{\"topic\":\"" THEMA "/status\",\"value_template\":\"{{ 'an' if value_json.senden else 'aus' }}\",\"payload_available\":\"an\",\"payload_not_available\":\"aus\"},"
         "{\"topic\":\"" THEMA "/schloss_bedienbar\",\"payload_available\":\"ja\",\"payload_not_available\":\"nein\"}," V_STAND
         "],\"icon\":\"mdi:car-door-lock\""},
    };
    // Entfernte Entitaeten: leere, gemerkte Anmeldung loescht sie in HA (Komfortoeffnen geht per Box nicht)
    static const char *const weg[][2] = {{"button", "komfort_auf"}, {"button", "komfort_zu"}, {"button", "komfort_stop"}, {"binary_sensor", "blinker_warnblinktaster"},
                                         {"button", "heckklappe_auf"}, {"sensor", "komfort_meldung"},
                                         {"sensor", "box_alarm"}, {"switch", "box_alarm_aktiv"},
                                         // Knopf Abfragen, doppelte und irrefuehrende Tabellenzeilen
                                         {"button", "standheizung_abfragen"}, {"binary_sensor", "alarm_oeffnen"},
                                         {"binary_sensor", "alarm_bewegung_innen"}, {"sensor", "heizung_sitz_fahrer"},
                                         {"sensor", "heizung_sitz_beifahrer"}, {"binary_sensor", "heizung_frontscheibe"},
                                         {"sensor", "fahrt_modus"},
                                         // AUTO ist ein Schalter mit Anzeige, die Laufzeit der Box sagt nichts
                                         {"button", "klima_auto"}, {"sensor", "box_laufzeit"},
                                         // Ja/Nein statt OK/Problem (Warnungen: ueber die Tabelle)
                                         {"binary_sensor", "unfall"},
                                         // ein Auswahlmenue statt Anzeige und Auswahl
                                         {"sensor", "fahrer_profil"}, {"select", "fahrer_profil_auswahl"},
                                         // ein Regler statt der Anzeige
                                         {"sensor", "klima_solltemperatur_links"}, {"sensor", "klima_solltemperatur_rechts"}};
    for (unsigned i = 0; i < sizeof weg / sizeof *weg; i++) {
        char t[128];
        snprintf(t, sizeof t, "homeassistant/%s/" GERAET_ID "/%s/config", weg[i][0], weg[i][1]);
        platz_abwarten();
        mqtt_senden(t, "", 0, 1, true);
    }
    static char thema[128], p[2048];
    for (unsigned i = 0; i < sizeof e / sizeof *e; i++) {
        snprintf(thema, sizeof thema, "homeassistant/%s/" GERAET_ID "/%s/config", e[i].art, e[i].name);
        int n = snprintf(p, sizeof p, "{\"name\":\"%s\",\"unique_id\":\"" GERAET_ID "_%s\",\"default_entity_id\":\"%s.superb_%s\",%s,%s}",
                         e[i].titel, e[i].name, e[i].art, e[i].name, e[i].rest, GERAET);
        platz_abwarten();
        if (n > 0 && (size_t)n < sizeof p) mqtt_senden(thema, p, n, 1, true);
        else printf("ANMELDEN %s zu lang (%d)\n", e[i].name, n);
    }
}

void werte_verbunden(void)
{
    s_alles_neu = true;
    s_fest_anmelden = true;
    s_anmelden_ab = 0;
    ambiente_verbunden();
    boxalarm_verbunden();
    verbrauch_verbunden();
    unfall_verbunden();
}

static void werte_aufgabe(void *arg)
{
    static struct { char name[40]; char text[32]; uint8_t qos; } raus[JE_RUNDE];
    int64_t auffrischen_us = esp_timer_get_time();
    int bus_gemeldet = -1;
    int schloss_gemeldet = -1;   // Istzustand der Schloss-Entitaet (0 auf / 1 zu), -1 = noch nicht gemeldet
    int bedienbar_gemeldet = -1; // Verfuegbarkeit der Schloss-Entitaet (0/1), -1 = noch nicht gemeldet
    int zuendung_gemeldet = -1, stand_gemeldet = -1;   // wert/bedienbar_zuendung, wert/bedienbar_stand (der Server erlaubt der Box nur wert/#) (fest_anmelden: V_ZUENDUNG, V_STAND)
    for (;;) {
        vTaskDelay(pdMS_TO_TICKS(250));
        unfall_takt();
        if (!mqtt_verbunden()) continue;
        if (s_fest_anmelden) { s_fest_anmelden = false; fest_anmelden(); meldungen_start(); bus_gemeldet = -1; schloss_gemeldet = -1; bedienbar_gemeldet = -1; zuendung_gemeldet = -1; stand_gemeldet = -1; }
        // Zustand des Busses fuer die Verfuegbarkeit der Live-Werte (Option l)
        int bus = can_bus_aktiv() ? 1 : 0;
        if (bus != bus_gemeldet && mqtt_melden("wert/bus", bus ? "wach" : "schlaeft", 1, true) >= 0) bus_gemeldet = bus;
        // Verfuegbarkeit nach Zustand des Autos. Schlaeft der Bus, ist die Zuendung aus und das Auto steht.
        {
            double w;
            int zu = bus && werte_wert("zuendung_an", &w, NULL) && w >= 1 ? 1 : 0;
            int faehrt = bus && ((werte_wert("motor_laeuft", &w, NULL) && w >= 1) || (werte_wert("fahrt_tempo", &w, NULL) && w > 0)) ? 1 : 0;
            if (zu != zuendung_gemeldet && mqtt_melden("wert/bedienbar_zuendung", zu ? "ja" : "nein", 1, true) >= 0) zuendung_gemeldet = zu;
            int steht = faehrt ? 0 : 1;
            if (steht != stand_gemeldet && mqtt_melden("wert/bedienbar_stand", steht ? "ja" : "nein", 1, true) >= 0) stand_gemeldet = steht;
        }
        // Schloss-Entitaet: Istzustand (3D0 Bit1 = verriegelt) und Teil der Verfuegbarkeit.
        // schloss_bedienbar = "ja" nur, wenn der zuletzt gehoerte Alarmzustand 0x80 ist (kein Alarm aktiv);
        // Alarm aktiv -> "nein"; unbekannt (noch kein 583 seit dem Start) -> "ja", sonst bliebe die Kachel nach einem
        // Neustart grau, bis das Auto von selbst aufwacht. Zusammen mit online und Sendefreigabe bildet das
        // die availability-Liste der Kachel (fest_anmelden). Die frische Pruefung beim Entriegeln bleibt (befehl.c).
        {
            uint8_t b0;
            if (werte_schloss(&b0)) {
                int zu = (b0 & 0x02) ? 1 : 0;
                if (zu != schloss_gemeldet && mqtt_melden("schloss_zustand", zu ? "LOCKED" : "UNLOCKED", 1, true) >= 0) schloss_gemeldet = zu;
            }
            uint8_t b2;
            int bed = !werte_alarm(&b2, NULL) || ALARM_FREI(b2) ? 1 : 0;   // unbekannt (nach Neustart): bedienbar, befehl.c prueft frisch
            if (bed != bedienbar_gemeldet && mqtt_melden("schloss_bedienbar", bed ? "ja" : "nein", 1, true) >= 0) bedienbar_gemeldet = bed;
        }
        // Anmeldung der Tabellenzeilen, stueckweise
        if (s_anmelden_ab >= 0) {
            static tab_zeile_t kopie[10];
            int k = 0;
            xSemaphoreTake(s_sperre, portMAX_DELAY);
            int ab = s_anmelden_ab;
            for (; ab < s_n && k < 10; ab++) kopie[k++] = s_z[ab];
            s_anmelden_ab = (ab >= s_n) ? -1 : ab;
            xSemaphoreGive(s_sperre);
            for (int i = 0; i < k; i++) { platz_abwarten(); anmelden(&kopie[i]); }
            continue;                               // Werte erst melden, wenn alle Entitaeten bekannt sind
        }
        int64_t jetzt = esp_timer_get_time();
        bool alles = s_alles_neu;
        if (jetzt - auffrischen_us > 30LL * 60 * 1000000) { alles = true; auffrischen_us = jetzt; }
        int k = 0;
        xSemaphoreTake(s_sperre, portMAX_DELAY);
        if (alles) {
            // alle bekannten Werte erneut melden, ohne auf den Mindestabstand zu warten
            for (int i = 0; i < s_n; i++)
                if (s_z[i].gueltig) { s_z[i].neu = true; s_z[i].gemeldet_us = 0; }
            s_alles_neu = false;
        }
        for (int i = 0; i < s_n; i++) {
            tab_zeile_t *z = &s_z[i];
            if (!z->gueltig || !z->neu || verborgen(z->name)) continue;
            if (z->gemeldet_us && jetzt - z->gemeldet_us < (int64_t)z->abstand_s * 1000000) continue;
            if (k + 1 > JE_RUNDE) break;
            if (z->spitze) {                        // Option gN: gerundet gleich wie zuletzt -> keine Meldung, neues Fenster
                int32_t w = tab_zehntel(z, z->roh);
                z->sp_da = false;
                if (z->gemeldet_us && w == z->sp_gemeldet) { z->neu = false; z->gemeldet_us = jetzt; continue; }
                z->sp_gemeldet = w;
            }
            // Option k: alle Wechsel seit der letzten Runde der Reihe nach, der letzte ist der heutige Stand
            int nm = (z->kurz && z->wechsel > 1) ? z->wechsel : 1;
            if (k + nm > JE_RUNDE) break;           // der Rest kommt in der naechsten Runde
            for (int j = 0; j < nm; j++) {
                bool anders = ((nm - 1 - j) & 1) != 0;
                snprintf(raus[k].name, sizeof raus[k].name, "%s", z->name);
                tab_text(z, anders ? (z->roh ? 0 : 1) : z->roh, raus[k].text, sizeof raus[k].text);
                raus[k].qos = z->kurz ? 1 : 0;
                k++;
            }
            z->wechsel = 0;
            z->neu = false;
            z->gemeldet_us = jetzt;
        }
        xSemaphoreGive(s_sperre);
        char thema[96];
        for (int i = 0; i < k; i++) {
            snprintf(thema, sizeof thema, THEMA "/wert/%.39s", raus[i].name);
            mqtt_senden(thema, raus[i].text, (int)strlen(raus[i].text), raus[i].qos, true);
        }
    }
}

static char *datei_lesen(size_t *n)
{
    FILE *f = fopen(TAB_DATEI, "rb");
    if (!f) return NULL;
    fseek(f, 0, SEEK_END);
    long l = ftell(f);
    fseek(f, 0, SEEK_SET);
    if (l <= 0 || l > 300000) { fclose(f); return NULL; }
    char *b = malloc((size_t)l + 1);
    if (!b) { fclose(f); return NULL; }
    if (fread(b, 1, (size_t)l, f) != (size_t)l) { free(b); fclose(f); return NULL; }
    fclose(f);
    b[l] = 0;
    *n = (size_t)l;
    return b;
}

bool werte_tabelle_setzen(const char *csv, size_t n, char *fehler, size_t fn)
{
    uint32_t crc = tab_crc32(csv, n);
    if (crc == s_crc && s_z) { snprintf(fehler, fn, "unveraendert"); return true; }
    tab_zeile_t *neu;
    int anzahl = tab_lesen(csv, n, &neu, fehler, fn);
    if (anzahl < 0) return false;
    const char *fehlt = pflicht_fehlt(neu, anzahl);
    if (fehlt) { snprintf(fehler, fn, "abgelehnt, Zeile fehlt: %s", fehlt); free(neu); return false; }
    // erst sichern, dann uebernehmen
    FILE *f = fopen(TAB_DATEI ".neu", "wb");
    bool ok = f && fwrite(csv, 1, n, f) == n;
    if (f) ok = (fclose(f) == 0) && ok;
    if (ok) { remove(TAB_DATEI); ok = rename(TAB_DATEI ".neu", TAB_DATEI) == 0; }
    bool gespeichert = ok;
    xSemaphoreTake(s_sperre, portMAX_DELAY);
    tab_zeile_t *alt = s_z;
    int alt_n = s_n;
    s_z = neu;
    s_n = anzahl;
    s_crc = crc;
    s_anmelden_ab = 0;
    s_alles_neu = true;
    xSemaphoreGive(s_sperre);
    // Entitaeten abmelden, die es nicht mehr gibt (oder deren Art gewechselt hat)
    if (alt && mqtt_verbunden()) {
        for (int i = 0; i < alt_n; i++) {
            bool noch = false;
            for (int j = 0; j < anzahl && !noch; j++)
                noch = !strcmp(alt[i].name, neu[j].name) && alt[i].art == neu[j].art;
            if (!noch) { abmelden(&alt[i]); s_fest_anmelden = true; }   // feste Entitaet gleichen Namens (etwa spiegel_eingeklappt) wieder anmelden
        }
    }
    free(alt);
    snprintf(fehler, fn, gespeichert ? "%d Zeilen" : "%d Zeilen, aber NICHT gespeichert (gilt bis zum Neustart)", anzahl);
    return true;
}

void werte_start(void)
{
    s_sperre = xSemaphoreCreateMutex();
    size_t n = 0;
    char *b = datei_lesen(&n);
    if (b) {
        char f[80];
        tab_zeile_t *z;
        int anzahl = tab_lesen(b, n, &z, f, sizeof f);
        if (anzahl >= 0) { s_z = z; s_n = anzahl; s_crc = tab_crc32(b, n); }
        else printf("TABELLE fehlerhaft: %s\n", f);
        free(b);
    }
    printf("TABELLE zeilen=%d crc=%08lx\n", s_n, (unsigned long)s_crc);
    xTaskCreate(werte_aufgabe, "werte", 8192, NULL, 5, NULL);
}
