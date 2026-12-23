// Prueft die Sperren gegen Senden in der Fahrt (befehl.c), das Ablehnen unvollstaendiger Tabellen (werte.c) und die Wahl des
// Fahrerprofils an einem nachgestellten Auto. Bauen:
//   python -m ziglang cc -std=c11 -D_GNU_SOURCE -Wall -Itest/attrappen -o /tmp/test_sperre test/test_sperre.c main/werte.c main/bap.c main/bap_lesen.c main/tabelle.c
// Aufruf: /tmp/test_sperre tabelle/tabelle.csv
#include "../main/befehl.c"
#include <stdarg.h>

static int64_t s_jetzt = 100000000, s_bus_us, s_wach_ab_us;
static struct { bool wach, stumm, nimmt_an; int zuendung, motor, tempo, profil; } A;   // stumm: keine 3C0/0FD/3BE
static int s_raus, s_fehler;
static char s_antwort[400];
static bool s_ok;
cfg_t g_cfg = {.senden = 1, .blinken_n = 1, .hupen_n = 1};
volatile uint32_t g_can_tx, g_can_txfehler;

int64_t esp_timer_get_time(void) { return s_jetzt; }
bool can_bus_aktiv(void) { return s_bus_us && s_jetzt - s_bus_us < 3000000; }
uint32_t can_wach_seit_ms(void) { return can_bus_aktiv() ? (uint32_t)((s_jetzt - s_wach_ab_us) / 1000) : 0; }
static void vom_auto(uint32_t id, const uint8_t *d, uint8_t n)
{
    can_nachricht_t m = {.t_us = s_jetzt, .id = id, .dlc = n};
    memcpy(m.d, d, n);
    if (!can_bus_aktiv()) s_wach_ab_us = s_jetzt;
    s_bus_us = s_jetzt;
    werte_nachricht(&m);
    bap_nachricht(&m);
}
void vTaskDelay(int ms)
{
    for (; ms > 0; ms -= 50) {
        s_jetzt += 50000;
        if (!A.wach) continue;
        vom_auto(0x583, (uint8_t[]){0, 0, 0x80}, 3);
        if (!A.stumm) {
            vom_auto(0x3C0, (uint8_t[]){0, 0, (uint8_t)(A.zuendung ? 2 : 0), 0}, 4);
            if (A.zuendung) {
                vom_auto(0x3BE, (uint8_t[]){0, 0, 0, 0, (uint8_t)(A.motor ? 0x80 : 0), 0, 0, 0}, 8);
                vom_auto(0x0FD, (uint8_t[]){0, 0, 0, 0, (uint8_t)(A.tempo * 100), (uint8_t)(A.tempo * 100 >> 8), 0, 0}, 8);
            }
        }
        vom_auto(0x16A9540A | CAN_LANG, (uint8_t[]){0, (uint8_t)(A.profil << 4), 0, 0x41, 0, 0, 0, 0}, 8);
    }
}
bool can_senden(const can_nachricht_t *m)
{
    uint32_t id = m->id & 0x1FFFFFFF;
    if ((id & 0xFFFF00FF) == 0x17330000 && m->d[0] >> 4 == 1) {      // GetAll weckt, das Steuergeraet meldet sich
        A.wach = true;
        vom_auto(m->id | 0x10, (uint8_t[]){(uint8_t)(0x40 | (m->d[0] & 0x0F)), (uint8_t)((m->d[1] & 0xC0) | 0x02), 0}, 3);
        return true;
    }
    s_raus++;
    g_can_tx++;
    if (id == 0x17330D00 && !memcmp(m->d, (uint8_t[]){0x23, 0x67, 0x24}, 3) && !m->d[4] && !m->d[5] && m->dlc == 6 && A.nimmt_an) A.profil = m->d[3];
    return true;
}
bool can_sendet(void) { return true; }
void can_zaehler(uint32_t *b, uint32_t *r) { if (b) *b = 0; if (r) *r = 0; }
void antwort(const char *b, bool ok, const char *f, ...)
{
    va_list ap; va_start(ap, f); vsnprintf(s_antwort, sizeof s_antwort, f, ap); va_end(ap);
    (void)b; s_ok = ok;
}
bool mqtt_verbunden(void) { return true; }
int mqtt_unbestaetigt(void) { return 0; }
int mqtt_senden(const char *t, const void *d, int n, int q, bool r) { (void)t; (void)d; (void)n; (void)q; (void)r; return 0; }
int mqtt_melden(const char *t, const char *x, int q, bool r) { (void)t; (void)x; (void)q; (void)r; return 0; }
bool cfg_setzen(const char *n, const char *w) { (void)n; (void)w; return true; }
bool cfg_speichern(void) { return true; }
void status_json(char *b, size_t n) { (void)n; *b = 0; }
void boxalarm_nachricht(const can_nachricht_t *m) { (void)m; }
void ambiente_nachricht(const can_nachricht_t *m) { (void)m; }
void ambiente_befehl(const char *t) { (void)t; }
void boxalarm_scharf(bool an) { (void)an; }
void boxalarm_eigen(void) {} void boxalarm_verbunden(void) {} void ambiente_verbunden(void) {} void verbrauch_verbunden(void) {}
void unfall_verbunden(void) {} void unfall_takt(void) {} bool unfall_befehl(const char *t) { (void)t; return true; }
void daten_null(void) {} void daten_stichtag_neu(void) {} void modem_neu(void) {} void roh_beenden(void) {}
bool roh_beginnen(int s, const char *f) { (void)s; (void)f; return true; }
bool modem_at(const char *b, char *a, size_t n, int ms) { (void)b; (void)a; (void)n; (void)ms; return true; }
void ota_anfang(const char *t) { (void)t; } void ota_daten(const uint8_t *d, size_t n) { (void)d; (void)n; } void ota_ende(void) {} void ota_takt(void) {}

