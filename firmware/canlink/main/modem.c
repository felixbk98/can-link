// Mobilfunk: schaltet das Modem ein, baut die Datenverbindung (PPP) auf und haelt sie.
// Im CMUX-Betrieb laufen daneben AT-Befehle (GPS, Signal). Reisst etwas ab, wird neu aufgebaut;
// hilft das nicht, wird das Modem aus- und wieder eingeschaltet.
//
// Sparbetrieb: Schlaeft das Auto (Bus 5 Minuten still), gehen GPS und Netz-LED aus, der Takt sinkt auf
// 80 MHz und Status wird nur noch alle 30 Minuten gemeldet. Die Verbindung zum Server bleibt, Befehle
// wirken also sofort. Stuendlich wird die Position kurz geprueft; hat sich das Auto ohne Bus bewegt
// (Abschleppen), endet der Sparbetrieb. Er endet ebenso, sobald der Bus aufwacht.
#include "canlink.h"
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/queue.h"
#include "freertos/semphr.h"
#include "driver/gpio.h"
#include "driver/uart.h"
#include "esp_netif.h"
#include "esp_netif_ppp.h"
#include "esp_netif_sntp.h"
#include "esp_event.h"
#include "esp_timer.h"
#include "esp_modem_api.h"
#include "esp_pm.h"
#include <math.h>

typedef struct {
    const char *befehl;
    char *antwort;
    size_t n;
    int ms;
    bool ok;
    SemaphoreHandle_t fertig;
} at_auftrag_t;

static esp_modem_dce_t *s_dce;
static esp_netif_t *s_netif;
static QueueHandle_t s_at_q;
static volatile bool s_ip, s_online, s_neu, s_at_bereit;
static volatile int s_rssi = 99;
static char s_netz[48] = "-";
static bool s_sntp;
static volatile bool s_spar;                 // Sparbetrieb aktiv
static int64_t s_pruef_us, s_wach_bis_us;
static bool s_park_ok;
static double s_park_b, s_park_l;
bool modem_sparen(void) { return s_spar; }

bool modem_online(void) { return s_online; }
int modem_rssi(void) { return s_rssi; }
const char *modem_netz(void) { return s_netz; }
void modem_neu(void) { s_neu = true; }

// Kurze Abfrage fuer den eigenen Gebrauch: liefert die letzte Zeile der Antwort vor dem OK.
static bool at(const char *befehl, char *aus, size_t n, int ms)
{
    static char puffer[CONFIG_ESP_MODEM_C_API_STR_MAX + 1];
    if (aus && n) aus[0] = 0;
    if (!s_dce || !s_at_bereit) { if (aus && n) snprintf(aus, n, "Modem nicht bereit"); return false; }
    puffer[0] = 0;
    esp_err_t e = esp_modem_at(s_dce, befehl, puffer, ms);
    puffer[sizeof puffer - 1] = 0;
    if (aus && n) strlcpy(aus, puffer, n);
    return e == ESP_OK;
}

// Diagnose (Konsole, MQTT): liefert die ganze Antwort, auch mehrzeilig und auch Fehlermeldungen.
static bool at_ganz(const char *befehl, char *aus, size_t n, int ms)
{
    static char puffer[CONFIG_ESP_MODEM_C_API_STR_MAX + 1];
    static char zeile[140];
    if (aus && n) aus[0] = 0;
    if (!s_dce || !s_at_bereit) { if (aus && n) snprintf(aus, n, "Modem nicht bereit"); return false; }
    if (strlen(befehl) > sizeof zeile - 2) { if (aus && n) snprintf(aus, n, "Befehl zu lang"); return false; }
    snprintf(zeile, sizeof zeile, "%s\r", befehl);
    puffer[0] = 0;
    esp_err_t e = esp_modem_at_raw(s_dce, zeile, puffer, "OK\r\n", "ERROR", ms);
    puffer[sizeof puffer - 1] = 0;
    if (aus && n) strlcpy(aus, puffer, n);
    return e == ESP_OK;
}

