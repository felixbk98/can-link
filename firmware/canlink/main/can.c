// CAN: im Normalfall nur mithoeren (TWAI listen-only: keine Bestaetigungen, keine Fehlerrahmen).
// Senden (can_senden) nur, wenn die Sendefreigabe gesetzt ist (cfg "senden"). Fuer einen Sendeauftrag
// schaltet die CAN-Aufgabe den Treiber in den Normalbetrieb und SENDE_HALTEN_MS nach der letzten
// Nachricht zurueck. Der Moduswechsel laeuft nur in der CAN-Aufgabe, damit nichts gleichzeitig am Treiber zieht.
#include "canlink.h"
#include <stdio.h>
#include <string.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/queue.h"
#include "freertos/idf_additions.h"
#include "esp_heap_caps.h"
#include "driver/twai.h"
#include "driver/uart.h"
#include "esp_timer.h"

volatile uint32_t g_can_rx;
volatile uint32_t g_can_zuletzt_ms;
static volatile uint32_t s_wach_ab_ms;          // erste Nachricht nach mindestens 3 s Stille

// Erst die Marke lesen, dann die Uhr: Schreibt der Empfang dazwischen eine neuere Marke, wird die Differenz sonst negativ, also
// riesig, und das Auto gilt fuer einen Takt als schlafend (in der Fahrt alle paar Minuten 0,3 s).
static uint32_t ms_seit(const volatile uint32_t *marke)
{
    uint32_t m = *marke;
    return (uint32_t)(esp_timer_get_time() / 1000) - m;
}
static bool s_laeuft;
static volatile bool s_dump;
static QueueHandle_t s_dump_q;
static QueueHandle_t s_tx_q;
static bool s_normal;                       // Treiber im Normalbetrieb (darf senden)
static int64_t s_tx_zuletzt_us;
volatile uint32_t g_can_tx, g_can_txfehler;
#define SENDE_HALTEN_MS 15000
static volatile uint32_t s_dump_verloren;

uint32_t can_wach_seit_ms(void)
{
    if (!can_bus_aktiv()) return 0;
    return ms_seit(&s_wach_ab_ms);
}

bool can_bus_aktiv(void)
{
    return s_laeuft && g_can_rx && ms_seit(&g_can_zuletzt_ms) < 3000;
}

void can_zaehler(uint32_t *buserr, uint32_t *rxmiss)
{
    twai_status_info_t s = {0};
    if (s_laeuft) twai_get_status_info(&s);
    if (buserr) *buserr = s.bus_error_count;
    if (rxmiss) *rxmiss = s.rx_missed_count;
}

void can_status_text(char *buf, size_t n)
{
    if (!s_laeuft) { snprintf(buf, n, "CAN off"); return; }
    twai_status_info_t s = {0};
    twai_get_status_info(&s);
    // Einzeilige Zustandsausgabe fuer die Konsole (Befehl "can stat" / "stat")
    snprintf(buf, n, "CANSTAT state=%d rx=%u tec=%u rec=%u txfail=%u rxmiss=%u arb=%u buserr=%u txq=%u rxq=%u",
             (int)s.state, (unsigned)g_can_rx, (unsigned)s.tx_error_counter, (unsigned)s.rx_error_counter,
             (unsigned)s.tx_failed_count, (unsigned)s.rx_missed_count, (unsigned)s.arb_lost_count,
             (unsigned)s.bus_error_count, (unsigned)s.msgs_to_tx, (unsigned)s.msgs_to_rx);
}

void dump_setzen(bool an)
{
    if (!s_dump_q) return;              // Befehl kam, bevor CAN gestartet ist
    if (an) { xQueueReset(s_dump_q); s_dump_verloren = 0; }
    s_dump = an;
}

// Eigene Aufgabe fuer die Ausgabe: staut die Konsole, gehen Zeilen der Ausgabe verloren, nie der Empfang.
static void dump_aufgabe(void *arg)
{
    can_nachricht_t m;
    char z[64];
    for (;;) {
        if (xQueueReceive(s_dump_q, &m, portMAX_DELAY) != pdTRUE) continue;
        if (!s_dump) continue;
        int n = snprintf(z, sizeof z, (m.id & CAN_LANG) ? "(%lu.%06lu) can0 %08lX#" : "(%lu.%06lu) can0 %03lX#",
                         (unsigned long)(m.t_us / 1000000), (unsigned long)(m.t_us % 1000000),
                         (unsigned long)(m.id & 0x1FFFFFFFu));
        for (int i = 0; i < m.dlc && i < 8; i++) n += snprintf(z + n, sizeof z - (size_t)n, "%02X", m.d[i]);
        z[n++] = '\n';
        uart_write_bytes(UART_NUM_0, z, (size_t)n);
    }
}

