// Pruefprogramm am PC: liest eine Tabelle und einen Mitschnitt (Format der Box) und gibt je Wert
// Zahl der Aenderungen und letzten Text aus. Vergleich mit cantools: test/vergleich.py
#include "../main/tabelle.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static char *datei(const char *pfad, size_t *n)
{
    FILE *f = fopen(pfad, "rb");
    if (!f) { perror(pfad); exit(2); }
    fseek(f, 0, SEEK_END); long l = ftell(f); fseek(f, 0, SEEK_SET);
    char *b = malloc((size_t)l + 1);
    if (fread(b, 1, (size_t)l, f) != (size_t)l) { perror("lesen"); exit(2); }
    b[l] = 0; fclose(f); *n = (size_t)l;
    return b;
}

static int selbsttest(void)
{
    int fehler = 0;
    tab_zeile_t z = {0};
    uint64_t r;
    uint8_t d[8] = {0x12, 0x34, 0x56, 0x78, 0x9A, 0xBC, 0xDE, 0xF0};
    // Intel: 16 Bit ab Bit 8 -> 0x5634
    z.start = 8; z.laenge = 16; z.be = false; z.faktor = 1;
    if (!tab_roh(&z, d, 8, &r) || r != 0x5634) { printf("FEHLER le16 %llx\n", (unsigned long long)r); fehler++; }
    // Motorola: 16 Bit ab Bit 7 -> 0x1234
    z.start = 7; z.laenge = 16; z.be = true;
    if (!tab_roh(&z, d, 8, &r) || r != 0x1234) { printf("FEHLER be16 %llx\n", (unsigned long long)r); fehler++; }
    // Motorola: 12 Bit ab Bit 11 (Byte 1, Bit 3) -> 0x4 56 -> 0x456
    z.start = 11; z.laenge = 12; z.be = true;
    if (!tab_roh(&z, d, 8, &r) || r != 0x456) { printf("FEHLER be12 %llx\n", (unsigned long long)r); fehler++; }
    // volle 64 Bit Intel
    z.start = 0; z.laenge = 64; z.be = false;
    if (!tab_roh(&z, d, 8, &r) || r != 0xF0DEBC9A78563412ull) { printf("FEHLER le64\n"); fehler++; }
    // zu kurze Nachricht
    z.start = 8; z.laenge = 16; z.be = false;
    if (tab_roh(&z, d, 2, &r)) { printf("FEHLER kurz le\n"); fehler++; }
    z.start = 7; z.laenge = 16; z.be = true;
    if (tab_roh(&z, d, 1, &r)) { printf("FEHLER kurz be\n"); fehler++; }
    // Vorzeichen: 8 Bit 0xF0 -> -16, mal 0.5 plus 1 -> -7
    z.start = 56; z.laenge = 8; z.be = false; z.vorzeichen = true; z.faktor = 0.5; z.versatz = 1;
    if (!tab_roh(&z, d, 8, &r) || tab_wert(&z, r) != -7.0) { printf("FEHLER vorzeichen %g\n", tab_wert(&z, r)); fehler++; }
    // Pruefsumme: bekannter Wert fuer "123456789"
    if (tab_crc32("123456789", 9) != 0xCBF43926u) { printf("FEHLER crc\n"); fehler++; }
    // Tabellenfehler muessen erkannt werden
    const char *schlecht[] = {
        "a;3D0;0;8;le;u;1;0;;s;;0\n",                       // 12 Felder
        "A;3D0;0;8;le;u;1;0;;s;;0;\n",                      // Grossbuchstabe
        "a;3D0;60;8;le;u;1;0;;s;;0;\n",                     // passt nicht
        "a;3D0;0;8;xx;u;1;0;;s;;0;\n",                      // Folge
        "a;3D0;0;8;le;u;1,5;0;;s;;0;\n",                    // Komma als Dezimalzeichen
        "a;3D0;0;8;le;u;1;0;;s;;0;\na;3D1;0;8;le;u;1;0;;s;;0;\n",  // Name doppelt
        "a;12345;0;8;le;u;1;0;;s;;0;\n",                    // Kennung 5 Stellen
        "a;3D0;0;0;le;u;1;0;;s;;0;\n",                      // Laenge 0
        "a;3D0;0;16;be;u;1;0;;s;;0;\n",                     // Motorola ab Bit 0, 16 Bit: laeuft ueber Byte 0 -> 1, passt
    };
    int erwartet[] = {-1, -1, -1, -1, -1, -1, -1, -1, 1};
    for (unsigned i = 0; i < sizeof schlecht / sizeof *schlecht; i++) {
        tab_zeile_t *t; char f[80] = "";
        int n = tab_lesen(schlecht[i], strlen(schlecht[i]), &t, f, sizeof f);
        if (n != erwartet[i]) { printf("FEHLER Tabellenpruefung %u: %d (%s)\n", i, n, f); fehler++; }
        free(t);
    }
    // Texte (Option t)
    const char *tx = "g;394;24;4;le;u;1;0;;s;;0;Gang;t10=-\nf;394;12;4;le;u;1;0;;s;;0;Stufe;l,t1=P/2=R/3=N/4=D/5=S/6=M,e3\n";
    tab_zeile_t *tt; char tf[80] = "", tb[16];
    int tn = tab_lesen(tx, strlen(tx), &tt, tf, sizeof tf);
    if (tn != 2) { printf("FEHLER Texte lesen (%s)\n", tf); fehler++; }
    else {
        tab_zeile_t *ff = !strcmp(tt[0].name, "f") ? &tt[0] : &tt[1], *gg = ff == &tt[0] ? &tt[1] : &tt[0];
        tab_text(ff, 1, tb, sizeof tb); if (strcmp(tb, "P")) { printf("FEHLER Text 1 %s\n", tb); fehler++; }
        tab_text(ff, 6, tb, sizeof tb); if (strcmp(tb, "M")) { printf("FEHLER Text 6 %s\n", tb); fehler++; }
        tab_text(ff, 0, tb, sizeof tb); if (strcmp(tb, "0")) { printf("FEHLER Text 0 %s\n", tb); fehler++; }
        tab_text(gg, 10, tb, sizeof tb); if (strcmp(tb, "-")) { printf("FEHLER Text 10 %s\n", tb); fehler++; }
        tab_text(gg, 7, tb, sizeof tb); if (strcmp(tb, "7")) { printf("FEHLER Text 7 %s\n", tb); fehler++; }
        if (!ff->live || ff->einschwing_s != 3) { printf("FEHLER Optionen gemischt\n"); fehler++; }
    }
    free(tt);
    const char *tschlecht[] = { "a;3D0;0;8;le;u;1;0;;s;;0;;t1=\n", "a;3D0;0;8;le;u;1;0;;s;;0;;tP=1\n", "a;3D0;0;8;le;u;1;0;;b;;0;;t1=A\n", "a;3D0;0;8;le;u;1;0;;s;;0;;t1=A/\n" };
    for (unsigned i = 0; i < 4; i++) {
        tab_zeile_t *t2; char f2[80] = "";
        if (tab_lesen(tschlecht[i], strlen(tschlecht[i]), &t2, f2, sizeof f2) != -1) { printf("FEHLER Texte schlecht %u\n", i); fehler++; }
        free(t2);
    }
    // Optionen n, d, pN, lange Texte
    const char *ox = "v;3D0;1;1;le;u;1;0;;b;lock;0;Schloss;n,d\nf;521;37;3;le;u;1;0;;s;;0;Fehler;t0=Kein Fehler/7=Unbekannter Zustand,p0\n";
    tab_zeile_t *ot; char of[80] = "", ob[32];
    if (tab_lesen(ox, strlen(ox), &ot, of, sizeof of) != 2) { printf("FEHLER Optionen n/d/p (%s)\n", of); fehler++; }
    else {
        tab_zeile_t *vv = !strcmp(ot[0].name, "v") ? &ot[0] : &ot[1], *fe = vv == &ot[0] ? &ot[1] : &ot[0];
        tab_text(vv, 1, ob, sizeof ob); if (strcmp(ob, "OFF") || !vv->diagnose || !vv->umdrehen) { printf("FEHLER n/d %s\n", ob); fehler++; }
        tab_text(fe, 0, ob, sizeof ob); if (strcmp(ob, "Kein Fehler") || fe->stellen != 0) { printf("FEHLER langer Text %s\n", ob); fehler++; }
        tab_text(fe, 7, ob, sizeof ob); if (strcmp(ob, "Unbekannter Zustand")) { printf("FEHLER Text 7 %s\n", ob); fehler++; }
        tab_text(fe, 3, ob, sizeof ob); if (strcmp(ob, "3")) { printf("FEHLER Zahl 3 %s\n", ob); fehler++; }
    }
    free(ot);
    const char *nschlecht = "a;3D0;0;8;le;u;1;0;;s;;0;;n\n";
    { tab_zeile_t *t3; char f3[80]; if (tab_lesen(nschlecht, strlen(nschlecht), &t3, f3, sizeof f3) != -1) { printf("FEHLER n bei Art s\n"); fehler++; } free(t3); }
    // Option h (Rohwert 0 haelt den letzten Wert): Zeile wie "Schloss letzte Aktion"
    const char *hx = "a;593;54;2;le;u;1;0;;s;;0;Aktion;t1=Verriegelt/2=Entriegelt,h\n";
    { tab_zeile_t *t4; char f4[80] = ""; int hn = tab_lesen(hx, strlen(hx), &t4, f4, sizeof f4);
      if (hn != 1 || !t4[0].halte_null) { printf("FEHLER Option h (%s)\n", f4); fehler++; } free(t4); }
    // Option k (kurze Wechsel einzeln melden): nur Art b mit Laenge 1
    const char *kx = "hupe;3D4;29;1;le;u;1;0;;b;;0;Hupe;k\n";
    { tab_zeile_t *t5; char f5[80] = ""; int kn = tab_lesen(kx, strlen(kx), &t5, f5, sizeof f5);
      if (kn != 1 || !t5[0].kurz) { printf("FEHLER Option k (%s)\n", f5); fehler++; } free(t5); }
    const char *kschlecht = "a;3D0;0;8;le;u;1;0;;s;;0;;k\n";
    { tab_zeile_t *t6; char f6[80]; if (tab_lesen(kschlecht, strlen(kschlecht), &t6, f6, sizeof f6) != -1) { printf("FEHLER k bei Art s\n"); fehler++; } free(t6); }
    // Option mN ("an" erst, wenn der Motor N s laeuft): nur Laenge 1
    const char *mx = "motor_kontrollleuchte;3C7;49;1;le;u;1;0;;s;;0;Motor Kontrollleuchte;t0=Nein/1=Ja,m5\n";
    { tab_zeile_t *t7; char f7[80] = ""; int mn = tab_lesen(mx, strlen(mx), &t7, f7, sizeof f7);
      if (mn != 1 || t7[0].motor_s != 5) { printf("FEHLER Option m (%s)\n", f7); fehler++; } free(t7); }
    const char *mschlecht = "a;3D0;0;8;le;u;1;0;;s;;0;;m5\n";   // Laenge 8
    { tab_zeile_t *t8; char f8[80]; if (tab_lesen(mschlecht, strlen(mschlecht), &t8, f8, sizeof f8) != -1) { printf("FEHLER m bei Art s\n"); fehler++; } free(t8); }
    // Option zR (Rohwert R bei Zuendung aus)
    const char *zx = "gurt_fahrer;520;40;2;le;u;1;0;;s;;0;Gurt Fahrer;t1=-/2=Nicht angelegt/3=Angelegt,z2\n";
    { tab_zeile_t *t9; char f9[80] = ""; int zn = tab_lesen(zx, strlen(zx), &t9, f9, sizeof f9);
      if (zn != 1 || !t9[0].hat_ruhe || t9[0].ruhe != 2) { printf("FEHLER Option z (%s)\n", f9); fehler++; } free(t9); }
    const char *zschlecht = "a;3D0;0;8;le;u;1;0;;s;;0;;zx\n";
    { tab_zeile_t *t10; char f10[80]; if (tab_lesen(zschlecht, strlen(zschlecht), &t10, f10, sizeof f10) != -1) { printf("FEHLER z ohne Zahl\n"); fehler++; } free(t10); }
    // Option c (Zaehler) und vB (Vorzeichen aus einem Bit der Nachricht): Lenkwinkel 3DA, Betrag ab Bit 43, Bit 42 = rechts
    const char *vx = "km;6B2;8;20;le;u;1;0;km;s;distance;60;Kilometer;c\nwinkel;3DA;43;13;le;u;-0.1;0;°;s;;2;Winkel;v42\n";
    { tab_zeile_t *t11; char f11[80] = ""; int vn = tab_lesen(vx, strlen(vx), &t11, f11, sizeof f11);
      if (vn != 2 || !t11[1].zaehler || t11[1].hat_vz || !t11[0].hat_vz || t11[0].vz_bit != 42) { printf("FEHLER Option c/v (%s)\n", f11); fehler++; }
      else {
          char vb[32]; uint64_t vr;
          uint8_t li[8] = {0, 0, 0, 0, 0, 0x28, 0x01, 0};      // Betrag 37 (3,7 Grad), Bit 42 = 0: links
          uint8_t re[8] = {0, 0, 0, 0, 0, 0x2C, 0x01, 0};      // dasselbe mit Bit 42 = 1: rechts
          uint8_t nu[8] = {0, 0, 0, 0, 0, 0x04, 0x00, 0};      // Betrag 0 mit Bit 42: keine zweite Null
          if (!tab_roh(&t11[0], li, 8, &vr)) { printf("FEHLER v links lesen\n"); fehler++; }
          tab_text(&t11[0], vr, vb, sizeof vb); if (strcmp(vb, "-3.7")) { printf("FEHLER v links %s\n", vb); fehler++; }
          if (!tab_roh(&t11[0], re, 8, &vr)) { printf("FEHLER v rechts lesen\n"); fehler++; }
          tab_text(&t11[0], vr, vb, sizeof vb); if (strcmp(vb, "3.7")) { printf("FEHLER v rechts %s\n", vb); fehler++; }
          if (!tab_roh(&t11[0], nu, 8, &vr) || vr != 0) { printf("FEHLER v null\n"); fehler++; }
          tab_text(&t11[0], vr, vb, sizeof vb); if (strcmp(vb, "0")) { printf("FEHLER v null %s\n", vb); fehler++; }
          if (tab_roh(&t11[0], li, 5, &vr)) { printf("FEHLER v kurz\n"); fehler++; }
      }
      free(t11); }
    const char *vschlecht = "a;3D0;0;8;le;u;1;0;;b;;0;;v3\n";
    { tab_zeile_t *t12; char f12[80]; if (tab_lesen(vschlecht, strlen(vschlecht), &t12, f12, sizeof f12) != -1) { printf("FEHLER v bei Art b\n"); fehler++; } free(t12); }
    // Texte bis 255 Byte: die laengste Zeile der Tabelle (Schloss letzter Ausloeser)
    const char *lx = "a;593;48;6;le;u;1;0;;s;;0;A;t4=Funk/5=Funk Klappe/6=Kessy Fahrer/7=Kessy Beifahrer/8=Kessy hinten links/9=Kessy hinten rechts/10=Kessy Klappe/15=Wiederverriegelt/18=Anfahren/19=Griff innen/21=App/27=Knopf innen/34=Taste Klappe,h\n";
    { tab_zeile_t *t13; char f13[80] = "", lb[32]; int ln2 = tab_lesen(lx, strlen(lx), &t13, f13, sizeof f13);
      if (ln2 != 1) { printf("FEHLER lange Texte (%s)\n", f13); fehler++; }
      else { tab_text(&t13[0], 34, lb, sizeof lb); if (strcmp(lb, "Taste Klappe")) { printf("FEHLER langer Text %s\n", lb); fehler++; }
             tab_text(&t13[0], 9, lb, sizeof lb); if (strcmp(lb, "Kessy hinten rechts")) { printf("FEHLER langer Text %s\n", lb); fehler++; } }
      free(t13); }
    // Suche
    const char *drei = "c;3D1;0;8;le;u;1;0;;s;;0;\na;101;0;8;le;u;1;0;;s;;0;\nb;17330110;0;8;le;u;1;0;;s;;0;\nd;3D1;8;8;le;u;1;0;;s;;0;\n";
    tab_zeile_t *t; char f[80];
    int n = tab_lesen(drei, strlen(drei), &t, f, sizeof f);
    if (n != 4 || tab_erste(t, n, 0x101) != 0 || tab_erste(t, n, 0x3D1) != 1 || strcmp(t[2].name, "d")
        || tab_erste(t, n, 0x17330110u | TAB_LANG) != 3 || tab_erste(t, n, 0x17330110u) != -1 || tab_erste(t, n, 0x3D0) != -1) {
        printf("FEHLER Suche\n"); fehler++;
    }
    free(t);
    printf("Selbsttest: %d Fehler\n", fehler);
    return fehler;
}

