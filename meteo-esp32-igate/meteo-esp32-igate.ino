/*
  Stazione meteo APRS - ESP32 DevKit + sensore BME680, BME280 o BMP280
  - Riconosce da solo il sensore (BME680, BME280 o BMP280) e legge temperatura, pressione e,
    dove c'e', umidita'. Il BMP280 non misura l'umidita': il pacchetto APRS esce con h..
  - Ogni 10 minuti manda un pacchetto meteo APRS in formato KISS alla porta TCP 8001
    del tuo iGate (firmware CA2RXU: Services > TNC > "Enable TNC server" e
    "Enable APRS Bridge" accesi).
  - TUTTA la configurazione (Wi-Fi, nominativo, posizione, quota, iGate, password, Telegram)
    si fa dal browser: alla prima accensione la scheda crea una sua rete Wi-Fi
    "Meteo-Setup-XXXX"; ci si collega col telefono o il PC e si apre la pagina.
    Niente da scrivere nel programma e niente da ricompilare.
  - Pagine web sulla porta 80: Meteo, Invio APRS, Rete, Impostazioni, Sistema.
  - Aggiornamento senza cavo (OTA): dall'IDE Arduino (porta di rete con il nome NOME_RETE)
    oppure dalla pagina web /aggiorna caricando il file .bin. Tutti e due con la password
    scelta nelle Impostazioni.
  - Se il sensore si blocca o il WiFi manca a lungo, l'ESP32 si riavvia da solo.
  - segreti.h e' FACOLTATIVO: serve solo a chi vuole compilare con valori gia' pronti
    (valori di partenza, vedi segreti.h.example). Quello che si salva dalla pagina vince.
  - Per cancellare tutta la configurazione: tenere premuto il tasto BOOT mentre si accende la
    scheda, per 6 secondi.

  Collegamenti del sensore (I2C): SDA = GPIO21, SCL = GPIO22, 3V3, GND.

  Librerie (Gestione librerie): Adafruit BME680 Library, Adafruit BME280 Library,
  Adafruit BMP280 Library, Adafruit Unified Sensor (se chiede altre librerie, rispondere Installa tutto).
  Schema di partizioni: lasciare "Default 4MB with spiffs" (serve per l'OTA).
  La PRIMA volta lo sketch si carica con il cavo USB; dopo si puo' usare l'OTA.
*/

#include <WiFi.h>
#include <DNSServer.h>
#include <ESPmDNS.h>
#include <WiFiClientSecure.h>
#include <HTTPClient.h>
#include <WebServer.h>
#include <ArduinoOTA.h>
#include <Update.h>
#include <Preferences.h>
#include <esp_system.h>
#include <esp_timer.h>
#include <Wire.h>
#include <time.h>
#include <Adafruit_Sensor.h>
#include "Adafruit_BME680.h"
#include <Adafruit_BME280.h>
#include <Adafruit_BMP280.h>
#if __has_include("segreti.h")
#include "segreti.h"      // facoltativo: solo valori di partenza
#endif
#include "aprs.h"
#include "emoji.h"

// ---------------- valori di partenza (facoltativi, da segreti.h) ----------------
// Se in segreti.h non c'e' niente, la scheda parte "vuota" e si configura dal browser.
#ifdef CHIAMATA
#define DEF_CHIAMATA CHIAMATA
#else
#define DEF_CHIAMATA ""
#endif
#ifdef SSID_PREDEFINITO
#define DEF_SSID_NUM SSID_PREDEFINITO
#else
#define DEF_SSID_NUM 13
#endif
#ifdef LATITUDINE
#define DEF_LAT LATITUDINE
#else
#define DEF_LAT 0.0
#endif
#ifdef LONGITUDINE
#define DEF_LON LONGITUDINE
#else
#define DEF_LON 0.0
#endif
#ifdef QUOTA_M
#define DEF_QUOTA QUOTA_M
#else
#define DEF_QUOTA 0
#endif
#ifdef WIFI_SSID
#define DEF_WIFI_SSID WIFI_SSID
#else
#define DEF_WIFI_SSID ""
#endif
#ifdef WIFI_PASSWORD
#define DEF_WIFI_PASS WIFI_PASSWORD
#else
#define DEF_WIFI_PASS ""
#endif
#ifdef IGATE_IP
#define DEF_IGATE_IP IGATE_IP
#else
#define DEF_IGATE_IP ""
#endif
#ifdef IGATE_NOMINATIVO
#define DEF_IGATE_NOM IGATE_NOMINATIVO
#else
#define DEF_IGATE_NOM ""
#endif
#if defined(WEB_PASSWORD)
#define DEF_PW WEB_PASSWORD
#elif defined(OTA_PASSWORD)
#define DEF_PW OTA_PASSWORD
#else
#define DEF_PW ""
#endif
#ifdef TG_TOKEN
#define DEF_TG_TOKEN TG_TOKEN
#else
#define DEF_TG_TOKEN ""
#endif
#ifdef TG_CHAT_ID
#define DEF_TG_CHAT TG_CHAT_ID
#else
#define DEF_TG_CHAT ""
#endif
#ifndef WEB_UTENTE
#define WEB_UTENTE "admin"        // nome utente per aggiornamento (e Impostazioni, se protette)
#endif

// ---------------- configurazione ----------------
// Valori facoltativi: se non li scrivi in segreti.h valgono questi.
#ifndef NOME_RETE
#define NOME_RETE      "meteo-esp32-igate"   // nome dell'ESP32 in rete e nell'IDE (niente spazi ne' underscore)
#endif
#ifndef PERCORSO_PREDEFINITO
#define PERCORSO_PREDEFINITO "WIDE1-1"       // percorso digipeater (cambiabile dalla pagina Impostazioni)
#endif
#ifndef IGATE_PORTA
#define IGATE_PORTA    8001
#endif
#ifndef SDA_PIN
#define SDA_PIN        21
#endif
#ifndef SCL_PIN
#define SCL_PIN        22
#endif
#ifndef INVIO_IGATE_PREDEFINITO
#define INVIO_IGATE_PREDEFINITO true         // false = il pacchetto viene preparato ma non inviato all'iGate
#endif
#define VERSIONE       "2.1"

const unsigned long LETTURA_MS          = 10000UL;    // lettura sensore
const unsigned long RICERCA_SENSORE_MS  = 60000UL;    // se non c'e' nessun sensore, riprova a cercarlo ogni minuto
const unsigned long INVIO_MS            = 600000UL;   // un pacchetto ogni 10 minuti
const unsigned long PRIMO_INVIO_MS      = 60000UL;    // primo invio dopo 1 minuto
const unsigned long BLOCCO_MAX_MS       = 600000UL;   // misure identiche per 10 min = sensore bloccato
const unsigned long WIFI_ASSENTE_MAX    = 900000UL;   // 15 min senza WiFi = riavvio
// Autoriparazione (v1.7): la scheda spesso sta in un posto scomodo (palo, tetto), deve ripartire da sola
const unsigned long SENZA_INVII_MAX     = 1800000UL;  // 30 min senza nessun invio riuscito all'iGate = riavvio (al massimo 3 volte di fila)
const unsigned long BLOCCO_PROGRAMMA_MS = 120000UL;   // il programma principale non gira da 2 min = riavvio (controllo software)
const int           RICONN_MAX          = 8;          // 8 riconnessioni WiFi in 10 minuti = collegamento instabile = riavvio
const unsigned long RICONN_FINESTRA_MS  = 600000UL;
const unsigned long GUARDIA_AVVIO_MS    = 1200000UL;  // i controlli "instabile" scattano solo dopo 20 min dall'avvio (niente giri di riavvii)
const int           LETTURE_FALLITE_MAX = 10;
const unsigned long PRESSIONE_CAMP_MS   = 600000UL;   // una pressione ogni 10 minuti per la tendenza
const unsigned long TELEGRAM_MS         = 900000UL;   // un messaggio Telegram ogni 15 minuti
const unsigned long PRIMO_TELEGRAM_MS   = 120000UL;   // il primo dopo 2 minuti


// ---------------- stato ----------------
Adafruit_BME680 bme680;
Adafruit_BME280 bme280;
Adafruit_BMP280 bmp280;
WebServer server(80);
DNSServer dns;         // portale di configurazione: tutti i nomi puntano alla scheda
Preferences prefs;

float temp = NAN, hum = NAN, pres = NAN, qnh = NAN;
float tempGrezza = NAN;          // temperatura letta dal sensore, senza correzione
float tempOffset = 0;            // correzione in gradi, da sommare alla temperatura (v2.1)
unsigned long ultimaLettura = 0, ultimoInvio = 0, ultimoCambio = 0, wifiGiuDa = 0;
unsigned long ultimaLetturaOk = 0;
float tempPrec = NAN, humPrec = NAN, presPrec = NAN;
int lettureFallite = 0;
bool primoInvioFatto = false, inviaSubito = false, otaAvviato = false;
unsigned long riavvioQuando = 0;   // se != 0: riavvio programmato (dopo l'aggiornamento)

unsigned long invii = 0, inviFalliti = 0;
String esitoInvio = "ancora nessun invio";
bool esitoOk = false;
String ultimoPacchetto = "";
time_t oraUltimoInvio = 0;

