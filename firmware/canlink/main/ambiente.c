// Ambientelicht (BAP LSG 08), Formate am Auto getestet (Mitschnitte 20_tests, 24_griff, 25_ambiente):
//   11 Modus [m 00]: 00 aus, 01 manuell, 02 automatisch (folgt Fahrmodus); 2 Byte, 1 Byte wird ignoriert.
//   20 Farbe [R G B 00]: nur im Modus manuell und nur die 10 Werksfarben (sonst Status mit alter Farbe).
//   18 Tueren, 19 Front [0x00-0x64 00] Helligkeit 0-100 %; 17 Fussraum (bleibt unberuehrt); 16 alle.
// Nach dem Umschalten auf manuell zeigt das Auto kurz die letzte manuelle Farbe; erst nach ~1 s nimmt es eine neue.
// Eigene Farbe je Fahrmodus: Zuordnung liegt auf der Box (NVS, geht ohne HA), eingestellt ueber
// HA. Fahrmodus aus BAP 17/11 (Tabellenzeile fahrmodus): 05 Eco, 01 Comfort, 02 Normal, 03 Sport, 07 Individual.
// Aufblinken (Benachrichtigung): Farbe bleibt, Tueren und Front schnell auf 0, 0,7 s dunkel, zurueck auf den alten Wert.
#include "canlink.h"
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include "nvs.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

typedef struct { const char *name, *titel; uint8_t rgb[3]; } farbe_t;
static const farbe_t FARBEN[] = {
    {"weiss", "Weiß", {0xD9, 0xDD, 0xEB}}, {"orange", "Orange", {0xFF, 0xAC, 0x05}},
    {"dunkelorange", "Dunkelorange", {0xFD, 0x6C, 0x37}}, {"rot", "Rot", {0xF2, 0x00, 0x28}},
    {"pink", "Pink", {0xFC, 0x74, 0xF0}}, {"lila", "Lila", {0x84, 0x4C, 0xDE}},
    {"blau", "Blau", {0x00, 0x66, 0xFF}}, {"hellblau", "Hellblau", {0x01, 0xC0, 0xFF}},
    {"gruen", "Grün", {0x00, 0xCC, 0x00}}, {"gelbgruen", "Gelbgrün", {0xB6, 0xFF, 0x39}}};
#define N_FARBEN ((int)(sizeof FARBEN / sizeof *FARBEN))

// Fahrmodi: BAP-Wert, Name (Befehl/NVS), Werksfarbe als Vorgabe
static const struct { uint8_t wert; const char *name; int vorgabe; } MODI[] = {
    {0x05, "eco", 8}, {0x01, "comfort", 6}, {0x02, "normal", 3}, {0x03, "sport", 3}, {0x07, "individual", 9}};
#define N_MODI ((int)(sizeof MODI / sizeof *MODI))

static int s_farbe[N_MODI];
static volatile bool s_je_modus;
static volatile bool s_blinken;
static volatile bool s_neu_melden = true;
static volatile int s_erzwingen;           // Farbe sofort neu setzen (nach Aenderung der Zuordnung)
static volatile bool s_aufgeschlossen;     // Fahrertuer wurde gerade entriegelt (3D0 Byte 0 Bit 1 faellt)

// aus der CAN-Aufgabe: nur Merker setzen. Beim Aufschliessen setzt die Aufgabe die Farbe fuer Normal (das Auto steht
// nach jedem Zuendungsstart in Normal), damit sie stimmt, bevor die Tuer aufgeht (sonst blieb nach dem Einsteigen
// eine von Hand gewaehlte Farbe stehen).
void ambiente_nachricht(const can_nachricht_t *m)
{
    static uint8_t alt = 0xFF;
    if (m->id != 0x3D0 || m->dlc < 1) return;
    uint8_t b = m->d[0];
    if (alt != 0xFF && (alt & 0x02) && !(b & 0x02)) s_aufgeschlossen = true;
    alt = b;
}

static int farbe_finden(const char *name)
{
    for (int i = 0; i < N_FARBEN; i++)
        if (!strcmp(FARBEN[i].name, name) || !strcmp(FARBEN[i].titel, name)) return i;
    return -1;
}

static void speichern(void)
{
    nvs_handle_t h;
    if (nvs_open("canlink", NVS_READWRITE, &h) != ESP_OK) return;
    nvs_set_u8(h, "amb_je", s_je_modus ? 1 : 0);
    for (int i = 0; i < N_MODI; i++) {
        char k[12];
        snprintf(k, sizeof k, "amb_%s", MODI[i].name);
        k[11] = 0;
        nvs_set_u8(h, k, (uint8_t)s_farbe[i]);
    }
    nvs_commit(h);
    nvs_close(h);
}

