#include "verbrauch_rechnen.h"
#include <string.h>

void vb_start(vb_t *v, uint64_t gesamt_ul)
{
    memset(v, 0, sizeof *v);
    v->gesamt_ul = gesamt_ul;
    v->zuendung = -1;
    v->bc_moment = v->bc_langzeit = v->bc_tanken = v->bc_reichweite = -1;
}

uint32_t vb_weg_m(uint64_t weg) { return (uint32_t)(weg / 360000000ULL); }   // 0,01 km/h = 1/360 m/s

int vb_je_100(uint64_t ul, uint32_t meter)
{
    if (meter < 100) return -1;
    return (int)((ul + meter / 2) / meter);         // ul/m = 0,1 l/100 km
}

static uint64_t bits(const uint8_t *d, uint8_t dlc)
{
    uint64_t x = 0;
    for (int i = 0; i < dlc && i < 8; i++) x |= (uint64_t)d[i] << (8 * i);
    return x;
}

static void dazu(vb_t *v, uint32_t ul)
{
    v->gesamt_ul += ul;
    if (v->fahrt && !v->abgeschlossen) v->fahrt_ul += ul;
}

static void motor(vb_t *v, int64_t t, uint64_t x)
{
    uint16_t k = (uint16_t)((x >> 48) & 0x7FFF);
    bool laeuft = ((x >> 24) & 0xFFF) != 0;
    if (v->hat) {
        int64_t dt = t - v->zaehler_us;
        // Hoechstens moeglich: 25 ml/s (90 l/h, mehr als der Motor schafft) und etwas Spiel, damit ein Neubeginn bei 0
        // nicht als Ueberlauf gilt. Ueber 1 s Luecke laesst sich beides nicht mehr sicher trennen.
        uint32_t grenze = 1000 + (uint32_t)((dt > 1000000 ? 1000000 : dt) / 40);
        uint32_t schritt = (uint32_t)(k - v->zaehler) & 0x7FFF;
        if (k >= v->zaehler) {
            if (schritt <= grenze || (dt > 1000000 && (laeuft || v->motor))) dazu(v, schritt);
        } else if (laeuft && v->motor && schritt <= grenze) {
            dazu(v, schritt);                       // Ueberlauf bei 32768
        } else if (k <= grenze) {
            dazu(v, k);                             // Zaehler hat neu bei 0 begonnen
        }
    }
    v->hat = true;
    v->zaehler = k;
    v->zaehler_us = t;
    v->motor = laeuft;
}

static void tempo(vb_t *v, int64_t t, uint64_t x)
{
    uint32_t roh = (uint32_t)((x >> 32) & 0xFFFF);
    int64_t dt = t - v->tempo_us;
    v->tempo_us = t;
    if (roh > 40000 || dt <= 0 || dt > 2000000) return;    // Kennwerte und Luecken
    if (v->fahrt && !v->abgeschlossen) v->fahrt_weg += (uint64_t)roh * (uint64_t)dt;
}

static void zuendung(vb_t *v, int64_t t, bool an)
{
    if (an) {
        if (!v->fahrt || (v->aus_us && t - v->aus_us > VB_PAUSE_US)) {
            v->fahrt = true;
            v->fahrt_ul = v->fahrt_weg = 0;
            v->fahrt_gemeldet = false;
        }
        v->aus_us = 0;
        v->abgeschlossen = false;
    } else if (v->zuendung == 1) {
        v->aus_us = t ? t : 1;
    }
    v->zuendung = an;
}

void vb_takt(vb_t *v, int64_t t)
{
    // Bus eingeschlafen, ohne dass "Zuendung aus" ankam: nach 60 s Stille gilt die Zuendung als aus
    if (v->fahrt && !v->aus_us && v->zuendung == 1 && v->zaehler_us && t - v->zaehler_us > 60000000 && t - v->tempo_us > 60000000)
        zuendung(v, t, false);
    if (!v->fahrt || !v->aus_us || v->abgeschlossen || t - v->aus_us < VB_NACHLAUF_US) return;
    v->abgeschlossen = true;
    uint32_t m = vb_weg_m(v->fahrt_weg);
    if (m < VB_MIN_WEG_M) return;
    // Zuendung nach der Fahrt nur kurz an und wieder aus: nichts Neues
    if (v->letzte_ok && v->fahrt_gemeldet && m == v->letzte_m && v->fahrt_ul == v->letzte_ul) return;
    v->letzte_ul = (uint32_t)v->fahrt_ul;
    v->letzte_m = m;
    v->letzte_ok = v->letzte_neu = v->fahrt_gemeldet = true;
}