// AT-Auftraege anderer Aufgaben (Konsole, MQTT) abarbeiten
static void auftraege(void)
{
    at_auftrag_t *a;
    while (xQueueReceive(s_at_q, &a, 0) == pdTRUE) {
        a->ok = at_ganz(a->befehl, a->antwort, a->n, a->ms);
        xSemaphoreGive(a->fertig);
    }
}

static void warten(int ms)
{
    while (ms > 0) {
        auftraege();
        int t = ms > 100 ? 100 : ms;
        vTaskDelay(pdMS_TO_TICKS(t));
        ms -= t;
    }
}

bool modem_at(const char *befehl, char *antw, size_t n, int ms)
{
    at_auftrag_t a = {.befehl = befehl, .antwort = antw, .n = n, .ms = ms, .ok = false};
    at_auftrag_t *p = &a;
    if (antw && n) antw[0] = 0;
    a.fertig = xSemaphoreCreateBinary();
    if (!a.fertig) return false;
    if (!s_at_q || xQueueSend(s_at_q, &p, pdMS_TO_TICKS(2000)) != pdTRUE) {
        vSemaphoreDelete(a.fertig);
        if (antw && n) snprintf(antw, n, "Modem beschaeftigt");
        return false;
    }
    // Die Modem-Aufgabe arbeitet jeden Auftrag ab (auch mit "nicht bereit"); deshalb ohne Zeitgrenze warten,
    // sonst wuerde sie spaeter in einen freigegebenen Speicher schreiben.
    xSemaphoreTake(a.fertig, portMAX_DELAY);
    vSemaphoreDelete(a.fertig);
    return a.ok;
}

// ---- Ein- und Ausschalten ----
static bool laeuft(void) { return gpio_get_level(PIN_MODEM_STATUS) == 1; }

static void puls(int ms)
{
    gpio_set_level(PIN_MODEM_PWRKEY, 1);
    vTaskDelay(pdMS_TO_TICKS(ms));
    gpio_set_level(PIN_MODEM_PWRKEY, 0);
}

static void einschalten(void)
{
    if (laeuft()) return;
    printf("MODEM einschalten\n");
    puls(500);
    for (int i = 0; i < 300 && !laeuft(); i++) warten(100);
    warten(12000);                       // bis AT-Befehle angenommen werden
}

static void aus_und_ein(void)
{
    printf("MODEM aus und wieder ein\n");
    if (laeuft()) {
        puls(3000);
        for (int i = 0; i < 350 && laeuft(); i++) warten(100);
        warten(3000);
    }
    einschalten();
}

// ---- Verbindung ----
static void ip_ereignis(void *arg, esp_event_base_t base, int32_t id, void *data)
{
    if (id == IP_EVENT_PPP_GOT_IP) {
        ip_event_got_ip_t *e = data;
        printf("NETZ IP " IPSTR "\n", IP2STR(&e->ip_info.ip));
        s_ip = true;
    } else if (id == IP_EVENT_PPP_LOST_IP) {
        printf("NETZ IP verloren\n");
        s_ip = false;
    }
}

static bool dce_bauen(int baud)
{
    esp_netif_config_t nc = ESP_NETIF_DEFAULT_PPP();
    s_netif = esp_netif_new(&nc);
    if (!s_netif) return false;
    esp_modem_dte_config_t dte = ESP_MODEM_DTE_DEFAULT_CONFIG();
    dte.uart_config.port_num = UART_NUM_1;
    dte.uart_config.tx_io_num = PIN_MODEM_TX;
    dte.uart_config.rx_io_num = PIN_MODEM_RX;
    dte.uart_config.rts_io_num = UART_PIN_NO_CHANGE;
    dte.uart_config.cts_io_num = UART_PIN_NO_CHANGE;
    dte.uart_config.flow_control = ESP_MODEM_FLOW_CONTROL_NONE;
    dte.uart_config.baud_rate = baud;
    dte.uart_config.rx_buffer_size = 16384;
    dte.uart_config.tx_buffer_size = 4096;
    dte.uart_config.event_queue_size = 30;
    dte.task_stack_size = 6144;
    dte.dte_buffer_size = 4096;
    esp_modem_dce_config_t dc = ESP_MODEM_DCE_DEFAULT_CONFIG(g_cfg.apn);
    s_dce = esp_modem_new_dev(ESP_MODEM_DCE_SIM7600, &dte, &dc, s_netif);
    daten_netif(s_netif);                       // Datenvolumen zaehlen
    if (!s_dce) { esp_netif_destroy(s_netif); s_netif = NULL; return false; }
    return true;
}

