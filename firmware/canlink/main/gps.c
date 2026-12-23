// Umrechnung der Antwort auf AT+CGPSINFO. Reine Rechenlogik (auch am PC pruefbar).
//   +CGPSINFO: 5230.000000,N,01324.000000,E,010126,120000.0,100.0,0.0,
//   Felder: Breite ddmm.mmmmmm, N/S, Laenge dddmm.mmmmmm, E/W, Datum TTMMJJ, Zeit hhmmss.s (UTC),
//           Hoehe m, Tempo in Knoten, Kurs in Grad. Ohne Fix sind die Felder leer.
#include "canlink.h"
#include <string.h>
#include <stdlib.h>
#include <stdio.h>

gps_t g_gps;

static double grad(const char *s, int gradstellen)
{
    // "5230.000000" -> 52 Grad + 30.000000 Minuten
    char g[4] = {0};
    memcpy(g, s, (size_t)gradstellen);
    return atof(g) + atof(s + gradstellen) / 60.0;
}

bool gps_lesen(const char *text, gps_t *g)
{
    memset(g, 0, sizeof *g);
    const char *p = strstr(text, "+CGPSINFO:");
    if (!p) return false;
    p += 10;
    while (*p == ' ') p++;
    // bis zum Zeilenende kopieren und an Kommas trennen (leere Felder bleiben erhalten)
    char zeile[160];
    size_t n = 0;
    while (p[n] && p[n] != '\r' && p[n] != '\n' && n < sizeof zeile - 1) n++;
    memcpy(zeile, p, n);
    zeile[n] = 0;
    char *f[9] = {0};
    int k = 0;
    char *a = zeile;
    for (char *c = zeile; ; c++) {
        if (*c == ',' || *c == 0) {
            bool ende = (*c == 0);
            *c = 0;
            if (k < 9) f[k] = a;
            k++;
            a = c + 1;
            if (ende) break;
        }
    }
    if (k < 8) return true;                         // Antwort da, aber kein Fix
    for (int i = 0; i < 6; i++) if (!f[i] || !*f[i]) return true;
    if (strlen(f[0]) < 4 || strlen(f[2]) < 5 || strlen(f[4]) != 6 || strlen(f[5]) < 6) return true;
    g->breite = grad(f[0], 2);
    if (f[1][0] == 'S') g->breite = -g->breite;
    g->laenge = grad(f[2], 3);
    if (f[3][0] == 'W') g->laenge = -g->laenge;
    g->hoehe_m = (f[6] && *f[6]) ? atof(f[6]) : 0;
    g->kmh = (f[7] && *f[7]) ? atof(f[7]) * 1.852 : 0;
    g->kurs = (k > 8 && f[8] && *f[8]) ? atof(f[8]) : 0;
    snprintf(g->zeit, sizeof g->zeit, "20%.2s-%.2s-%.2sT%.2s:%.2s:%.2sZ",
             f[4] + 4, f[4] + 2, f[4], f[5], f[5] + 2, f[5] + 4);
    g->fix = true;
    return true;
}
