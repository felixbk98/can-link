// MQTT ueber WebSocket mit TLS. Der Server wird gegen die eingebauten Wurzelzertifikate geprueft.
#include "canlink.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdarg.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "mqtt_client.h"
#include <time.h>
#include "esp_crt_bundle.h"
#include "esp_log.h"
#include "esp_timer.h"

#define NACHRICHT_MAX 300000        // groesste angenommene Nachricht (Tabelle)

static esp_mqtt_client_handle_t s_c;
static volatile bool s_verbunden;
static volatile uint32_t s_getrennt_ab_s;       // Zeitpunkt der Trennung in Sekunden seit Start (0 = seit Start)

static volatile uint32_t s_verbunden_ab_s;

// Warum riss die Verbindung ab? Die Bibliothek nennt den Grund nur in ihren Fehlerzeilen. Die letzten davon werden
// mitgelesen und beim Abriss festgehalten; nach dem naechsten Verbinden stehen die letzten Abrisse seit dem Start der Box,
// der neueste zuerst, unter THEMA/wert/abriss: "<Unixzeit> nach <Sekunden> s: <Zeile> | <Zeile>".
#define ZEILEN 4
static portMUX_TYPE s_zeilen_mux = portMUX_INITIALIZER_UNLOCKED;
static char s_zeilen[ZEILEN][120];
static unsigned s_zeile_n;
static char s_abrisse[1600];
static vprintf_like_t s_ausgabe = vprintf;   // schon vor dem Umhaengen gueltig, andere Aufgaben schreiben gleichzeitig

static int fehler_mitlesen(const char *fmt, va_list ap)
{
    if (s_verbunden && fmt[0] == 'E') {
        char z[sizeof s_zeilen[0]];
        va_list k;
        va_copy(k, ap);
        vsnprintf(z, sizeof z, fmt, k);
        va_end(k);
        z[strcspn(z, "\r\n")] = 0;
        portENTER_CRITICAL(&s_zeilen_mux);
        memcpy(s_zeilen[s_zeile_n++ % ZEILEN], z, sizeof z);
        portEXIT_CRITICAL(&s_zeilen_mux);
    }
    return s_ausgabe(fmt, ap);
}

// aus dem Ereignis "getrennt": die Bibliothek haelt dabei ihre Sperre, es laeuft also nur einmal zugleich
static void abriss_merken(void)
{
    static char zeilen[ZEILEN][sizeof s_zeilen[0]], neu[sizeof s_abrisse];
    portENTER_CRITICAL(&s_zeilen_mux);
    unsigned n = s_zeile_n;
    memcpy(zeilen, s_zeilen, sizeof zeilen);
    s_zeile_n = 0;
    portEXIT_CRITICAL(&s_zeilen_mux);
    size_t k = (size_t)snprintf(neu, sizeof neu, "%lld nach %u s:", (long long)time(NULL), (unsigned)mqtt_verbunden_s());
    if (!n) k += (size_t)snprintf(neu + k, sizeof neu - k, " ohne Fehlerzeile");
    for (unsigned i = n > ZEILEN ? n - ZEILEN : 0; i < n; i++)
        k += (size_t)snprintf(neu + k, sizeof neu - k, " %s%s", zeilen[i % ZEILEN], i + 1 < n ? " |" : "");
    snprintf(neu + k, sizeof neu - k, "\n%s", s_abrisse);
    memcpy(s_abrisse, neu, sizeof neu);
}

// Zusammensetzen grosser Nachrichten (kommen in Stuecken an)
static char s_thema[96];
static uint8_t *s_puffer;
static size_t s_soll, s_ist;
static bool s_verwerfen;

bool mqtt_verbunden(void) { return s_verbunden; }
uint32_t mqtt_verbunden_s(void)
{
    if (!s_verbunden) return 0;
    return (uint32_t)(esp_timer_get_time() / 1000000) - s_verbunden_ab_s + 1;
}
int mqtt_unbestaetigt(void) { return s_c ? esp_mqtt_client_get_outbox_size(s_c) : 0; }
uint32_t mqtt_getrennt_s(void)
{
    if (s_verbunden) return 0;
    uint32_t jetzt = (uint32_t)(esp_timer_get_time() / 1000000);
    return jetzt - s_getrennt_ab_s + 1;
}