static void dce_weg(void)
{
    s_at_bereit = false;
    s_ip = false;
    if (s_dce) { esp_modem_destroy(s_dce); s_dce = NULL; }
    if (s_netif) { esp_netif_destroy(s_netif); s_netif = NULL; }
}

static bool meldet_sich(void)
{
    for (int i = 0; i < 4; i++) {
        if (esp_modem_sync(s_dce) == ESP_OK) return true;
        warten(400);
    }
    return false;
}

static void netz_lesen(void)
{
    char r[200];
    int rssi = 99, ber = 0;
    if (esp_modem_get_signal_quality(s_dce, &rssi, &ber) == ESP_OK) s_rssi = rssi;
    if (at("AT+CPSI?", r, sizeof r, 2000)) {
        // "+CPSI: LTE,Online,001-01,0x...": die ersten drei Angaben merken
        char *p = strstr(r, "+CPSI:");
        if (p) {
            p += 6;
            while (*p == ' ') p++;
            size_t n = 0;
            int kommas = 0;
            while (p[n] && p[n] != '\r' && p[n] != '\n' && n < sizeof s_netz - 1) {
                if (p[n] == ',' && ++kommas == 3) break;
                n++;
            }
            memcpy(s_netz, p, n);
            s_netz[n] = 0;
        }
    }
}

// Im Mobilfunknetz eingebucht? (Stand 1 = Heimnetz, 5 = Roaming; LTE, Daten oder klassisch)
static bool eingebucht(void)
{
    static const char *const frage[] = {"AT+CEREG?", "AT+CGREG?", "AT+CREG?"};
    char r[200];
    for (int i = 0; i < 3; i++) {
        if (!at(frage[i], r, sizeof r, 2000)) continue;     // z. B. "+CEREG: 0,1"
        char *k = strchr(r, ',');
        if (k && (k[1] == '1' || k[1] == '5')) return true;
    }
    return false;
}

// Nach einem Neustart nur des ESP32 steckt das Modem evtl. noch im CMUX-Betrieb. Dieser Rahmen
// (Multiplexer schliessen, 3GPP TS 27.010) holt es zurueck in den Befehlsbetrieb. Hilft er nicht,
// schadet er nicht: dann wird das Modem aus- und eingeschaltet.
static void cmux_verlassen(void)
{
    static const uint8_t schliessen[] = {0xF9, 0x03, 0xEF, 0x05, 0xC3, 0x01, 0xF2, 0xF9};
    uart_config_t u = {.baud_rate = g_cfg.baud, .data_bits = UART_DATA_8_BITS, .parity = UART_PARITY_DISABLE,
                       .stop_bits = UART_STOP_BITS_1, .flow_ctrl = UART_HW_FLOWCTRL_DISABLE, .source_clk = UART_SCLK_DEFAULT};
    if (uart_driver_install(UART_NUM_1, 1024, 0, 0, NULL, 0) != ESP_OK) return;
    uart_param_config(UART_NUM_1, &u);
    uart_set_pin(UART_NUM_1, PIN_MODEM_TX, PIN_MODEM_RX, UART_PIN_NO_CHANGE, UART_PIN_NO_CHANGE);
    uart_write_bytes(UART_NUM_1, schliessen, sizeof schliessen);
    uart_wait_tx_done(UART_NUM_1, pdMS_TO_TICKS(200));
    vTaskDelay(pdMS_TO_TICKS(500));
    uart_driver_delete(UART_NUM_1);
}

typedef enum { V_OK, V_MODEM_STUMM, V_KEIN_NETZ } verb_t;

