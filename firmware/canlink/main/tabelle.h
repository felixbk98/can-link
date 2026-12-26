// Zuordnungstabelle: welche Bits welcher CAN-Nachricht welcher Wert sind.
// Reine Rechenlogik ohne ESP-Teile, damit sie sich am PC pruefen laesst (test/).
//
// Format: Text, eine Zeile je Wert, Felder mit Semikolon getrennt, '#' = Kommentar:
//   name;kennung;startbit;laenge;folge;vorzeichen;faktor;versatz;einheit;art;klasse;abstand_s;titel
//   name       nur a-z, 0-9, _  (wird Thema und Entitaet)
//   kennung    hex; 3 Stellen = kurze, 8 Stellen = lange Kennung (wie in den Mitschnitten)
//   startbit   wie in DBC-Dateien; laenge 1..64
//   folge      le (Intel) oder be (Motorola)
//   vorzeichen u oder s
//   wert = roh * faktor + versatz
//   art        s = Messwert, b = Ja/Nein (roh != 0), i = nur Thema, keine eigene Entitaet
//              (der Wert dient einer fest eingebauten Steuer-Entitaet als Zustand, siehe werte.c)
//   klasse     device_class fuer Home Assistant oder leer
//   abstand_s  fruehestens alle so viele Sekunden melden (0 = jede Aenderung)
//   titel      Anzeigename oder leer
//   optionen   (optional, 14. Feld) durch Komma getrennt: l = nur bei wachem Bus gueltig (HA zeigt sonst
//              "nicht verfuegbar"), eN = die ersten N Sekunden, nachdem diese Kennung nach >= 3 s Stille wieder sendet, nicht melden,
//              tR=T/R=T/... = Rohwert R als Text T melden (nur Art s; nicht genannte Rohwerte als Zahl; T bis 24 Byte),
//              n = Ja/Nein umdrehen (nur Art b), d = Diagnose-Entitaet in HA, pN = in HA mit N Nachkommastellen anzeigen,
//              xR = Rohwert R (dezimal) nicht melden, letzter Wert bleibt (z. B. x1023 = "kein Wert" bei 10 Bit),
//              h = Rohwert 0 nicht melden, letzten Wert halten (fuer Zeilen, die das Auto kurz nach dem Ereignis auf 0 zuruecksetzt),
//              k = kurze Wechsel einzeln melden (nur Art b, Laenge 1): jeder Wechsel zwischen zwei Melderunden wird
//              nachgereicht (hoechstens 8), z. B. zwei kurze Hupstoesse als ON, OFF, ON, OFF,
//              mN = "an" nur melden, wenn der Motor seit mindestens N Sekunden laeuft (nur Laenge 1; braucht die Zeile
//              motor_laeuft), sonst gilt der Wert als aus; fuer Warnlampen, die beim Einschalten der Zuendung zur Probe leuchten,
//              zR = bei Zuendung aus gilt der Rohwert R (dezimal; braucht die Zeile zuendung_an): fuer Werte, die nur bei
//              Zuendung an etwas aussagen und die das Auto beim Abstellen stehen laesst (Gurt bleibt "angelegt", ACC "bereit"),
//              uR = Rohwert R (dezimal) als "None" melden (HA: unbekannt; nur Art s): "kein Wert" bei Zahlen mit Einheit,
//              gN = Spitzenwert (nur Art s): gemeldet wird der groesste Betrag seit der letzten Meldung, auf eine Nachkommastelle,
//              unter N Zehnteln als 0 (Beschleunigung: ein kurzer Stoss zwischen zwei Meldungen ginge sonst verloren),
//              c = Zaehler, der nur steigt (nur Art s): HA fuehrt ihn als total_increasing und rechnet daraus den Zuwachs
//              je Zeitraum statt eines Mittelwerts (Kilometerstand),
//              vB = Vorzeichen aus Bit B derselben Nachricht (gezaehlt wie startbit bei le; nur Art s, Laenge < 64): ist das
//              Bit gesetzt, zaehlt der Rohwert negativ, also wert = -roh * faktor + versatz. Fuer Werte, die Betrag und
//              Richtung getrennt tragen (Lenkwinkel: Bit 0 = links, mit Faktor -0.1 wird links negativ)
#pragma once
#include <stdint.h>
#include <stddef.h>
#include <stdbool.h>

