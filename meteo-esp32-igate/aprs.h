// Funzioni pure per il pacchetto meteo APRS e il frame KISS (niente Arduino qui:
// si possono provare anche sul PC con g++).
#pragma once
#include <stdint.h>
#include <stddef.h>
#include <stdio.h>
#include <string.h>
#include <math.h>
#include <stdlib.h>

// Pressione ridotta al livello del mare (hPa), formula standard con la quota in metri.
inline float aprsQnh(float pHpa, float tC, float quotaM) {
  return pHpa * powf(1.0f - 0.0065f * quotaM / (tC + 0.0065f * quotaM + 273.15f), -5.257f);
}

// Latitudine "DDMM.mmN" (out di almeno 9 byte)
inline void aprsLat(double lat, char* out) {
  char h = lat >= 0 ? 'N' : 'S';
  lat = fabs(lat);
  int d = (int)lat;
  int cm = (int)((lat - d) * 6000.0 + 0.5);   // centesimi di primo
  if (cm >= 6000) { cm -= 6000; d++; }
  snprintf(out, 9, "%02d%02d.%02d%c", d, cm / 100, cm % 100, h);
}

// Longitudine "DDDMM.mmE" (out di almeno 10 byte)
inline void aprsLon(double lon, char* out) {
  char h = lon >= 0 ? 'E' : 'W';
  lon = fabs(lon);
  int d = (int)lon;
  int cm = (int)((lon - d) * 6000.0 + 0.5);
  if (cm >= 6000) { cm -= 6000; d++; }
  snprintf(out, 10, "%03d%02d.%02d%c", d, cm / 100, cm % 100, h);
}

// Pacchetto meteo con posizione: vento e pioggia non misurati (punti).
// Temperatura in gradi Fahrenheit, umidita' 00 = 100% (NAN = campo vuoto h..), pressione in decimi di hPa.
inline int aprsMeteo(char* out, size_t n, double lat, double lon,
                     float tC, float umid, float qnhHpa, const char* commento) {
  char la[10], lo[11];
  aprsLat(lat, la);
  aprsLon(lon, lo);
  int tF = (int)lroundf(tC * 9.0f / 5.0f + 32.0f);
  int b = (int)lroundf(qnhHpa * 10.0f);
  if (isnan(umid)) {   // sensore senza umidita' (BMP280): campo vuoto "h.."
    return snprintf(out, n, "!%s/%s_.../...g...t%03dh..b%05d%s", la, lo, tF, b, commento);
  }
  int h = (int)lroundf(umid);
  if (h < 1) h = 1;
  if (h >= 100) h = 0;
  return snprintf(out, n, "!%s/%s_.../...g...t%03dh%02db%05d%s", la, lo, tF, h, b, commento);
}

// Indirizzo AX.25 di 7 byte da "NOMINATIVO-SSID".
inline bool aprsIndirizzo(uint8_t* out, const char* cs, bool ultimo) {
  char call[6] = {' ', ' ', ' ', ' ', ' ', ' '};
  int i = 0;
  while (cs[i] && cs[i] != '-') {
    if (i >= 6) return false;
    call[i] = cs[i];
    i++;
  }
  if (i == 0) return false;
  int ssid = cs[i] == '-' ? atoi(cs + i + 1) : 0;
  if (ssid < 0 || ssid > 15) return false;
  for (int k = 0; k < 6; k++) out[k] = (uint8_t)call[k] << 1;
  out[6] = 0x60 | (ssid << 1) | (ultimo ? 1 : 0);
  return true;
}

// Controlla "NOMINATIVO" o "NOMINATIVO-SSID": 1-6 lettere/cifre maiuscole, SSID 0-15.
inline bool aprsNominativoValido(const char* cs) {
  int i = 0;
  while (cs[i] && cs[i] != '-') {
    char c = cs[i];
    if (!((c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9')) || i >= 6) return false;
    i++;
  }
  if (i == 0) return false;
  if (cs[i] == 0) return true;
  const char* s = cs + i + 1;
  if (*s == 0 || strlen(s) > 2) return false;
  for (const char* q = s; *q; q++) if (*q < '0' || *q > '9') return false;
  return atoi(s) <= 15;
}

// Percorso: vuoto oppure fino a 2 digipeater separati da virgola ("WIDE1-1,WIDE2-1").
inline bool aprsPercorsoValido(const char* via) {
  if (via == NULL || via[0] == 0) return true;
  char tmp[40];
  if (strlen(via) >= sizeof tmp) return false;
  strcpy(tmp, via);
  int n = 0;
  for (char* t = strtok(tmp, ","); t; t = strtok(NULL, ",")) {
    if (++n > 2 || !aprsNominativoValido(t)) return false;
  }
  return n >= 1;
}

// Frame KISS (porta 0, dati) con frame AX.25 UI: dst, src, fino a 2 digipeater, info.
// via = "" oppure "WIDE1-1" oppure "WIDE1-1,WIDE2-1".
// Restituisce la lunghezza scritta in out, 0 se non entra o i nominativi non vanno.
inline size_t aprsKiss(uint8_t* out, size_t n, const char* src, const char* dst,
                       const char* via, const char* info) {
  uint8_t raw[300];
  size_t r = 0;
  size_t li = strlen(info);
  if (li > 200) return 0;
  char vv[40] = "";
  if (via && via[0]) {
    if (strlen(via) >= sizeof vv) return 0;
    strcpy(vv, via);
  }
  char* dig[2] = {NULL, NULL};
  int nd = 0;
  if (vv[0]) {
    for (char* t = strtok(vv, ","); t; t = strtok(NULL, ",")) {
      if (nd >= 2) return 0;
      dig[nd++] = t;
    }
  }
  if (!aprsIndirizzo(raw + r, dst, false)) return 0; r += 7;
  if (!aprsIndirizzo(raw + r, src, nd == 0)) return 0; r += 7;
  for (int k = 0; k < nd; k++) {
    if (!aprsIndirizzo(raw + r, dig[k], k == nd - 1)) return 0;
    r += 7;
  }
  raw[r++] = 0x03;   // UI frame
  raw[r++] = 0xF0;   // nessun protocollo di livello 3
  memcpy(raw + r, info, li); r += li;

  size_t o = 0;
  if (n < 4) return 0;
  out[o++] = 0xC0;
  out[o++] = 0x00;
  for (size_t k = 0; k < r; k++) {
    if (o + 3 > n) return 0;
    if (raw[k] == 0xC0) { out[o++] = 0xDB; out[o++] = 0xDC; }
    else if (raw[k] == 0xDB) { out[o++] = 0xDB; out[o++] = 0xDD; }
    else out[o++] = raw[k];
  }
  if (o + 1 > n) return 0;
  out[o++] = 0xC0;
  return o;
}