// impostazioni modificabili dalla pagina web (salvate nella memoria dell'ESP32)
uint8_t ssidNum = DEF_SSID_NUM;
String percorso = PERCORSO_PREDEFINITO;
bool telegramAttivo = true;
bool invioIgateAttivo = INVIO_IGATE_PREDEFINITO;
// sensore (v1.9): 0 = automatico, altrimenti il tipo scelto dalla pagina Impostazioni
// (niente enum: il preprocessore dell'IDE Arduino metterebbe i prototipi delle funzioni prima della sua definizione)
const uint8_t S_NESSUNO = 0, S_BMP280 = 1, S_BME280 = 2, S_BME680 = 3;
uint8_t sensoreScelto = 0;       // 0 automatico, 1 BMP280, 2 BME280, 3 BME680
uint8_t indirizzoScelto = 0;     // 0 automatico, oppure 0x76 / 0x77
uint8_t sensore = S_NESSUNO;     // quello trovato e avviato (S_...)
uint8_t indirizzoSensore = 0;
unsigned long ultimaRicercaSensore = 0;
// ultime pressioni misurate (una ogni 10 minuti) per la tendenza a 3 ore; dopo un riavvio servono 3 ore
float storiaP[19];
int nStoria = 0;
unsigned long ultimoCampione = 0;
// configurazione salvata nella memoria della scheda (v2.0)
String wifiSsid, wifiPass, chiamata, igateIp, igateNom, pwAgg, tgToken, tgChat;
double latitudine = 0, longitudine = 0;
bool apAttivo = false;               // rete propria "Meteo-..." accesa (portale di configurazione)
unsigned long apDa = 0, provaWifiDa = 0;
bool mdnsAvviato = false;
float quotaM = DEF_QUOTA;   // metri sul livello del mare, per la pressione ridotta al mare

// Telegram
unsigned long ultimoTelegram = 0, telegramInviati = 0;
bool primoTelegramFatto = false, telegramOk = false;
String esitoTelegram = "ancora nessun messaggio";
time_t oraUltimoTelegram = 0;

// riconnessioni Wi-Fi
int riconnessioni = 0;
long ultimoDistaccoS = -1;
bool wifiPrima = false;
unsigned long distaccoDa = 0;

String nominativo() {
  return ssidNum ? chiamata + "-" + String(ssidNum) : chiamata;
}

// La stazione trasmette solo se nominativo e posizione sono stati scritti.
bool nominativoValido(const String& c) {
  return c.length() >= 3 && c.length() <= 6 && aprsNominativoValido(c.c_str()) && c.indexOf('-') < 0;
}
bool stazioneConfigurata() {
  return nominativoValido(chiamata) && (latitudine != 0.0 || longitudine != 0.0);
}
bool telegramDisponibile() { return tgToken.length() > 10 && tgChat.length() > 0; }
bool ipValido(const String& s) { IPAddress a; return s.length() >= 7 && a.fromString(s); }

String htmlEsc(const String& t) {
  String r;
  r.reserve(t.length() + 8);
  for (size_t i = 0; i < t.length(); i++) {
    char c = t[i];
    if (c == '&') r += "&amp;"; else if (c == '<') r += "&lt;"; else if (c == '>') r += "&gt;";
    else if (c == '"') r += "&quot;"; else if (c == '\'') r += "&#39;"; else r += c;
  }
  return r;
}

// ---------------- sensore: riconoscimento e lettura (v1.9) ----------------
const char* nomeSensore(uint8_t t) {
  switch (t) {
    case S_BMP280: return "BMP280";
    case S_BME280: return "BME280";
    case S_BME680: return "BME680";
    default:       return "nessuno";
  }
}

bool haUmidita() { return sensore == S_BME280 || sensore == S_BME680; }

String commento() {
#ifdef COMMENTO
  return String(COMMENTO);
#else
  return String(" Meteo ESP32 ") + nomeSensore(sensore);
#endif
}

// Legge il registro 0xD0 (codice del chip): -1 se all'indirizzo non risponde niente.
int leggiIdChip(uint8_t addr) {
  Wire.beginTransmission(addr);
  Wire.write((uint8_t)0xD0);
  if (Wire.endTransmission(false) != 0) return -1;
  if (Wire.requestFrom((int)addr, 1) != 1) return -1;
  return Wire.read();
}

uint8_t tipoDaId(int id) {
  if (id == 0x56 || id == 0x57 || id == 0x58) return S_BMP280;
  if (id == 0x60) return S_BME280;
  if (id == 0x61) return S_BME680;
  return S_NESSUNO;
}

bool avviaTipo(uint8_t t, uint8_t addr, int id) {
  switch (t) {
    case S_BMP280:
      if (!bmp280.begin(addr, id > 0 ? id : 0x58)) return false;
      bmp280.setSampling(Adafruit_BMP280::MODE_NORMAL, Adafruit_BMP280::SAMPLING_X2,
                         Adafruit_BMP280::SAMPLING_X4, Adafruit_BMP280::FILTER_X4, Adafruit_BMP280::STANDBY_MS_500);
      return true;
    case S_BME280:
      if (!bme280.begin(addr)) return false;
      bme280.setSampling(Adafruit_BME280::MODE_NORMAL, Adafruit_BME280::SAMPLING_X2, Adafruit_BME280::SAMPLING_X4,
                         Adafruit_BME280::SAMPLING_X2, Adafruit_BME280::FILTER_X4, Adafruit_BME280::STANDBY_MS_500);
      return true;
    case S_BME680:
      if (!bme680.begin(addr)) return false;
      bme680.setTemperatureOversampling(BME680_OS_8X);
      bme680.setHumidityOversampling(BME680_OS_2X);
      bme680.setPressureOversampling(BME680_OS_4X);
      bme680.setIIRFilterSize(BME680_FILTER_SIZE_3);
      bme680.setGasHeater(0, 0);   // niente riscaldatore del gas: non serve e scalda il sensore
      return true;
    default:
      return false;
  }
}

// Cerca e avvia il sensore. Automatico: guarda 0x76 e 0x77 e legge il codice del chip.
// Se l'utente ha scelto un tipo, prova quello (anche se il codice del chip non lo conferma).
bool avviaSensore() {
  sensore = S_NESSUNO;
  indirizzoSensore = 0;
  const uint8_t indirizzi[2] = {0x76, 0x77};
  for (uint8_t addr : indirizzi) {
    if (indirizzoScelto && addr != indirizzoScelto) continue;
    int id = leggiIdChip(addr);
    if (id < 0) continue;
    uint8_t t = sensoreScelto ? sensoreScelto : tipoDaId(id);
    if (t == S_NESSUNO) continue;
    if (avviaTipo(t, addr, id)) {
      sensore = t;
      indirizzoSensore = addr;
      Serial.printf("Sensore: %s a 0x%02X (codice chip 0x%02X)\n", nomeSensore(t), addr, id);
      return true;
    }
  }
  Serial.println("Nessun sensore trovato: controllare i collegamenti.");
  return false;
}

// Legge temperatura, umidita' (NAN se il sensore non la misura) e pressione.
bool leggiSensore() {
  float t = NAN, u = NAN, p = NAN;
  switch (sensore) {
    case S_BMP280:
      t = bmp280.readTemperature();
      p = bmp280.readPressure() / 100.0f;
      break;
    case S_BME280:
      t = bme280.readTemperature();
      u = bme280.readHumidity();
      p = bme280.readPressure() / 100.0f;
      break;
    case S_BME680:
      if (!bme680.performReading()) return false;
      t = bme680.temperature;
      u = bme680.humidity;
      p = bme680.pressure / 100.0f;
      break;
    default:
      return false;
  }
  if (isnan(t) || isnan(p) || p < 300 || p > 1100) return false;
  if (sensore != S_BMP280 && (isnan(u) || u < 0 || u > 100)) return false;
  tempGrezza = t;
  temp = t + tempOffset;
  hum = u;
  pres = p;
  return true;
}

bool diverso(float a, float b) { return isnan(a) != isnan(b) || (!isnan(a) && a != b); }

// ---------------- punto di rugiada (v1.8) ----------------
// Formula di Magnus (la stessa di aprs.fi): NAN se i dati non sono validi.
float puntoRugiada(float tC, float umid) {
  if (isnan(tC) || isnan(umid) || umid <= 0 || umid > 100) return NAN;
  const float b = 17.62f, c = 243.12f;
  float g = logf(umid / 100.0f) + (b * tC) / (c + tC);
  return c * g / (b - g);
}

// ---------------- autoriparazione ----------------
RTC_NOINIT_ATTR uint32_t motivoRtc;          // sopravvive ai riavvii da programma
const uint32_t MOTIVO_MAGIC = 0xA5C30000UL;  // segno "riavvio per blocco del programma"
bool avvioPerBlocco = false;
volatile unsigned long ultimoGiroLoop = 0;   // aggiornato a ogni giro del programma principale
unsigned long ultimoInvioRiuscito = 0;       // millis() dell'ultimo invio riuscito all'iGate
unsigned long riconnTempi[RICONN_MAX];
unsigned long riconnIdx = 0;

// Controllo software indipendente dal programma principale (gira nel task dei timer di sistema):
// se il programma principale non gira piu' da BLOCCO_PROGRAMMA_MS, riavvia la scheda.
static void controlloBlocco(void*) {
  if (millis() - ultimoGiroLoop > BLOCCO_PROGRAMMA_MS) {
    motivoRtc = MOTIVO_MAGIC | 1;
    esp_restart();
  }
}

// ---------------- utilita' ----------------
void riavvia(const char* motivo) {
  Serial.printf("Riavvio automatico: %s\n", motivo);
  prefs.putString("motivo", motivo);
  prefs.putUInt("n", prefs.getUInt("n", 0) + 1);
  delay(500);
  ESP.restart();
}

String oraTesto(time_t t) {
  if (t < 1700000000) return "--";
  struct tm tmv;
  localtime_r(&t, &tmv);
  char b[24];
  strftime(b, sizeof b, "%d/%m %H:%M", &tmv);
  return String(b);
}

String durata(unsigned long s) {
  String r;
  if (s >= 86400) { r += String(s / 86400) + " g "; s %= 86400; }
  r += String(s / 3600) + " h " + String((s % 3600) / 60) + " min";
  return r;
}

