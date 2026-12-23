// CAN-LINK, Software der Box. Start und Ueberwachung.
// Uebersicht der Teile: canlink.h. Bedienung am Laptop: konsole.c. Aus der Ferne: befehl.c.
#include "canlink.h"
#include <stdio.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "driver/gpio.h"
#include "nvs_flash.h"
#include "nvs.h"
#include "esp_netif.h"
#include "esp_event.h"
#include "esp_spiffs.h"
#include "esp_system.h"
#include "esp_timer.h"

static void ablage_einhaengen(void)
{
    esp_vfs_spiffs_conf_t c = {.base_path = "/daten", .partition_label = "daten", .max_files = 4, .format_if_mount_failed = true};
    esp_err_t e = esp_vfs_spiffs_register(&c);
    if (e != ESP_OK) printf("ABLAGE Fehler %d (Tabelle gilt dann nur bis zum Neustart)\n", (int)e);
}

#define STABIL_S 600
#define PULS_MAX_S 900

// Merker fuer die Neustarts ohne stabile Verbindung (ueberlebt den Neustart, NVS). 0 = seit der letzten keiner.
static int wache_lesen(void)
{
    nvs_handle_t h;
    int32_t v = 0;
    if (nvs_open("wache", NVS_READONLY, &h) == ESP_OK) { nvs_get_i32(h, "neu", &v); nvs_close(h); }
    return (int)v;
}

static void wache_schreiben(int v)
{
    nvs_handle_t h;
    if (nvs_open("wache", NVS_READWRITE, &h) == ESP_OK) { nvs_set_i32(h, "neu", v); nvs_commit(h); nvs_close(h); }
}

// Haengt die Hauptschleife, haelt niemand mehr die Verbindung und auch die Wache laeuft nicht: neu starten.
// Laeuft in der Zeitgeber-Aufgabe. Im Normalfall dauert eine Runde hoechstens rund eine halbe Minute (Sendesperre).
static volatile uint32_t s_puls_s;
static void puls_pruefen(void *arg)
{
    // mit Vorzeichen: der Puls kann auf dem anderen Kern gerade juenger geworden sein als die hier gelesene Zeit
    if ((int32_t)((uint32_t)(esp_timer_get_time() / 1000000) - s_puls_s) > PULS_MAX_S) esp_restart();
}

void app_main(void)
{
    konsole_start();
    printf("\nBOX v" FW_VERSION " bereit\n");
    gpio_config_t led = {.pin_bit_mask = 1ULL << PIN_LED, .mode = GPIO_MODE_OUTPUT};
    gpio_config(&led);
    gpio_set_level(PIN_LED, 1);

    esp_err_t e = nvs_flash_init();
    if (e == ESP_ERR_NVS_NO_FREE_PAGES || e == ESP_ERR_NVS_NEW_VERSION_FOUND) {
        nvs_flash_erase();
        nvs_flash_init();
    }
    cfg_laden();
    boxalarm_laden();
    cfg_zeigen();
    esp_netif_init();
    esp_event_loop_create_default();
    ablage_einhaengen();
    ota_start_pruefen();

    werte_start();
    ambiente_start();          // vor can_start: die CAN-Aufgabe ruft sofort werte_nachricht
    verbrauch_start();         // ebenso
    unfall_laden();            // ebenso
    roh_start();
    befehl_start();
    can_start();
    modem_start();

    static esp_timer_handle_t puls;
    const esp_timer_create_args_t pa = {.callback = puls_pruefen, .name = "puls"};
    s_puls_s = (uint32_t)(esp_timer_get_time() / 1000000);
    if (esp_timer_create(&pa, &puls) == ESP_OK) esp_timer_start_periodic(puls, 60LL * 1000000);

    static char s[700];
    int sek = 0, gemeldet = -55;
    uint32_t gut_s = 0;              // letzter Zeitpunkt mit stabiler Verbindung (Sekunden seit dem Start)
    int neustarts = wache_lesen();   // Neustarts seit der letzten stabilen Verbindung (ueberlebt den Neustart)
    for (;;) {
        vTaskDelay(pdMS_TO_TICKS(1000));
        sek++;
        // Status jede Minute, im Sparbetrieb alle 30 Minuten (jede Meldung weckt die Funkstrecke)
        if (sek - gemeldet >= (modem_sparen() ? 1800 : 60) && mqtt_verbunden()) {
            gemeldet = sek;
            status_json(s, sizeof s);
            mqtt_melden("status", s, 0, true);
        }
        unsigned pos, groesse;
        if (ota_stand(&pos, &groesse)) antwort("update", true, "stand=%u von %u", pos, groesse);
        mqtt_pflegen();   // Wiederverbinden mit Backoff
        daten_takt();     // Datenvolumen
        verbrauch_takt(); // Verbrauch und letzte Fahrt
        boxalarm_takt();  // Box-Alarm nach Kachel-Zu
        // Letzte Rettung: lange keine Verbindung, die STABIL_S am Stueck hielt (auch wenn sie immer wieder kurz steht). Beim
        // ersten Mal nach 2 Stunden neu starten, danach nur noch alle 24 Stunden (der Merker ueberlebt den Neustart). Nur bei
        // schlafendem Bus: Beim Neustart ist die Box rund eine Minute blind, auch fuer einen Unfall.
        uint32_t jetzt_s = (uint32_t)(esp_timer_get_time() / 1000000);
        s_puls_s = jetzt_s;
        if (mqtt_verbunden_s() >= STABIL_S) {
            gut_s = jetzt_s;
            if (neustarts != 0) { wache_schreiben(0); neustarts = 0; }
        } else if (g_cfg.pass[0] && !can_bus_aktiv() && !ota_laeuft()) {
            uint32_t grenze = (neustarts == 0 ? 2u : 24u) * 3600;
            if (jetzt_s - gut_s > grenze) {
                printf("WACHE %u h ohne stabile Verbindung, starte neu (Neustart %d)\n", (unsigned)(grenze / 3600), neustarts + 1);
                wache_schreiben(neustarts + 1);
                vTaskDelay(pdMS_TO_TICKS(200));
                esp_restart();
            }
        }
    }
}
