#include "unfall_lesen.h"
#include <stdio.h>

// CRC-8 (Polynom 2F, Start FF, Ende invertiert) ueber Byte 1-7 und die Kennzahl 40 der Botschaft
uint8_t uf_pruefsumme(const uint8_t *d)
{
    uint8_t c = 0xFF;
    for (int i = 1; i <= 8; i++) {
        c ^= i < 8 ? d[i] : 0x40;
        for (int k = 0; k < 8; k++) c = (uint8_t)((c & 0x80) ? (c << 1) ^ 0x2F : c << 1);
    }
    return (uint8_t)~c;
}

uf_erg_t uf_nachricht(uf_t *u, int64_t t_us, const uint8_t *d, int dlc)
{
    bool ok = dlc == 8 && uf_pruefsumme(d) == d[0];
    // Byte 3 Bit 4 Diagnose, Bit 5 Stellgliedtest: Dann stellt ein Tester die Signale, das ist kein Unfall
    if (!ok || (d[3] & 0x30)) { u->folge_unfall = u->folge_null = 0; u->zaehler = 0xFF; return UF_NICHTS; }
    uint8_t z = d[1] & 0x0F;
    bool frisch = u->zuletzt_us && t_us - u->zuletzt_us < 500000;
    if (frisch && z == u->zaehler) return UF_NICHTS;                        // dieselbe Botschaft noch einmal
    if (!frisch) u->folge_unfall = u->folge_null = 0;
    u->zuletzt_us = t_us;
    u->zaehler = z;
    if (d[2]) {
        u->folge_null = 0;
        u->art = u->folge_unfall ? uf_dazu(u->art, d[2]) : d[2];
        if (u->folge_unfall < UF_FOLGE) u->folge_unfall++;
        return u->folge_unfall >= UF_FOLGE ? UF_UNFALL : UF_NICHTS;
    }
    u->folge_unfall = 0;
    if (u->folge_null < UF_FOLGE) u->folge_null++;
    return u->folge_null >= UF_FOLGE ? UF_KEIN_UNFALL : UF_NICHTS;
}

int uf_schwere(uint8_t art)
{
    // Klartext aus vw_mlb.dbc: 1 = Stufe 1, 2 und 3 = Stufe 2, 4, 5 und 7 = Stufe 3
    static const uint8_t s[8] = {0, 1, 2, 2, 3, 3, 3, 3};
    return s[art >> 5];
}

uint8_t uf_dazu(uint8_t alt, uint8_t neu)
{
    uint8_t h = uf_schwere(neu) > uf_schwere(alt) ? neu : alt;
    return (uint8_t)((h & 0xE0) | ((alt | neu) & 0x1F));
}

void uf_text(uint8_t art, int kmh, char *z, size_t n)
{
    static const char *const o[5] = {"Front", "Heck", "Fahrerseite", "Beifahrerseite", "Überschlag"};
    size_t k = 0;
    z[0] = 0;
    for (int i = 0; i < 5; i++)
        if ((art >> i & 1) && k < n) k += (size_t)snprintf(z + k, n - k, "%s%s", k ? " + " : "", o[i]);
    if (!k) k += (size_t)snprintf(z, n, "Richtung unbekannt");
    if (uf_schwere(art) && k < n) k += (size_t)snprintf(z + k, n - k, ", Schwere %d von 3", uf_schwere(art));
    if (kmh >= 0 && k < n) snprintf(z + k, n - k, ", davor %d km/h", kmh);
}
