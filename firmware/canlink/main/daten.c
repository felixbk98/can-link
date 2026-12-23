// Datenvolumen der SIM: zaehlt die Bytes, die ueber die PPP-Verbindung gehen (rein und raus, samt PPP-Rahmung;
// das ist etwas mehr als der Anbieter zaehlt, also eher zu hoch als zu niedrig). Quelle sind die Ereignisse
// IP_EVENT_TX_RX von esp_netif (CONFIG_ESP_NETIF_REPORT_DATA_TRAFFIC). Laeuft die Ereignis-Schlange voll (etwa bei
// einem Update), gehen einzelne Meldungen verloren; der Wert ist deshalb eine Naeherung.
// Summe je Abrechnungszeitraum: beginnt am Stichtag (cfg stichtag, 1-28, Standard 1) um 00:00 UTC. Gespeichert im NVS
// alle 10 Minuten (und beim Wechsel des Zeitraums), damit ein Neustart hoechstens 10 Minuten verliert.
#include "canlink.h"
#include <stdio.h>
#include <time.h>
#include "esp_netif.h"
#include "esp_event.h"
#include "nvs.h"

static volatile uint32_t s_bytes;      // laufender Zaehler, nur die Ereignis-Aufgabe schreibt
static uint32_t s_bytes_alt;
static uint64_t s_summe;               // Bytes im aktuellen Zeitraum
static int32_t s_periode = -1;         // Jahr*12 + Monat (0-11) des Zeitraum-Beginns, -1 = unbekannt
static bool s_geladen, s_geaendert;
static int s_sek;

static volatile bool s_null;

static void ereignis(void *arg, esp_event_base_t base, int32_t id, void *data)
{
    const ip_event_tx_rx_t *e = data;
    s_bytes += (uint32_t)e->len;
}

void daten_netif(void *netif)
{
    static bool registriert;
    if (!registriert) {
        esp_event_handler_register(IP_EVENT, IP_EVENT_TX_RX, ereignis, NULL);
        registriert = true;
    }
    if (netif) esp_netif_tx_rx_event_enable((esp_netif_t *)netif);
}

static int32_t periode_jetzt(void)
{
    time_t t = time(NULL);
    if (t < 1700000000) return -1;      // Uhr noch nicht gestellt
    struct tm tm;
    gmtime_r(&t, &tm);
    int stichtag = g_cfg.stichtag >= 1 && g_cfg.stichtag <= 28 ? g_cfg.stichtag : 1;
    int32_t p = (tm.tm_year + 1900) * 12 + tm.tm_mon;
    if (tm.tm_mday < stichtag) p--;
    return p;
}

static void laden(void)
{
    nvs_handle_t h;
    s_geladen = true;
    if (nvs_open("canlink", NVS_READONLY, &h) != ESP_OK) return;
    uint64_t v;
    int32_t p;
    if (nvs_get_u64(h, "dv_summe", &v) == ESP_OK) s_summe = v;
    if (nvs_get_i32(h, "dv_periode", &p) == ESP_OK) s_periode = p;
    nvs_close(h);
}

static void speichern(void)
{
    nvs_handle_t h;
    if (nvs_open("canlink", NVS_READWRITE, &h) != ESP_OK) return;
    nvs_set_u64(h, "dv_summe", s_summe);
    nvs_set_i32(h, "dv_periode", s_periode);
    nvs_commit(h);
    nvs_close(h);
    s_geaendert = false;
}

// einmal je Sekunde (main.c)
void daten_takt(void)
{
    if (!s_geladen) laden();
    if (s_null) { s_null = false; s_summe = 0; s_bytes_alt = s_bytes; speichern(); }
    uint32_t b = s_bytes;
    if (b != s_bytes_alt) { s_summe += (uint32_t)(b - s_bytes_alt); s_bytes_alt = b; s_geaendert = true; }
    int32_t p = periode_jetzt();
    if (p >= 0 && p != s_periode) {
        // Neuer Zeitraum. War der alte unbekannt (erster Start), zaehlt das Bisherige zum neuen.
        if (s_periode >= 0) s_summe = 0;
        s_periode = p;
        speichern();
    }
    if (++s_sek >= 600) { s_sek = 0; if (s_geaendert) speichern(); }
}

// Stichtag geaendert: Zeitraum neu bestimmen (die Summe bleibt, bis der naechste Stichtag kommt)
void daten_stichtag_neu(void)
{
    int32_t p = periode_jetzt();
    if (p >= 0) { s_periode = p; speichern(); }
}

// Zaehler auf 0 (befehl/datenvolumen null, beim Zuruecksetzen von HA); wirkt im naechsten Takt
void daten_null(void) { s_null = true; }

double daten_mb(void)
{
    return (double)s_summe / 1e6;
}
