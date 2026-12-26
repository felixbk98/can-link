#include "tabelle.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ctype.h>

static void fehler_setzen(char *f, size_t fn, int zeile, const char *grund)
{
    if (f && fn) snprintf(f, fn, "Zeile %d: %s", zeile, grund);
}

static bool name_ok(const char *s)
{
    if (!*s) return false;
    for (; *s; s++)
        if (!((*s >= 'a' && *s <= 'z') || (*s >= '0' && *s <= '9') || *s == '_')) return false;
    return true;
}

// Kopiert ein Feld und entfernt Leerzeichen an den Raendern. false, wenn es nicht passt.
static bool feld(const char *von, size_t n, char *nach, size_t platz)
{
    while (n && (*von == ' ' || *von == '\t')) { von++; n--; }
    while (n && (von[n - 1] == ' ' || von[n - 1] == '\t' || von[n - 1] == '\r')) n--;
    if (n >= platz) return false;
    memcpy(nach, von, n);
    nach[n] = 0;
    return true;
}

static bool zahl_u(const char *s, int basis, unsigned long max, unsigned long *aus)
{
    if (!*s) return false;
    char *ende;
    unsigned long v = strtoul(s, &ende, basis);
    if (*ende || v > max) return false;
    *aus = v;
    return true;
}

static bool zahl_d(const char *s, double *aus)
{
    if (!*s) return false;
    char *ende;
    double v = strtod(s, &ende);
    if (*ende) return false;
    *aus = v;
    return true;
}

static int vergleich(const void *a, const void *b)
{
    const tab_zeile_t *x = a, *y = b;
    if (x->id != y->id) return x->id < y->id ? -1 : 1;
    return strcmp(x->name, y->name);
}

static int vergleich_name(const void *a, const void *b)
{
    return strcmp((*(const tab_zeile_t *const *)a)->name, (*(const tab_zeile_t *const *)b)->name);
}

// Prueft, ob Startbit und Laenge in 8 Byte passen.
static bool lage_ok(const tab_zeile_t *z)
{
    if (z->laenge < 1 || z->laenge > 64 || z->start > 63) return false;
    if (!z->be) return (unsigned)z->start + z->laenge <= 64;
    int byte = z->start / 8, bit = z->start % 8;
    for (int i = 0; i < z->laenge; i++) {
        if (byte > 7) return false;
        if (bit == 0) { byte++; bit = 7; } else bit--;
    }
    return true;
}

// Prueft "R=T/R=T": R Dezimalzahl, T 1..24 Byte ohne '/', '=', ',', ';'
static bool texte_ok(const char *s)
{
    if (!*s) return false;
    while (*s) {
        const char *a = s;
        while (*s >= '0' && *s <= '9') s++;
        if (s == a || s - a > 5 || *s != '=') return false;
        a = ++s;
        while (*s && *s != '/' && *s != '=') s++;
        if (s == a || s - a > 24 || *s == '=') return false;
        if (*s == '/') { s++; if (!*s) return false; }
    }
    return true;
}