static verb_t verbinden(void)
{
    einschalten();
    if (!dce_bauen(g_cfg.baud)) return V_MODEM_STUMM;
    bool ok = meldet_sich();
    if (!ok) {
        // 1. Versuch: aus dem CMUX-Betrieb zurueckholen
        dce_weg();
        cmux_verlassen();
        if (!dce_bauen(g_cfg.baud)) return V_MODEM_STUMM;
        ok = meldet_sich();
    }
    if (!ok) {
        // 2. Versuch: steckt es im reinen Datenbetrieb, holt die Bibliothek es zurueck
        if (esp_modem_set_mode(s_dce, ESP_MODEM_MODE_DETECT) == ESP_OK) {
            esp_modem_dce_mode_t m = esp_modem_get_mode(s_dce);
            if (m == ESP_MODEM_MODE_DATA) esp_modem_set_mode(s_dce, ESP_MODEM_MODE_COMMAND);
            if (m == ESP_MODEM_MODE_DATA || m == ESP_MODEM_MODE_COMMAND) ok = meldet_sich();
            else { printf("MODEM steckt im CMUX-Betrieb\n"); return V_MODEM_STUMM; }
        }
    }
    if (!ok && g_cfg.baud != 115200) {
        // 3. Versuch: frisch eingeschaltet spricht das Modem 115200, dort abholen und umstellen
        dce_weg();
        if (!dce_bauen(115200)) return V_MODEM_STUMM;
        ok = meldet_sich();
        if (ok) {
            esp_modem_set_baud(s_dce, g_cfg.baud);
            vTaskDelay(pdMS_TO_TICKS(300));
            dce_weg();
            if (!dce_bauen(g_cfg.baud)) return V_MODEM_STUMM;
            ok = meldet_sich();
        }
    }
    if (!ok) { printf("MODEM antwortet nicht\n"); return V_MODEM_STUMM; }
    s_at_bereit = true;
    char r[200];
    at("ATE0", r, sizeof r, 1000);
    at(s_spar ? "AT+CGPS=0" : "AT+CGPS=1", r, sizeof r, 3000);   // meldet ERROR, wenn GPS schon so steht: egal
    // auf das Netz warten (nach dem Einschalten dauert das Einbuchen bis zu einer Minute)
    bool im_netz = false;
    for (int i = 0; i < 120 && !im_netz; i++) {
        if (eingebucht()) im_netz = true;
        else warten(1000);
    }
    if (!im_netz) { printf("MODEM nicht im Netz\n"); return V_KEIN_NETZ; }
    netz_lesen();
    printf("MODEM im Netz: %s Signal %d\n", s_netz, s_rssi);
    s_ip = false;
    esp_err_t e = esp_modem_set_mode(s_dce, g_cfg.cmux ? ESP_MODEM_MODE_CMUX : ESP_MODEM_MODE_DATA);
    if (e != ESP_OK) { printf("MODEM Datenbetrieb fehlgeschlagen (%d)\n", (int)e); return V_KEIN_NETZ; }
    if (!g_cfg.cmux) s_at_bereit = false;        // im reinen Datenbetrieb gibt es keine AT-Befehle
    for (int i = 0; i < 600 && !s_ip; i++) warten(100);
    if (!s_ip) { printf("NETZ keine IP\n"); return V_KEIN_NETZ; }
    return V_OK;
}

// Rueckgabe: diese Abfrage hat eine Position geliefert (g_gps behaelt bei einem AT-Fehler den alten Stand)
static bool gps_abfragen(void)
{
    char r[200], j[260];
    gps_t g;
    if (!at("AT+CGPSINFO", r, sizeof r, 2000)) return false;
    if (!gps_lesen(r, &g)) return false;
    g_gps = g;
    if (!g.fix) return false;
    snprintf(j, sizeof j, "{\"latitude\":%.6f,\"longitude\":%.6f,\"altitude\":%.1f,\"speed\":%.1f,\"course\":%.1f,\"zeit\":\"%s\"}",
             g.breite, g.laenge, g.hoehe_m, g.kmh, g.kurs, g.zeit);
    mqtt_melden("gps", j, 0, true);
    return true;
}

// ---- Sparbetrieb ----
static void takt_setzen(int mhz)
{
    esp_pm_config_t c = {.max_freq_mhz = mhz, .min_freq_mhz = mhz, .light_sleep_enable = false};
    esp_pm_configure(&c);
}

static void status_senden(void)
{
    static char s[700];
    status_json(s, sizeof s);
    mqtt_melden("status", s, 0, true);
}

