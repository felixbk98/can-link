// Unfall aus der Botschaft des Airbag-Steuergeraets lesen (Airbag_01, 040, alle 50 ms bei Zuendung an). Reine Rechenlogik.
#pragma once
#include <stdint.h>
#include <stdbool.h>
#include <stddef.h>

#define UF_FOLGE 3              // so viele gueltige Botschaften hintereinander braucht jeder Wechsel (0,15 s)

typedef struct {
    uint8_t folge_unfall, folge_null;
    uint8_t zaehler;            // Botschaftszaehler der letzten gueltigen Botschaft, 0xFF = keine
    uint8_t art;                // Byte 2 der laufenden Folge: Bit 0 Front, 1 Heck, 2 Fahrerseite, 3 Beifahrerseite, 4 Ueberschlag, 5-7 Schwere
    int64_t zuletzt_us;
} uf_t;

typedef enum { UF_NICHTS, UF_KEIN_UNFALL, UF_UNFALL } uf_erg_t;

uint8_t  uf_pruefsumme(const uint8_t *d);                                   // ueber Byte 1-7
uf_erg_t uf_nachricht(uf_t *u, int64_t t_us, const uint8_t *d, int dlc);    // UF_NICHTS = noch nichts Sicheres
uint8_t  uf_dazu(uint8_t alt, uint8_t neu);                                 // Arten vereinen, hoechste Schwere behalten
int      uf_schwere(uint8_t art);                                           // 0 = keine Angabe, sonst 1-3
void     uf_text(uint8_t art, int kmh, char *z, size_t n);                  // "Front + Fahrerseite, Schwere 2 von 3, davor 52 km/h"