static void laden(void)
{
    for (int i = 0; i < N_MODI; i++) s_farbe[i] = MODI[i].vorgabe;
    nvs_handle_t h;
    if (nvs_open("canlink", NVS_READONLY, &h) != ESP_OK) return;
    uint8_t v;
    if (nvs_get_u8(h, "amb_je", &v) == ESP_OK) s_je_modus = v;
    for (int i = 0; i < N_MODI; i++) {
        char k[12];
        snprintf(k, sizeof k, "amb_%s", MODI[i].name);
        k[11] = 0;
        if (nvs_get_u8(h, k, &v) == ESP_OK && v < N_FARBEN) s_farbe[i] = v;
    }
    nvs_close(h);
}

static bool set(int fct, const uint8_t *d, int n, char *r, size_t rn) { return bap_senden(0x08, fct, 2, d, n, r, rn); }

// Modus manuell sicherstellen, dann Farbe setzen
static bool farbe_setzen(int f, char *r, size_t rn)
{
    uint64_t modus = 0;
    if (!(werte_roh("ambiente_modus", &modus) && modus == 1)) {
        uint8_t m[2] = {0x01, 0x00};
        if (!set(0x11, m, 2, r, rn)) return false;
        vTaskDelay(pdMS_TO_TICKS(1500));
    }
    uint8_t d[4] = {FARBEN[f].rgb[0], FARBEN[f].rgb[1], FARBEN[f].rgb[2], 0x00};
    return set(0x20, d, 4, r, rn);
}

static bool helligkeit_setzen(int tuer, int front, char *r, size_t rn)
{
    uint8_t a[2] = {(uint8_t)tuer, 0}, b[2] = {(uint8_t)front, 0};
    return set(0x18, a, 2, r, rn) && set(0x19, b, 2, r, rn);
}

// -1 = unbekannt (seit dem Start der Box nicht gemeldet)
static int helligkeit_lesen(const char *name)
{
    uint64_t v = 0;
    return werte_roh(name, &v) && v <= 100 ? (int)v : -1;
}

// Ambiente-Steuergeraet alles melden lassen (GetAll), damit Modus und Helligkeit bekannt sind
static void abfragen(void)
{
    char r[64];
    bap_senden(0x08, 0x01, 1, NULL, 0, r, sizeof r);
    vTaskDelay(pdMS_TO_TICKS(700));
}

static void melden(void)
{
    char t[40];                             // "wert/ambiente_individual" braucht 25
    mqtt_melden("wert/ambiente_je_fahrmodus", s_je_modus ? "an" : "aus", 1, true);
    for (int i = 0; i < N_MODI; i++) {
        snprintf(t, sizeof t, "wert/ambiente_%s", MODI[i].name);
        mqtt_melden(t, FARBEN[s_farbe[i]].titel, 1, true);
    }
}

static void aufgabe(void *arg)
{
    // Fahrmodus, fuer den die Farbe zuletzt gesetzt wurde. Bleibt ueber den Busschlaf erhalten: gesendet wird nur
    // bei einem echten Wechsel des Fahrmodus oder wenn die Zuordnung geaendert wurde (s_erzwingen), nicht bei jedem
    // Aufwachen des Busses. Der erste Wert nach dem Start der Box wird nur gemerkt.
    int letzter_modus = -1;
    for (;;) {
        vTaskDelay(pdMS_TO_TICKS(200));
        if (s_neu_melden && mqtt_verbunden()) { s_neu_melden = false; melden(); }
        if (!g_cfg.senden || !can_bus_aktiv()) { s_blinken = false; continue; }
        if (s_blinken) {
            s_blinken = false;
            char r[64];
            int t0 = helligkeit_lesen("ambiente_hell_tuer"), f0 = helligkeit_lesen("ambiente_hell_front");
            if (t0 < 0 || f0 < 0) { abfragen(); t0 = helligkeit_lesen("ambiente_hell_tuer"); f0 = helligkeit_lesen("ambiente_hell_front"); }
            if (t0 >= 0 && f0 >= 0) {              // ohne bekannten Ausgangswert nicht blinken (sonst danach 100 %)
                // schnell auf 0, dort 0,7 s bleiben, zurueck (ein weiches Dimmen fiel kaum auf)
                for (int k = 3; k >= 0; k--) { helligkeit_setzen(t0 * k / 4, f0 * k / 4, r, sizeof r); vTaskDelay(pdMS_TO_TICKS(80)); }
                vTaskDelay(pdMS_TO_TICKS(700));
                for (int k = 1; k <= 4; k++) { helligkeit_setzen(t0 * k / 4, f0 * k / 4, r, sizeof r); vTaskDelay(pdMS_TO_TICKS(80)); }
            }
        }
        uint64_t fm;
        if (!s_je_modus) { s_erzwingen = 0; s_aufgeschlossen = false; continue; }
        if (s_aufgeschlossen) {
            s_aufgeschlossen = false;
            double z;
            uint32_t alter;
            bool zuendung = werte_wert("zuendung_an", &z, &alter) && alter < 5000 && z >= 1;
            if (!zuendung) {                       // in der Fahrt (Knopf innen) nichts aendern
                uint64_t am = 0;
                if (!werte_roh("ambiente_modus", &am)) { abfragen(); werte_roh("ambiente_modus", &am); }
                if (am == 1) {                     // nur im Modus manuell (aus/automatisch/unbekannt: nichts aendern)
                    char r[64];
                    farbe_setzen(s_farbe[2], r, sizeof r);   // MODI[2] = normal
                    // gemerkten (alten) Fahrmodus stehen lassen: meldet das Auto nach dem Start einen anderen, wird neu gesetzt
                    if (werte_roh("fahrmodus", &fm)) letzter_modus = (int)fm;
                }
                continue;
            }
        }
        if (!werte_roh("fahrmodus", &fm)) continue;
        if (letzter_modus < 0 && !s_erzwingen) { letzter_modus = (int)fm; continue; }
        if ((int)fm == letzter_modus && !s_erzwingen) continue;
        s_erzwingen = 0;
        int i = 0;
        for (; i < N_MODI && MODI[i].wert != fm; i++) {}
        letzter_modus = (int)fm;
        if (i == N_MODI) continue;
        uint64_t am = 0;
        if (!werte_roh("ambiente_modus", &am)) { abfragen(); if (!werte_roh("ambiente_modus", &am)) continue; }
        if (am != 1) continue;                     // nur im Modus manuell; aus oder automatisch bleibt, wie es ist
        char r[64];
        farbe_setzen(s_farbe[i], r, sizeof r);
    }
}

