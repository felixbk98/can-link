// Spielt einen Mitschnitt durch werte.c, bap.c und tabelle.c (mit Attrappen statt ESP) und gibt aus, was die Box melden wuerde.
// Bauen:  python -m ziglang cc -std=c11 -D_GNU_SOURCE -Wall -Itest/attrappen -o /tmp/test_werte test/test_werte.c main/bap.c main/bap_lesen.c main/tabelle.c
// Aufruf: zcat x.log.gz | /tmp/test_werte tabelle/tabelle.csv <Anfang des Namens> [...]    (- = nur Zahl der Meldungen je Name)
//         /tmp/test_werte tabelle/tabelle.csv anmelden <Name>                              zeigt die Anmeldung fuer HA
#include "../main/werte.c"
#include <time.h>
#include <setjmp.h>
static int64_t s_jetzt = 10000000; static double s_t0; static jmp_buf s_ende; static int s_na; static char **s_a;
static struct { char n[48]; int z; } s_zahl[700]; static int s_nz; static bool s_zeigen; static bool s_still;
static int64_t s_gesehen_us;
int64_t esp_timer_get_time(void) { return s_jetzt; }
cfg_t g_cfg;
bool mqtt_verbunden(void) { return true; }
int mqtt_unbestaetigt(void) { return 0; }
bool can_bus_aktiv(void) { return s_gesehen_us && s_jetzt - s_gesehen_us < 3000000; }
bool can_senden(const can_nachricht_t *m) { (void)m; printf("GESENDET\n"); return false; }
void sh_meldung(const char *t, bool f) { (void)t; (void)f; }
void meldungen_start(void) {}
void boxalarm_nachricht(const can_nachricht_t *m) { (void)m; }
void ambiente_nachricht(const can_nachricht_t *m) { (void)m; }
void boxalarm_verbunden(void) {} void ambiente_verbunden(void) {} void verbrauch_verbunden(void) {} void unfall_verbunden(void) {} void unfall_takt(void) {}
int mqtt_senden(const char *th, const void *dv, int n, int q, bool r)
{
    const char *d = dv; (void)q; (void)r;
    if (s_still) return 0;
    const char *w = strstr(th, "/wert/");
    if (!w) { if (s_zeigen && strstr(th, s_a[1])) printf("%s\n%.*s\n", th, n, d); return 0; }
    w += 6;
    int i = 0; while (i < s_nz && strcmp(s_zahl[i].n, w)) i++;
    if (i == s_nz && s_nz < 700) snprintf(s_zahl[s_nz++].n, 48, "%s", w);
    s_zahl[i].z++;
    for (int k = 0; k < s_na; k++) if (!strncmp(w, s_a[k], strlen(s_a[k]))) {
        time_t s = (time_t)(s_t0 + (double)(s_jetzt - 10000000) / 1e6); char b[16]; strftime(b, 16, "%H:%M:%S", localtime(&s));
        printf("%s %s = %.*s\n", b, w, n, d);
    }
    return 0;
}
int mqtt_melden(const char *th, const char *x, int q, bool m) { char t[128]; snprintf(t, sizeof t, "%s/%s", THEMA, th); return mqtt_senden(t, x, (int)strlen(x), q, m); }
void vTaskDelay(int ms)
{
    static char z[256]; static bool da; static double t; static can_nachricht_t m; static int rest = 40;
    int64_t bis = s_jetzt + (int64_t)ms * 1000;
    if (s_zeigen) { if (!rest--) longjmp(s_ende, 1); s_jetzt = bis; return; }
    for (;;) {
        while (!da) {
            char id[12], hex[40];
            if (!fgets(z, sizeof z, stdin)) { if (!rest--) longjmp(s_ende, 1); s_jetzt = bis; return; }
            if (sscanf(z, "%lf (%*[^)]) can0 %11[^#]#%39s", &t, id, hex) != 3) continue;
            if (!s_t0) s_t0 = t;
            memset(&m, 0, sizeof m);
            m.id = (uint32_t)strtoul(id, NULL, 16) | (strlen(id) == 8 ? CAN_LANG : 0);
            unsigned b; while (m.dlc < 8 && sscanf(hex + 2 * m.dlc, "%2x", &b) == 1) m.d[m.dlc++] = (uint8_t)b;
            m.t_us = 10000000 + (int64_t)((t - s_t0) * 1e6);
            da = true;
        }
        if (m.t_us > bis) { s_jetzt = bis; return; }
        if (m.t_us > s_jetzt) s_jetzt = m.t_us;
        s_gesehen_us = s_jetzt;
        werte_nachricht(&m); bap_nachricht(&m);
        da = false;
    }
}
int main(int argc, char **argv)
{
    if (argc < 2) return 2;
    FILE *f = fopen(argv[1], "rb"); if (!f) { perror(argv[1]); return 2; }
    static char c[60000]; size_t n = fread(c, 1, sizeof c, f); fclose(f);
    char fe[120]; s_na = argc - 2; s_a = argv + 2;
    s_zeigen = s_na == 2 && !strcmp(s_a[0], "anmelden");
    s_sperre = xSemaphoreCreateMutex();
    tab_zeile_t *z; int a = tab_lesen(c, n, &z, fe, sizeof fe);
    if (a < 0) { printf("TABELLE: %s\n", fe); return 1; }
    s_z = z; s_n = a;
    werte_verbunden();
    if (!setjmp(s_ende)) werte_aufgabe(NULL);
    if (s_zeigen) return 0;
    int summe = 0; for (int i = 0; i < s_nz; i++) summe += s_zahl[i].z;
    printf("MELDUNGEN %d in %.0f min\n", summe, (double)(s_jetzt - 10000000) / 6e7);
    if (s_na && !strcmp(s_a[0], "-")) for (int i = 0; i < s_nz; i++) printf("%6d %s\n", s_zahl[i].z, s_zahl[i].n);
    return 0;
}
