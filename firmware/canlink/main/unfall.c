// Unfall: haelt fest und meldet, was das Airbag-Steuergeraet sendet (Auswertung in unfall_lesen.c). Liest nur mit.
// THEMA/wert/unfall (gemerkt): {"aktiv":…,"probe":…,"text":"…","zeit":<Unixzeit oder 0>,"mitfahrer":…}
//   aktiv      bleibt stehen, auch ueber Zuendung aus und Neustart (NVS), bis befehl/unfall "zurueck" kommt oder das
//              Steuergeraet fruehestens 24 h spaeter eine Minute lang wieder "kein Unfall" sendet (Reparatur)
//   mitfahrer  beim Aufprall war ausser dem Fahrergurt noch einer angelegt
//   probe      Probealarm (befehl/unfall "probe"): gleiche Auswertung mit einer nachgestellten Botschaft, aktiv bleibt false
#include "canlink.h"
#include "unfall_lesen.h"
#include <stdio.h>
#include <string.h>
#include <time.h>
#include "freertos/FreeRTOS.h"
#include "esp_timer.h"
#include "nvs.h"

#define TEMPO_S   6                             // hoechstes Tempo der letzten 5-6 s
#define PROBE_S   60                            // so lange steht der Probealarm
#define LOESCH_S  (24 * 3600)
#define NULL_S    60

enum { NORMAL, AKTIV, WARTE_NULL };             // WARTE_NULL: zurueckgesetzt, das Steuergeraet meldet den alten Unfall noch
static portMUX_TYPE s_mux = portMUX_INITIALIZER_UNLOCKED;
static struct { uint8_t modus, art, mitfahrer; int16_t kmh; uint32_t zeit; int64_t seit_us; } s_u = {.kmh = -1};
static uf_t s_lesen;
static struct { int64_t sek; uint16_t v; } s_tempo[TEMPO_S];
static bool s_mitfahrer;
static int64_t s_null_seit_us, s_probe_us;
static uint32_t s_probe_zeit;
static uint8_t s_probe_art;
static volatile bool s_speichern, s_melden = true;

void unfall_laden(void)
{
    nvs_handle_t h;
    if (nvs_open("canlink", NVS_READONLY, &h) != ESP_OK) return;
    uint8_t m = 0, a = 0, g = 0;
    uint32_t k = 0, z = 0;
    nvs_get_u8(h, "uf_modus", &m);
    nvs_get_u8(h, "uf_art", &a);
    nvs_get_u8(h, "uf_mit", &g);
    nvs_get_u32(h, "uf_kmh", &k);
    nvs_get_u32(h, "uf_zeit", &z);
    nvs_close(h);
    if (m > WARTE_NULL) return;
    s_u.modus = m; s_u.art = a; s_u.mitfahrer = g; s_u.zeit = z;
    s_u.kmh = m == AKTIV && k < 1000 ? (int16_t)k : -1;
}

// aus der CAN-Aufgabe
void unfall_nachricht(const can_nachricht_t *m)
{
    if (m->id == 0x0FD && m->dlc >= 6) {        // Tempo (ESP_21), 0,01 km/h
        int64_t sek = m->t_us / 1000000;
        uint16_t v = (uint16_t)(m->d[4] | m->d[5] << 8);
        int i = (int)(sek % TEMPO_S);
        if (s_tempo[i].sek != sek) { s_tempo[i].sek = sek; s_tempo[i].v = 0; }
        if (v > s_tempo[i].v && v < 0xFF00) s_tempo[i].v = v;
        return;
    }
    if (m->id == 0x520 && m->dlc >= 7) {        // Gurtschloesser: je 2 Bit, 3 = angelegt; ohne den Fahrer
        uint16_t g = (uint16_t)(m->d[5] | m->d[6] << 8);
        s_mitfahrer = (g >> 2 & 3) == 3 || (g >> 4 & 3) == 3 || (g >> 6 & 3) == 3 || (g >> 8 & 3) == 3;
        return;
    }
    if (m->id != 0x040) return;
    portENTER_CRITICAL(&s_mux);
    uf_erg_t e = uf_nachricht(&s_lesen, m->t_us, m->d, m->dlc);
    if (e == UF_KEIN_UNFALL) {
        if (!s_null_seit_us) s_null_seit_us = m->t_us;
        if (s_u.modus == WARTE_NULL) { s_u.modus = NORMAL; s_speichern = true; }
    } else if (e == UF_UNFALL) {
        s_null_seit_us = 0;
        if (s_u.modus == NORMAL) {
            int v = -1;
            int64_t sek = m->t_us / 1000000;
            for (int i = 0; i < TEMPO_S; i++) if (s_tempo[i].sek && sek - s_tempo[i].sek < TEMPO_S && (s_tempo[i].v + 50) / 100 > v) v = (s_tempo[i].v + 50) / 100;
            s_u.modus = AKTIV; s_u.art = s_lesen.art; s_u.kmh = (int16_t)v; s_u.mitfahrer = s_mitfahrer;
            s_u.zeit = 0; s_u.seit_us = m->t_us;
            s_speichern = s_melden = true;
        } else if (s_u.modus == AKTIV && uf_dazu(s_u.art, s_lesen.art) != s_u.art) {
            s_u.art = uf_dazu(s_u.art, s_lesen.art);    // Folgeaufprall
            s_speichern = s_melden = true;
        }
    }
    portEXIT_CRITICAL(&s_mux);
}