String motivoAvvio() {
  switch (esp_reset_reason()) {
    case ESP_RST_POWERON:  return "accensione";
    case ESP_RST_SW:       return avvioPerBlocco ? "blocco del programma (riavvio dal controllo software)" : "riavvio da programma";
    case ESP_RST_PANIC:    return "errore del programma";
    case ESP_RST_INT_WDT:
    case ESP_RST_TASK_WDT:
    case ESP_RST_WDT:      return "blocco del programma (watchdog)";
    case ESP_RST_BROWNOUT: return "tensione di alimentazione troppo bassa";
    default:               return "altro";
  }
}

// ---------------- invio KISS ----------------
bool inviaKiss() {
  esitoOk = false;
  if (!stazioneConfigurata()) {
    esitoInvio = "nessun invio: stazione non configurata (scrivi nominativo e posizione in Impostazioni)";
    return false;
  }
  if (isnan(temp) || isnan(pres) || (haUmidita() && isnan(hum))) {
    esitoInvio = "nessun invio: il sensore non ha misure valide";
    return false;
  }
  if (invioIgateAttivo && !ipValido(igateIp)) {
    esitoInvio = "nessun invio: manca l'indirizzo IP dell'iGate (Impostazioni)";
    return false;
  }
  if (invioIgateAttivo && WiFi.status() != WL_CONNECTED) {
    esitoInvio = "nessun invio: WiFi non connesso";
    return false;
  }

  char info[140];
  aprsMeteo(info, sizeof info, latitudine, longitudine, temp, hum, qnh, commento().c_str());

  uint8_t frame[260];
  size_t n = aprsKiss(frame, sizeof frame, nominativo().c_str(), "APRS", percorso.c_str(), info);
  if (n == 0) {
    esitoInvio = "errore: pacchetto non valido";
    return false;
  }

  ultimoPacchetto = nominativo() + ">APRS" + (percorso.length() ? "," + percorso : String("")) + ":" + info;
  oraUltimoInvio = time(nullptr);

  if (!invioIgateAttivo) {
    esitoInvio = "invio all'iGate disattivato: pacchetto preparato ma non inviato";
    Serial.println("Pacchetto (non inviato): " + ultimoPacchetto);
    return false;
  }

  WiFiClient c;
  if (!c.connect(igateIp.c_str(), IGATE_PORTA, 5000)) {
    inviFalliti++;
    esitoInvio = "iGate non raggiungibile sulla porta 8001 (controllare che il TNC server sia acceso)";
    Serial.println(esitoInvio);
    return false;
  }
  c.write(frame, n);
  c.flush();
  delay(300);
  c.stop();

  invii++;
  esitoInvio = "inviato all'iGate";
  esitoOk = true;
  ultimoInvioRiuscito = millis();
  if (prefs.getUChar("rbInvii", 0)) prefs.putUChar("rbInvii", 0);   // un invio e' riuscito: si riparte da zero
  Serial.println("Inviato: " + ultimoPacchetto);
  return true;
}

// ---------------- tendenza della pressione ----------------
void registraPressione(float p) {
  for (int i = 18; i > 0; i--) storiaP[i] = storiaP[i - 1];
  storiaP[0] = p;
  if (nStoria < 19) nStoria++;
}

// variazione della pressione rispetto a 3 ore fa; false se non ci sono ancora 3 ore di dati
bool tendenza3h(float& d) {
  if (nStoria < 19 || isnan(pres)) return false;
  d = pres - storiaP[18];
  return true;
}

// ---------------- Telegram ----------------
// Messaggio con temperatura, umidita, pressione e tendenza di questa stazione.
String urlCodifica(const String& s) {
  String r;
  r.reserve(s.length() * 3);
  for (size_t i = 0; i < s.length(); i++) {
    uint8_t ch = (uint8_t)s[i];
    if ((ch >= 'a' && ch <= 'z') || (ch >= 'A' && ch <= 'Z') || (ch >= '0' && ch <= '9') ||
        ch == '-' || ch == '_' || ch == '.' || ch == '~') {
      r += (char)ch;
    } else {
      char b[4];
      snprintf(b, sizeof b, "%%%02X", ch);
      r += b;
    }
  }
  return r;
}

bool inviaTelegram() {
  telegramOk = false;
  if (isnan(temp) || isnan(pres) || (haUmidita() && isnan(hum))) {
    esitoTelegram = "nessun messaggio: il sensore non ha misure valide";
    return false;
  }
  if (WiFi.status() != WL_CONNECTED) {
    esitoTelegram = "nessun messaggio: WiFi non connesso";
    return false;
  }
  float d = 0;
  bool haTrend = tendenza3h(d);
  String msg = "🌳 Meteo " + nominativo() + "\n";
  msg += String(emojiTemp(temp)) + " Temp: " + String(temp, 1) + " °C\n";
  if (!isnan(hum)) msg += String(emojiUmid(hum)) + " Umidità: " + String(hum, 1) + " %\n";
  float rug = puntoRugiada(temp, hum);
  if (!isnan(rug)) {
    msg += "💧 Rugiada: " + String(rug, 1) + " °C";
    if (temp - rug <= 2.0f) msg += temp <= 3.0f ? "  ⚠️ vicina alla temperatura: possibile brina o nebbia" : "  ⚠️ vicina alla temperatura: possibile nebbia";
    msg += "\n";
  }
  msg += String(haTrend ? emojiTrend(d) : "🔵") + " Pressione: " + String(pres, 1) + " hPa (mare " + String(qnh, 1) + ")";
  if (haTrend) msg += ", " + String(d > 0 ? "+" : "") + String(d, 1) + " hPa in 3 ore";
  msg += "\n";
  if (haTrend) {
    const char *em, *testo;
    previsione(qnh, d, hum, &em, &testo);
    msg += String(em) + " Tendenza: " + testo;
  } else {
    msg += "🕓 Tendenza: in calcolo (servono 3 ore dall'avvio)";
  }

  WiFiClientSecure client;
  client.setInsecure();   // niente controllo del certificato (basta per un bot di avvisi)
  HTTPClient http;
  http.setTimeout(8000);
  if (!http.begin(client, "https://api.telegram.org/bot" + tgToken + "/sendMessage")) {
    esitoTelegram = "errore: connessione a Telegram non avviata";
    return false;
  }
  http.addHeader("Content-Type", "application/x-www-form-urlencoded");
  int code = http.POST("chat_id=" + tgChat + "&text=" + urlCodifica(msg));
  http.end();
  oraUltimoTelegram = time(nullptr);
  if (code == 200) {
    telegramInviati++;
    telegramOk = true;
    esitoTelegram = "inviato";
    Serial.println("Telegram inviato");
    return true;
  }
  esitoTelegram = "errore Telegram (codice " + String(code) + "): riprovo al prossimo giro";
  Serial.println(esitoTelegram);
  return false;
}

// ---------------- pagine web ----------------
// Stile ispirato alla pagina di configurazione dell'iGate: barra rossa, menu a sinistra,
// riquadri scuri. Rosso piu' scuro e caratteri grandi per avere un contrasto alto.
const char CSS[] PROGMEM =
  ":root[data-tema=scuro]{--sf:#14171c;--ri:#1e2228;--bo:#4a515c;--te:#f2f2f2;--sb:#aeb6c2;--ac:#7cc4ff;--ok:#5fe08a;--no:#ff8a80}"
  ":root[data-tema=chiaro]{--sf:#eceff3;--ri:#fff;--bo:#8a93a0;--te:#111;--sb:#3a4350;--ac:#003f8a;--ok:#005a22;--no:#a00000}"
  "*{box-sizing:border-box}"
  "body{margin:0;background:var(--sf);color:var(--te);font:18px/1.45 Arial,Helvetica,sans-serif}"
  "header{background:#9b1c1c;color:#fff;padding:12px 18px;display:flex;align-items:center;justify-content:space-between;gap:10px}"
  "header h1{margin:0;font-size:24px}"
  "header button{font-size:16px;padding:8px 12px;background:#fff;color:#9b1c1c;border:0;border-radius:6px;font-weight:bold;cursor:pointer}"
  ".cont{display:flex;align-items:flex-start}"
  "nav{width:210px;padding:14px 10px;flex-shrink:0}"
  "nav a{display:block;padding:11px 14px;margin-bottom:6px;color:var(--te);text-decoration:none;border-radius:8px;border:1px solid transparent}"
  "nav a.at{background:#9b1c1c;color:#fff;font-weight:bold}"
  "nav a:hover{border-color:var(--bo)}"
  "main{flex:1;padding:14px 18px;min-width:0;max-width:900px}"
  ".ri{background:var(--ri);border:1px solid var(--bo);border-radius:10px;padding:14px 18px;margin-bottom:16px}"
  ".ri h2{margin:0 0 10px;font-size:21px}"
  ".dati{display:flex;flex-wrap:wrap;gap:14px;margin-bottom:16px}"
  ".dato{flex:1;min-width:190px;background:var(--ri);border:1px solid var(--bo);border-radius:10px;padding:12px 18px}"
  ".dato span{display:block;color:var(--sb);font-size:16px}"
  ".dato b{font-size:40px}"
  "table{border-collapse:collapse;width:100%}"
  "td{border-bottom:1px solid var(--bo);padding:8px 4px;vertical-align:top}"
  "tr:last-child td{border-bottom:0}"
  "td:first-child{color:var(--sb);width:42%}"
  ".ok{color:var(--ok);font-weight:bold}.no{color:var(--no);font-weight:bold}"
  "code{display:block;background:var(--sf);border:1px solid var(--bo);border-radius:6px;padding:10px;word-break:break-all;font-size:16px}"
  "button.az,input[type=submit]{font-size:18px;padding:10px 18px;background:#9b1c1c;color:#fff;border:0;border-radius:6px;cursor:pointer}"
  "input[type=text],input[type=password],input[type=number],select{font-size:18px;padding:8px;width:100%;max-width:420px;"
  "background:var(--sf);color:var(--te);border:1px solid var(--bo);border-radius:6px}"
  "label.l{display:block;margin:12px 0 4px;color:var(--sb)}"
  "input[type=file]{font-size:16px;color:var(--te);margin:8px 0;max-width:100%}"
  "a{color:var(--ac)}p{margin:8px 0}.pi{color:var(--sb);font-size:16px}"
  "@media(max-width:720px){.cont{display:block}nav{width:auto;display:flex;flex-wrap:wrap;gap:6px;padding:10px 12px}"
  "nav a{margin:0}.dato b{font-size:34px}}";

