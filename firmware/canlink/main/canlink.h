// CAN-LINK: gemeinsame Erklaerungen aller Teile.
#pragma once
#include <stdint.h>
#include <stdbool.h>
#include <stddef.h>

#define FW_VERSION "2.6.1"
#define GERAET_ID  "canlink_superb"       // Kennung des Geraets in Home Assistant
#define THEMA      "canlink/superb"       // Wurzel aller MQTT-Themen

// Anschluesse des LilyGO T-SIM7600E
#define PIN_MODEM_TX     27
#define PIN_MODEM_RX     26
#define PIN_MODEM_PWRKEY 4
#define PIN_MODEM_FLIGHT 25
#define PIN_MODEM_STATUS 34
#define PIN_LED          12
#define PIN_CAN_TX       22
#define PIN_CAN_RX       21

// ---- Einstellungen (cfg.c), liegen im NVS ----
typedef struct {
    char url[128];   // z. B. wss://<server>:443/mqtt
    char user[32];
    char pass[72];
    char apn[40];
    int  baud;       // Geschwindigkeit zum Modem
    int  cmux;       // 1 = Daten und AT-Befehle gleichzeitig (noetig fuer GPS)
    int  sparen;     // 1 = Sparbetrieb, wenn das Auto schlaeft
    int  keepalive;  // Sekunden zwischen Lebenszeichen an den Server (MQTT)
    int  senden;     // 1 = Box darf auf dem CAN-Bus senden (Standard 0)
    int  stichtag;   // Datenvolumen: erster Tag des Abrechnungszeitraums (1-28, Standard 1)
    int  boxalarm;   // 1 = Box-Alarm nach Kachel-Zu (Standard 1)
    int  blinken_n;  // Knopf "Signal Blinken": wie oft (1-10, Standard 1)
    int  hupen_n;    // Knopf "Signal Hupen": wie oft (1-10, Standard 1)
} cfg_t;
extern cfg_t g_cfg;
void cfg_laden(void);
bool cfg_setzen(const char *name, const char *wert);   // false = unbekannter Name / ungueltig
bool cfg_speichern(void);
void cfg_zeigen(void);

// ---- CAN (can.c): mithoeren, senden nur mit Freigabe ----
typedef struct {
    int64_t  t_us;      // Zeit seit Start
    uint32_t id;        // Bit 31 = lange Kennung (29 Bit)
    uint8_t  dlc;
    uint8_t  d[8];
} can_nachricht_t;
#define CAN_LANG 0x80000000u
void can_start(void);
void can_status_text(char *buf, size_t n);
extern volatile uint32_t g_can_rx;          // empfangene Nachrichten
extern volatile uint32_t g_can_zuletzt_ms;  // Zeit der letzten Nachricht (ms seit Start, 32 Bit: unteilbar lesbar)
bool can_bus_aktiv(void);                   // Nachricht in den letzten 3 s
uint32_t can_wach_seit_ms(void);            // seit wann der Bus wach ist (0 = schlaeft)
void can_zaehler(uint32_t *buserr, uint32_t *rxmiss);
void dump_setzen(bool an);                  // Ausgabe auf der Konsole (Format candump -L)
bool can_senden(const can_nachricht_t *m);  // reiht ein; false ohne Freigabe oder bei voller Schlange
bool can_sendet(void);                      // Treiber gerade im Normalbetrieb
extern volatile uint32_t g_can_tx, g_can_txfehler;

// ---- BAP (bap.c): Klima und Standheizung ----
#define BAP_KENNUNG 0x1BA00000u             // gedachte Kennung fuer die Tabelle: | LSG<<8 | Funktion
void bap_nachricht(const can_nachricht_t *m);           // aus der CAN-Aufgabe
void bap_sh_ablauf(bool aktiv);                         // Ablauf Heizen-an laeuft: Starts nicht einzeln zaehlen
int  bap_sh_starts(void);                               // Standheizungs-Starts seit der letzten Fahrt
void bap_takt(void);                                    // einmal je Sekunde (Befehls-Aufgabe)
bool bap_senden(int lsg, int fct, int op, const uint8_t *daten, int n, char *text, size_t tn);  // text: Rahmen oder Fehler
bool bap_senden_von(int von, int lsg, int fct, int op, const uint8_t *daten, int n, char *text, size_t tn);  // von 00/01