int tab_lesen(const char *text, size_t n, tab_zeile_t **zeilen, char *fehler, size_t fn)
{
    *zeilen = NULL;
    // Platz nach der Zahl der Textzeilen bemessen (hoechstens TAB_MAX_ZEILEN)
    size_t platz = 1;
    for (size_t i = 0; i < n; i++) if (text[i] == '\n') platz++;
    if (platz > TAB_MAX_ZEILEN) platz = TAB_MAX_ZEILEN;
    tab_zeile_t *z = calloc(platz, sizeof(tab_zeile_t));
    if (!z) { fehler_setzen(fehler, fn, 0, "kein Speicher"); return -1; }
    int anzahl = 0, nr = 0;
    size_t pos = 0;
    while (pos < n) {
        size_t ende = pos;
        while (ende < n && text[ende] != '\n') ende++;
        const char *l = text + pos;
        size_t ln = ende - pos;
        pos = ende + 1;
        nr++;
        // Leerzeilen und Kommentare
        size_t i = 0;
        while (i < ln && (l[i] == ' ' || l[i] == '\t' || l[i] == '\r')) i++;
        if (i == ln || l[i] == '#') continue;
        if ((size_t)anzahl >= platz) { fehler_setzen(fehler, fn, nr, "zu viele Zeilen"); goto schlecht; }
        // Felder trennen
        const char *f[14]; size_t fl[14]; int k = 0;
        size_t a = 0;
        for (size_t j = 0; j <= ln; j++) {
            if (j == ln || l[j] == ';') {
                if (k < 14) { f[k] = l + a; fl[k] = j - a; }
                k++;
                a = j + 1;
            }
        }
        if (k != 13 && k != 14) { fehler_setzen(fehler, fn, nr, "braucht 13 oder 14 Felder"); goto schlecht; }
        tab_zeile_t *t = &z[anzahl];
        memset(t, 0, sizeof *t);
        t->stellen = -1;
        char tmp[32];
        unsigned long u;
        if (!feld(f[0], fl[0], t->name, sizeof t->name) || !name_ok(t->name)) { fehler_setzen(fehler, fn, nr, "Name ungueltig"); goto schlecht; }
        if (!feld(f[1], fl[1], tmp, sizeof tmp) || !zahl_u(tmp, 16, 0x1FFFFFFFul, &u)) { fehler_setzen(fehler, fn, nr, "Kennung ungueltig"); goto schlecht; }
        size_t stellen = strlen(tmp);
        if (stellen == 8) t->id = (uint32_t)u | TAB_LANG;
        else if (stellen <= 3 && u <= 0x7FF) t->id = (uint32_t)u;
        else { fehler_setzen(fehler, fn, nr, "Kennung braucht 3 oder 8 Stellen"); goto schlecht; }
        if (!feld(f[2], fl[2], tmp, sizeof tmp) || !zahl_u(tmp, 10, 63, &u)) { fehler_setzen(fehler, fn, nr, "Startbit ungueltig"); goto schlecht; }
        t->start = (uint8_t)u;
        if (!feld(f[3], fl[3], tmp, sizeof tmp) || !zahl_u(tmp, 10, 64, &u) || u < 1) { fehler_setzen(fehler, fn, nr, "Laenge ungueltig"); goto schlecht; }
        t->laenge = (uint8_t)u;
        if (!feld(f[4], fl[4], tmp, sizeof tmp)) { fehler_setzen(fehler, fn, nr, "Folge ungueltig"); goto schlecht; }
        if (!strcmp(tmp, "le")) t->be = false; else if (!strcmp(tmp, "be")) t->be = true;
        else { fehler_setzen(fehler, fn, nr, "Folge muss le oder be sein"); goto schlecht; }
        if (!feld(f[5], fl[5], tmp, sizeof tmp)) { fehler_setzen(fehler, fn, nr, "Vorzeichen ungueltig"); goto schlecht; }
        if (!strcmp(tmp, "u")) t->vorzeichen = false; else if (!strcmp(tmp, "s")) t->vorzeichen = true;
        else { fehler_setzen(fehler, fn, nr, "Vorzeichen muss u oder s sein"); goto schlecht; }
        if (!feld(f[6], fl[6], tmp, sizeof tmp) || !zahl_d(tmp, &t->faktor)) { fehler_setzen(fehler, fn, nr, "Faktor ungueltig"); goto schlecht; }
        if (!feld(f[7], fl[7], tmp, sizeof tmp) || !zahl_d(tmp, &t->versatz)) { fehler_setzen(fehler, fn, nr, "Versatz ungueltig"); goto schlecht; }
        if (!feld(f[8], fl[8], t->einheit, sizeof t->einheit)) { fehler_setzen(fehler, fn, nr, "Einheit zu lang"); goto schlecht; }
        if (!feld(f[9], fl[9], tmp, sizeof tmp) || (strcmp(tmp, "s") && strcmp(tmp, "b") && strcmp(tmp, "i"))) { fehler_setzen(fehler, fn, nr, "Art muss s, b oder i sein"); goto schlecht; }
        t->art = tmp[0];
        if (!feld(f[10], fl[10], t->klasse, sizeof t->klasse)) { fehler_setzen(fehler, fn, nr, "Klasse zu lang"); goto schlecht; }
        if (!feld(f[11], fl[11], tmp, sizeof tmp) || !zahl_u(tmp, 10, 65535, &u)) { fehler_setzen(fehler, fn, nr, "Abstand ungueltig"); goto schlecht; }
        t->abstand_s = (uint16_t)u;
        if (!feld(f[12], fl[12], t->titel, sizeof t->titel)) { fehler_setzen(fehler, fn, nr, "Titel zu lang"); goto schlecht; }
        if (k == 14) {
            char o[280];
            if (!feld(f[13], fl[13], o, sizeof o)) { fehler_setzen(fehler, fn, nr, "Optionen zu lang"); goto schlecht; }
            char *rest = NULL;
            for (char *w = strtok_r(o, ",", &rest); w; w = strtok_r(NULL, ",", &rest)) {
                if (!strcmp(w, "l")) t->live = true;
                else if (w[0] == 'e' && zahl_u(w + 1, 10, 255, &u)) t->einschwing_s = (uint8_t)u;
                else if (w[0] == 't' && t->art == 's' && texte_ok(w + 1) && strlen(w + 1) < sizeof t->texte) strcpy(t->texte, w + 1);
                else if (!strcmp(w, "n") && t->art == 'b') t->umdrehen = true;
                else if (!strcmp(w, "h")) t->halte_null = true;
                else if (!strcmp(w, "k") && t->art == 'b' && t->laenge == 1) t->kurz = true;
                else if (w[0] == 'm' && t->laenge == 1 && zahl_u(w + 1, 10, 255, &u) && u > 0) t->motor_s = (uint8_t)u;
                else if (!strcmp(w, "d")) t->diagnose = true;
                else if (w[0] == 'x' && zahl_u(w + 1, 10, 0xFFFFFFFFul, &u)) { t->hat_ungueltig = true; t->ungueltig = u; }
                else if (w[0] == 'z' && zahl_u(w + 1, 10, 0xFFFFFFFFul, &u)) { t->hat_ruhe = true; t->ruhe = u; }
                else if (w[0] == 'u' && t->art == 's' && zahl_u(w + 1, 10, 0xFFFFFFFFul, &u)) { t->hat_leer = true; t->leer = u; }
                else if (w[0] == 'g' && t->art == 's' && zahl_u(w + 1, 10, 255, &u) && u > 0) t->spitze = (uint8_t)u;
                else if (w[0] == 'p' && zahl_u(w + 1, 10, 6, &u)) t->stellen = (int8_t)u;
                else if (!strcmp(w, "c") && t->art == 's') t->zaehler = true;
                else if (w[0] == 'v' && t->art == 's' && t->laenge < 64 && zahl_u(w + 1, 10, 63, &u)) { t->hat_vz = true; t->vz_bit = (uint8_t)u; }
                else if (w[0]) { fehler_setzen(fehler, fn, nr, "Option unbekannt (l, eN, tR=T/..., n, h, k, mN, d, pN, xR, zR, uR, gN, c, vB)"); goto schlecht; }
            }
        }
        if (!lage_ok(t)) { fehler_setzen(fehler, fn, nr, "Bits passen nicht in 8 Byte"); goto schlecht; }
        anzahl++;
    }
    // Namen muessen eindeutig sein
    if (anzahl > 1) {
        const tab_zeile_t **p = malloc(sizeof(*p) * (size_t)anzahl);
        if (!p) { fehler_setzen(fehler, fn, 0, "kein Speicher"); goto schlecht; }
        for (int i = 0; i < anzahl; i++) p[i] = &z[i];
        qsort(p, (size_t)anzahl, sizeof(*p), vergleich_name);
        for (int i = 1; i < anzahl; i++) {
            if (!strcmp(p[i]->name, p[i - 1]->name)) {
                if (fehler && fn) snprintf(fehler, fn, "Name doppelt: %s", p[i]->name);
                free(p);
                goto schlecht;
            }
        }
        free(p);
    }
    qsort(z, (size_t)anzahl, sizeof(tab_zeile_t), vergleich);
    *zeilen = z;
    return anzahl;
schlecht:
    free(z);
    return -1;
}