static bool treiber(twai_mode_t modus)
{
    twai_general_config_t g = TWAI_GENERAL_CONFIG_DEFAULT(PIN_CAN_TX, PIN_CAN_RX, modus);
    g.rx_queue_len = 512;
    g.tx_queue_len = 8;
    twai_timing_config_t t = TWAI_TIMING_CONFIG_500KBITS();
    twai_filter_config_t f = TWAI_FILTER_CONFIG_ACCEPT_ALL();
    esp_err_t e = twai_driver_install(&g, &t, &f);
    if (e == ESP_OK) e = twai_start();
    printf("CAN %s kbit=500 mode=%c err=%d\n", e == ESP_OK ? "ON" : "FAIL", modus == TWAI_MODE_NORMAL ? 'n' : 'l', (int)e);
    return e == ESP_OK;
}

static void modus_wechseln(bool normal)
{
    s_laeuft = false;
    twai_stop();                // bricht auch eine unbestaetigte Sendung ab
    twai_driver_uninstall();
    s_laeuft = treiber(normal ? TWAI_MODE_NORMAL : TWAI_MODE_LISTEN_ONLY);
    s_normal = normal && s_laeuft;
    if (normal && !s_laeuft) s_laeuft = treiber(TWAI_MODE_LISTEN_ONLY);
}

bool can_senden(const can_nachricht_t *m)
{
    if (!g_cfg.senden || !s_tx_q) return false;
    return xQueueSend(s_tx_q, m, 0) == pdTRUE;
}

bool can_sendet(void) { return s_normal; }

static void sendeauftraege(void)
{
    can_nachricht_t m;
    while (xQueueReceive(s_tx_q, &m, 0) == pdTRUE) {
        if (!g_cfg.senden) continue;                       // Freigabe inzwischen entzogen
        if (!s_normal) modus_wechseln(true);
        if (!s_normal) { g_can_txfehler++; continue; }
        twai_message_t t = {0};
        t.identifier = m.id & 0x1FFFFFFFu;
        t.extd = (m.id & CAN_LANG) ? 1 : 0;
        t.data_length_code = m.dlc;
        memcpy(t.data, m.d, 8);
        if (twai_transmit(&t, pdMS_TO_TICKS(100)) == ESP_OK) g_can_tx++; else g_can_txfehler++;
        s_tx_zuletzt_us = esp_timer_get_time();
        // Kopie fuer Mitschnitt und Konsole, damit die eigene Sendung im Protokoll steht
        m.t_us = s_tx_zuletzt_us;
        roh_nachricht(&m);
        if (s_dump) xQueueSend(s_dump_q, &m, 0);
    }
    if (s_normal && (!g_cfg.senden || esp_timer_get_time() - s_tx_zuletzt_us > SENDE_HALTEN_MS * 1000LL))
        modus_wechseln(false);
}

static void can_aufgabe(void *arg)
{
    twai_message_t t;
    can_nachricht_t m;
    for (;;) {
        sendeauftraege();
        if (!s_laeuft) { vTaskDelay(pdMS_TO_TICKS(1000)); modus_wechseln(false); continue; }
        if (twai_receive(&t, pdMS_TO_TICKS(100)) != ESP_OK) continue;
        if (t.rtr) continue;                       // Anfragen ohne Daten tragen keinen Wert
        m.t_us = esp_timer_get_time();
        m.id = t.identifier | (t.extd ? CAN_LANG : 0);
        m.dlc = t.data_length_code > 8 ? 8 : t.data_length_code;
        memcpy(m.d, t.data, 8);
        uint32_t jetzt_ms = (uint32_t)(m.t_us / 1000);
        if (!g_can_rx || jetzt_ms - g_can_zuletzt_ms >= 3000) s_wach_ab_ms = jetzt_ms;
        g_can_rx++;
        g_can_zuletzt_ms = jetzt_ms;
        unfall_nachricht(&m);
        werte_nachricht(&m);
        verbrauch_nachricht(&m);
        bap_nachricht(&m);
        roh_nachricht(&m);
        if (s_dump && xQueueSend(s_dump_q, &m, 0) != pdTRUE) s_dump_verloren++;
    }
}

void can_start(void)
{
    s_dump_q = xQueueCreateWithCaps(1024, sizeof(can_nachricht_t), MALLOC_CAP_SPIRAM);   // der interne Speicher ist knapp
    if (!s_dump_q) s_dump_q = xQueueCreate(64, sizeof(can_nachricht_t));   // Zusatzspeicher defekt: lieber klein als Neustartschleife
    s_tx_q = xQueueCreate(16, sizeof(can_nachricht_t));
    s_laeuft = treiber(TWAI_MODE_LISTEN_ONLY);
    xTaskCreate(dump_aufgabe, "dump", 3072, NULL, 4, NULL);
    if (s_laeuft) xTaskCreate(can_aufgabe, "can", 4096, NULL, 10, NULL);
}