static void befehl(const char *thema, const char *text)
{
    auftrag_t a = {.daten = (uint8_t *)text, .n = strlen(text)};
    snprintf(a.thema, sizeof a.thema, THEMA "/befehl/%s", thema);
    s_raus = 0; s_ok = false; s_antwort[0] = 0;
    ausfuehren(&a);
}
static void pruefe(const char *was, bool gesendet)
{
    bool gut = (s_raus > 0) == gesendet && s_ok == gesendet;
    if (!gut) s_fehler++;
    printf("%s %-58s Rahmen %3d  %s\n", gut ? "ok    " : "FEHLER", was, s_raus, s_antwort);
}
static void lage(bool wach, int zuendung, int motor, int tempo)
{
    A.wach = false; vTaskDelay(5000);
    A.wach = wach; A.zuendung = zuendung; A.motor = motor; A.tempo = tempo; A.stumm = false;
    if (wach) vTaskDelay(10000);
}
// CSV ohne die Zeile, die mit name beginnt
static size_t ohne(const char *csv, const char *name, char *aus)
{
    size_t n = 0;
    for (const char *z = csv; *z; ) {
        const char *e = strchr(z, '\n'); size_t l = e ? (size_t)(e - z) + 1 : strlen(z);
        if (strncmp(z, name, strlen(name)) || z[strlen(name)] != ';') { memcpy(aus + n, z, l); n += l; }
        z += l;
    }
    aus[n] = 0;
    return n;
}
static void tabelle(const char *was, const char *csv, size_t n, bool soll)
{
    char f[100];
    int vorher = werte_zeilen();
    bool ok = werte_tabelle_setzen(csv, n, f, sizeof f), gut = ok == soll && (soll || werte_zeilen() == vorher);
    if (!gut) s_fehler++;
    printf("%s Tabelle %-50s %s, danach %d Zeilen\n", gut ? "ok    " : "FEHLER", was, f, werte_zeilen());
}