const char* VOCI[][2] = {
  {"/", "Meteo"}, {"/aprs", "Invio APRS"}, {"/rete", "Rete"}, {"/impostazioni", "Impostazioni"}, {"/sistema", "Sistema"}
};

String riga(const String& etichetta, const String& valore) {
  return "<tr><td>" + etichetta + "</td><td>" + valore + "</td></tr>";
}

String segnale(int rssi) {
  if (rssi > -60) return "ottimo";
  if (rssi > -70) return "buono";
  if (rssi > -80) return "discreto";
  return "debole";
}

String valore(float v, int dec, const char* unita) {
  if (isnan(v)) return "--";
  return String(v, dec) + " " + unita;
}

// Cornice comune a tutte le pagine. aggiorna = ricarica da sola ogni 10 secondi.
void invia(const char* attiva, const String& corpo, bool aggiorna = true) {
  String h;
  h.reserve(corpo.length() + 3200);
  h += F("<!DOCTYPE html><html lang='it' data-tema='scuro'><head><meta charset='utf-8'>"
         "<meta name='viewport' content='width=device-width,initial-scale=1'>");
  if (aggiorna) h += F("<meta http-equiv='refresh' content='10'>");
  h += "<title>" + String(chiamata.length() ? nominativo() + " " : "") + "Stazione Meteo</title>";
  h += F("<script>try{document.documentElement.setAttribute('data-tema',localStorage.getItem('tema')||'scuro')}catch(e){}"
         "function tema(){var r=document.documentElement,t=r.getAttribute('data-tema')=='scuro'?'chiaro':'scuro';"
         "r.setAttribute('data-tema',t);try{localStorage.setItem('tema',t)}catch(e){}}</script><style>");
  h += FPSTR(CSS);
  h += F("</style></head><body><header><h1>");
  if (chiamata.length()) { h += nominativo(); h += F(" &middot; "); }
  h += F("Stazione Meteo</h1>"
         "<button onclick='tema()' title='Cambia tra tema scuro e chiaro'>Chiaro / Scuro</button></header>"
         "<div class='cont'><nav>");
  for (auto& v : VOCI) {
    h += "<a href='" + String(v[0]) + "'" + (strcmp(v[0], attiva) == 0 ? " class='at'" : "") + ">" + v[1] + "</a>";
  }
  h += F("</nav><main>");
  if (!stazioneConfigurata() && strcmp(attiva, "/impostazioni") != 0)
    h += F("<div class='ri'><p class='no'>Stazione non ancora configurata: apri <a href='/impostazioni'>Impostazioni</a> "
           "e scrivi nominativo e posizione. Finch&eacute; non lo fai non trasmette niente.</p></div>");
  h += corpo;
  h += F("</main></div></body></html>");
  server.send(200, "text/html", h);
}

void paginaMeteo() {
  String c;
  c += F("<div class='dati'>");
  c += "<div class='dato'><span>Temperatura</span><b>" + valore(temp, 1, "&deg;C") + "</b></div>";
  float rug = puntoRugiada(temp, hum);
  if (haUmidita()) {
    c += "<div class='dato'><span>Umidit&agrave;</span><b>" + valore(hum, 0, "%") + "</b></div>";
    c += "<div class='dato'><span>Punto di rugiada</span><b>" + valore(rug, 1, "&deg;C") + "</b></div>";
  }
  c += "<div class='dato'><span>Pressione (livello del mare)</span><b>" + valore(qnh, 1, "hPa") + "</b></div>";
  c += F("</div><div class='ri'><h2>Dettagli</h2><table>");
  c += riga("Pressione misurata", valore(pres, 1, "hPa") + " a " + String(quotaM, 0) + " m di quota");
  if (!isnan(rug)) {
    float dist = temp - rug;
    c += riga("Distanza dalla rugiada", String(dist, 1) + " &deg;C" +
              (dist <= 2.0f ? String(" &nbsp; <span class='no'>vicina: possibile nebbia") + (temp <= 3.0f ? " o brina" : "") + "</span>" : String("")));
  }
  if (sensore == S_NESSUNO) {
    c += riga("Sensore", "<span class='no'>nessun sensore trovato</span>: controlla i collegamenti (SDA, SCL, 3V3, GND). "
                         "Lo cerco di nuovo ogni minuto.");
  } else {
    c += riga("Sensore", String(nomeSensore(sensore)) + " (indirizzo 0x" + String(indirizzoSensore, HEX) + "): " +
              (isnan(temp) ? String("<span class='no'>nessuna misura valida</span>")
                           : "<span class='ok'>funziona</span>, ultima misura " +
                             String((millis() - ultimaLetturaOk) / 1000) + " secondi fa"));
    if (!haUmidita()) c += riga("Umidit&agrave;", "questo sensore non la misura (nel pacchetto APRS esce h..)");
  }
  c += riga("Ora", oraTesto(time(nullptr)));
  c += F("</table></div><p class='pi'>La pagina si aggiorna da sola ogni 10 secondi.</p>");
  invia("/", c);
}

void paginaAprs() {
  String prossimo;
  if (!primoInvioFatto) {
    prossimo = "tra circa " + String(PRIMO_INVIO_MS > millis() ? (PRIMO_INVIO_MS - millis()) / 1000 : 0) + " secondi";
  } else {
    unsigned long passato = millis() - ultimoInvio;
    prossimo = "tra circa " + String(INVIO_MS > passato ? (INVIO_MS - passato) / 60000 + 1 : 0) + " minuti";
  }
  String c;
  c += F("<div class='ri'><h2>Ultimo invio</h2><table>");
  c += riga("Quando", oraUltimoInvio ? oraTesto(oraUltimoInvio) : String("--"));
  c += riga("Esito", "<span class='" + String(esitoOk ? "ok" : (invioIgateAttivo ? "no" : "pi")) + "'>" + esitoInvio + "</span>");
  c += riga("Pacchetti inviati", String(invii) + " (falliti: " + String(inviFalliti) + ")");
  c += riga("Prossimo invio", prossimo);
  c += F("</table></div><div class='ri'><h2>Ultimo pacchetto APRS</h2><code>");
  c += ultimoPacchetto.length() ? ultimoPacchetto : String("nessuno ancora");
  c += F("</code></div><div class='ri'><h2>Impostazioni</h2><table>");
  c += riga("Nominativo", nominativo());
  c += riga("Posizione", String(latitudine, 6) + ", " + String(longitudine, 6) + " (quota " + String(quotaM, 0) + " m)");
  c += riga("Percorso", percorso.length() ? percorso : String("nessuno"));
  c += riga("Invio all'iGate", invioIgateAttivo ? "<span class='ok'>attivo</span>" : "<span class='no'>DISATTIVATO</span> (si cambia da Impostazioni)");
  c += riga("Destinazione", "iGate " + htmlEsc(igateNom) + ", " + htmlEsc(igateIp) + ", porta KISS " + String(IGATE_PORTA));
  c += riga("Frequenza di invio", "ogni " + String(INVIO_MS / 60000) + " minuti");
  c += F("</table></div><div class='ri'><h2>Telegram</h2><table>");
  if (telegramDisponibile()) {
  c += riga("Messaggi ogni 15 minuti", telegramAttivo ? "<span class='ok'>attivi</span>" : "<span class='no'>spenti</span>");
  c += riga("Ultimo messaggio", oraUltimoTelegram ? oraTesto(oraUltimoTelegram) : String("--"));
  c += riga("Esito", "<span class='" + String(telegramOk ? "ok" : "no") + "'>" + esitoTelegram + "</span>");
  c += riga("Messaggi inviati", String(telegramInviati));
  } else {
  c += riga("Stato", "<span class='no'>non configurato</span> (token e chat id si scrivono in Impostazioni)");
  }
  c += F("</table></div><div class='ri'><h2>Invia subito</h2>"
         "<form method='post' action='/invia'><button class='az'>Invia un pacchetto adesso</button></form></div>");
  invia("/aprs", c);
}

void paginaRete() {
  bool ok = WiFi.status() == WL_CONNECTED;
  String c;
  c += F("<div class='ri'><h2>WiFi</h2><table>");
  c += riga("Stato", ok ? "<span class='ok'>connesso</span>" : "<span class='no'>NON connesso</span>");
  if (ok) {
    c += riga("Rete", WiFi.SSID());
    c += riga("Segnale", String(WiFi.RSSI()) + " dBm (" + segnale(WiFi.RSSI()) + ")");
    c += riga("Indirizzo", WiFi.localIP().toString());
    c += riga("Router", WiFi.gatewayIP().toString());
  }
  c += riga("Nome in rete", NOME_RETE);
  c += riga("Indirizzo fisico (MAC)", WiFi.macAddress());
  c += F("</table></div><div class='ri'><h2>iGate</h2><table>");
  c += riga("Destinazione KISS", htmlEsc(igateIp) + ":" + String(IGATE_PORTA));
  c += riga("Ultima connessione", esitoOk ? "<span class='ok'>riuscita</span>"
                                           : (invii + inviFalliti == 0 ? String("ancora nessuna") : String("<span class='no'>non riuscita</span>")));
  c += F("</table></div><div class='ri'><h2>Riconnessioni</h2><table>");
  c += riga("Riconnessioni WiFi dall'avvio", String(riconnessioni) +
            (ultimoDistaccoS >= 0 ? " (ultimo distacco: " + String(ultimoDistaccoS) + " s)" : String("")));
  c += F("</table></div>");
  invia("/rete", c);
}