// ---- Werte (werte.c): Tabelle anwenden, Aenderungen melden ----
void werte_start(void);
void werte_nachricht(const can_nachricht_t *m);        // aus der CAN-Aufgabe
bool werte_tabelle_setzen(const char *csv, size_t n, char *fehler, size_t fn);  // prueft, speichert, uebernimmt
void werte_verbunden(void);                             // nach MQTT-Verbindung: alles neu melden
int  werte_zeilen(void);
bool werte_sperre_da(void);                             // Tabelle hat die Zeilen, an denen die Sperren gegen Senden in der Fahrt haengen
uint32_t werte_pruefsumme(void);
bool werte_bordspannung(double *v);                     // Bordspannung aus 663, nur wenn ueber 1 s stabil (ohne Startrahmen)
void werte_vergessen(const char *name);                 // naechster Rahmen wird gemeldet, auch wenn gleich
bool werte_roh(const char *name, uint64_t *roh);        // letzter Rohwert einer Tabellenzeile (false = unbekannt)
bool werte_alarm(uint8_t *byte2, uint32_t *alter_ms);        // letzter 583 Byte 2 (Alarmzustand) und sein Alter; false = nie gesehen
// 583 Byte 2 ohne aktiven Alarm: 0x80 (offen) oder 0x05 (Selbstverriegeln in Fahrt). 0x08/0x0A/0x28/0x3A = Alarm an.
#define ALARM_FREI(b) ((((b) & 0x3A) == 0) && ((b) & 0x84))   // kein Alarm-Bit und Bit 7 (offen) oder Bit 2 (zu ohne Alarm); kein Alarm-Bit (1 Oeffnen, 3 Anlage an, 4/5 Bewegung innen): 0x80 offen, 0x05 nach Selbstverriegeln in Fahrt
uint16_t werte_alarm_folge(void);                           // aufeinanderfolgende 583 mit Byte 2 == 0x80 (kein Alarm aktiv)
void werte_alarm_folge_reset(void);                         // Zaehler der 0x80-Folge zuruecksetzen
bool werte_wert(const char *name, double *wert, uint32_t *alter_ms);  // umgerechneter Wert und sein Alter
extern volatile bool g_sh_verbergen;                    // Standheizung: Zwischenschritte nicht melden (befehl.c)

// ---- Rohdaten (roh.c): Mitschnitt ueber MQTT ----
void roh_start(void);
bool roh_beginnen(int sekunden, const char *filter);    // filter: "3D0,3D1,17330110" oder leer
void roh_beenden(void);
void roh_nachricht(const can_nachricht_t *m);           // aus der CAN-Aufgabe
bool roh_laeuft(void);

// ---- Update (ota.c) ----
void ota_start_pruefen(void);                           // beim Start: Rueckfall-Ueberwachung
void ota_anfang(const char *text);                      // "groesse;sha256;version"
void ota_daten(const uint8_t *d, size_t n);             // 4 Byte Position (hoechstes zuerst) + Daten
void ota_ende(void);
void ota_takt(void);                                    // einmal je Sekunde (Befehls-Aufgabe)
bool ota_stand(unsigned *pos, unsigned *groesse);       // neuer Zwischenstand zum Melden?
bool ota_laeuft(void);                                  // Update wird gerade empfangen
bool ota_probe_laeuft(void);                            // neue Software laeuft auf Probe (noch nicht bestaetigt)

// ---- Modem (modem.c) ----
void modem_start(void);
bool modem_online(void);
int  modem_rssi(void);
const char *modem_netz(void);
bool modem_at(const char *befehl, char *antwort, size_t n, int ms);  // ganze Antwort; ueber die Modem-Aufgabe, wartet
void modem_neu(void);                                   // Verbindung neu aufbauen
bool modem_sparen(void);                                // Sparbetrieb aktiv (siehe modem.c)