// Pause bis zum naechsten Verbindungsversuch: schnell (10 s), wenn das Auto wach ist oder neue Software auf Probe
// laeuft; sonst steigend 10 s -> 1 min -> 5 min -> 15 min nach der Zahl der erfolglosen Versuche.
uint32_t verbindung_pause_s(int versuch)
{
    if (can_bus_aktiv() || ota_probe_laeuft()) return 10;
    return versuch <= 0 ? 10 : versuch == 1 ? 60 : versuch == 2 ? 300 : 900;
}

// Haelt die Verbindung, ohne dass das esp-mqtt-eigene Wiederverbinden im festen 10-s-Takt arbeitet (abgeschaltet):
// steht das Netz (Modem online) und sind wir getrennt, wird nach der Backoff-Pause ein Versuch angestossen.
void mqtt_pflegen(void)
{
    static int s_fehler;
    static uint32_t s_letzter_s;
    static bool s_netz;
    if (!s_c) return;
    if (s_verbunden) { s_fehler = 0; return; }
    if (!modem_online()) { s_netz = false; return; } // ohne Netz kuemmert sich die Modem-Aufgabe
    bool netz_neu = !s_netz;                        // Netz gerade neu aufgebaut: sofort versuchen, nicht die Pause absitzen
    s_netz = true;
    uint32_t jetzt = (uint32_t)(esp_timer_get_time() / 1000000);
    if (!netz_neu && jetzt - s_letzter_s < verbindung_pause_s(s_fehler)) return;
    s_letzter_s = jetzt;
    esp_mqtt_client_reconnect(s_c);
    if (!netz_neu && !(can_bus_aktiv() || ota_probe_laeuft())) s_fehler++;   // nur im Schlaf die Pause steigern
}

int mqtt_senden(const char *thema, const void *daten, int n, int qos, bool merken)
{
    if (!s_c || !s_verbunden) return -1;
    return esp_mqtt_client_publish(s_c, thema, daten, n, qos, merken ? 1 : 0);
}

int mqtt_melden(const char *unterthema, const char *text, int qos, bool merken)
{
    char thema[96];
    snprintf(thema, sizeof thema, THEMA "/%s", unterthema);
    return mqtt_senden(thema, text, (int)strlen(text), qos, merken);
}

void antwort(const char *befehl, bool ok, const char *fmt, ...)
{
    char text[400], json[520];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(text, sizeof text, fmt, ap);
    va_end(ap);
    // Text fuer JSON entschaerfen
    size_t n = (size_t)snprintf(json, sizeof json, "{\"befehl\":\"%s\",\"ok\":%s,\"text\":\"", befehl, ok ? "true" : "false");
    for (const char *p = text; *p && n + 8 < sizeof json; p++) {
        unsigned char c = (unsigned char)*p;
        if (c == '"' || c == '\\') { json[n++] = '\\'; json[n++] = (char)c; }
        else if (c == '\n') { json[n++] = '\\'; json[n++] = 'n'; }
        else if (c < 0x20) { json[n++] = ' '; }
        else json[n++] = (char)c;
    }
    n += (size_t)snprintf(json + n, sizeof json - n, "\"}");
    printf("ANTWORT %s\n", json);
    if (s_verbunden) esp_mqtt_client_publish(s_c, THEMA "/antwort", json, (int)n, 1, 0);
}

static void daten(esp_mqtt_event_handle_t e)
{
    if (e->current_data_offset == 0) {
        // Anfang einer Nachricht
        free(s_puffer);
        s_puffer = NULL;
        s_verwerfen = false;
        s_ist = 0;
        s_soll = (size_t)e->total_data_len;
        size_t tn = (size_t)e->topic_len;
        if (tn == 0 || tn >= sizeof s_thema || s_soll > NACHRICHT_MAX) { s_verwerfen = true; return; }
        memcpy(s_thema, e->topic, tn);
        s_thema[tn] = 0;
        // Gemerkte (retained) Nachrichten sind nur bei der Tabelle erwuenscht. Ein gemerkter Befehl
        // wuerde sonst nach jedem Verbinden erneut ausgefuehrt.
        if (e->retain && strcmp(s_thema, THEMA "/tabelle")) { s_verwerfen = true; return; }
        s_puffer = malloc(s_soll + 1);
        if (!s_puffer) { s_verwerfen = true; return; }
    }
    if (s_verwerfen || !s_puffer) return;
    if ((size_t)e->current_data_offset != s_ist || s_ist + (size_t)e->data_len > s_soll) {
        free(s_puffer); s_puffer = NULL; s_verwerfen = true; return;
    }
    memcpy(s_puffer + s_ist, e->data, (size_t)e->data_len);
    s_ist += (size_t)e->data_len;
    if (s_ist == s_soll) {
        s_puffer[s_soll] = 0;
        befehl_einreihen(s_thema, s_puffer, s_soll);    // gibt den Puffer weiter
        s_puffer = NULL;
    }
}

