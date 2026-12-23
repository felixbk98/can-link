// Prueft unfall.c und unfall_lesen.c am PC (Attrappen statt ESP).
// Bauen:  python -m ziglang cc -std=c11 -D_GNU_SOURCE -Wall -Itest/attrappen -o /tmp/test_unfall test/test_unfall.c main/unfall_lesen.c
// Aufruf: /tmp/test_unfall                      feste Faelle
//         zcat x.log.gz | /tmp/test_unfall -    spielt einen Mitschnitt durch und zeigt jede Meldung (erwartet: nur "Kein Unfall")
//         zcat x.log.gz | /tmp/test_unfall 600  dasselbe, ab Sekunde 600 eine Sekunde lang Front + Fahrerseite, Stufe 3, in die echten Botschaften gesetzt
#include <time.h>
static time_t test_uhr(void);
#define time(x) test_uhr()
#include "../main/unfall.c"
#include <stdlib.h>
static int64_t s_jetzt = 5000000; static time_t s_uhr0 = 1800000000; static bool s_netz = true, s_laut; static int s_n; static char s_letzte[256];
static struct { char k[16]; uint32_t v; } s_sp[16];
static time_t test_uhr(void) { return s_uhr0 ? s_uhr0 + s_jetzt / 1000000 : 5; }
int64_t esp_timer_get_time(void) { return s_jetzt; }
bool mqtt_verbunden(void) { return s_netz; }
int mqtt_melden(const char *th, const char *x, int q, bool m) { (void)q; (void)m; s_n++; snprintf(s_letzte, sizeof s_letzte, "%s", x); if (s_laut) printf("  %.1f s %s %s\n", (double)s_jetzt / 1e6, th, x); return 0; }
int nvs_open(const char *n, int m, nvs_handle_t *h) { (void)n; (void)m; *h = 1; return 0; }
void nvs_close(nvs_handle_t h) { (void)h; }
int nvs_commit(nvs_handle_t h) { (void)h; return 0; }
static uint32_t *platz(const char *k) { int i = 0; while (s_sp[i].k[0] && strcmp(s_sp[i].k, k)) i++; snprintf(s_sp[i].k, 16, "%s", k); return &s_sp[i].v; }
int nvs_get_u32(nvs_handle_t h, const char *k, uint32_t *v) { (void)h; *v = *platz(k); return 0; }
int nvs_get_u8(nvs_handle_t h, const char *k, uint8_t *v) { (void)h; *v = (uint8_t)*platz(k); return 0; }
int nvs_set_u32(nvs_handle_t h, const char *k, uint32_t v) { (void)h; *platz(k) = v; return 0; }
int nvs_set_u8(nvs_handle_t h, const char *k, uint8_t v) { (void)h; *platz(k) = v; return 0; }

static uint8_t s_z;
static void neustart(void)      // Arbeitsspeicher leer, NVS bleibt
{
    memset(&s_u, 0, sizeof s_u); s_u.kmh = -1; memset(&s_lesen, 0, sizeof s_lesen); memset(s_tempo, 0, sizeof s_tempo);
    s_mitfahrer = false; s_null_seit_us = s_probe_us = 0; s_speichern = false; s_melden = true; unfall_laden();
}
static void frisch(void) { memset(s_sp, 0, sizeof s_sp); s_netz = true; s_uhr0 = 1800000000; neustart(); }
static void ab(int n, uint8_t b2, uint8_t b3, bool falsch)   // n Botschaften des Airbags im 50-ms-Takt, dazu Tempo 80, dann der Takt
{
    for (int i = 0; i < n; i++) {
        s_jetzt += 50000;
        can_nachricht_t m = {.t_us = s_jetzt, .id = 0x040, .dlc = 8, .d = {0, (uint8_t)(s_z++ & 15), b2, b3, 0xC1}};
        m.d[0] = uf_pruefsumme(m.d) ^ (falsch ? 1 : 0);
        unfall_nachricht(&m);
        if (i % 5 == 4) unfall_takt();
    }
    unfall_takt();
}
static void fahrt(int v) { can_nachricht_t m = {.t_us = s_jetzt, .id = 0x0FD, .dlc = 8}; m.d[4] = (uint8_t)(v * 100); m.d[5] = (uint8_t)(v * 100 >> 8); unfall_nachricht(&m); }
static void gurte(uint8_t b5) { can_nachricht_t m = {.t_us = s_jetzt, .id = 0x520, .dlc = 8, .d = {0, 0, 0, 0, 0, b5, 0x02}}; unfall_nachricht(&m); }
static int s_fehler;
static void soll(const char *was, const char *teil) { bool ok = strstr(s_letzte, teil) != NULL; if (!ok) s_fehler++; printf("%s %s: %s\n", ok ? "ok    " : "FEHLER", was, s_letzte); }

