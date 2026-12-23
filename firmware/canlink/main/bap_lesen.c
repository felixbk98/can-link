#include "bap_lesen.h"
#include <string.h>

#define UNBEKANNT ((int16_t)0x8000)

bool bl_lesen(bl_service_t *s, int lsg, const uint8_t *d, uint8_t dlc, int *fct, uint8_t *daten, uint8_t *n)
{
    if (dlc < 2 || dlc > 8) return false;
    const uint8_t *k = d;
    uint8_t rest = (uint8_t)(dlc - 2);
    bool lang = (d[0] & 0x80) != 0;
    if (lang) {
        if (lsg != BL_LSG_ZEICHEN || (d[0] & 0x40) || dlc < 6) return false;    // nur der erste Teil
        k = d + 2;
        rest = (uint8_t)(dlc - 4);
    }
    int op = (k[0] >> 4) & 0x07;
    if (op != 3 && op != 4) return false;
    if ((((k[0] & 0x0F) << 2) | (k[1] >> 6)) != lsg) return false;
    *fct = k[1] & 0x3F;
    const uint8_t *w = k + 2;
    if (lsg == BL_LSG_ZEICHEN) {
        if (!lang || *fct != 0x10) return false;
        // Byte 0 = 01: Tempolimit in Byte 1; alles andere (gesehen: 0D 00) = keins
        daten[0] = w[0] == 0x01 && w[1] >= 5 && w[1] <= 200 ? w[1] : 0;
        *n = 1;
        return true;
    }
    if (lsg == BL_LSG_SERVICE) {
        if (*fct < 0x10 || *fct > 0x13 || rest < 3) return false;
        int i = *fct - 0x10;
        // Byte 0 = Einheit: 20 = 100 km, 02 = Tage. Andere Einheiten kennen wir nicht.
        bool gut = w[0] == ((i & 1) ? 0x02 : 0x20) && !(w[1] == 0xFF && w[2] == 0xFF);
        s->hat[i] = true;
        s->w[i] = gut ? (int16_t)(w[1] | w[2] << 8) : UNBEKANNT;
        int j = i ^ 2;                              // dieselbe Groesse der anderen Faelligkeit
        if (!s->hat[j]) return false;               // erst melden, wenn beide da sind
        int16_t a = s->w[i], b = s->w[j], m = a == UNBEKANNT ? b : b == UNBEKANNT ? a : a < b ? a : b;
        *fct = 0x10 | (i & 1);
        daten[0] = (uint8_t)m;
        daten[1] = (uint8_t)((uint16_t)m >> 8);
        *n = 2;
        return true;
    }
    memcpy(daten, w, rest);
    *n = rest;
    return true;
}