int tab_erste(const tab_zeile_t *z, int anzahl, uint32_t id)
{
    int lo = 0, hi = anzahl;        // untere Schranke
    while (lo < hi) {
        int m = lo + (hi - lo) / 2;
        if (z[m].id < id) lo = m + 1; else hi = m;
    }
    return (lo < anzahl && z[lo].id == id) ? lo : -1;
}

bool tab_roh(const tab_zeile_t *z, const uint8_t *d, uint8_t dlc, uint64_t *roh)
{
    if (dlc > 8) dlc = 8;
    uint64_t v = 0;
    if (!z->be) {
        if ((unsigned)z->start + z->laenge > (unsigned)dlc * 8u) return false;
        uint64_t alle = 0;
        for (int i = 0; i < dlc; i++) alle |= (uint64_t)d[i] << (8 * i);
        v = alle >> z->start;
        if (z->laenge < 64) v &= (1ull << z->laenge) - 1;
    } else {
        int byte = z->start / 8, bit = z->start % 8;
        for (int i = 0; i < z->laenge; i++) {
            if (byte >= dlc) return false;
            v = (v << 1) | ((d[byte] >> bit) & 1u);
            if (bit == 0) { byte++; bit = 7; } else bit--;
        }
    }
    if (z->hat_vz) {
        if ((unsigned)z->vz_bit >= (unsigned)dlc * 8u) return false;
        if (v && ((d[z->vz_bit / 8] >> (z->vz_bit % 8)) & 1u)) v |= TAB_MINUS;
    }
    *roh = v;
    return true;
}