void paginaSistema() {
  String c;
  c += F("<div class='ri'><h2>Stazione</h2><table>");
  c += riga("Programma", "versione " VERSIONE);
  c += riga("Acceso da", durata(millis() / 1000));
  c += riga("Motivo dell'ultimo avvio", motivoAvvio());
  c += riga("Riavvii automatici", String(prefs.getUInt("n", 0)) +
            (prefs.getUInt("n", 0) ? " (ultimo motivo: " + prefs.getString("motivo", "-") + ")" : String("")));
  c += riga("Sensore", sensore == S_NESSUNO ? String("<span class='no'>nessuno trovato</span>")
                                            : String(nomeSensore(sensore)) + " a 0x" + String(indirizzoSensore, HEX));
  c += riga("Ultimo invio riuscito all'iGate", invioIgateAttivo ? durata((millis() - ultimoInvioRiuscito) / 1000) + " fa"
                                                                : String("invio disattivato"));
  c += riga("Memoria libera", String(ESP.getFreeHeap() / 1024) + " kB");
  c += F("</table></div><div class='ri'><h2>Aggiornamento senza cavo</h2>"
         "<p>Dall'IDE Arduino: scegliere la porta di rete <b>" NOME_RETE "</b> e caricare come al solito "
         "(chiede la password OTA).</p>"
         "<p>Dal browser: <a href='/aggiorna'>pagina di aggiornamento</a> (chiede nome utente e password).</p></div>");
  c += F("<div class='ri'><h2>Dati in formato JSON</h2><p><a href='/dati'>/dati</a></p></div>");
  invia("/sistema", c, false);
}

void paginaDati() {
  String j = "{\"temp\":" + (isnan(temp) ? String("null") : String(temp, 2)) +
             ",\"hum\":" + (isnan(hum) ? String("null") : String(hum, 1)) +
             ",\"rugiada\":" + (isnan(puntoRugiada(temp, hum)) ? String("null") : String(puntoRugiada(temp, hum), 1)) +
             ",\"pres\":" + (isnan(pres) ? String("null") : String(pres, 1)) +
             ",\"qnh\":" + (isnan(qnh) ? String("null") : String(qnh, 1)) +
             ",\"sensore\":\"" + String(nomeSensore(sensore)) + "\"" +
             ",\"invii\":" + String(invii) +
             ",\"falliti\":" + String(inviFalliti) +
             ",\"rssi\":" + String(WiFi.RSSI()) +
             ",\"uptime_s\":" + String(millis() / 1000) +
             ",\"avvio\":\"" + motivoAvvio() + "\"}";
  server.send(200, "application/json", j);
}

void paginaInvia() {
  inviaSubito = true;
  server.sendHeader("Location", "/aprs");
  server.send(303);
}

// ---------------- rete propria e portale di configurazione (v2.0) ----------------
// Se la scheda non ha un Wi-Fi o non riesce a collegarsi, accende una rete tutta sua
// (Meteo-Setup-XXXX, poi Meteo-NOMINATIVO-SSID): ci si collega col telefono e si apre la pagina.
String nomeAp() {
  if (stazioneConfigurata()) return "Meteo-" + nominativo();
  uint8_t m[6];
  WiFi.macAddress(m);
  char b[8];
  snprintf(b, sizeof b, "%02X%02X", m[4], m[5]);
  return String("Meteo-Setup-") + b;
}

void avviaAp() {
  if (apAttivo) return;
  WiFi.mode(WIFI_AP_STA);
  WiFi.softAP(nomeAp().c_str());
  dns.start(53, "*", WiFi.softAPIP());
  apAttivo = true;
  apDa = millis();
  Serial.println("Rete propria accesa: " + nomeAp() + " (pagina: http://192.168.4.1)");
}

void fermaAp() {
  if (!apAttivo) return;
  dns.stop();
  WiFi.softAPdisconnect(true);
  WiFi.mode(WIFI_STA);
  apAttivo = false;
  Serial.println("Rete propria spenta");
}

void nonTrovato() {
  if (apAttivo) {   // portale: qualunque indirizzo apre la pagina di configurazione
    server.sendHeader("Location", "http://" + WiFi.softAPIP().toString() + "/impostazioni");
    server.send(302, "text/plain", "");
  } else {
    server.send(404, "text/plain", "Pagina non trovata");
  }
}

// Stato del collegamento Wi-Fi, per la pagina che aspetta il risultato.
void paginaWifi() {
  bool ok = WiFi.status() == WL_CONNECTED;
  const char* st = ok ? "ok" : (millis() - provaWifiDa < 25000UL ? "prova" : "no");
  server.send(200, "application/json", String("{\"st\":\"") + st + "\",\"ip\":\"" + (ok ? WiFi.localIP().toString() : String("")) +
              "\",\"ssid\":\"" + htmlEsc(WiFi.SSID()) + "\"}");
}

void paginaConnessione() {
  String c;
  c += F("<div class='ri'><h2>Collegamento al Wi-Fi</h2><p id='t'>Un momento, la stazione si sta collegando...</p>"
         "<p id='u' class='pi'></p></div>"
         "<script>function v(){fetch('/wifi').then(r=>r.json()).then(function(j){var t=document.getElementById('t'),u=document.getElementById('u');"
         "if(j.st=='ok'){t.innerHTML='<span class=ok>Collegata!</span> Indirizzo della stazione: <b>http://'+j.ip+'</b>';"
         "u.innerHTML='Scrivilo da qualche parte. Ora ricollega il telefono o il PC al tuo Wi-Fi di casa e apri quell\\'indirizzo "
         "(oppure http://" NOME_RETE ".local). La rete Meteo-... della stazione si spegne da sola.';return}"
         "if(j.st=='no'){t.innerHTML='<span class=no>Non riesco a collegarmi.</span> Controlla nome e password della rete.';"
         "u.innerHTML='<a href=/impostazioni>Torna alle Impostazioni</a>';return}"
         "setTimeout(v,2000)}).catch(function(){setTimeout(v,2000)})}v();</script>");
  invia("/impostazioni", c, false);
}

// ---------------- impostazioni ----------------
// Di default aperte a chi e' nella rete. Con  #define IMPOSTAZIONI_CON_PASSWORD  in segreti.h
// chiedono nome utente e password (quella scelta qui). L'aggiornamento del programma (/aggiorna)
// chiede SEMPRE la password: li' si puo' caricare un programma nuovo sulla scheda.
bool impostazioniAutorizzate() {
#ifdef IMPOSTAZIONI_CON_PASSWORD
  if (pwAgg.length() == 0) return true;
  return server.authenticate(WEB_UTENTE, pwAgg.c_str());
#else
  return true;
#endif
}
const char* PERCORSI[] = {"", "WIDE1-1", "WIDE2-1", "WIDE1-1,WIDE2-1"};

