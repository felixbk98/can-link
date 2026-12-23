// BAP (Bedien- und Anzeigeprotokoll) der Klima und Standheizung, MQB Komfort-CAN.
// Kennungen 0x1733LLxx: LL = Steuergeraet (LSG), xx = 00 Anzeigegeraet (Infotainment) sendet,
// xx = 10 das Steuergeraet antwortet. Quelle des Schemas: github.com/MIGINC/BAP_RE, an eigenen Mitschnitten bestaetigt.
// Kopf 2 Byte: B0 = 0|Opcode(3)|LSG oben(4), B1 = LSG unten(2)|Funktion(6). Danach 0-6 Daten (Einzelrahmen).
// Opcodes: 1 Get, 2 SetGet, 3 Heartbeat, 4 Status.
//
// Lesen: Einzelrahmen mit Opcode 3/4 der LSG 01 (Klima) und 03 (Standheizung) werden als gedachte
// Nachricht BAP_KENNUNG|LL<<8|Funktion mit den Daten ab Byte 0 an die Tabelle gegeben. So beschreibt
// die Tabelle auch BAP-Werte, etwa: standheizung_laufzeit;1BA00311;0;8;...
// Lesen zusaetzlich LSG 08 (Ambiente), 0D (Fahrzeug, etwa aktiver Fahrer 0D/25), 17 (Fahrmodus), 12 (Service) und
// 21 (Verkehrszeichen); an die letzten beiden geht nie etwas (lsg_erlaubt). Auspacken der Rahmen: bap_lesen.c.
// Senden: nur Einzelrahmen, nur Get/SetGet, so wie es das Infotainment tut. SetGet nur ueber eine Positivliste:
// LSG 01/03 alle Funktionen, LSG 08 nur 11, 15-19, 20 (Ambiente), LSG 0D nur 27 (Fahrerprofil),
// LSG 17 nur 11 (Fahrmodus). 0D/1F (signiertes Schloss) und alles andere bleibt gesperrt.
// Absender: 00 = Infotainment (Standard), 01 = Online-Steuergeraet (bap_senden_von).
// Wecken: Ein Set an ein schlafendes Steuergeraet geht beim Aufwachen verloren. Hat die LSG
// seit WACH_MS nichts gesendet, geht zuerst ein GetAll hinaus (weckt Bus und Klimabedienteil), dann
// wird auf ihre Antwort und weitere NACH_WECKEN_MS gewartet. Laeuft in der Befehls-Aufgabe (blockiert dort).
#include "canlink.h"
#include "bap_lesen.h"
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "esp_timer.h"

#define WACH_MS        2000
#define ANTWORT_MS     5000
#define NACH_WECKEN_MS 2500

static volatile int64_t s_zuletzt_us[64];       // letzte Nachricht je LSG

// Zaehler der Standheizungs-Starts seit der letzten Fahrt (nur Anzeige, keine Grenze).
// Gezaehlt wird jeder Wechsel von Ein/Aus (LSG 03, Funktion 1B) auf 1, also auch Starts per Knopf.
// Zurueck auf 0, sobald der Motor laeuft.
static volatile int s_sh_starts;
static int s_sh_ein = -1;
static volatile int s_sh_aus_meldung;      // vom Auto gemeldetes Aus: 1 = Laufzeit zu Ende, 2 = sonst (Meldung in bap_takt)
static int64_t s_sh_start_us;
static volatile bool s_sh_abgebrochen;          // nach Start binnen SH_ABBRUCH_S wieder aus: Heizung nahm nicht an
#define SH_ABBRUCH_S 10
static volatile bool s_sh_ablauf;              // Ablauf "Heizen an": Zwischenstarts nicht zaehlen, kein Abbruch melden
int bap_sh_starts(void) { return s_sh_starts; }

// Ende der Laufzeit: Der Bus schlaeft waehrend des Heizens, das Auto meldet das Aus erst
// beim naechsten Aufwachen. Die Box rechnet das Ende selbst aus (Start + Laufzeit, solange der Bus wach
// ist nachgefuehrt ueber die Restlaufzeit) und setzt den Schalter dann auf aus. Meldet das Auto spaeter
// etwas anderes, gilt sein Wert (werte_vergessen: der naechste Rahmen wird gemeldet).
static int64_t s_sh_ende_us;
static bool s_sh_abgelaufen;                    // von der Box auf aus gesetzt; naechstes "ein" vom Auto ist kein neuer Start

static void sh_ende_setzen(int64_t ab_us)
{
    double min;
    uint32_t alter;
    if (!werte_wert("standheizung_laufzeit", &min, &alter) || min < 1 || min > 120) min = 60;
    s_sh_ende_us = ab_us + (int64_t)(min * 60e6);
}

void bap_sh_ablauf(bool aktiv)
{
    if (!aktiv && s_sh_ablauf) {
        s_sh_starts++;                              // der ganze Ablauf ist ein Start
        if (s_sh_ein == 1) { s_sh_start_us = esp_timer_get_time(); sh_ende_setzen(s_sh_start_us); }
    }
    s_sh_ablauf = aktiv;
}