static void ereignis(void *arg, esp_event_base_t base, int32_t id, void *data)
{
    esp_mqtt_event_handle_t e = data;
    switch ((esp_mqtt_event_id_t)id) {
    case MQTT_EVENT_CONNECTED:
        s_verbunden_ab_s = (uint32_t)(esp_timer_get_time() / 1000000);
        s_verbunden = true;
        esp_mqtt_client_publish(s_c, THEMA "/online", "online", 6, 1, 1);
        esp_mqtt_client_subscribe(s_c, THEMA "/tabelle", 1);
        esp_mqtt_client_subscribe(s_c, THEMA "/befehl/#", 1);
        esp_mqtt_client_subscribe(s_c, THEMA "/update/#", 1);
        printf("MQTT verbunden\n");
        if (s_abrisse[0]) mqtt_melden("wert/abriss", s_abrisse, 1, true);
        werte_verbunden();
        break;
    case MQTT_EVENT_DISCONNECTED:
        if (s_verbunden) {
            printf("MQTT getrennt\n");
            abriss_merken();
            s_getrennt_ab_s = (uint32_t)(esp_timer_get_time() / 1000000);
        }
        s_verbunden = false;
        break;
    case MQTT_EVENT_DATA:
        daten(e);
        break;
    case MQTT_EVENT_ERROR: {
        static uint32_t zuletzt_s;
        uint32_t jetzt_s = (uint32_t)(esp_timer_get_time() / 1000000);
        if (e->error_handle && (zuletzt_s == 0 || jetzt_s - zuletzt_s >= 60)) {
            zuletzt_s = jetzt_s ? jetzt_s : 1;
            printf("MQTT Fehler art=%d tls=%d sock=%d rc=%d\n", (int)e->error_handle->error_type,
                   (int)e->error_handle->esp_tls_last_esp_err, (int)e->error_handle->esp_transport_sock_errno,
                   (int)e->error_handle->connect_return_code);
        }
        break;
    }
    default:
        break;
    }
}

void mqtt_start(void)
{
    if (s_c) return;
    if (!g_cfg.pass[0]) { printf("MQTT nicht gestartet: Passwort fehlt (set pass ..., save)\n"); return; }
    esp_mqtt_client_config_t c = {0};
    c.broker.address.uri = g_cfg.url;
    c.broker.verification.crt_bundle_attach = esp_crt_bundle_attach;
    c.credentials.username = g_cfg.user;
    c.credentials.client_id = "canlink-superb";
    c.credentials.authentication.password = g_cfg.pass;
    c.session.keepalive = g_cfg.keepalive;
    c.session.last_will.topic = THEMA "/online";
    c.session.last_will.msg = "offline";
    c.session.last_will.msg_len = 7;
    c.session.last_will.qos = 1;
    c.session.last_will.retain = 1;
    c.network.disable_auto_reconnect = true;   // Wiederverbinden steuert mqtt_pflegen mit Backoff (siehe oben)
    c.network.timeout_ms = 20000;
    c.buffer.size = 8192;
    c.buffer.out_size = 8192;
    c.task.stack_size = 8192;
    c.outbox.limit = 256 * 1024;
    s_c = esp_mqtt_client_init(&c);
    if (!s_c) { printf("MQTT Start fehlgeschlagen\n"); return; }
    esp_mqtt_client_register_event(s_c, ESP_EVENT_ANY_ID, ereignis, NULL);
    s_ausgabe = esp_log_set_vprintf(fehler_mitlesen);
    esp_mqtt_client_start(s_c);
    printf("MQTT gestartet: %s als %s\n", g_cfg.url, g_cfg.user);
}
