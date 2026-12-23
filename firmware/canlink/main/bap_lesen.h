// BAP lesen: ein Rahmen der Kennung 1733LL10 -> gedachte Nachricht (Funktion und Daten) fuer die Tabelle.
// Reine Rechenlogik ohne ESP-Teile, damit sie sich am PC an den Mitschnitten pruefen laesst (test/test_werte.c).
//
// Einzelrahmen kommen unveraendert durch. Dazu zwei Sonderfaelle (auswertung/funde.md):
//   LSG 21 (Verkehrszeichen), Funktion 10: langer Rahmen, das Tempolimit steht schon im ersten Teil.
//          Daten: Byte 0 = km/h, 0 = kein Tempolimit
//   LSG 12 (Service): 10/12 Restkilometer, 11/13 Resttage, je zwei Faelligkeiten. Weitergegeben wird unter 10 und 11
//          die fruehere von beiden als 16 Bit mit Vorzeichen (Kilometer in Hundertern), 0x8000 = unbekannt
#pragma once
#include <stdint.h>
#include <stdbool.h>

#define BL_LSG_SERVICE 0x12
#define BL_LSG_ZEICHEN 0x21

typedef struct { bool hat[4]; int16_t w[4]; } bl_service_t;

// Rueckgabe: false = nichts fuer die Tabelle. daten braucht 6 Byte Platz.
bool bl_lesen(bl_service_t *s, int lsg, const uint8_t *d, uint8_t dlc, int *fct, uint8_t *daten, uint8_t *n);
