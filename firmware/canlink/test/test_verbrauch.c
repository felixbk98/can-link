// Prueft verbrauch_rechnen.c am PC: erst feste Faelle, dann ein Mitschnitt ueber die Standardeingabe.
// Bauen:  python -m ziglang cc -std=c11 -D_GNU_SOURCE -Wall -Wextra -O2 -o /tmp/test_verbrauch test/test_verbrauch.c main/verbrauch_rechnen.c
// Aufruf: /tmp/test_verbrauch            feste Faelle
//         zcat x.log.gz | /tmp/test_verbrauch -    Fahrten, Summen und Bordcomputer aus dem Mitschnitt
#include "../main/verbrauch_rechnen.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

static int fehler;
#define SOLL(was, ist, soll) do { long long i_ = (long long)(ist), s_ = (long long)(soll); \
    if (i_ != s_) { printf("FEHLER %s: %lld statt %lld\n", was, i_, s_); fehler++; } } while (0)

static void m107(vb_t *v, int64_t t, int k, int upm)
{
    uint64_t x = (uint64_t)(k & 0x7FFF) << 48 | (uint64_t)((upm / 3) & 0xFFF) << 24;
    uint8_t d[8]; for (int i = 0; i < 8; i++) d[i] = (uint8_t)(x >> (8 * i));
    vb_nachricht(v, t, 0x107, false, d, 8);
}
static void m0fd(vb_t *v, int64_t t, double kmh)
{
    int r = (int)(kmh * 100); uint8_t d[8] = {0, 0, 0, 0, (uint8_t)r, (uint8_t)(r >> 8), 0, 0};
    vb_nachricht(v, t, 0x0FD, false, d, 8);
}
static void m3c0(vb_t *v, int64_t t, int an) { uint8_t d[4] = {0, 0, (uint8_t)(an << 1), 0}; vb_nachricht(v, t, 0x3C0, false, d, 4); }
#define S 1000000LL

// faehrt s Sekunden mit kmh und ul je 20 ms; gibt die neue Zeit zurueck
static int64_t fahre(vb_t *v, int64_t t, int s, double kmh, int ul, int *k)
{
    for (int i = 0; i < s * 50; i++) { t += 20000; *k += ul; if (i % 50 == 0) { m3c0(v, t, 1); vb_takt(v, t); } m107(v, t, *k, 1500); m0fd(v, t, kmh); }
    return t;
}
static int64_t steht(vb_t *v, int64_t t, int s, int k, int zu)
{
    for (int i = 0; i < s * 10; i++) { t += 100000; m107(v, t, k, 0); m0fd(v, t, 0); m3c0(v, t, zu); vb_takt(v, t); }
    return t;
}