double tab_wert(const tab_zeile_t *z, uint64_t roh)
{
    double x;
    bool minus = z->hat_vz && (roh & TAB_MINUS);
    if (z->hat_vz) roh &= ~TAB_MINUS;
    if (z->vorzeichen && z->laenge < 64 && (roh >> (z->laenge - 1)) & 1u) {
        int64_t s = (int64_t)(roh | ~((1ull << z->laenge) - 1));
        x = (double)s;
    } else if (z->vorzeichen) {
        x = (double)(int64_t)roh;
    } else {
        x = (double)roh;
    }
    if (minus) x = -x;
    x = x * z->faktor + z->versatz;
    return x == 0 ? 0 : x;   // nie "-0" melden
}

int32_t tab_zehntel(const tab_zeile_t *z, uint64_t roh)
{
    double x = tab_wert(z, roh) * 10;
    int32_t i = (int32_t)(x < 0 ? x - 0.5 : x + 0.5);
    return i < z->spitze && i > -(int32_t)z->spitze ? 0 : i;
}

uint64_t tab_spitze(tab_zeile_t *z, uint64_t roh)
{
    double a = tab_wert(z, roh), b = z->sp_da ? tab_wert(z, z->sp_roh) : 0;
    if (!z->sp_da || (a < 0 ? -a : a) > (b < 0 ? -b : b)) { z->sp_roh = roh; z->sp_da = true; }
    return z->sp_roh;
}

void tab_text(const tab_zeile_t *z, uint64_t roh, char *buf, size_t n)
{
    if (z->hat_leer && roh == z->leer) { snprintf(buf, n, "None"); return; }
    if (z->spitze) {
        int32_t i = tab_zehntel(z, roh), b = i < 0 ? -i : i;
        snprintf(buf, n, "%s%ld.%ld", i < 0 ? "-" : "", (long)(b / 10), (long)(b % 10));
        return;
    }
    if (z->art == 'b') { snprintf(buf, n, "%s", (roh != 0) != z->umdrehen ? "ON" : "OFF"); return; }
    for (const char *p = z->texte; *p; ) {      // "R=T/R=T": passenden Text suchen
        char *e;
        unsigned long r = strtoul(p, &e, 10);
        const char *t = e + 1, *ende = strchr(t, '/');
        size_t tl = ende ? (size_t)(ende - t) : strlen(t);
        if (r == roh) { snprintf(buf, n, "%.*s", (int)tl, t); return; }
        p = ende ? ende + 1 : t + tl;
    }
    snprintf(buf, n, "%.10g", tab_wert(z, roh));
}

uint32_t tab_crc32(const void *daten, size_t n)
{
    const uint8_t *p = daten;
    uint32_t c = 0xFFFFFFFFu;
    for (size_t i = 0; i < n; i++) {
        c ^= p[i];
        for (int k = 0; k < 8; k++) c = (c >> 1) ^ (0xEDB88320u & (0u - (c & 1u)));
    }
    return ~c;
}