static uint32_t bus_still_s(void)
{
    uint32_t marke = g_can_rx ? g_can_zuletzt_ms : 0;    // erst die Marke, dann die Uhr (siehe ms_seit in can.c)
    return ((uint32_t)(esp_timer_get_time() / 1000) - marke) / 1000;
}

static double abstand_m(double b1, double l1, double b2, double l2)
{
    double x = (l2 - l1) * cos((b1 + b2) * M_PI / 360.0), y = b2 - b1;
    return sqrt(x * x + y * y) * 111195.0;
}

static void spar_beginnen(void)
{
    char r[100];
    s_spar = true;
    s_pruef_us = esp_timer_get_time();
    s_park_ok = g_gps.fix;
    s_park_b = g_gps.breite;
    s_park_l = g_gps.laenge;
    at("AT+CGPS=0", r, sizeof r, 3000);
    at("AT+CNETLIGHT=0", r, sizeof r, 1000);
    gpio_set_level(PIN_LED, 0);
    takt_setzen(80);
    printf("SPAREN an\n");
    status_senden();
}

static void spar_beenden(const char *grund)
{
    char r[100];
    s_spar = false;
    takt_setzen(CONFIG_ESP_DEFAULT_CPU_FREQ_MHZ);
    gpio_set_level(PIN_LED, 1);
    at("AT+CNETLIGHT=1", r, sizeof r, 1000);
    at("AT+CGPS=1", r, sizeof r, 3000);
    printf("SPAREN aus: %s\n", grund);
    status_senden();
}

// GPS kurz an, bis zu 3 Minuten auf einen Fix warten, Position melden und mit dem Parkplatz vergleichen
static void position_pruefen(void)
{
    char r[100];
    at("AT+CGPS=1", r, sizeof r, 3000);
    bool fix = false;
    for (int i = 0; i < 36 && !fix && s_ip && !can_bus_aktiv(); i++) {
        warten(5000);
        fix = gps_abfragen();
    }
    if (can_bus_aktiv()) return;                 // der Sparbetrieb endet gleich, GPS bleibt an
    at("AT+CGPS=0", r, sizeof r, 3000);
    if (!fix) return;
    if (!s_park_ok) { s_park_ok = true; s_park_b = g_gps.breite; s_park_l = g_gps.laenge; return; }
    double m = abstand_m(s_park_b, s_park_l, g_gps.breite, g_gps.laenge);
    if (m > 300) {
        char t[80];
        snprintf(t, sizeof t, "{\"meter\":%d}", (int)m);
        mqtt_melden("wert/bewegt", t, 1, false);
        s_wach_bis_us = esp_timer_get_time() + 30LL * 60 * 1000000;   // 30 Minuten verfolgen
        spar_beenden("bewegt ohne Bus");
    }
}

static void spar_takt(void)
{
    int64_t jetzt = esp_timer_get_time();
    if (!s_spar) {
        if (g_cfg.sparen && jetzt >= s_wach_bis_us && bus_still_s() >= 300 && !roh_laeuft() && !ota_laeuft())
            spar_beginnen();
        return;
    }
    if (!g_cfg.sparen) { spar_beenden("abgeschaltet"); return; }
    if (can_bus_aktiv()) { spar_beenden("Auto wach"); return; }
    if (roh_laeuft() || ota_laeuft()) { spar_beenden("Auftrag"); return; }
    if (jetzt - s_pruef_us >= 3600LL * 1000000) { s_pruef_us = jetzt; position_pruefen(); }
}