// ---- Datenvolumen (daten.c) ----
void daten_netif(void *netif);                          // esp_netif der PPP-Verbindung: Zaehlen einschalten
void daten_takt(void);                                  // einmal je Sekunde (main.c)
void daten_stichtag_neu(void);                          // nach Aenderung von cfg stichtag
double daten_mb(void);
void daten_null(void);                                  // Zaehler auf 0 (befehl/datenvolumen null)                                  // MB im aktuellen Abrechnungszeitraum
// ---- Verbrauch (verbrauch.c) ----
void verbrauch_start(void);                             // vor can_start: Summen aus dem NVS
void verbrauch_nachricht(const can_nachricht_t *m);     // aus der CAN-Aufgabe
void verbrauch_takt(void);                              // einmal je Sekunde (main.c)
void verbrauch_verbunden(void);                         // nach MQTT-Verbindung neu melden
// ---- Unfall (unfall.c) ----
void unfall_laden(void);                                // vor can_start: Zustand aus dem NVS
void unfall_nachricht(const can_nachricht_t *m);        // aus der CAN-Aufgabe
void unfall_takt(void);                                 // alle 250 ms (werte.c), auch ohne Verbindung
void unfall_verbunden(void);                            // nach MQTT-Verbindung neu melden
bool unfall_befehl(const char *text);                   // "zurueck" | "probe"
// ambiente.c
void ambiente_start(void);
void ambiente_verbunden(void);                          // nach MQTT-Verbindung Zuordnung neu melden
void ambiente_befehl(const char *text);                 // befehl/ambiente
void ambiente_nachricht(const can_nachricht_t *m);      // aus der CAN-Aufgabe: Aufschliessen erkennen
// boxalarm.c
void boxalarm_laden(void);                              // Zustand aus NVS (nach cfg_laden)
void boxalarm_nachricht(const can_nachricht_t *m);      // aus der CAN-Aufgabe
void boxalarm_takt(void);                               // jede Sekunde
void boxalarm_scharf(bool an);                          // nach Kachel-Zu (an) / Kachel-Auf (aus)
bool boxalarm_ist_scharf(void);
void boxalarm_eigen(void);                              // Box schliesst gleich selbst auf: zaehlt 3 s als Besitzer
void boxalarm_verbunden(void);                          // nach MQTT-Verbindung neu melden

// ---- GPS (gps.c): reine Umrechnung ----
typedef struct {
    bool   fix;
    double breite, laenge, hoehe_m, kmh, kurs;
    char   zeit[24];        // JJJJ-MM-TTThh:mm:ssZ
} gps_t;
bool gps_lesen(const char *cgpsinfo, gps_t *g);         // Antwort auf AT+CGPSINFO
extern gps_t g_gps;

// ---- MQTT (mqtt.c) ----
void mqtt_start(void);                                  // einmal, sobald das Netz steht
bool mqtt_verbunden(void);
void mqtt_pflegen(void);                                // Verbindung mit Backoff pflegen (einmal je Sekunde, main.c)
uint32_t mqtt_getrennt_s(void);                         // Sekunden ohne Verbindung, 0 = verbunden
int mqtt_unbestaetigt(void);                            // Byte, die der Server noch nicht bestaetigt hat (nur QoS 1)
uint32_t mqtt_verbunden_s(void);                        // Sekunden seit dem Verbinden, 0 = getrennt
// Pause bis zum naechsten Verbindungsversuch: schnell (10 s), wenn das Auto wach ist oder neue Software auf Probe laeuft;
// sonst steigend 10 s -> 1 min -> 5 min -> 15 min (versuch = Zahl der erfolglosen Versuche).
uint32_t verbindung_pause_s(int versuch);
int  mqtt_senden(const char *thema, const void *daten, int n, int qos, bool merken);  // thema vollstaendig
int  mqtt_melden(const char *unterthema, const char *text, int qos, bool merken);     // THEMA/unterthema
void antwort(const char *befehl, bool ok, const char *fmt, ...) __attribute__((format(printf, 3, 4)));

// ---- Befehle (befehl.c): Auftraege aus MQTT abarbeiten ----
void befehl_start(void);
void sh_meldung(const char *text, bool zustand_neu);    // Standheizung: Meldung an HA
void meldungen_start(void);                             // nach dem Anmelden: Meldungs-Sensoren ohne Meldung seit dem Start auf "Bereit"
extern volatile bool g_meldung_sh, g_meldung_zv;        // seit dem Start der Box wurde eine Meldung geschickt
void befehl_einreihen(const char *thema, uint8_t *daten, size_t n);  // uebernimmt daten (free)

// ---- Konsole (konsole.c) ----
void konsole_start(void);
void status_json(char *buf, size_t n);