static void bordcomputer(vb_t *v, int64_t t, int fct, const uint8_t *d, int n)
{
    if (n < 3) return;
    int w = d[0] | d[1] << 8;
    bool gueltig = w != 0xFFFF;
    if (fct == 0x15) {
        v->bc_moment = !gueltig ? -1 : d[2] == 0x00 ? w : d[2] == 0x02 ? -2 : -1;
        v->bc_moment_us = t;
    } else if (fct == 0x16) {
        if (d[2] == 0x00 && w <= 3000) v->bc_reichweite = w;    // FFFF und Kennwerte: letzten Wert halten
    } else if (gueltig && d[2] == 0x00 && w > 0) {
        if (fct == 0x19) v->bc_langzeit = w;
        else if (fct == 0x1A) v->bc_tanken = w;
    }
}

// Ein Rahmen der Kennung 17330F10. Kurz: 2 Byte Kopf + bis 6 Byte. Lang: 8x LL Kopf Kopf + 4 Byte, dann Cx + 7 Byte
// (Kanal in Bit 4-5, Nummer in Bit 0-3).
static void bap(vb_t *v, int64_t t, const uint8_t *d, uint8_t dlc)
{
    if (dlc < 3) return;
    int k = (d[0] >> 4) & 3;
    if ((d[0] & 0xC0) == 0xC0) {
        if (!v->lang[k].soll) return;
        if ((d[0] & 0x0F) != v->lang[k].folge) { v->lang[k].soll = 0; return; }     // Rahmen verloren
        v->lang[k].folge = (uint8_t)((v->lang[k].folge + 1) & 0x0F);
        for (int i = 1; i < dlc && v->lang[k].ist < v->lang[k].soll; i++) v->lang[k].d[v->lang[k].ist++] = d[i];
        if (v->lang[k].ist < v->lang[k].soll) return;
        bordcomputer(v, t, v->lang[k].fct, v->lang[k].d, v->lang[k].soll);
        v->lang[k].soll = 0;
        return;
    }
    const uint8_t *kopf = (d[0] & 0x80) ? d + 2 : d;
    if (dlc < 4 && (d[0] & 0x80)) return;
    int op = (kopf[0] >> 4) & 7, lsg = ((kopf[0] & 0x0F) << 2) | (kopf[1] >> 6), fct = kopf[1] & 0x3F;
    bool gut = lsg == 0x0F && (op == 3 || op == 4);
    if (!(d[0] & 0x80)) {
        if (gut) bordcomputer(v, t, fct, d + 2, dlc - 2);
        return;
    }
    unsigned laenge = (unsigned)(d[0] & 0x0F) << 8 | d[1];
    v->lang[k].soll = 0;
    if (!gut || laenge > sizeof v->lang[k].d || laenge <= 4) return;                // z. B. die Gesamtliste (Funktion 01)
    v->lang[k].soll = (uint8_t)laenge;
    v->lang[k].fct = (uint8_t)fct;
    v->lang[k].folge = 0;
    v->lang[k].ist = 0;
    for (int i = 4; i < dlc; i++) v->lang[k].d[v->lang[k].ist++] = d[i];
}

void vb_nachricht(vb_t *v, int64_t t, uint32_t id, bool lang, const uint8_t *d, uint8_t dlc)
{
    if (lang) {
        if (id == 0x17330F10) bap(v, t, d, dlc);
        return;
    }
    if (id == 0x107 && dlc >= 8) motor(v, t, bits(d, dlc));
    else if (id == 0x0FD && dlc >= 6) tempo(v, t, bits(d, dlc));
    else if (id == 0x3C0 && dlc >= 3) zuendung(v, t, (d[2] >> 1) & 1);
}