static void faelle(void)
{
    frisch(); ab(40, 0, 0, false); soll("Fahrt ohne Unfall", "Kein Unfall");
    ab(2, 0xE1, 0, false); ab(20, 0, 0, false); soll("nur zwei Botschaften", "Kein Unfall");
    ab(40, 0xE1, 0, true); soll("Pruefsumme falsch", "Kein Unfall");
    ab(40, 0x81, 0x20, false); soll("Stellgliedtest", "Kein Unfall");
    ab(40, 0xE1, 0x10, false); soll("Diagnose", "Kein Unfall");
    ab(40, 0, 0x01, false); soll("Airbag-Lampe (Stoerung)", "Kein Unfall");
    gurte(0xAF); fahrt(80); s_jetzt += 1000000; fahrt(20); ab(3, 0x21, 0, false); soll("Front leicht, drei Botschaften", "\"aktiv\":true,\"probe\":false,\"text\":\"Front, Schwere 1 von 3, davor 80 km/h\"");
    soll("Beifahrer angeschnallt", "\"mitfahrer\":true");
    ab(10, 0xE4, 0, false); soll("Folgeaufprall", "Front + Fahrerseite, Schwere 3 von 3, davor 80");
    ab(100, 0, 0, false); soll("Signal wieder weg: bleibt", "\"aktiv\":true");
    neustart(); unfall_takt(); soll("nach Neustart der Box", "\"aktiv\":true,\"probe\":false,\"text\":\"Front + Fahrerseite, Schwere 3 von 3, davor 80 km/h\"");
    soll("Mitfahrer nach Neustart", "\"mitfahrer\":true");
    unfall_befehl("zurueck"); unfall_takt(); soll("zurueckgesetzt", "Kein Unfall");
    ab(40, 0, 0, false);
    frisch(); gurte(0xAB); ab(40, 0, 0, false); s_netz = false; ab(6, 0x22, 0, false); ab(400, 0, 0, false); soll("Funkloch: noch nichts", "Kein Unfall");
    s_netz = true; unfall_verbunden(); unfall_takt(); soll("nach dem Funkloch", "Heck, Schwere 1 von 3"); soll("Fahrer allein", "\"mitfahrer\":false");
    ab(10, 0x22, 0, false); unfall_befehl("zurueck"); ab(40, 0x22, 0, false); soll("zurueckgesetzt, Signal steht noch", "Kein Unfall");
    neustart(); ab(40, 0x22, 0, false); soll("dazu Neustart", "Kein Unfall");
    ab(5, 0, 0, false); ab(5, 0x68, 0, false); soll("danach neuer Unfall", "Beifahrerseite, Schwere 2 von 3");
    s_jetzt += 90000000000LL; ab(1000, 0, 0, false); soll("nach 25 h, unter einer Minute", "\"aktiv\":true"); ab(300, 0, 0, false); soll("nach 25 h, eine Minute in Ordnung", "Kein Unfall");
    frisch(); s_uhr0 = 0; ab(5, 0x10, 0, false); soll("Uhr nicht gestellt", "Überschlag\",\"zeit\":0"); s_uhr0 = 1800000000; ab(5, 0x10, 0, false); soll("Zeit nachgetragen", "\"zeit\":18");
    frisch(); unfall_takt(); printf("%s", unfall_befehl("probe") ? "" : "FEHLER probe\n"); unfall_takt(); soll("Probealarm", "\"aktiv\":false,\"probe\":true,\"text\":\"Probealarm: Front, Schwere 3 von 3");
    s_jetzt += 61000000; unfall_takt(); soll("Probealarm vorbei", "\"probe\":false,\"text\":\"Kein Unfall\"");
    unfall_befehl("probe"); unfall_takt(); ab(5, 0xE1, 0, false); soll("echter Unfall im Probealarm", "\"aktiv\":true,\"probe\":false");
    printf(s_fehler ? "%d FEHLER\n" : "ALLES OK\n", s_fehler);
}

int main(int argc, char **argv)
{
    if (argc < 2) { faelle(); return s_fehler != 0; }
    double ein = strcmp(argv[1], "-") ? atof(argv[1]) : -1, t, t0 = 0;
    char z[256], id[12], hex[40]; int64_t takt = 0; long n040 = 0; s_laut = true; frisch();
    while (fgets(z, sizeof z, stdin)) {
        if (sscanf(z, "%lf (%*[^)]) can0 %11[^#]#%39s", &t, id, hex) != 3) continue;
        if (!t0) t0 = t;
        can_nachricht_t m = {.id = (uint32_t)strtoul(id, NULL, 16) | (strlen(id) == 8 ? CAN_LANG : 0)};
        unsigned b; while (m.dlc < 8 && sscanf(hex + 2 * m.dlc, "%2x", &b) == 1) m.d[m.dlc++] = (uint8_t)b;
        m.t_us = s_jetzt = 10000000 + (int64_t)((t - t0) * 1e6);
        if (m.id == 0x040) { n040++; if (ein >= 0 && t - t0 >= ein && t - t0 < ein + 1) { m.d[2] = 0xE5; m.d[0] = uf_pruefsumme(m.d); } }
        unfall_nachricht(&m);
        while (takt < s_jetzt) { if (takt + 250000 > s_jetzt) unfall_takt(); takt += 250000; }
    }
    printf("  %ld Botschaften des Airbags, %d Meldungen\n", n040, s_n);
    return 0;
}