void bap_takt(void)
{
    uint64_t r;
    if (werte_roh("motor_laeuft", &r) && r) s_sh_starts = 0;
    if (s_sh_abgebrochen) {
        s_sh_abgebrochen = false;
        sh_meldung("Gestartet, aber nach wenigen Sekunden wieder aus (Heizung nahm nicht an, Sperre?)", false);
    } else if (s_sh_start_us && esp_timer_get_time() - s_sh_start_us > SH_ABBRUCH_S * 1000000LL) {
        s_sh_start_us = 0;
        sh_meldung("Läuft", false);
    }
    if (s_sh_aus_meldung) {
        int a = s_sh_aus_meldung;
        s_sh_aus_meldung = 0;
        s_sh_start_us = 0;
        sh_meldung(a == 1 ? "Laufzeit abgelaufen" : "Ausgeschaltet", false);
    }
    if (s_sh_ende_us && s_sh_ein == 1) {
        double rest;
        uint32_t alter;
        int64_t jetzt = esp_timer_get_time();
        if (werte_wert("standheizung_restlaufzeit", &rest, &alter) && alter < 5000 && rest > 0)
            s_sh_ende_us = jetzt - (int64_t)alter * 1000 + (int64_t)(rest * 60e6);
        if (jetzt > s_sh_ende_us && !s_sh_ablauf) {
            s_sh_ende_us = 0;
            s_sh_ein = 0;
            s_sh_start_us = 0;
            s_sh_abgelaufen = true;
            werte_vergessen("standheizung_ein");
            mqtt_melden("wert/standheizung_ein", "0", 1, true);
            sh_meldung("Laufzeit abgelaufen", false);
        }
    }
}

// nur mitlesen: Service und Verkehrszeichen
static bool lsg_lesen(int lsg) { return lsg == BL_LSG_SERVICE || lsg == BL_LSG_ZEICHEN; }
// lesen und senden
static bool lsg_erlaubt(int lsg) { return lsg == 0x01 || lsg == 0x03 || lsg == 0x08 || lsg == 0x0D || lsg == 0x17; }

// SetGet nur fuer diese Funktionen (Get ist auf allen erlaubten LSG frei)
static bool set_erlaubt(int lsg, int fct)
{
    switch (lsg) {
    case 0x01: case 0x03: return true;
    case 0x08: return fct == 0x11 || (fct >= 0x15 && fct <= 0x19) || fct == 0x20;
    // 0D sonst nichts (22/23 Hupen/Blinken gibt es im Auto nicht; 1D Heckklappe ohne Wirkung)
    case 0x0D: return fct == 0x27;
    case 0x17: return fct == 0x11;
    default:   return false;
    }
}

void bap_nachricht(const can_nachricht_t *m)
{
    if (!(m->id & CAN_LANG) || m->dlc < 2) return;
    uint32_t id = m->id & 0x1FFFFFFFu;
    if ((id & 0xFFFF00FFu) != 0x17330010u) return;          // nur Antworten der Steuergeraete
    int lsg = (int)((id >> 8) & 0xFF);
    if (lsg_lesen(lsg)) {
        static bl_service_t service;
        can_nachricht_t v = {.t_us = m->t_us};
        int fct;
        if (!bl_lesen(&service, lsg, m->d, m->dlc, &fct, v.d, &v.dlc)) return;
        v.id = CAN_LANG | BAP_KENNUNG | ((uint32_t)lsg << 8) | (uint32_t)fct;
        werte_nachricht(&v);
        return;
    }
    if (!lsg_erlaubt(lsg)) return;
    s_zuletzt_us[lsg] = m->t_us;
    if (m->d[0] & 0x80) return;                              // Teil eines langen Rahmens: nicht ausgewertet
    int op = (m->d[0] >> 4) & 0x07;
    if (op != 3 && op != 4) return;
    int lsg_kopf = ((m->d[0] & 0x0F) << 2) | (m->d[1] >> 6);
    if (lsg_kopf != lsg) return;
    if (lsg == 0x03 && (m->d[1] & 0x3F) == 0x1B && m->dlc >= 3) {
        int ein = m->d[2] ? 1 : 0;
        // Zustand vorher unbekannt (gleich nach dem Neustart der Box) zaehlt wie aus
        if (ein && s_sh_ein != 1 && s_sh_abgelaufen) {
            s_sh_ende_us = m->t_us + 60000000LL;   // laeuft laut Auto noch: Ende ueber die Restlaufzeit nachfuehren
        } else if (ein && s_sh_ein != 1 && !s_sh_ablauf) {
            s_sh_starts++; s_sh_start_us = m->t_us; sh_ende_setzen(m->t_us);
        }
        // Auto meldet das Ende teils selbst (Bus wach); die Meldung bliebe sonst auf "Laeuft"
        if (!ein && s_sh_ein == 1 && !s_sh_ablauf && !(s_sh_start_us && m->t_us - s_sh_start_us < SH_ABBRUCH_S * 1000000LL))
            s_sh_aus_meldung = (s_sh_ende_us && llabs(m->t_us - s_sh_ende_us) < 90000000LL) ? 1 : 2;
        if (!ein) s_sh_ende_us = 0;
        s_sh_abgelaufen = false;
        if (!ein && s_sh_ein == 1 && s_sh_start_us && !s_sh_ablauf) {
            if (m->t_us - s_sh_start_us < SH_ABBRUCH_S * 1000000LL) s_sh_abgebrochen = true;
            s_sh_start_us = 0;
        }
        s_sh_ein = ein;
    }
    can_nachricht_t v = {.t_us = m->t_us, .dlc = (uint8_t)(m->dlc - 2)};
    v.id = CAN_LANG | BAP_KENNUNG | ((uint32_t)lsg << 8) | (m->d[1] & 0x3F);
    memcpy(v.d, m->d + 2, v.dlc);
    werte_nachricht(&v);
}

