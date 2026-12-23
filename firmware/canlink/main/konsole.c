// Konsole ueber "TTL" (115200 Baud), der Notweg mit dem Laptop. Eine Zeile je Befehl:
//   stat | can stat          Zustand
//   dump on | dump off       jede CAN-Nachricht ausgeben (Format candump -L)
//   AT...                    AT-Befehl ans Modem
//   show                     Einstellungen zeigen (Passwort nie im Klartext)
//   set <name> <wert>        url | user | pass | apn | baud | cmux | sparen | keepalive | senden
//   save                     Einstellungen dauerhaft speichern
//   reboot                   neu starten
#include "canlink.h"
#include <stdio.h>
#include <string.h>
#include <strings.h>
#include <time.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "driver/uart.h"
#include "driver/uart_vfs.h"
#include "esp_heap_caps.h"
#include "esp_system.h"
#include "esp_timer.h"

void status_json(char *buf, size_t n)
{
    uint32_t buserr = 0, rxmiss = 0;
    can_zaehler(&buserr, &rxmiss);
    snprintf(buf, n,
             "{\"version\":\"" FW_VERSION "\",\"laufzeit_s\":%lld,\"neustartgrund\":%d,\"rssi\":%d,\"netz\":\"%s\","
             "\"can_rx\":%u,\"can_buserr\":%u,\"can_rxmiss\":%u,\"bus_aktiv\":%s,\"gps_fix\":%s,"
             "\"tabelle_zeilen\":%d,\"tabelle_crc\":\"%08lx\",\"mitschnitt\":%s,\"sparen\":%s,\"senden\":%s,\"can_tx\":%u,\"can_txfehler\":%u,\"sh_starts\":%d,\"speicher_intern_min\":%u,\"uhr\":%lld,\"daten_mb\":%.1f,\"stichtag\":%d,\"boxalarm\":%s,\"blinken_n\":%d,\"hupen_n\":%d}",
             (long long)(esp_timer_get_time() / 1000000), (int)esp_reset_reason(), modem_rssi(), modem_netz(),
             (unsigned)g_can_rx, (unsigned)buserr, (unsigned)rxmiss, can_bus_aktiv() ? "true" : "false",
             g_gps.fix ? "true" : "false", werte_zeilen(), (unsigned long)werte_pruefsumme(),
             roh_laeuft() ? "true" : "false", modem_sparen() ? "true" : "false", g_cfg.senden ? "true" : "false",
             (unsigned)g_can_tx, (unsigned)g_can_txfehler, bap_sh_starts(), (unsigned)heap_caps_get_minimum_free_size(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT), (long long)time(NULL), daten_mb(), g_cfg.stichtag, g_cfg.boxalarm ? "true" : "false", g_cfg.blinken_n, g_cfg.hupen_n);
}

static void zeile(char *l)
{
    // Leerzeichen an den Raendern weg
    while (*l == ' ') l++;
    size_t n = strlen(l);
    while (n && (l[n - 1] == ' ' || l[n - 1] == '\r')) l[--n] = 0;
    if (!n) return;
    static char r[700];
    if (!strncasecmp(l, "AT", 2)) {
        bool ok = modem_at(l, r, sizeof r, 8000);
        printf("%s\n%s\n", r, ok ? "OK" : "FEHLER");
    } else if (!strcmp(l, "stat")) {
        status_json(r, sizeof r);
        printf("STATUS %s\n", r);
        printf("VERBINDUNG netz=%d mqtt=%d\n", modem_online(), mqtt_verbunden());
        can_status_text(r, sizeof r);
        printf("%s\n", r);
    } else if (!strcmp(l, "can stat")) {
        can_status_text(r, sizeof r);
        printf("%s\n", r);
    } else if (!strcmp(l, "dump on")) {
        dump_setzen(true);
    } else if (!strcmp(l, "dump off")) {
        dump_setzen(false);
        vTaskDelay(pdMS_TO_TICKS(50));
        printf("DUMP off\n");
    } else if (!strcmp(l, "show")) {
        cfg_zeigen();
    } else if (!strncmp(l, "set ", 4)) {
        char *name = l + 4;
        char *wert = strchr(name, ' ');
        if (!wert) { printf("ERR set <name> <wert>\n"); return; }
        *wert++ = 0;
        while (*wert == ' ') wert++;
        printf(cfg_setzen(name, wert) ? "OK (noch nicht gespeichert: save)\n" : "ERR Name oder Wert ungueltig\n");
    } else if (!strcmp(l, "save")) {
        printf(cfg_speichern() ? "OK gespeichert, wirkt nach reboot\n" : "ERR Speichern fehlgeschlagen\n");
    } else if (!strcmp(l, "reboot")) {
        printf("starte neu\n");
        vTaskDelay(pdMS_TO_TICKS(200));
        esp_restart();
    } else {
        printf("ERR unbekannt\n");
    }
}

static void konsole_aufgabe(void *arg)
{
    static char l[260];
    size_t n = 0;
    uint8_t c;
    for (;;) {
        if (uart_read_bytes(UART_NUM_0, &c, 1, portMAX_DELAY) != 1) continue;
        if (c == '\n' || c == '\r') {
            l[n] = 0;
            n = 0;
            zeile(l);
        } else if (n < sizeof l - 1) {
            l[n++] = (char)c;
        }
    }
}

void konsole_start(void)
{
    // Der Sendepuffer liegt im knappen internen Speicher; "dump on" puffert davor in seiner Schlange (can.c). printf laeuft
    // ueber denselben Treiber.
    uart_driver_install(UART_NUM_0, 2048, 16384, 0, NULL, 0);
    uart_vfs_dev_use_driver(UART_NUM_0);
    setvbuf(stdout, NULL, _IOLBF, 0);
    xTaskCreate(konsole_aufgabe, "konsole", 6144, NULL, 4, NULL);
}