void paginaImpostazioni() {
  if (!impostazioniAutorizzate()) return server.requestAuthentication();
  String c;
  if (server.hasArg("ok")) c += F("<div class='ri'><p class='ok'>Impostazioni salvate.</p></div>");
  if (server.hasArg("errore")) c += "<div class='ri'><p class='no'>" + htmlEsc(server.arg("errore")) + "</p></div>";
  c += F("<form method='post' action='/impostazioni'>");

  // ----- Wi-Fi
  String reti;
  if (apAttivo || server.hasArg("scan")) {
    int n = WiFi.scanNetworks();
    for (int i = 0; i < n; i++) reti += "<option value=\"" + htmlEsc(WiFi.SSID(i)) + "\">";
    WiFi.scanDelete();
  }
  c += F("<div class='ri'><h2>Wi-Fi</h2><p>Stato: ");
  if (WiFi.status() == WL_CONNECTED) c += "<span class='ok'>collegata a " + htmlEsc(WiFi.SSID()) + "</span>, indirizzo " + WiFi.localIP().toString();
  else c += F("<span class='no'>non collegata</span>");
  c += F("</p><label class='l'>Nome della rete (solo 2,4 GHz)</label><input type='text' name='wssid' list='reti' maxlength='32' value=\"");
  c += htmlEsc(wifiSsid);
  c += "\"><datalist id='reti'>" + reti + "</datalist>";
  c += F("<label class='l'>Password della rete</label><input type='password' name='wpass' maxlength='63' "
         "placeholder='vuota = non cambiarla'>"
         "<p class='pi'><a href='/impostazioni?scan=1'>Cerca le reti Wi-Fi vicine</a> "
         "(poi tocca il campo del nome per scegliere dall'elenco).</p></div>");

  // ----- stazione
  String nome = chiamata.length() ? chiamata : String("NOMINATIVO");
  c += F("<div class='ri'><h2>La tua stazione</h2><label class='l'>Nominativo (senza il trattino)</label>"
         "<input type='text' name='call' maxlength='6' style='text-transform:uppercase' value=\"");
  c += htmlEsc(chiamata);
  c += F("\"><label class='l'>Numero dopo il trattino (SSID)</label><select name='ssid'>");
  for (int i = 0; i <= 15; i++) {
    c += "<option value='" + String(i) + "'" + (i == ssidNum ? " selected" : "") + ">" + htmlEsc(nome) +
         (i ? "-" + String(i) : String(" (senza numero)")) + "</option>";
  }
  c += F("</select><p class='pi'>Se lo cambi, su aprs.fi nasce una stazione nuova con il nuovo nome; "
         "quella vecchia resta visibile per un po' di tempo.</p>"
         "<label class='l'>Latitudine (gradi con il punto, es. 43.7695604; sud = meno)</label>"
         "<input type='text' name='lat' inputmode='decimal' maxlength='12' value=\"");
  if (latitudine != 0.0 || longitudine != 0.0) c += String(latitudine, 6);
  c += F("\"><label class='l'>Longitudine (es. 11.2558136; ovest = meno)</label>"
         "<input type='text' name='lon' inputmode='decimal' maxlength='12' value=\"");
  if (latitudine != 0.0 || longitudine != 0.0) c += String(longitudine, 6);
  c += F("\"><label class='l'>Quota: altezza del sensore sul livello del mare, in metri</label>"
         "<input type='number' name='quota' min='0' max='3000' step='1' value=\"");
  c += String(quotaM, 0);
  c += F("\"><p class='pi'>Serve a portare la pressione al livello del mare (1 hPa ogni 8 metri circa). "
         "Regolala finch&eacute; il valore coincide con le stazioni vicine.</p></div>");

  // ----- iGate e percorso
  c += F("<div class='ri'><h2>iGate</h2><p><label><input type='checkbox' name='igate' value='1'");
  if (invioIgateAttivo) c += F(" checked");
  c += F("> Manda il pacchetto meteo all'iGate (porta ");
  c += String(IGATE_PORTA);
  c += F(")</label></p><label class='l'>Indirizzo IP dell'iGate (es. 192.168.1.10)</label>"
         "<input type='text' name='iip' inputmode='decimal' maxlength='15' value=\"");
  c += htmlEsc(igateIp);
  c += F("\"><label class='l'>Nominativo dell'iGate (solo per ricordo, es. IU5XYZ-10)</label>"
         "<input type='text' name='inom' maxlength='9' style='text-transform:uppercase' value=\"");
  c += htmlEsc(igateNom);
  c += F("\"><p class='pi'>Se togli la spunta, il pacchetto viene preparato e si vede nella pagina Invio APRS, ma non parte.</p>"
         "<label class='l'>Percorso del pacchetto (chi lo deve ripetere)</label><select name='via'>");
  bool trovato = false;
  for (auto v : PERCORSI) {
    bool sel = percorso == v;
    trovato |= sel;
    c += "<option value='" + String(v) + "'" + (sel ? " selected" : "") + ">" +
         (v[0] ? String(v) : String("nessuno (non chiedere ai digipeater di ripetere)")) + "</option>";
  }
  if (!trovato) c += "<option value='" + htmlEsc(percorso) + "' selected>" + htmlEsc(percorso) + "</option>";
  c += F("</select></div>");

  // ----- sensore
  c += F("<div class='ri'><h2>Sensore</h2>"
         "<p>Di solito basta <b>Automatico</b>: la stazione riconosce da sola se hai un BME680, un BME280 o un BMP280. "
         "Se cambi sensore, spegni, sostituiscilo e riaccendi (oppure salva qui sotto).</p>"
         "<label class='l'>Tipo</label><select name='sens'>");
  const char* nomiSens[] = {"Automatico (consigliato)", "BMP280 (temperatura e pressione)", "BME280 (anche umidit&agrave;)", "BME680 (anche umidit&agrave; e gas)"};
  for (int i = 0; i < 4; i++) c += "<option value='" + String(i) + "'" + (i == sensoreScelto ? " selected" : "") + ">" + nomiSens[i] + "</option>";
  c += F("</select><label class='l'>Indirizzo</label><select name='addr'>");
  const uint8_t valAddr[] = {0, 0x76, 0x77};
  const char* nomiAddr[] = {"Automatico (consigliato)", "0x76", "0x77"};
  for (int i = 0; i < 3; i++) c += "<option value='" + String(valAddr[i]) + "'" + (valAddr[i] == indirizzoScelto ? " selected" : "") + ">" + nomiAddr[i] + "</option>";
  c += F("</select><p>Trovato adesso: <b>");
  c += sensore == S_NESSUNO ? String("<span class='no'>nessun sensore</span>")
                            : String(nomeSensore(sensore)) + " a 0x" + String(indirizzoSensore, HEX);
  c += F("</b></p>"
         "<h3>Correzione della temperatura</h3>"
         "<p class='pi'>Per tarare il sensore: mettilo accanto a un buon termometro (per esempio a mercurio), "
         "aspetta qualche minuto che si stabilizzi, poi scrivi qui sotto "
         "<b>temperatura del termometro &minus; temperatura letta dal sensore</b>. "
         "Esempio: il termometro segna 19,8 e il sensore legge 20,2: scrivi -0,4. "
         "L'umidit&agrave; non viene corretta.</p>");
  c += "<p>Letta dal sensore: <b>" + (isnan(tempGrezza) ? String("--") : String(tempGrezza, 1) + " &deg;C") + "</b><br>"
       "Dopo la correzione: <b>" + (isnan(temp) ? String("--") : String(temp, 1) + " &deg;C") + "</b></p>";
  c += "<label class='l'>Correzione in &deg;C (da -10 a +10)</label>"
       "<input type='number' name='toff' min='-10' max='10' step='0.1' value=\"" + String(tempOffset, 1) + "\">";
  c += F("</div>");

  // ----- Telegram
  c += F("<div class='ri'><h2>Telegram (facoltativo)</h2>"
         "<p class='pi'>Un messaggio ogni 15 minuti. Il token si crea con @BotFather, il chat id con @userinfobot.</p>"
         "<label class='l'>Token del bot</label><input type='password' name='tgt' maxlength='80' "
         "placeholder='");
  c += tgToken.length() ? "salvato (vuoto = non cambiarlo, - = cancellalo)" : "non impostato";
  c += F("'><label class='l'>Chat id</label><input type='text' name='tgc' maxlength='20' value=\"");
  c += htmlEsc(tgChat);
  c += F("\"><p><label><input type='checkbox' name='tg' value='1'");
  if (telegramAttivo) c += F(" checked");
  c += F("> Manda il messaggio (temperatura, umidit&agrave; se c'&egrave;, pressione)</label></p></div>");

  // ----- password
  c += F("<div class='ri'><h2>Password per aggiornare il programma</h2>"
         "<p class='pi'>Serve per la pagina di aggiornamento (nome utente: <b>" WEB_UTENTE "</b>) e per l'aggiornamento dall'IDE Arduino. "
         "Senza password non si pu&ograve; aggiornare.</p>");
  if (pwAgg.length()) c += F("<label class='l'>Password attuale</label><input type='password' name='pwold' maxlength='40'>"
                             "<label class='l'>Nuova password (vuota = non cambiarla)</label>");
  else c += F("<label class='l'>Scegli una password (almeno 4 caratteri)</label>");
  c += F("<input type='password' name='pwnew' maxlength='40'></div>"
         "<input type='submit' value='Salva'></form>");
  invia("/impostazioni", c, false);
}

void erroreImp(const String& m) {
  server.sendHeader("Location", "/impostazioni?errore=" + urlCodifica(m));
  server.send(303);
}

bool leggiGradi(String t, double minimo, double massimo, double& v) {
  t.trim();
  t.replace(',', '.');
  if (!t.length()) return false;
  char* fine;
  v = strtod(t.c_str(), &fine);
  return *fine == 0 && v >= minimo && v <= massimo;
}

