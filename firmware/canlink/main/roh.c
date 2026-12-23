// Rohdaten-Mitschnitt ueber MQTT: auf Befehl schickt die Box eine Zeit lang alle (oder gefilterte)
// CAN-Nachrichten gebuendelt an THEMA/roh. Gegenstueck: werkzeug/canlink.py mitschnitt.
//
// Paket: "CL" 0x01, Merker (Bit 0 = Uhr gestellt), u32 Paketnummer, u64 Unixzeit der Basis in µs,
//        u32 bisher verlorene Nachrichten; dann je Nachricht:
//        u32 Abstand zur Basis in µs, u32 Kennung (Bit 31 = lang), u8 Laenge, Datenbytes.
//        Alle Zahlen mit dem niedrigsten Byte zuerst.
#include "canlink.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/time.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/queue.h"
#include "freertos/idf_additions.h"
#include "esp_heap_caps.h"
#include "esp_timer.h"

#define PAKET_MAX 3800
#define KOPF 20
#define FILTER_MAX 32

static QueueHandle_t s_q;
static volatile bool s_an;
static volatile uint32_t s_ende_s;       // Ende in Sekunden seit Start (32 Bit: unteilbar lesbar)
static uint32_t s_filter[FILTER_MAX];
static volatile int s_filter_n;
static volatile uint32_t s_verloren, s_gesendet;
static volatile uint32_t s_lauf;         // zaehlt die Mitschnitte: ein alter Abschluss beendet keinen neuen

bool roh_laeuft(void) { return s_an; }

void roh_nachricht(const can_nachricht_t *m)
{
    if (!s_an) return;
    int fn = s_filter_n;
    if (fn) {
        bool passt = false;
        for (int i = 0; i < fn && !passt; i++) passt = (s_filter[i] == m->id);
        if (!passt) return;
    }
    if (xQueueSend(s_q, m, 0) != pdTRUE) s_verloren++;
}

bool roh_beginnen(int sekunden, const char *filter)
{
    if (sekunden < 1 || sekunden > 3600) return false;
    s_an = false;
    int n = 0;
    const char *p = filter ? filter : "";
    while (*p) {
        while (*p == ',' || *p == ' ') p++;
        if (!*p) break;
        char *ende;
        unsigned long v = strtoul(p, &ende, 16);
        size_t stellen = (size_t)(ende - p);
        if (stellen == 0 || (*ende && *ende != ',' && *ende != ' ')) return false;
        if (n >= FILTER_MAX) return false;
        if (stellen == 8 && v <= 0x1FFFFFFFul) s_filter[n++] = (uint32_t)v | CAN_LANG;
        else if (stellen <= 3 && v <= 0x7FF) s_filter[n++] = (uint32_t)v;
        else return false;
        p = ende;
    }
    s_filter_n = n;
    xQueueReset(s_q);
    s_verloren = 0;
    s_gesendet = 0;
    s_ende_s = (uint32_t)(esp_timer_get_time() / 1000000) + (uint32_t)sekunden;
    s_lauf++;
    s_an = true;
    return true;
}

void roh_beenden(void)
{
    if (s_an) s_ende_s = 0;             // die Aufgabe schliesst ab und meldet das Ergebnis
}

static void u32(uint8_t *p, uint32_t v) { p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8); p[2] = (uint8_t)(v >> 16); p[3] = (uint8_t)(v >> 24); }
static void u64(uint8_t *p, uint64_t v) { u32(p, (uint32_t)v); u32(p + 4, (uint32_t)(v >> 32)); }

static void roh_aufgabe(void *arg)
{
    static uint8_t paket[PAKET_MAX + 32];
    uint32_t nr = 0;
    size_t n = 0;
    int64_t basis_us = 0, angefangen_us = 0;
    bool war_an = false;
    uint32_t lauf = 0;
    can_nachricht_t m;
    for (;;) {
        bool da = xQueueReceive(s_q, &m, pdMS_TO_TICKS(100)) == pdTRUE;
        int64_t jetzt = esp_timer_get_time();
        if (s_an && (!war_an || lauf != s_lauf)) { nr = 0; n = 0; war_an = true; lauf = s_lauf; }
        if (da && s_an) {
            if (n == 0) {
                basis_us = m.t_us;
                angefangen_us = jetzt;
                struct timeval tv;
                gettimeofday(&tv, NULL);
                // Unixzeit der Basis = jetzige Uhrzeit minus Alter der Nachricht
                uint64_t unix_us = (uint64_t)tv.tv_sec * 1000000ull + (uint64_t)tv.tv_usec - (uint64_t)(jetzt - m.t_us);
                paket[0] = 'C'; paket[1] = 'L'; paket[2] = 1;
                paket[3] = tv.tv_sec > 1700000000 ? 1 : 0;
                u32(paket + 4, nr);
                u64(paket + 8, unix_us);
                u32(paket + 16, s_verloren);
                n = KOPF;
            }
            u32(paket + n, (uint32_t)(m.t_us - basis_us));
            u32(paket + n + 4, m.id);
            paket[n + 8] = m.dlc;
            memcpy(paket + n + 9, m.d, m.dlc);
            n += 9u + m.dlc;
        }
        bool schluss = war_an && lauf == s_lauf && (!s_an || (uint32_t)(jetzt / 1000000) >= s_ende_s);
        if (n > KOPF && (n >= PAKET_MAX - 17 || jetzt - angefangen_us > 200000 || schluss)) {
            if (mqtt_senden(THEMA "/roh", paket, (int)n, 0, false) >= 0) s_gesendet++;
            nr++;
            n = 0;
        }
        if (schluss) {
            if (lauf == s_lauf) s_an = false;
            war_an = false;
            n = 0;
            antwort("mitschnitt", true, "beendet, pakete=%u verloren=%u", (unsigned)s_gesendet, (unsigned)s_verloren);
        }
    }
}

void roh_start(void)
{
    s_q = xQueueCreateWithCaps(1500, sizeof(can_nachricht_t), MALLOC_CAP_SPIRAM);        // der interne Speicher ist knapp
    if (!s_q) s_q = xQueueCreate(64, sizeof(can_nachricht_t));         // Zusatzspeicher defekt: lieber klein als Neustartschleife
    xTaskCreate(roh_aufgabe, "roh", 8192, NULL, 6, NULL);
}