void unfall_verbunden(void) { s_melden = true; }

bool unfall_befehl(const char *text)
{
    if (!strcmp(text, "zurueck")) {
        portENTER_CRITICAL(&s_mux);
        if (s_u.modus == AKTIV) s_u.modus = WARTE_NULL;
        s_probe_us = 0;
        s_speichern = s_melden = true;
        portEXIT_CRITICAL(&s_mux);
        return true;
    }
    if (strcmp(text, "probe") || s_u.modus == AKTIV) return false;
    uf_t u = {0};
    uf_erg_t e = UF_NICHTS;
    for (int i = 0; i < UF_FOLGE; i++) {        // nachgestellt: Front, Stufe 3; geht nur durch die Auswertung, nie auf den Bus
        uint8_t d[8] = {0, (uint8_t)i, 0xE1, 0, 0xC0, 0, 0, 0};
        d[0] = uf_pruefsumme(d);
        e = uf_nachricht(&u, 1000000 + i * 50000, d, 8);
    }
    if (e != UF_UNFALL) return false;
    time_t t = time(NULL);
    portENTER_CRITICAL(&s_mux);
    s_probe_art = u.art;
    s_probe_zeit = t > 1700000000 ? (uint32_t)t : 0;
    s_probe_us = esp_timer_get_time();
    s_melden = true;
    portEXIT_CRITICAL(&s_mux);
    return true;
}

// alle 250 ms aus werte.c, auch ohne Verbindung
void unfall_takt(void)
{
    int64_t jetzt = esp_timer_get_time();
    time_t uhr = time(NULL);
    bool uhr_ok = uhr > 1700000000;
    portENTER_CRITICAL(&s_mux);
    if (s_u.modus == AKTIV && !s_u.zeit && uhr_ok) {        // Zeitpunkt nachtragen, sobald die Uhr gestellt ist
        s_u.zeit = (uint32_t)(uhr - (jetzt - s_u.seit_us) / 1000000);
        s_speichern = s_melden = true;
    }
    if (s_u.modus == AKTIV && s_u.zeit && uhr_ok && uhr - (time_t)s_u.zeit > LOESCH_S && s_null_seit_us
        && s_lesen.zuletzt_us - s_null_seit_us > NULL_S * 1000000LL) { s_u.modus = NORMAL; s_speichern = s_melden = true; }
    if (jetzt - s_lesen.zuletzt_us > 2000000) s_null_seit_us = 0;
    if (s_probe_us && jetzt - s_probe_us > PROBE_S * 1000000LL) { s_probe_us = 0; s_melden = true; }
    __typeof__(s_u) u = s_u;
    bool probe = s_probe_us != 0 && u.modus != AKTIV;
    uint8_t art = probe ? s_probe_art : u.art;
    uint32_t zeit = probe ? s_probe_zeit : u.modus == AKTIV ? u.zeit : 0;
    bool speichern = s_speichern, melden = s_melden && mqtt_verbunden();
    s_speichern = false;
    if (melden) s_melden = false;
    portEXIT_CRITICAL(&s_mux);

    if (speichern) {                            // erst sichern, dann senden: Senden kann bei totem Netz haengen
        nvs_handle_t h;
        if (nvs_open("canlink", NVS_READWRITE, &h) == ESP_OK) {
            nvs_set_u8(h, "uf_art", u.art);
            nvs_set_u8(h, "uf_mit", u.mitfahrer);
            nvs_set_u32(h, "uf_kmh", (uint32_t)(u.kmh < 0 ? 9999 : u.kmh));
            nvs_set_u32(h, "uf_zeit", u.zeit);
            nvs_set_u8(h, "uf_modus", u.modus);
            if (nvs_commit(h) != ESP_OK) s_speichern = true;
            nvs_close(h);
        } else s_speichern = true;
    }
    if (!melden) return;
    char t[96], j[220];
    if (probe || u.modus == AKTIV) uf_text(art, probe ? 50 : u.kmh, t, sizeof t);
    else snprintf(t, sizeof t, "Kein Unfall");
    snprintf(j, sizeof j, "{\"aktiv\":%s,\"probe\":%s,\"text\":\"%s%s\",\"zeit\":%lu,\"mitfahrer\":%s}", u.modus == AKTIV ? "true" : "false",
             probe ? "true" : "false", probe ? "Probealarm: " : "", t, (unsigned long)zeit, u.modus == AKTIV && u.mitfahrer ? "true" : "false");
    if (mqtt_melden("wert/unfall", j, 1, true) < 0) s_melden = true;
}
