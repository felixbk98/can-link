// Verbrauch: Zaehler des Motors, letzte Fahrt und Bordcomputer (Rechenlogik in verbrauch_rechnen.c).
// Liest nur mit; an den Bordcomputer (LSG 0F) wird nichts gesendet, bap.c laesst das auch nicht zu.
// Gemeldet wird nur unter wert/ (mehr erlaubt der Server der Box nicht), alles gemerkt (retained):
//   verbrauch_aktuell        l/100 km vom Bordcomputer, im Stand "None" (HA: unbekannt)
//   verbrauch_pro_stunde     l/h aus dem Motorzaehler, Mittel ueber 3 s
//   verbrauch_letzte_fahrt, letzte_fahrt_sprit, letzte_fahrt_strecke   einmal je Fahrt, kurz nach Zuendung aus
//   verbrauch_ab_tanken, verbrauch_langzeit   vom Bordcomputer
//   restreichweite           km vom Bordcomputer, letzter Wert bleibt bei Zuendung aus stehen
//   sprit_gesamt             Liter seit dem Einbau dieser Fassung, steigt nur
#include "canlink.h"
#include "verbrauch_rechnen.h"
#include <stdio.h>
#include "freertos/FreeRTOS.h"
#include "esp_timer.h"
#include "nvs.h"

#define FENSTER 4                               // 1-s-Stuetzstellen fuer l/h: Abstand 3 s

static vb_t s_v;                                // geschuetzt durch s_mux
static portMUX_TYPE s_mux = portMUX_INITIALIZER_UNLOCKED;
static volatile bool s_alles;                   // nach (Wieder-)Verbindung neu melden
static bool s_offen;                            // letzte Fahrt noch nicht gemeldet (z. B. Tiefgarage)
static uint64_t s_gesichert_ul;

void verbrauch_start(void)
{
    nvs_handle_t h;
    uint64_t ul = 0;
    uint32_t f_ul = 0, f_m = 0;
    uint8_t offen = 0;
    if (nvs_open("canlink", NVS_READONLY, &h) == ESP_OK) {
        nvs_get_u64(h, "vb_gesamt", &ul);
        nvs_get_u32(h, "vb_f_ul", &f_ul);
        nvs_get_u32(h, "vb_f_m", &f_m);
        nvs_get_u8(h, "vb_offen", &offen);
        nvs_close(h);
    }
    vb_start(&s_v, ul);
    s_gesichert_ul = ul;
    s_v.letzte_ul = f_ul;
    s_v.letzte_m = f_m;
    s_v.letzte_ok = f_m > 0;
    s_offen = offen && f_m > 0;
}

static void sichern(const vb_t *v)
{
    nvs_handle_t h;
    if (nvs_open("canlink", NVS_READWRITE, &h) != ESP_OK) return;
    nvs_set_u64(h, "vb_gesamt", v->gesamt_ul);
    nvs_set_u32(h, "vb_f_ul", v->letzte_ul);
    nvs_set_u32(h, "vb_f_m", v->letzte_m);
    nvs_set_u8(h, "vb_offen", s_offen ? 1 : 0);
    if (nvs_commit(h) == ESP_OK) s_gesichert_ul = v->gesamt_ul;
    nvs_close(h);
}

void verbrauch_nachricht(const can_nachricht_t *m)
{
    bool lang = (m->id & CAN_LANG) != 0;
    uint32_t id = m->id & 0x1FFFFFFFu;
    if (lang ? id != 0x17330F10 : (id != 0x107 && id != 0x0FD && id != 0x3C0)) return;
    portENTER_CRITICAL(&s_mux);
    vb_nachricht(&s_v, m->t_us, id, lang, m->d, m->dlc);
    portEXIT_CRITICAL(&s_mux);
}

void verbrauch_verbunden(void) { s_alles = true; }

static bool zehntel(const char *thema, int wert, int qos)
{
    char t[16];
    snprintf(t, sizeof t, "%d.%d", wert / 10, wert % 10);
    return mqtt_melden(thema, t, qos, true) >= 0;
}