static bool rahmen(int von, int lsg, int fct, int op, const uint8_t *daten, int n, char *fehler, size_t fn);

static bool wach(int lsg)
{
    return esp_timer_get_time() - s_zuletzt_us[lsg] < WACH_MS * 1000LL;
}

bool bap_senden(int lsg, int fct, int op, const uint8_t *daten, int n, char *fehler, size_t fn)
{
    return bap_senden_von(0x00, lsg, fct, op, daten, n, fehler, fn);
}

bool bap_senden_von(int von, int lsg, int fct, int op, const uint8_t *daten, int n, char *fehler, size_t fn)
{
    if (!g_cfg.senden) { snprintf(fehler, fn, "Sendefreigabe aus (befehl/senden 1)"); return false; }
    if (!lsg_erlaubt(lsg)) { snprintf(fehler, fn, "LSG %02X nicht erlaubt (01, 03, 08, 0D, 17)", lsg); return false; }
    if (von != 0x00 && von != 0x01) { snprintf(fehler, fn, "Absender nur 00 oder 01"); return false; }
    if (op == 2 && !set_erlaubt(lsg, fct)) { snprintf(fehler, fn, "SetGet %02X/%02X nicht erlaubt", lsg, fct); return false; }
    if (op == 2 && !wach(lsg)) {
        if (!rahmen(von, lsg, 0x01, 1, NULL, 0, fehler, fn)) return false;
        int64_t ab = esp_timer_get_time();
        while (!wach(lsg) && esp_timer_get_time() - ab < ANTWORT_MS * 1000LL) vTaskDelay(pdMS_TO_TICKS(50));
        if (!wach(lsg)) { snprintf(fehler, fn, "Steuergeraet antwortet nicht auf Wecken"); return false; }
        vTaskDelay(pdMS_TO_TICKS(NACH_WECKEN_MS));
    }
    return rahmen(von, lsg, fct, op, daten, n, fehler, fn);
}

static bool rahmen(int von, int lsg, int fct, int op, const uint8_t *daten, int n, char *fehler, size_t fn)
{
    if (!g_cfg.senden) { snprintf(fehler, fn, "Sendefreigabe aus (befehl/senden 1)"); return false; }
    if (!lsg_erlaubt(lsg)) { snprintf(fehler, fn, "LSG %02X nicht erlaubt", lsg); return false; }
    if (op == 2 && !set_erlaubt(lsg, fct)) { snprintf(fehler, fn, "SetGet %02X/%02X nicht erlaubt", lsg, fct); return false; }
    if (fct < 0 || fct > 0x3F) { snprintf(fehler, fn, "Funktion 00-3F"); return false; }
    if (op != 1 && op != 2) { snprintf(fehler, fn, "Opcode nur 1 (Get) oder 2 (SetGet)"); return false; }
    if (n < 0 || n > 6) { snprintf(fehler, fn, "hoechstens 6 Datenbytes"); return false; }
    can_nachricht_t m = {.id = CAN_LANG | 0x17330000u | ((uint32_t)lsg << 8) | (uint32_t)von, .dlc = (uint8_t)(n + 2)};
    m.d[0] = (uint8_t)((op << 4) | (lsg >> 2));
    m.d[1] = (uint8_t)(((lsg & 0x03) << 6) | fct);
    if (n) memcpy(m.d + 2, daten, (size_t)n);
    if (!can_senden(&m)) { snprintf(fehler, fn, "Sendeschlange voll"); return false; }
    char *p = fehler;
    size_t r = fn;
    int k = snprintf(p, r, "%08lX#", (unsigned long)(m.id & 0x1FFFFFFFu));
    for (int i = 0; i < m.dlc && k > 0 && (size_t)k < r; i++) k += snprintf(p + k, r - (size_t)k, "%02X", m.d[i]);
    return true;
}
