// Spielt einen Mitschnitt durch verbrauch.c (mit Attrappen statt ESP) und gibt aus, was die Box melden wuerde.
// Bauen:  python -m ziglang cc -std=c11 -D_GNU_SOURCE -Wall -Itest/attrappen -o /tmp/test_melden test/test_melden.c main/verbrauch.c main/verbrauch_rechnen.c
// Aufruf: zcat x.log.gz | /tmp/test_melden [ab_sekunde bis_sekunde]   (dazwischen ohne Server)
#include "../main/canlink.h"
#include "nvs.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
static int64_t s_jetzt; static double s_t, s_t0; static bool s_server = true; static int s_n, s_nvs;
static struct { char k[16]; uint64_t v; } s_sp[8];
int64_t esp_timer_get_time(void) { return s_jetzt; }
bool mqtt_verbunden(void) { return s_server; }
int mqtt_melden(const char *th, const char *x, int q, bool m)
{
    (void)q; (void)m; if (!s_server) return -1;
    time_t s = (time_t)s_t; char b[16]; strftime(b, 16, "%H:%M:%S", localtime(&s)); printf("%s %s = %s\n", b, th, x); s_n++; return 0;
}
int nvs_open(const char *n, int m, nvs_handle_t *h) { (void)n; (void)m; *h = 1; return 0; }
void nvs_close(nvs_handle_t h) { (void)h; }
int nvs_commit(nvs_handle_t h) { (void)h; s_nvs++; return 0; }
static uint64_t *platz(const char *k) { int i = 0; while (s_sp[i].k[0] && strcmp(s_sp[i].k, k)) i++; if (!s_sp[i].k[0]) { snprintf(s_sp[i].k, 16, "%s", k); } return &s_sp[i].v; }
int nvs_get_u64(nvs_handle_t h, const char *k, uint64_t *v) { (void)h; *v = *platz(k); return 0; }
int nvs_get_u32(nvs_handle_t h, const char *k, uint32_t *v) { (void)h; *v = (uint32_t)*platz(k); return 0; }
int nvs_get_u8(nvs_handle_t h, const char *k, uint8_t *v) { (void)h; *v = (uint8_t)*platz(k); return 0; }
int nvs_set_u64(nvs_handle_t h, const char *k, uint64_t v) { (void)h; *platz(k) = v; return 0; }
int nvs_set_u32(nvs_handle_t h, const char *k, uint32_t v) { (void)h; *platz(k) = v; return 0; }
int nvs_set_u8(nvs_handle_t h, const char *k, uint8_t v) { (void)h; *platz(k) = v; return 0; }
int main(int argc, char **argv)
{
    double ab = argc > 2 ? atof(argv[1]) : 1e18, bis = argc > 2 ? atof(argv[2]) : 1e18, takt = 0; char z[256];
    verbrauch_start(); verbrauch_verbunden();
    while (fgets(z, sizeof z, stdin)) {
        char id[12], hex[40]; double t;
        if (sscanf(z, "%lf (%*[^)]) can0 %11[^#]#%39s", &t, id, hex) != 3) continue;
        if (!s_t0) takt = s_t0 = t;
        // Sekundentakt auch in den Pausen des Busses nachholen
        for (; takt + 1 <= t; takt += 1) {
            s_t = takt + 1; s_jetzt = (int64_t)((s_t - s_t0 + 10) * 1e6);
            bool srv = !(s_t - s_t0 >= ab && s_t - s_t0 < bis); if (srv && !s_server) { s_server = true; verbrauch_verbunden(); } s_server = srv;
            verbrauch_takt();
        }
        can_nachricht_t m = {.t_us = (int64_t)((t - s_t0 + 10) * 1e6), .id = (uint32_t)strtoul(id, NULL, 16) | (strlen(id) == 8 ? CAN_LANG : 0)};
        unsigned b; while (m.dlc < 8 && sscanf(hex + 2 * m.dlc, "%2x", &b) == 1) m.d[m.dlc++] = (uint8_t)b;
        verbrauch_nachricht(&m);
    }
    for (int i = 0; i < 30; i++) { s_t += 1; s_jetzt += 1000000; s_server = true; verbrauch_takt(); }
    printf("MELDUNGEN %d in %.0f min, NVS geschrieben %d\n", s_n, (s_t - s_t0) / 60, s_nvs);
    return 0;
}