// einmal je Sekunde (main.c)
void verbrauch_takt(void)
{
    static vb_t v;                              // Abzug, nur diese Aufgabe
    static struct { int64_t t; uint64_t ul; } f[FENSTER];
    static int fi, sek, seit_live = 99, seit_gesamt = 9999;
    static int moment_alt = -9, stunde_alt = -9, langzeit_alt = -9, tanken_alt = -9, reichweite_alt = -9;
    static uint64_t gesamt_alt = UINT64_MAX;
    static bool fertig_alt;

    int64_t jetzt = esp_timer_get_time();
    portENTER_CRITICAL(&s_mux);
    vb_takt(&s_v, jetzt);
    v = s_v;
    s_v.letzte_neu = false;
    portEXIT_CRITICAL(&s_mux);

    // Liter je Stunde ueber die letzten 3 s
    int64_t t0 = f[fi].t;
    uint64_t ul0 = f[fi].ul;
    f[fi].t = jetzt;
    f[fi].ul = v.gesamt_ul;
    fi = (fi + 1) % FENSTER;
    bool motor = v.motor && jetzt - v.zaehler_us < 2000000;
    int stunde = 0;                             // 0,1 l/h
    if (motor && t0) stunde = (int)(((v.gesamt_ul - ul0) * 36000 + (uint64_t)(jetzt - t0) / 2) / (uint64_t)(jetzt - t0));
    int moment = motor && v.bc_moment >= 0 && jetzt - v.bc_moment_us < 5000000 ? v.bc_moment : -1;

    // sichern: am Ende jeder Fahrt und sonst hoechstens alle 10 Minuten
    if (v.letzte_neu) s_offen = true;
    bool fertig = v.abgeschlossen;
    sek++;
    if (v.letzte_neu || ((sek >= 600 || (fertig && !fertig_alt)) && v.gesamt_ul != s_gesichert_ul)) { sek = 0; sichern(&v); }

    if (!mqtt_verbunden()) { fertig_alt = fertig; return; }
    if (s_alles) { s_alles = false; moment_alt = stunde_alt = langzeit_alt = tanken_alt = reichweite_alt = -9; gesamt_alt = UINT64_MAX; seit_live = 99; }

    if (++seit_live >= 2) {                     // Live-Werte hoechstens alle 2 s, nur bei Aenderung
        bool raus = false;
        if (moment != moment_alt) {
            bool ok = moment < 0 ? mqtt_melden("wert/verbrauch_aktuell", "None", 0, true) >= 0 : zehntel("wert/verbrauch_aktuell", moment, 0);
            if (ok) { moment_alt = moment; raus = true; }
        }
        if (stunde != stunde_alt && zehntel("wert/verbrauch_pro_stunde", stunde, 0)) { stunde_alt = stunde; raus = true; }
        if (raus) seit_live = 0;
    }
    if (v.bc_langzeit > 0 && v.bc_langzeit != langzeit_alt && zehntel("wert/verbrauch_langzeit", v.bc_langzeit, 1)) langzeit_alt = v.bc_langzeit;
    if (v.bc_tanken > 0 && v.bc_tanken != tanken_alt && zehntel("wert/verbrauch_ab_tanken", v.bc_tanken, 1)) tanken_alt = v.bc_tanken;

    char t[24];
    if (v.bc_reichweite >= 0 && v.bc_reichweite != reichweite_alt) {
        snprintf(t, sizeof t, "%d", v.bc_reichweite);
        if (mqtt_melden("wert/restreichweite", t, 1, true) >= 0) reichweite_alt = v.bc_reichweite;
    }

    // Summe: in der Fahrt jede Minute, dazu am Ende
    seit_gesamt++;
    if (gesamt_alt == UINT64_MAX || (v.gesamt_ul / 1000 != gesamt_alt / 1000 && (seit_gesamt >= 60 || (fertig && !fertig_alt)))) {
        snprintf(t, sizeof t, "%lu.%03lu", (unsigned long)(v.gesamt_ul / 1000000), (unsigned long)(v.gesamt_ul / 1000 % 1000));
        if (mqtt_melden("wert/sprit_gesamt", t, 1, true) >= 0) { gesamt_alt = v.gesamt_ul; seit_gesamt = 0; }
    }
    fertig_alt = fertig;

    // Letzte Fahrt: genau einmal je Fahrt (HA legt durch force_update auch bei gleichem Wert einen Punkt an)
    if (s_offen) {
        int e = vb_je_100(v.letzte_ul, v.letzte_m);
        bool ok = e >= 0 && zehntel("wert/verbrauch_letzte_fahrt", e, 1);
        snprintf(t, sizeof t, "%lu.%02lu", (unsigned long)((v.letzte_ul + 5000) / 1000000), (unsigned long)((v.letzte_ul + 5000) / 10000 % 100));
        ok = ok && mqtt_melden("wert/letzte_fahrt_sprit", t, 1, true) >= 0;
        snprintf(t, sizeof t, "%lu.%lu", (unsigned long)((v.letzte_m + 50) / 1000), (unsigned long)((v.letzte_m + 50) / 100 % 10));
        ok = ok && mqtt_melden("wert/letzte_fahrt_strecke", t, 1, true) >= 0;
        if (ok) { s_offen = false; sichern(&v); }
    }
}
