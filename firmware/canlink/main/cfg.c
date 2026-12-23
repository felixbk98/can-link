// Einstellungen im NVS. Gesetzt werden sie ueber die Konsole: set <name> <wert>, dann save.
#include "canlink.h"
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include "nvs_flash.h"
#include "nvs.h"

cfg_t g_cfg;

static void standard(void)
{
    memset(&g_cfg, 0, sizeof g_cfg);
    snprintf(g_cfg.url, sizeof g_cfg.url, "wss://mqtt.example.org:443/mqtt");
    snprintf(g_cfg.user, sizeof g_cfg.user, "canlink");
    snprintf(g_cfg.apn, sizeof g_cfg.apn, "internet");
    g_cfg.baud = 460800;
    g_cfg.cmux = 1;
    g_cfg.sparen = 1;
    g_cfg.keepalive = 120;
    g_cfg.stichtag = 1;
    g_cfg.boxalarm = 1;
    g_cfg.blinken_n = g_cfg.hupen_n = 1;
}

static void text_lesen(nvs_handle_t h, const char *name, char *ziel, size_t platz)
{
    size_t n = platz;
    char tmp[128];
    if (platz > sizeof tmp) return;
    if (nvs_get_str(h, name, tmp, &n) == ESP_OK) snprintf(ziel, platz, "%s", tmp);
}

void cfg_laden(void)
{
    standard();
    nvs_handle_t h;
    if (nvs_open("canlink", NVS_READONLY, &h) != ESP_OK) return;
    text_lesen(h, "url", g_cfg.url, sizeof g_cfg.url);
    text_lesen(h, "user", g_cfg.user, sizeof g_cfg.user);
    text_lesen(h, "pass", g_cfg.pass, sizeof g_cfg.pass);
    text_lesen(h, "apn", g_cfg.apn, sizeof g_cfg.apn);
    int32_t v;
    if (nvs_get_i32(h, "baud", &v) == ESP_OK) g_cfg.baud = v;
    if (nvs_get_i32(h, "cmux", &v) == ESP_OK) g_cfg.cmux = v;
    if (nvs_get_i32(h, "sparen", &v) == ESP_OK) g_cfg.sparen = v;
    if (nvs_get_i32(h, "keepalive", &v) == ESP_OK) g_cfg.keepalive = v;
    if (nvs_get_i32(h, "senden", &v) == ESP_OK) g_cfg.senden = v;
    if (nvs_get_i32(h, "stichtag", &v) == ESP_OK) g_cfg.stichtag = v;
    if (nvs_get_i32(h, "boxalarm", &v) == ESP_OK) g_cfg.boxalarm = v;
    if (nvs_get_i32(h, "blinken_n", &v) == ESP_OK && v >= 1 && v <= 10) g_cfg.blinken_n = v;
    if (nvs_get_i32(h, "hupen_n", &v) == ESP_OK && v >= 1 && v <= 10) g_cfg.hupen_n = v;
    nvs_close(h);
}

bool cfg_setzen(const char *name, const char *wert)
{
    if (!strcmp(name, "url")) {
        if (strlen(wert) >= sizeof g_cfg.url) return false;
        if (strncmp(wert, "wss://", 6) && strncmp(wert, "mqtts://", 8)) return false;   // nur verschluesselt
        snprintf(g_cfg.url, sizeof g_cfg.url, "%s", wert);
    } else if (!strcmp(name, "user")) {
        if (strlen(wert) >= sizeof g_cfg.user) return false;
        snprintf(g_cfg.user, sizeof g_cfg.user, "%s", wert);
    } else if (!strcmp(name, "pass")) {
        if (strlen(wert) >= sizeof g_cfg.pass) return false;
        snprintf(g_cfg.pass, sizeof g_cfg.pass, "%s", wert);
    } else if (!strcmp(name, "apn")) {
        if (strlen(wert) >= sizeof g_cfg.apn) return false;
        snprintf(g_cfg.apn, sizeof g_cfg.apn, "%s", wert);
    } else if (!strcmp(name, "baud")) {
        int b = atoi(wert);
        if (b != 115200 && b != 230400 && b != 460800 && b != 921600) return false;
        g_cfg.baud = b;
    } else if (!strcmp(name, "cmux")) {
        if (strcmp(wert, "0") && strcmp(wert, "1")) return false;
        g_cfg.cmux = atoi(wert);
    } else if (!strcmp(name, "sparen")) {
        if (strcmp(wert, "0") && strcmp(wert, "1")) return false;
        g_cfg.sparen = atoi(wert);
    } else if (!strcmp(name, "senden")) {
        if (strcmp(wert, "0") && strcmp(wert, "1")) return false;
        g_cfg.senden = atoi(wert);
    } else if (!strcmp(name, "stichtag")) {
        int t = atoi(wert);
        if (t < 1 || t > 28) return false;
        g_cfg.stichtag = t;
    } else if (!strcmp(name, "boxalarm")) {
        if (strcmp(wert, "0") && strcmp(wert, "1")) return false;
        g_cfg.boxalarm = atoi(wert);
    } else if (!strcmp(name, "blinken_n") || !strcmp(name, "hupen_n")) {
        int n = atoi(wert);
        if (n < 1 || n > 10) return false;
        if (name[0] == 'b') g_cfg.blinken_n = n; else g_cfg.hupen_n = n;
    } else if (!strcmp(name, "keepalive")) {
        int k = atoi(wert);
        if (k < 30 || k > 1800) return false;
        g_cfg.keepalive = k;
    } else {
        return false;
    }
    return true;
}

bool cfg_speichern(void)
{
    nvs_handle_t h;
    if (nvs_open("canlink", NVS_READWRITE, &h) != ESP_OK) return false;
    bool ok = nvs_set_str(h, "url", g_cfg.url) == ESP_OK
           && nvs_set_str(h, "user", g_cfg.user) == ESP_OK
           && nvs_set_str(h, "pass", g_cfg.pass) == ESP_OK
           && nvs_set_str(h, "apn", g_cfg.apn) == ESP_OK
           && nvs_set_i32(h, "baud", g_cfg.baud) == ESP_OK
           && nvs_set_i32(h, "cmux", g_cfg.cmux) == ESP_OK
           && nvs_set_i32(h, "sparen", g_cfg.sparen) == ESP_OK
           && nvs_set_i32(h, "keepalive", g_cfg.keepalive) == ESP_OK
           && nvs_set_i32(h, "senden", g_cfg.senden) == ESP_OK
           && nvs_set_i32(h, "stichtag", g_cfg.stichtag) == ESP_OK
           && nvs_set_i32(h, "boxalarm", g_cfg.boxalarm) == ESP_OK
           && nvs_set_i32(h, "blinken_n", g_cfg.blinken_n) == ESP_OK
           && nvs_set_i32(h, "hupen_n", g_cfg.hupen_n) == ESP_OK
           && nvs_commit(h) == ESP_OK;
    nvs_close(h);
    return ok;
}

void cfg_zeigen(void)
{
    printf("CFG url=%s user=%s pass=%s apn=%s baud=%d cmux=%d sparen=%d keepalive=%d senden=%d stichtag=%d\n",
           g_cfg.url, g_cfg.user, g_cfg.pass[0] ? "(gesetzt)" : "(leer)", g_cfg.apn, g_cfg.baud, g_cfg.cmux,
           g_cfg.sparen, g_cfg.keepalive, g_cfg.senden, g_cfg.stichtag);
}