void salvaImpostazioni() {
  if (!impostazioniAutorizzate()) return server.requestAuthentication();

  // ---- controllo di tutti i valori prima di salvare qualcosa
  String nuovoSsidWifi = server.arg("wssid");
  nuovoSsidWifi.trim();
  String nuovaPassWifi = server.arg("wpass");
  String nuovaCall = server.arg("call");
  nuovaCall.trim();
  nuovaCall.toUpperCase();
  int nuovoSsid = server.arg("ssid").toInt();
  String nuovoVia = server.arg("via");
  nuovoVia.trim();
  nuovoVia.toUpperCase();
  int nuovaQuota = server.arg("quota").toInt();   // metri interi
  int nuovoSens = server.arg("sens").toInt();
  int nuovoAddr = server.arg("addr").toInt();
  String testoOff = server.arg("toff");
  testoOff.trim();
  testoOff.replace(',', '.');   // chi scrive con la virgola
  float nuovoOff = testoOff.toFloat();
  String nuovoIp = server.arg("iip");
  nuovoIp.trim();
  String nuovoNomIgate = server.arg("inom");
  nuovoNomIgate.trim();
  nuovoNomIgate.toUpperCase();
  String nuovoTgTok = server.arg("tgt");
  nuovoTgTok.trim();
  String nuovoTgChat = server.arg("tgc");
  nuovoTgChat.trim();
  String pwVecchia = server.arg("pwold");
  String pwNuova = server.arg("pwnew");

  if (nuovoSsidWifi.length() > 32) return erroreImp("Il nome della rete Wi-Fi e' troppo lungo.");
  if (nuovaCall.length() && !nominativoValido(nuovaCall)) return erroreImp("Il nominativo non e' valido: da 3 a 6 lettere e cifre, senza il trattino (esempio IU5XYZ).");
  if (nuovoSsid < 0 || nuovoSsid > 15 || server.arg("ssid").length() == 0) return erroreImp("Il numero dopo il trattino deve essere tra 0 e 15.");
  if (server.arg("quota").length() == 0 || nuovaQuota < 0 || nuovaQuota > 3000) return erroreImp("La quota deve essere tra 0 e 3000 metri.");
  if (!aprsPercorsoValido(nuovoVia.c_str())) return erroreImp("Il percorso del pacchetto non e' valido.");
  if (nuovoSens < 0 || nuovoSens > 3 || (nuovoAddr != 0 && nuovoAddr != 0x76 && nuovoAddr != 0x77)) return erroreImp("Sensore o indirizzo non validi.");
  if (testoOff.length() && (testoOff.length() > 6 || strspn(testoOff.c_str(), "0123456789.-+") != testoOff.length() || nuovoOff < -10 || nuovoOff > 10))
    return erroreImp("La correzione della temperatura deve essere un numero tra -10 e +10 (esempio -0,4).");
  if (nuovoIp.length() && !ipValido(nuovoIp)) return erroreImp("L'indirizzo IP dell'iGate non e' valido (esempio 192.168.1.10).");
  if (nuovoNomIgate.length() && !aprsNominativoValido(nuovoNomIgate.c_str())) return erroreImp("Il nominativo dell'iGate non e' valido (esempio IU5XYZ-10).");
  double nuovaLat = latitudine, nuovaLon = longitudine;
  bool haLat = server.arg("lat").length() > 0, haLon = server.arg("lon").length() > 0;
  if (haLat != haLon) return erroreImp("Scrivi sia la latitudine sia la longitudine.");
  if (haLat) {
    if (!leggiGradi(server.arg("lat"), -90, 90, nuovaLat)) return erroreImp("La latitudine deve essere un numero tra -90 e 90, con il punto (esempio 43.7695604).");
    if (!leggiGradi(server.arg("lon"), -180, 180, nuovaLon)) return erroreImp("La longitudine deve essere un numero tra -180 e 180, con il punto (esempio 11.2558136).");
  } else {
    nuovaLat = 0; nuovaLon = 0;
  }
  if (pwNuova.length()) {
    if (pwNuova.length() < 4) return erroreImp("La nuova password deve avere almeno 4 caratteri.");
    if (pwAgg.length() && pwVecchia != pwAgg) return erroreImp("La password attuale non e' giusta: la password non e' stata cambiata.");
  }
  if (nuovoTgTok.length() && nuovoTgTok != "-" && nuovoTgTok.length() < 20) return erroreImp("Il token di Telegram sembra troppo corto.");

  // ---- tutto a posto: salvo
  bool wifiCambiato = nuovoSsidWifi != wifiSsid || (nuovaPassWifi.length() > 0 && nuovaPassWifi != wifiPass);
  if (nuovoSsidWifi != wifiSsid && nuovaPassWifi.length() == 0) nuovaPassWifi = "";            // rete nuova senza password = rete aperta
  else if (nuovaPassWifi.length() == 0) nuovaPassWifi = wifiPass;                              // stessa rete: password vuota = non cambiare
  wifiSsid = nuovoSsidWifi;
  wifiPass = nuovaPassWifi;
  prefs.putString("wssid", wifiSsid);
  prefs.putString("wpass", wifiPass);

  chiamata = nuovaCall;
  prefs.putString("call", chiamata);
  latitudine = nuovaLat;
  longitudine = nuovaLon;
  prefs.putString("lat", String(latitudine, 6));
  prefs.putString("lon", String(longitudine, 6));
  igateIp = nuovoIp;
  igateNom = nuovoNomIgate;
  prefs.putString("iip", igateIp);
  prefs.putString("inom", igateNom);
  if (nuovoTgTok == "-") tgToken = "";
  else if (nuovoTgTok.length()) tgToken = nuovoTgTok;
  tgChat = nuovoTgChat;
  prefs.putString("tgt", tgToken);
  prefs.putString("tgc", tgChat);
  if (pwNuova.length()) {
    pwAgg = pwNuova;
    prefs.putString("wpw", pwAgg);
    if (otaAvviato) { ArduinoOTA.end(); ArduinoOTA.setPassword(pwAgg.c_str()); ArduinoOTA.begin(); }
  }

  bool sensoreCambiato = nuovoSens != sensoreScelto || nuovoAddr != indirizzoScelto || sensore == S_NESSUNO;
  sensoreScelto = nuovoSens;
  indirizzoScelto = nuovoAddr;
  prefs.putUChar("sens", sensoreScelto);
  prefs.putUChar("addr", indirizzoScelto);
  tempOffset = testoOff.length() ? nuovoOff : 0;
  prefs.putFloat("toff", tempOffset);
  if (!isnan(tempGrezza)) temp = tempGrezza + tempOffset;   // vale subito, senza aspettare la lettura
  invioIgateAttivo = server.hasArg("igate");
  prefs.putBool("igate", invioIgateAttivo);
  if (sensoreCambiato) {
    avviaSensore();
    temp = NAN; hum = NAN; pres = NAN; qnh = NAN;
    ultimaLettura = 0;          // rilegge subito
    tempPrec = NAN; humPrec = NAN; presPrec = NAN; ultimoCambio = 0;
    nStoria = 0;                // la tendenza riparte (altro sensore, altre misure)
    ultimoCampione = 0;
  }
  ssidNum = nuovoSsid;
  quotaM = nuovaQuota;
  if (!isnan(pres) && !isnan(temp)) qnh = aprsQnh(pres, temp, quotaM);
  prefs.putFloat("quota", quotaM);
  percorso = nuovoVia;
  telegramAttivo = server.hasArg("tg");
  prefs.putUChar("ssid", ssidNum);
  prefs.putString("via", percorso);
  prefs.putBool("tg", telegramAttivo);

  if (wifiCambiato && wifiSsid.length()) {
    WiFi.disconnect();
    WiFi.begin(wifiSsid.c_str(), wifiPass.c_str());
    provaWifiDa = millis();
    server.sendHeader("Location", "/connessione");
  } else {
    server.sendHeader("Location", "/impostazioni?ok=1");
  }
  server.send(303);
}

// ---------------- aggiornamento dalla pagina web (protetto da password) ----------------
bool otaAutorizzato = false, otaErrore = false;

void paginaAggiorna() {
  if (pwAgg.length() == 0) {
    String m = F("<div class='ri'><h2>Aggiornamento del programma</h2><p class='no'>Prima scegli una password in "
                 "<a href='/impostazioni'>Impostazioni</a> (in fondo alla pagina): senza password non si pu&ograve; aggiornare.</p></div>");
    return invia("/sistema", m, false);
  }
  if (!server.authenticate(WEB_UTENTE, pwAgg.c_str())) return server.requestAuthentication();
  String c;
  c += F("<div class='ri'><h2>Aggiornamento del programma</h2>"
         "<p>Nell'IDE Arduino: menu <b>Sketch &rarr; Esporta Binario compilato</b>. "
         "Scegli il file che finisce con <b>.ino.bin</b> (non quelli con bootloader, partitions o merged).</p>"
         "<form method='post' action='/aggiorna' enctype='multipart/form-data'>"
         "<input type='file' name='firmware' accept='.bin' required><br>"
         "<input type='submit' value='Carica e riavvia'></form>"
         "<p class='pi'>Ci vogliono circa 30 secondi. Non spegnere l'ESP32 durante il caricamento: "
         "al termine si riavvia da solo.</p></div>");
  invia("/sistema", c, false);
}

void otaCarica() {
  HTTPUpload& up = server.upload();
  if (up.status == UPLOAD_FILE_START) {
    otaAutorizzato = pwAgg.length() > 0 && server.authenticate(WEB_UTENTE, pwAgg.c_str());
    otaErrore = false;
    if (otaAutorizzato && !Update.begin(UPDATE_SIZE_UNKNOWN)) otaErrore = true;
  } else if (up.status == UPLOAD_FILE_WRITE) {
    if (otaAutorizzato && !otaErrore && Update.write(up.buf, up.currentSize) != up.currentSize) otaErrore = true;
  } else if (up.status == UPLOAD_FILE_END) {
    if (otaAutorizzato && !otaErrore && !Update.end(true)) otaErrore = true;
  } else if (up.status == UPLOAD_FILE_ABORTED) {
    if (otaAutorizzato) Update.abort();
    otaErrore = true;
  }
}

void otaFine() {
  if (!otaAutorizzato) return server.requestAuthentication();
  String c;
  if (otaErrore || Update.hasError()) {
    c = F("<div class='ri'><h2>Aggiornamento non riuscito</h2>"
          "<p class='no'>Il file non &egrave; stato accettato. La stazione continua con il programma di prima.</p>"
          "<p><a href='/aggiorna'>Riprova</a></p></div>");
  } else {
    c = F("<div class='ri'><h2>Aggiornamento riuscito</h2>"
          "<p class='ok'>La stazione si riavvia tra pochi secondi.</p>"
          "<p>Tra circa 20 secondi riapri la pagina <a href='/'>Meteo</a>.</p></div>");
    riavvioQuando = millis() + 2000;
  }
  invia("/sistema", c, false);
}

