// Update ueber MQTT mit Rueckfall.
//   THEMA/update/anfang  "groesse;sha256(hex);version"
//   THEMA/update/daten   4 Byte Position (hoechstes Byte zuerst) + Daten, luckenlos in Reihenfolge
//   THEMA/update/ende    (leer)
// Die Box schreibt in den freien Programmplatz, prueft Groesse und Pruefsumme und startet neu.
// Die neue Software laeuft auf Probe, bis sie PROBE_STABIL_S am Stueck mit dem Server verbunden war. Startet die Box vorher
// neu (Absturz, Stromausfall, befehl/neustart), steht 15 Minuten am Stueck keine Verbindung oder haelt sie binnen PROBE_ENDE_S
// nie so lange, nimmt der Bootloader wieder die alte. Aufgespielt wird nur bei Zuendung aus: Beim Neustart ist die Box rund eine Minute blind, auch fuer einen Unfall.
#include "canlink.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "esp_ota_ops.h"
#include "esp_system.h"
#include "esp_timer.h"
#include "mbedtls/sha256.h"

#define PROBE_STABIL_S 600
#define PROBE_ENDE_S 3600

static bool s_aktiv, s_probe;
static esp_ota_handle_t s_h;
static const esp_partition_t *s_ziel;
static size_t s_groesse, s_pos, s_gemeldet;
static uint8_t s_soll[32];
static mbedtls_sha256_context s_sha;
static int64_t s_zuletzt_us;
static volatile bool s_stand_neu;
static volatile unsigned s_stand_pos, s_stand_groesse;

bool ota_laeuft(void) { return s_aktiv; }
bool ota_probe_laeuft(void) { return s_probe; }

void ota_start_pruefen(void)
{
    const esp_partition_t *p = esp_ota_get_running_partition();
    esp_ota_img_states_t z;
    if (p && esp_ota_get_state_partition(p, &z) == ESP_OK && z == ESP_OTA_IMG_PENDING_VERIFY) {
        s_probe = true;
        printf("UPDATE neue Software auf Probe (Platz %s)\n", p->label);
    }
}

static bool zuendung_an(void)
{
    double z;
    return can_bus_aktiv() && werte_wert("zuendung_an", &z, NULL) && z >= 1;
}

static void abbrechen(const char *grund)
{
    if (s_aktiv) { esp_ota_abort(s_h); mbedtls_sha256_free(&s_sha); }
    s_aktiv = false;
    antwort("update", false, "%s", grund);
}

