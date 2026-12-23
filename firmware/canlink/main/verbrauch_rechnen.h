// Verbrauch: reine Rechenlogik ohne ESP-Teile, damit sie sich am PC an den Mitschnitten pruefen laesst (test/).
// Quellen (auswertung/funde.md):
//   107 Bit 48, 15 Bit: Verbrauchszaehler des Motors in Mikrolitern, faengt bei jedem Motorstart bei 0 an
//   0FD Bit 32, 16 Bit: Tempo in 0,01 km/h (Weg = Summe ueber die Zeit)
//   3C0 Bit 17: Zuendung an
//   17330F10 (BAP LSG 0F): Bordcomputer, Funktion 15 momentan, 16 Restreichweite, 19 Langzeit, 1A ab Tanken
#pragma once
#include <stdint.h>
#include <stdbool.h>

#define VB_PAUSE_US     120000000LL     // Zuendung kuerzer aus als das: dieselbe Fahrt
#define VB_NACHLAUF_US  5000000LL       // so lange nach "Zuendung aus" wird die Fahrt abgeschlossen (Motor laeuft gut 1 s nach)
#define VB_MIN_WEG_M    500             // kuerzere Fahrten werden nicht als "letzte Fahrt" gemeldet

typedef struct {
    // Zaehler des Motors
    bool     hat;
    uint16_t zaehler;
    int64_t  zaehler_us;
    bool     motor;             // Drehzahl > 0
    uint64_t gesamt_ul;         // Summe seit jeher (aus dem NVS vorbelegt)
    // Weg: Summe aus Tempo (0,01 km/h) mal Mikrosekunden
    int64_t  tempo_us;
    // laufende Fahrt
    int      zuendung;          // -1 = noch nicht gesehen
    bool     fahrt;
    int64_t  aus_us;            // Zuendung aus seit, 0 = an
    bool     abgeschlossen;     // Ergebnis der laufenden Fahrt schon gemeldet
    bool     fahrt_gemeldet;    // diese Fahrt stand schon einmal in "letzte Fahrt"
    uint64_t fahrt_ul, fahrt_weg;
    // letzte Fahrt
    bool     letzte_ok, letzte_neu;
    uint32_t letzte_ul, letzte_m;
    // Bordcomputer, Rohwerte in 0,1; -1 = unbekannt
    int      bc_moment;         // l/100 km, nur in Fahrt; -2 = Stand (Auto zeigt l/h)
    int      bc_langzeit, bc_tanken;
    int      bc_reichweite;     // km, -1 = noch keine; bleibt bei Zuendung aus stehen (Auto meldet dann FFFF)
    int64_t  bc_moment_us;
    // Zusammensetzen langer BAP-Rahmen je Kanal
    struct { uint8_t soll, ist, folge; uint8_t fct; uint8_t d[32]; } lang[4];
} vb_t;

void vb_start(vb_t *v, uint64_t gesamt_ul);
void vb_nachricht(vb_t *v, int64_t t_us, uint32_t id, bool lang, const uint8_t *d, uint8_t dlc);
void vb_takt(vb_t *v, int64_t t_us);                // mindestens einmal je Sekunde: schliesst die Fahrt ab
uint32_t vb_weg_m(uint64_t weg);
// Verbrauch in 0,1 l/100 km, -1 wenn der Weg zu kurz ist
int vb_je_100(uint64_t ul, uint32_t meter);