// ---------------- setup / loop ----------------
void setup() {
  Serial.begin(115200);
  // era un riavvio fatto dal controllo software? (il segno vale solo se il motivo di reset e' "software")
  avvioPerBlocco = (esp_reset_reason() == ESP_RST_SW) && ((motivoRtc & 0xFFFF0000UL) == MOTIVO_MAGIC);
  motivoRtc = 0;
  ultimoGiroLoop = millis();
  ultimoInvioRiuscito = millis();
  {
    esp_timer_create_args_t a = {};
    a.callback = controlloBlocco;
    a.name = "blocco";
    esp_timer_handle_t h;
    if (esp_timer_create(&a, &h) == ESP_OK) esp_timer_start_periodic(h, 10000000ULL);   // ogni 10 s
  }
  prefs.begin("meteo", false);
  // Tasto BOOT premuto per 6 secondi all'accensione = cancella tutta la configurazione
  pinMode(0, INPUT_PULLUP);
  if (digitalRead(0) == LOW) {
    unsigned long t = millis();
    while (digitalRead(0) == LOW && millis() - t < 6000) delay(50);
    if (digitalRead(0) == LOW) {
      Serial.println("Configurazione cancellata (tasto BOOT)");
      prefs.clear();
      delay(500);
      ESP.restart();
    }
  }
  wifiSsid = prefs.getString("wssid", DEF_WIFI_SSID);
  wifiPass = prefs.getString("wpass", DEF_WIFI_PASS);
  chiamata = prefs.getString("call", DEF_CHIAMATA);
  chiamata.toUpperCase();
  latitudine = prefs.getString("lat", String(DEF_LAT, 6)).toDouble();
  longitudine = prefs.getString("lon", String(DEF_LON, 6)).toDouble();
  igateIp = prefs.getString("iip", DEF_IGATE_IP);
  igateNom = prefs.getString("inom", DEF_IGATE_NOM);
  pwAgg = prefs.getString("wpw", DEF_PW);
  tgToken = prefs.getString("tgt", DEF_TG_TOKEN);
  tgChat = prefs.getString("tgc", DEF_TG_CHAT);
  ssidNum = prefs.getUChar("ssid", DEF_SSID_NUM);
  if (ssidNum > 15) ssidNum = DEF_SSID_NUM;
  percorso = prefs.getString("via", PERCORSO_PREDEFINITO);
  if (!aprsPercorsoValido(percorso.c_str())) percorso = PERCORSO_PREDEFINITO;
  telegramAttivo = prefs.getBool("tg", true);
  quotaM = prefs.getFloat("quota", DEF_QUOTA);
  if (!(quotaM >= 0 && quotaM <= 3000)) quotaM = DEF_QUOTA;
  invioIgateAttivo = prefs.getBool("igate", INVIO_IGATE_PREDEFINITO);
  sensoreScelto = prefs.getUChar("sens", 0);
  if (sensoreScelto > 3) sensoreScelto = 0;
  indirizzoScelto = prefs.getUChar("addr", 0);
  if (indirizzoScelto != 0x76 && indirizzoScelto != 0x77) indirizzoScelto = 0;
  tempOffset = prefs.getFloat("toff", 0);
  if (!(tempOffset >= -10 && tempOffset <= 10)) tempOffset = 0;
  Wire.begin(SDA_PIN, SCL_PIN);
  // niente riavvio se il sensore manca: la pagina web resta raggiungibile e lo cerca di nuovo ogni minuto
  avviaSensore();
  ultimaRicercaSensore = millis();

  WiFi.mode(WIFI_STA);
  WiFi.setSleep(false);   // niente risparmio energetico del WiFi: risponde meglio e perde meno pacchetti
  WiFi.setHostname(NOME_RETE);
  WiFi.setAutoReconnect(true);
  if (wifiSsid.length()) {
    WiFi.begin(wifiSsid.c_str(), wifiPass.c_str());
    unsigned long t0 = millis();
    while (WiFi.status() != WL_CONNECTED && millis() - t0 < 20000) delay(250);
  }
  if (WiFi.status() == WL_CONNECTED) Serial.println("WiFi, IP: " + WiFi.localIP().toString());
  else avviaAp();   // niente Wi-Fi salvato o rete non raggiungibile: si accende la rete propria

  configTzTime("CET-1CEST,M3.5.0,M10.5.0/3", "it.pool.ntp.org", "time.google.com");

  ArduinoOTA.setHostname(NOME_RETE);   // la password si imposta quando parte (serve quella scelta nelle Impostazioni)

  server.on("/", HTTP_GET, paginaMeteo);
  server.on("/aprs", HTTP_GET, paginaAprs);
  server.on("/rete", HTTP_GET, paginaRete);
  server.on("/sistema", HTTP_GET, paginaSistema);
  server.on("/impostazioni", HTTP_GET, paginaImpostazioni);
  server.on("/impostazioni", HTTP_POST, salvaImpostazioni);
  server.on("/dati", HTTP_GET, paginaDati);
  server.on("/invia", HTTP_POST, paginaInvia);
  server.on("/aggiorna", HTTP_GET, paginaAggiorna);
  server.on("/aggiorna", HTTP_POST, otaFine, otaCarica);
  server.on("/wifi", HTTP_GET, paginaWifi);
  server.on("/connessione", HTTP_GET, paginaConnessione);
  server.onNotFound(nonTrovato);
  server.begin();
}

void loop() {
  server.handleClient();
  if (apAttivo) dns.processNextRequest();
  if (otaAvviato) ArduinoOTA.handle();
  unsigned long now = millis();
  ultimoGiroLoop = now;

  if (riavvioQuando && now >= riavvioQuando) ESP.restart();

  // nessun invio riuscito all'iGate da troppo tempo, anche se il WiFi sembra collegato
  // (al massimo 3 riavvii di fila per questo motivo: se l'iGate e' spento non si riavvia all'infinito)
  if (invioIgateAttivo && sensore != S_NESSUNO && stazioneConfigurata() &&
      now - ultimoInvioRiuscito > SENZA_INVII_MAX && prefs.getUChar("rbInvii", 0) < 3) {
    prefs.putUChar("rbInvii", prefs.getUChar("rbInvii", 0) + 1);
    riavvia("nessun invio riuscito all'iGate da 30 minuti");
  }

  // cambi di stato del WiFi: alla riconnessione conta il distacco
  bool wifiOra = WiFi.status() == WL_CONNECTED;
  if (wifiPrima && !wifiOra) distaccoDa = now;
  if (!wifiPrima && wifiOra && distaccoDa > 0) {
    riconnessioni++;
    ultimoDistaccoS = (now - distaccoDa) / 1000;
    // WiFi instabile: RICONN_MAX riconnessioni in 10 minuti -> riavvio (non nei primi 20 minuti dall'avvio)
    riconnTempi[riconnIdx % RICONN_MAX] = now;
    riconnIdx++;
    if (riconnIdx >= RICONN_MAX && now > GUARDIA_AVVIO_MS &&
        now - riconnTempi[riconnIdx % RICONN_MAX] <= RICONN_FINESTRA_MS) {
      riavvia("WiFi instabile: 8 riconnessioni in 10 minuti");
    }
  }
  wifiPrima = wifiOra;

  // WiFi: riconnessione e riavvio se manca troppo a lungo
  if (WiFi.status() != WL_CONNECTED) {
    if (wifiGiuDa == 0) wifiGiuDa = now;
    static unsigned long ultimoTentativo = 0;
    bool qualcunoNelPortale = apAttivo && WiFi.softAPgetStationNum() > 0;   // sta scrivendo le impostazioni: non disturbarlo
    if (wifiSsid.length() && !qualcunoNelPortale && now - ultimoTentativo > 15000) {
      ultimoTentativo = now;
      WiFi.begin(wifiSsid.c_str(), wifiPass.c_str());
    }
    if (!apAttivo && now - wifiGiuDa > 120000UL) avviaAp();   // Wi-Fi assente da 2 minuti: si riaccende la rete propria
    if (wifiSsid.length() && !qualcunoNelPortale && now - wifiGiuDa > WIFI_ASSENTE_MAX) riavvia("WiFi assente da 15 minuti");
  } else {
    wifiGiuDa = 0;
    if (!otaAvviato && pwAgg.length()) {   // l'aggiornamento dall'IDE parte solo con una password scelta
      ArduinoOTA.setPassword(pwAgg.c_str());
      ArduinoOTA.begin();
      otaAvviato = true;
    }
    if (!mdnsAvviato && MDNS.begin(NOME_RETE)) { MDNS.addService("http", "tcp", 80); mdnsAvviato = true; }
    // collegata: la rete propria si spegne, ma solo se nessuno la sta usando
    if (apAttivo && now - apDa > 30000UL && WiFi.softAPgetStationNum() == 0) fermaAp();
  }

  // nessun sensore trovato: riprova ogni minuto (si puo' collegare anche a stazione accesa)
  if (sensore == S_NESSUNO && now - ultimaRicercaSensore >= RICERCA_SENSORE_MS) {
    ultimaRicercaSensore = now;
    avviaSensore();
    ultimaLettura = 0;
  }

  if (sensore != S_NESSUNO && (ultimaLettura == 0 || now - ultimaLettura >= LETTURA_MS)) {
    ultimaLettura = now;
    if (leggiSensore()) {
      qnh  = aprsQnh(pres, temp, quotaM);
      lettureFallite = 0;
      ultimaLetturaOk = now;
      if (ultimoCampione == 0 || now - ultimoCampione >= PRESSIONE_CAMP_MS) { ultimoCampione = now; registraPressione(pres); }
      Serial.printf("%s  T %.1f C  U %.0f %%  P %.1f hPa  (mare %.1f)\n", nomeSensore(sensore), temp, hum, pres, qnh);
      // misure identiche: sensore forse bloccato
      if (diverso(temp, tempPrec) || diverso(hum, humPrec) || diverso(pres, presPrec) || ultimoCambio == 0) {
        ultimoCambio = now;
        tempPrec = temp; humPrec = hum; presPrec = pres;
      } else if (now - ultimoCambio >= BLOCCO_MAX_MS) {
        riavvia("misure identiche da 10 minuti");
      }
    } else {
      // niente valori vecchi: non vanno mai inviati
      temp = NAN; hum = NAN; pres = NAN; qnh = NAN;
      Serial.println("Lettura fallita");
      if (++lettureFallite >= LETTURE_FALLITE_MAX) riavvia("10 letture fallite di fila");
    }
  }

  bool scaduto = primoInvioFatto ? (now - ultimoInvio >= INVIO_MS) : (now >= PRIMO_INVIO_MS);
  if (!isnan(temp) && (scaduto || inviaSubito)) {
    inviaSubito = false;
    primoInvioFatto = true;
    ultimoInvio = now;
    inviaKiss();
  }

  if (telegramAttivo && telegramDisponibile() && !isnan(temp)) {
    bool tScaduto = primoTelegramFatto ? (now - ultimoTelegram >= TELEGRAM_MS) : (now >= PRIMO_TELEGRAM_MS);
    if (tScaduto) {
      primoTelegramFatto = true;
      ultimoTelegram = now;
      inviaTelegram();
    }
  }
}