static void modem_aufgabe(void *arg)
{
    int fehlversuche = 0;
    for (;;) {
        verb_t v = verbinden();
        if (v != V_OK) {
            if (s_dce) esp_modem_set_mode(s_dce, ESP_MODEM_MODE_COMMAND);
            dce_weg();
            fehlversuche++;
            // Antwortet das Modem nicht, hilft nur aus und ein; fehlt bloss das Netz, nicht jedes Mal (das Einbuchen
            // begaenne sonst von vorn). Die Pause zwischen den Versuchen steigt im Schlaf (verbindung_pause_s).
            if (v == V_MODEM_STUMM || fehlversuche % 3 == 0) aus_und_ein();
            warten((int)verbindung_pause_s(fehlversuche - 1) * 1000);
            continue;
        }
        fehlversuche = 0;
        s_online = true;
        if (!s_sntp) {
            esp_sntp_config_t sc = ESP_NETIF_SNTP_DEFAULT_CONFIG("pool.ntp.org");
            s_sntp = (esp_netif_sntp_init(&sc) == ESP_OK);
        }
        mqtt_start();
        uint32_t seit_s = (uint32_t)(esp_timer_get_time() / 1000000);
        int64_t gps_us = 0, netz_us = esp_timer_get_time();
        for (;;) {
            warten(1000);
            int64_t jetzt = esp_timer_get_time();
            if (!s_ip) break;
            if (s_neu) { s_neu = false; break; }
            // Steht das Netz, aber MQTT kommt nicht zustande (z. B. Funkstrecke still abgerissen): Verbindung neu
            // aufbauen, das Modem bleibt an. Wach nach 4 min; im Schlaf erst nach 15 min, damit der Neuaufbau nicht
            // staendig die Funkstrecke weckt (mqtt_pflegen versucht derweil ueber die stehende Strecke mit Backoff).
            uint32_t ohne_s = mqtt_getrennt_s();
            uint32_t hier_s = (uint32_t)(jetzt / 1000000) - seit_s;
            uint32_t grenze = (can_bus_aktiv() || ota_probe_laeuft()) ? 240 : 900;
            if (g_cfg.pass[0] && ohne_s > grenze && hier_s > grenze) { printf("NETZ MQTT kommt nicht zustande, baue neu auf\n"); break; }
            if (!g_cfg.cmux) continue;
            spar_takt();
            if (jetzt - netz_us > (s_spar ? 600LL : 60LL) * 1000000) { netz_us = jetzt; netz_lesen(); }
            // GPS nach Bewegung: faehrt das Auto (Tempo vom Bus > 3 km/h), alle 2 s, sonst alle 60 s
            double tempo = 0;
            uint32_t tempo_alter = 0;
            bool faehrt = can_bus_aktiv() && werte_wert("fahrt_tempo", &tempo, &tempo_alter) && tempo_alter < 5000 && tempo > 3.0;
            // Rueckfall: ein abgeschalteter Sparbetrieb gilt nur bis zur naechsten Fahrt,
            // dann schaltet die Box ihn selbst wieder ein (vergessen wuerde sonst die Batterie leeren).
            // Die Sendefreigabe ist davon ausgenommen und bleibt gespeichert.
            if (faehrt && !g_cfg.sparen && cfg_setzen("sparen", "1")) {
                bool ok = cfg_speichern();
                printf("SPAREN wieder erlaubt (Fahrt erkannt)%s\n", ok ? "" : ", NICHT gespeichert");
                status_senden();
            }
            int64_t abstand = (faehrt ? 2 : 60) * 1000000LL;
            if (!s_spar && jetzt - gps_us >= abstand) { gps_us = jetzt; gps_abfragen(); }
        }
        s_online = false;
        printf("NETZ wird neu aufgebaut\n");
        esp_modem_set_mode(s_dce, ESP_MODEM_MODE_COMMAND);
        dce_weg();
        warten(2000);
    }
}

void modem_start(void)
{
    gpio_config_t aus = {.pin_bit_mask = (1ULL << PIN_MODEM_PWRKEY) | (1ULL << PIN_MODEM_FLIGHT), .mode = GPIO_MODE_OUTPUT};
    gpio_config(&aus);
    gpio_set_level(PIN_MODEM_PWRKEY, 0);
    gpio_set_level(PIN_MODEM_FLIGHT, 1);
    gpio_config_t ein = {.pin_bit_mask = (1ULL << PIN_MODEM_STATUS), .mode = GPIO_MODE_INPUT};
    gpio_config(&ein);
    s_at_q = xQueueCreate(4, sizeof(at_auftrag_t *));
    esp_event_handler_register(IP_EVENT, ESP_EVENT_ANY_ID, ip_ereignis, NULL);
    xTaskCreate(modem_aufgabe, "modem", 8192, NULL, 5, NULL);
}