static void fest(void)
{
    vb_t v; int k = 0; int64_t t = 5 * S;
    vb_start(&v, 1000);
    t = steht(&v, t, 3, 0, 0);
    // 600 s mit 60 km/h = 10 km, 20 ul je 20 ms = 600 ml = 6,0 l/100 km, dabei viele Ueberlaeufe
    t = fahre(&v, t, 600, 60, 20, &k);
    t = steht(&v, t, 10, k, 0);
    SOLL("fahrt1 ok", v.letzte_neu, 1); SOLL("fahrt1 ul", v.letzte_ul, 600000); SOLL("gesamt", v.gesamt_ul, 601000);
    if (abs((int)v.letzte_m - 10000) > 2) { printf("FEHLER fahrt1 m %u\n", (unsigned)v.letzte_m); fehler++; }
    SOLL("je100", vb_je_100(v.letzte_ul, v.letzte_m), 60);
    // Zuendung nach 40 s wieder an: dieselbe Fahrt, Zaehler beginnt neu bei 0
    v.letzte_neu = false; t = steht(&v, t, 30, k, 0); k = 0;
    t = steht(&v, t, 1, 0, 1); t = fahre(&v, t, 60, 60, 20, &k); t = steht(&v, t, 10, k, 0);
    SOLL("weiter ul", v.letzte_ul, 660000); SOLL("weiter gesamt", v.gesamt_ul, 661000);
    // Zuendung 10 s spaeter kurz an und aus, nicht gefahren: keine zweite Meldung
    v.letzte_neu = false; t = steht(&v, t, 5, k, 1); t = steht(&v, t, 10, k, 0); SOLL("nichts neues", v.letzte_neu, 0);
    // Bus schlaeft, Zaehler faellt auf 0, neue Fahrt nach 10 min
    v.letzte_neu = false; t += 600 * S; vb_takt(&v, t); k = 0;
    t = steht(&v, t, 2, 0, 0); SOLL("schlaf zaehlt nicht", v.gesamt_ul, 661000);
    t = fahre(&v, t, 120, 30, 10, &k); t = steht(&v, t, 10, k, 0);
    SOLL("fahrt2 neu", v.letzte_neu, 1); SOLL("fahrt2 ul", v.letzte_ul, 60000);
    // Rangieren unter 500 m: keine Fahrt, Sprit zaehlt
    v.letzte_neu = false; t += 600 * S; k = 0; t = steht(&v, t, 2, 0, 0);
    uint64_t vor = v.gesamt_ul; t = fahre(&v, t, 20, 10, 10, &k); t = steht(&v, t, 10, k, 0);
    SOLL("rangieren", v.letzte_neu, 0); SOLL("rangieren sprit", v.gesamt_ul - vor, 10000); SOLL("letzte bleibt", v.letzte_ul, 60000);
    // Start-Stopp: Zuendung bleibt an, Zaehler beginnt nach dem Neustart bei 0
    t += 600 * S; k = 0; t = steht(&v, t, 2, 0, 0); vor = v.gesamt_ul;
    t = fahre(&v, t, 100, 50, 10, &k); t = steht(&v, t, 30, k, 1); k = 0; t = steht(&v, t, 1, 0, 1);
    t = fahre(&v, t, 100, 50, 10, &k); t = steht(&v, t, 10, k, 0);
    SOLL("startstopp", v.gesamt_ul - vor, 100000); SOLL("startstopp fahrt", v.letzte_ul, 100000);
    // Start-Stopp, bei dem der Zaehler weiterlaeuft
    t += 600 * S; k = 0; t = steht(&v, t, 2, 0, 0); vor = v.gesamt_ul;
    t = fahre(&v, t, 100, 50, 10, &k); t = steht(&v, t, 30, k, 1);
    t = fahre(&v, t, 100, 50, 10, &k); t = steht(&v, t, 10, k, 0);
    SOLL("startstopp weiter", v.gesamt_ul - vor, 100000);
    // Box startet mitten in der Fahrt: der erste Zaehlerstand zaehlt nicht
    vb_start(&v, 0); k = 20000; t = fahre(&v, t, 100, 50, 10, &k);
    SOLL("mitten drin", v.gesamt_ul, 49990);
    // Bus verstummt ohne "Zuendung aus": Fahrt wird trotzdem abgeschlossen
    for (int i = 0; i < 70; i++) { t += S; vb_takt(&v, t); }
    SOLL("stille", v.letzte_neu, 1);
    // Bordcomputer: kurz und lang, verlorener Folgerahmen, kein Wert
    uint8_t a[8] = {0x43, 0xD5, 0x72, 0x00, 0x00, 0xFF, 0xFF, 0x00}; vb_nachricht(&v, t, 0x17330F10, true, a, 8); SOLL("moment", v.bc_moment, 114);
    a[4] = 2; vb_nachricht(&v, t, 0x17330F10, true, a, 8); SOLL("moment stand", v.bc_moment, -2);
    a[2] = a[3] = 0xFF; vb_nachricht(&v, t, 0x17330F10, true, a, 8); SOLL("moment nichts", v.bc_moment, -1);
    uint8_t w[8] = {0x43, 0xD6, 0xFF, 0xFF, 0x00, 0xFF, 0xFF, 0x00}; vb_nachricht(&v, t, 0x17330F10, true, w, 8); SOLL("reichweite leer", v.bc_reichweite, -1);
    w[2] = 0x5E; w[3] = 1; vb_nachricht(&v, t, 0x17330F10, true, w, 8); SOLL("reichweite", v.bc_reichweite, 350);
    w[2] = w[3] = 0xFF; vb_nachricht(&v, t, 0x17330F10, true, w, 8); SOLL("reichweite gehalten", v.bc_reichweite, 350);
    w[0] = 0x33; w[2] = w[3] = 0; vb_nachricht(&v, t, 0x17330F10, true, w, 8); SOLL("reichweite null", v.bc_reichweite, 0);
    uint8_t l0[8] = {0x90, 0x12, 0x43, 0xD9, 0x76, 0, 0, 0xFF}, l1[8] = {0xD0, 0xFF, 0, 0xA7, 0x50, 0, 0, 0}, l2[8] = {0xD1, 0x9F, 0x0E, 0, 0, 0x4A, 1, 0};
    vb_nachricht(&v, t, 0x17330F10, true, l0, 8); vb_nachricht(&v, t, 0x17330F10, true, l2, 8); SOLL("lang mit luecke", v.bc_langzeit, -1);
    vb_nachricht(&v, t, 0x17330F10, true, l0, 8); vb_nachricht(&v, t, 0x17330F10, true, l1, 8); vb_nachricht(&v, t, 0x17330F10, true, l2, 8);
    SOLL("langzeit", v.bc_langzeit, 118);
    printf(fehler ? "%d FEHLER\n" : "feste Faelle in Ordnung\n", fehler);
}

static const char *uhr(double t) { static char b[4][24]; static int i; i = (i + 1) & 3; time_t s = (time_t)t; strftime(b[i], 24, "%d.%m. %H:%M:%S", localtime(&s)); return b[i]; }

int main(int argc, char **argv)
{
    (void)argv;
    if (argc < 2) { fest(); return fehler != 0; }
    vb_t v; vb_start(&v, 0);
    char z[256]; double t = 0, takt = 0; int lz = -9, ta = -9;
    while (fgets(z, sizeof z, stdin)) {
        char id[12], hex[40];
        if (sscanf(z, "%lf (%*[^)]) can0 %11[^#]#%39s", &t, id, hex) != 3) continue;
        uint8_t d[8]; int n = 0; unsigned b;
        while (n < 8 && sscanf(hex + 2 * n, "%2x", &b) == 1) d[n++] = (uint8_t)b;
        int64_t us = (int64_t)(t * 1e6);
        vb_nachricht(&v, us, (uint32_t)strtoul(id, NULL, 16), strlen(id) == 8, d, (uint8_t)n);
        if (t - takt >= 1) { takt = t; vb_takt(&v, us); }
        if (v.letzte_neu) { v.letzte_neu = false; int e = vb_je_100(v.letzte_ul, v.letzte_m);
            printf("  %s Fahrt: %.3f l, %.2f km, %d,%d l/100 km\n", uhr(t), v.letzte_ul / 1e6, v.letzte_m / 1000.0, e / 10, e % 10); }
        if (v.bc_langzeit != lz || v.bc_tanken != ta) { lz = v.bc_langzeit; ta = v.bc_tanken; printf("  %s Langzeit %.1f, ab Tanken %.1f\n", uhr(t), lz / 10.0, ta / 10.0); }
    }
    printf("  gesamt %.3f l\n", v.gesamt_ul / 1e6);
    return 0;
}