int main(int c, char **v)
{
    static char csv[40000], weniger[40000];
    FILE *f = c > 1 ? fopen(v[1], "rb") : NULL;
    if (!f) return 2;
    size_t n = fread(csv, 1, sizeof csv - 1, f);
    fclose(f);
    werte_start();
    lage(true, 0, 0, 0);
    befehl("zentralverriegelung", "entriegeln"); pruefe("ohne Tabelle: entriegeln", false);
    tabelle("vollstaendig", csv, n, true);
    tabelle("leer", "", 0, false);
    const char *const p[] = {"fahrt_tempo", "motor_laeuft", "zuendung_an"};
    for (int i = 0; i < 3; i++) { size_t k = ohne(csv, p[i], weniger); tabelle(p[i], weniger, k, false); }

    lage(true, 0, 0, 0);
    befehl("zentralverriegelung", "entriegeln"); pruefe("steht, wach, Zuendung aus: entriegeln", true);
    befehl("signal", "blinken 1"); pruefe("steht, wach, Zuendung aus: blinken", true);
    lage(true, 1, 0, 0);
    befehl("zentralverriegelung", "verriegeln"); pruefe("Zuendung an, Motor aus: verriegeln", true);
    befehl("signal", "hupen 1"); pruefe("Zuendung an: hupen", false);
    lage(true, 1, 1, 0);
    befehl("zentralverriegelung", "entriegeln"); pruefe("Motor laeuft: entriegeln", false);
    lage(true, 1, 1, 50);
    befehl("zentralverriegelung", "notentriegeln"); pruefe("faehrt: notentriegeln", false);
    A.motor = 0; vTaskDelay(500);
    befehl("zentralverriegelung", "notentriegeln"); pruefe("rollt ohne Motor: notentriegeln", false);
    A.stumm = true; vTaskDelay(8000);
    befehl("zentralverriegelung", "entriegeln"); pruefe("wach, aber Zuendung nicht zu hoeren: entriegeln", false);
    befehl("signal", "blinken 1"); pruefe("wach, aber Zuendung nicht zu hoeren: blinken", false);
    lage(true, 0, 0, 0); lage(false, 0, 0, 0);
    befehl("zentralverriegelung", "entriegeln"); pruefe("schlaeft: entriegeln (weckt)", true);
    lage(false, 0, 0, 0);
    befehl("signal", "hupen 2"); pruefe("schlaeft: hupen (weckt)", true);

    A.nimmt_an = true; A.profil = 1;
    lage(true, 1, 1, 0); befehl("fahrer", "2"); pruefe("Motor laeuft: Fahrerprofil 2", true);
    lage(true, 1, 1, 50); befehl("fahrer", "4"); pruefe("faehrt: Fahrerprofil 4", false);
    lage(false, 0, 0, 0); befehl("fahrer", "1"); pruefe("schlaeft: Fahrerprofil 1 (weckt)", true);
    befehl("fahrer", "5"); pruefe("Fahrerprofil 5", false);
    befehl("fahrer", "Fahrer 2"); pruefe("Fahrerprofil als Name", false);
    lage(true, 1, 0, 0); befehl("klima", "links 21.5"); pruefe("Zuendung an: Solltemperatur links 21,5", !!strstr(s_antwort, "17330100#205B7300"));
    befehl("klima", "rechts 24"); pruefe("Zuendung an: Solltemperatur rechts 24", !!strstr(s_antwort, "17330100#20618C00"));
    lage(true, 1, 1, 50); befehl("klima", "links 22.0"); pruefe("faehrt: Solltemperatur links 22", true);
    befehl("klima", "links 30"); pruefe("Solltemperatur 30 (zu hoch)", false);
    lage(true, 0, 0, 0); befehl("klima", "links 21"); pruefe("Zuendung aus: Solltemperatur", false);
    A.nimmt_an = false; befehl("fahrer", "3"); s_raus = 0; pruefe("Auto nimmt Fahrerprofil 3 nicht an", false);
    befehl("bap", "D;1F;2;01"); pruefe("BAP 0D/1F bleibt gesperrt", false);
    g_cfg.senden = 0; befehl("fahrer", "2"); pruefe("Sendefreigabe aus: Fahrerprofil", false);
    printf("%s, %d Fehler\n", s_fehler ? "NICHT BESTANDEN" : "bestanden", s_fehler);
    return s_fehler != 0;
}