int main(int argc, char **argv)
{
    if (argc < 3) return selbsttest() ? 1 : 0;
    size_t n;
    char *csv = datei(argv[1], &n);
    tab_zeile_t *z; char f[100];
    int anzahl = tab_lesen(csv, n, &z, f, sizeof f);
    if (anzahl < 0) { fprintf(stderr, "Tabelle: %s\n", f); return 2; }
    unsigned *aend = calloc((size_t)anzahl, sizeof(unsigned));
    FILE *log = fopen(argv[2], "r");
    if (!log) { perror(argv[2]); return 2; }
    char l[200];
    while (fgets(l, sizeof l, log)) {
        char *c = strstr(l, " can0 ");
        if (!c) continue;
        c += 6;
        char *raute = strchr(c, '#');
        if (!raute) continue;
        size_t stellen = (size_t)(raute - c);
        uint32_t id = (uint32_t)strtoul(c, NULL, 16);
        if (stellen == 8) id |= TAB_LANG;
        uint8_t d[8]; uint8_t dlc = 0;
        for (char *p = raute + 1; dlc < 8 && p[0] && p[1] && p[0] != '\n' && p[0] != '\r'; p += 2) {
            char h[3] = {p[0], p[1], 0};
            d[dlc++] = (uint8_t)strtoul(h, NULL, 16);
        }
        int i = tab_erste(z, anzahl, id);
        if (i < 0) continue;
        for (; i < anzahl && z[i].id == id; i++) {
            uint64_t r;
            if (!tab_roh(&z[i], d, dlc, &r)) continue;
            if (z[i].halte_null && r == 0) continue;        // Option h: Rohwert 0 haelt den letzten Wert
            if (!z[i].gueltig || z[i].roh != r) { z[i].roh = r; z[i].gueltig = true; aend[i]++; }
        }
    }
    for (int i = 0; i < anzahl; i++) {
        char t[32] = "-";
        if (z[i].gueltig) tab_text(&z[i], z[i].roh, t, sizeof t);
        printf("%s\t%u\t%s\n", z[i].name, aend[i], t);
    }
    return 0;
}