void ambiente_start(void)
{
    laden();
    xTaskCreate(aufgabe, "ambiente", 4096, NULL, 4, NULL);
}

void ambiente_verbunden(void) { s_neu_melden = true; }

// befehl/ambiente (aus der Befehls-Aufgabe)
void ambiente_befehl(const char *text)
{
    char r[64] = "", w[24], w2[24];
    int x;
    bool ok;
    if (sscanf(text, "farbe %23s", w) == 1) {
        int f = farbe_finden(w);
        if (f < 0) { antwort("ambiente", false, "farbe weiss|orange|dunkelorange|rot|pink|lila|blau|hellblau|gruen|gelbgruen"); return; }
        ok = farbe_setzen(f, r, sizeof r);
    } else if (sscanf(text, "modus %23s", w) == 1 && (!strcmp(w, "aus") || !strcmp(w, "manuell") || !strcmp(w, "automatisch"))) {
        uint8_t m[2] = {(uint8_t)(!strcmp(w, "aus") ? 0 : !strcmp(w, "manuell") ? 1 : 2), 0x00};
        ok = set(0x11, m, 2, r, sizeof r);
    } else if (sscanf(text, "helligkeit %d", &x) == 1 && x >= 0 && x <= 100) {
        ok = helligkeit_setzen(x, x, r, sizeof r);   // Tueren und Front, Fussraum bleibt
        if (ok) snprintf(r, sizeof r, "Tueren und Front %d %%", x);
    } else if (!strcmp(text, "aufblinken")) {
        ok = g_cfg.senden && can_bus_aktiv();  // die Aufgabe blinkt nur bei wachem Bus und mit Freigabe
        if (ok) s_blinken = true;
        snprintf(r, sizeof r, "%s", ok ? "aufblinken" : !g_cfg.senden ? "Sendefreigabe aus" : "Auto schlaeft");
    } else if (!strcmp(text, "je_fahrmodus an") || !strcmp(text, "je_fahrmodus aus")) {
        s_je_modus = !strcmp(text, "je_fahrmodus an");
        s_erzwingen = 1;
        speichern();
        s_neu_melden = true;
        ok = true;
        snprintf(r, sizeof r, "je_fahrmodus %s", s_je_modus ? "an" : "aus");
    } else if (sscanf(text, "fahrmodusfarbe %23s %23s", w, w2) == 2) {
        int i = 0, f = farbe_finden(w2);
        for (; i < N_MODI && strcmp(MODI[i].name, w); i++) {}
        if (i == N_MODI || f < 0) { antwort("ambiente", false, "fahrmodusfarbe eco|comfort|normal|sport|individual <farbe>"); return; }
        s_farbe[i] = f;
        s_erzwingen = 1;
        speichern();
        s_neu_melden = true;
        ok = true;
        snprintf(r, sizeof r, "%s = %s", MODI[i].name, FARBEN[f].name);
    } else {
        antwort("ambiente", false, "farbe <name> | modus aus|manuell|automatisch | helligkeit 0-100 | aufblinken | "
                "je_fahrmodus an|aus | fahrmodusfarbe <modus> <farbe>");
        return;
    }
    antwort("ambiente", ok, "%s", r);
}