static int hexwert(char c)
{
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

void ota_anfang(const char *text)
{
    if (s_aktiv) { esp_ota_abort(s_h); mbedtls_sha256_free(&s_sha); s_aktiv = false; }
    if (s_probe) { antwort("update", false, "laufende Software ist noch auf Probe (bis sie 10 Minuten am Stueck verbunden war)"); return; }
    if (zuendung_an()) { antwort("update", false, "Zuendung an, nur bei Zuendung aus"); return; }
    char *ende;
    unsigned long g = strtoul(text, &ende, 10);
    if (*ende != ';' || g < 100000) { antwort("update", false, "Anfang ungueltig"); return; }
    const char *h = ende + 1;
    for (int i = 0; i < 32; i++) {
        int a = hexwert(h[2 * i]), b = (a < 0) ? -1 : hexwert(h[2 * i + 1]);
        if (a < 0 || b < 0) { antwort("update", false, "Pruefsumme ungueltig"); return; }
        s_soll[i] = (uint8_t)(a * 16 + b);
    }
    if (h[64] != ';' && h[64] != 0) { antwort("update", false, "Pruefsumme ungueltig"); return; }
    s_ziel = esp_ota_get_next_update_partition(NULL);
    if (!s_ziel || g > s_ziel->size) { antwort("update", false, "passt nicht in den Programmplatz"); return; }
    esp_err_t e = esp_ota_begin(s_ziel, g, &s_h);
    if (e != ESP_OK) { antwort("update", false, "Beginn fehlgeschlagen (%d)", (int)e); return; }
    mbedtls_sha256_init(&s_sha);
    mbedtls_sha256_starts(&s_sha, 0);
    s_groesse = g;
    s_pos = 0;
    s_gemeldet = 0;
    s_zuletzt_us = esp_timer_get_time();
    s_aktiv = true;
    antwort("update", true, "bereit, platz=%s groesse=%lu", s_ziel->label, g);
}

void ota_daten(const uint8_t *d, size_t n)
{
    if (!s_aktiv) return;                       // Reste eines abgebrochenen Updates still verwerfen
    if (n < 5) { abbrechen("Datenstueck zu kurz"); return; }
    size_t pos = ((size_t)d[0] << 24) | ((size_t)d[1] << 16) | ((size_t)d[2] << 8) | d[3];
    d += 4;
    n -= 4;
    if (pos != s_pos) { abbrechen("Luecke in den Daten"); return; }
    if (s_pos + n > s_groesse) { abbrechen("mehr Daten als angekuendigt"); return; }
    esp_err_t e = esp_ota_write(s_h, d, n);
    if (e != ESP_OK) { abbrechen("Schreiben fehlgeschlagen"); return; }
    mbedtls_sha256_update(&s_sha, d, n);
    s_pos += n;
    s_zuletzt_us = esp_timer_get_time();
    if (s_pos - s_gemeldet >= 100000) {
        // Nur vormerken: gemeldet wird aus der Hauptschleife. Wuerde hier gesendet, koennten sich diese
        // Aufgabe und die MQTT-Aufgabe (wartet auf Platz in der Befehlsschlange) gegenseitig aufhalten.
        s_gemeldet = s_pos;
        s_stand_pos = (unsigned)s_pos;
        s_stand_groesse = (unsigned)s_groesse;
        s_stand_neu = true;
    }
}

void ota_ende(void)
{
    if (!s_aktiv) { antwort("update", false, "kein Update im Gang"); return; }
    if (s_pos != s_groesse) { abbrechen("unvollstaendig"); return; }
    if (zuendung_an()) { abbrechen("Zuendung inzwischen an, nur bei Zuendung aus"); return; }
    uint8_t ist[32];
    mbedtls_sha256_finish(&s_sha, ist);
    mbedtls_sha256_free(&s_sha);
    s_aktiv = false;
    if (memcmp(ist, s_soll, 32)) { esp_ota_abort(s_h); antwort("update", false, "Pruefsumme falsch"); return; }
    esp_err_t e = esp_ota_end(s_h);
    if (e == ESP_OK) e = esp_ota_set_boot_partition(s_ziel);
    if (e != ESP_OK) { antwort("update", false, "Abschluss fehlgeschlagen (%d)", (int)e); return; }
    antwort("update", true, "fertig, starte neu");
    vTaskDelay(pdMS_TO_TICKS(3000));
    esp_restart();
}

bool ota_stand(unsigned *pos, unsigned *groesse)
{
    if (!s_stand_neu) return false;
    s_stand_neu = false;
    *pos = s_stand_pos;
    *groesse = s_stand_groesse;
    return true;
}

void ota_takt(void)
{
    int64_t jetzt = esp_timer_get_time();
    if (s_aktiv && jetzt - s_zuletzt_us > 120LL * 1000000) abbrechen("Zeitueberschreitung");
    if (!s_probe) return;
    uint32_t verbunden_s = mqtt_verbunden_s();
    if (verbunden_s >= PROBE_STABIL_S) {
        esp_err_t e = esp_ota_mark_app_valid_cancel_rollback();
        s_probe = false;
        antwort("update", e == ESP_OK, "Version " FW_VERSION " %s", e == ESP_OK ? "bestaetigt" : "NICHT bestaetigt");
    } else if (mqtt_getrennt_s() > 15 * 60 && !zuendung_an()) {
        printf("UPDATE neue Software erreicht den Server nicht, zurueck zur alten\n");
        vTaskDelay(pdMS_TO_TICKS(200));
        esp_restart();
    } else if (jetzt > (int64_t)PROBE_ENDE_S * 1000000 && !zuendung_an()) {
        antwort("update", false, "Version " FW_VERSION " haelt die Verbindung nicht, zurueck zur alten");
        vTaskDelay(pdMS_TO_TICKS(1000));
        esp_restart();
    }
}