#ifndef TAB_MAX_ZEILEN
#define TAB_MAX_ZEILEN 600
#endif
#define TAB_LANG 0x80000000u
#define TAB_WECHSEL_MAX 8
#define TAB_MINUS (1ull << 63)   // Option vB: tab_roh legt das Vorzeichen in dieses Bit des Rohwerts

typedef struct {
    char     name[40];
    char     titel[48];
    char     einheit[16];
    char     klasse[24];
    uint32_t id;            // Bit 31 = lange Kennung
    uint8_t  start, laenge;
    bool     be, vorzeichen;
    char     art;           // 's', 'b' oder 'i'
    uint16_t abstand_s;
    bool     live;          // Option l
    uint8_t  einschwing_s;  // Option eN
    char     texte[256];     // Option t, ohne das t: "1=P/2=R"
    bool     umdrehen;      // Option n
    bool     halte_null;    // Option h: Rohwert 0 nicht melden, letzten Wert halten
    bool     kurz;          // Option k: jeden Wechsel einzeln melden
    uint8_t  motor_s;       // Option mN: "an" erst, wenn der Motor seit N s laeuft
    bool     diagnose;      // Option d
    bool     hat_ungueltig; // Option xR: Rohwert R nicht melden (Kennwert "kein Wert"), letzter Wert bleibt
    uint64_t ungueltig;
    bool     hat_ruhe;      // Option zR: bei Zuendung aus gilt Rohwert R
    uint64_t ruhe;
    bool     hat_leer;      // Option uR: Rohwert R als "None"
    uint64_t leer;
    uint8_t  spitze;        // Option gN, 0 = aus
    int8_t   stellen;       // Option pN, -1 = nicht gesetzt
    bool     zaehler;       // Option c
    bool     hat_vz;        // Option vB: Vorzeichen aus Bit vz_bit der Nachricht
    uint8_t  vz_bit;
    double   faktor, versatz;
    // Zustand im Betrieb
    uint64_t roh;
    bool     gueltig, neu;
    uint8_t  wechsel;       // Option k: Wechsel seit der letzten Meldung (hoechstens TAB_WECHSEL_MAX)
    bool     sp_da;         // Option g: Spitze seit der letzten Meldung
    uint64_t sp_roh;
    int32_t  sp_gemeldet;   // Option g: zuletzt gemeldeter Wert in Zehnteln
    int64_t  gemeldet_us;
    int64_t  zuletzt_us;    // letzte passende Nachricht
    int64_t  gesehen_us;    // letzte Nachricht dieser Kennung (auch verworfene)
    int64_t  wieder_us;     // Beginn der laufenden Sendephase dieser Kennung (nach >= 3 s Stille)
} tab_zeile_t;

// Liest die Tabelle. Ergebnis ist nach Kennung sortiert und mit malloc angelegt (Aufrufer gibt frei).
// Rueckgabe: Zahl der Zeilen, oder -1 bei Fehler (dann steht der Grund in fehler).
int tab_lesen(const char *text, size_t n, tab_zeile_t **zeilen, char *fehler, size_t fn);

// Erste Zeile mit dieser Kennung (oder -1). Alle Zeilen derselben Kennung folgen direkt.
int tab_erste(const tab_zeile_t *z, int anzahl, uint32_t id);

// Holt den Rohwert aus den Datenbytes. false, wenn die Nachricht zu kurz ist. Mit Option vB steht ein negatives
// Vorzeichen in TAB_MINUS; der Betrag 0 bleibt ohne Vorzeichen, sonst gaebe es zwei verschiedene Nullen.
bool tab_roh(const tab_zeile_t *z, const uint8_t *d, uint8_t dlc, uint64_t *roh);

// Option g: nimmt einen Rohwert auf und liefert den mit dem groessten Betrag seit dem letzten Ruecksetzen von sp_da (werte.c nach jeder Meldung).
uint64_t tab_spitze(tab_zeile_t *z, uint64_t roh);
// Option g: Wert in Zehnteln, unter der Schwelle 0.
int32_t tab_zehntel(const tab_zeile_t *z, uint64_t roh);

// Rohwert -> Zahl (Vorzeichen, Faktor, Versatz).
double tab_wert(const tab_zeile_t *z, uint64_t roh);

// Schreibt den Wert als Text fuer MQTT ("ON"/"OFF" bei Art b, sonst Zahl).
void tab_text(const tab_zeile_t *z, uint64_t roh, char *buf, size_t n);

uint32_t tab_crc32(const void *daten, size_t n);
