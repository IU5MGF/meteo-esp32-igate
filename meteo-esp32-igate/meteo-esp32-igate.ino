/*
  Stazione meteo APRS - ESP32 DevKit + BME680
  - Legge temperatura, umidita' e pressione dal BME680.
  - Ogni 10 minuti manda un pacchetto meteo APRS in formato KISS alla porta TCP 8001
    del tuo iGate (firmware CA2RXU: Services > TNC > "Enable TNC server" e
    "Enable APRS Bridge" accesi).
  - Pagine web sulla porta 80: Meteo, Invio APRS, Rete, Sistema.
  - Aggiornamento senza cavo (OTA): dall'IDE Arduino (porta di rete con il nome NOME_RETE)
    oppure dalla pagina web /aggiorna caricando il file .bin. Tutti e due con password.

  TUTTI i dati personali (nominativo, posizione, Wi-Fi, iGate, password) stanno in segreti.h.
  Questo file non va modificato: copia segreti.h.example in segreti.h e compila quello.
  - Se il sensore si blocca o il WiFi manca a lungo, l'ESP32 si riavvia da solo.

  Collegamenti BME680 (I2C): SDA = GPIO21, SCL = GPIO22, 3V3, GND.

  Librerie (Gestione librerie): Adafruit BME680 Library, Adafruit Unified Sensor.
  Schema di partizioni: lasciare "Default 4MB with spiffs" (serve per l'OTA).
  Prima di compilare: copiare segreti.h.example in segreti.h e compilarlo.
  La PRIMA volta lo sketch si carica con il cavo USB; dopo si puo' usare l'OTA.
*/

#include <WiFi.h>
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
#include "segreti.h"
#include "aprs.h"
#include "emoji.h"

// ---------------- controllo di segreti.h ----------------
#if !defined(WIFI_SSID) || !defined(WIFI_PASSWORD) || !defined(OTA_PASSWORD) || \
    !defined(WEB_UTENTE) || !defined(WEB_PASSWORD)
#error "segreti.h incompleto: servono WIFI_SSID, WIFI_PASSWORD, OTA_PASSWORD, WEB_UTENTE, WEB_PASSWORD (vedi segreti.h.example)"
#endif
#if !defined(CHIAMATA) || !defined(SSID_PREDEFINITO) || !defined(LATITUDINE) || \
    !defined(LONGITUDINE) || !defined(QUOTA_M) || !defined(IGATE_IP) || !defined(IGATE_NOMINATIVO)
#error "segreti.h incompleto: servono CHIAMATA, SSID_PREDEFINITO, LATITUDINE, LONGITUDINE, QUOTA_M, IGATE_IP, IGATE_NOMINATIVO (vedi segreti.h.example)"
#endif

// Segnala se nel segreti.h sono rimasti i valori d'esempio.
constexpr bool testoUguale(const char* a, const char* b) {
  return *a == *b && (*a == 0 || testoUguale(a + 1, b + 1));
}
static_assert(!testoUguale(CHIAMATA, "NOCALL"), "segreti.h: scrivi il tuo nominativo in CHIAMATA (senza -SSID)");
static_assert(!testoUguale(WIFI_SSID, "nome-della-tua-rete"), "segreti.h: scrivi il nome della tua rete Wi-Fi in WIFI_SSID");
static_assert(!testoUguale(OTA_PASSWORD, "scegli-una-password-ota"), "segreti.h: scegli una OTA_PASSWORD");
static_assert(!testoUguale(WEB_PASSWORD, "scegli-una-password-web"), "segreti.h: scegli una WEB_PASSWORD");
static_assert(LATITUDINE != 0.0 || LONGITUDINE != 0.0, "segreti.h: scrivi latitudine e longitudine della stazione");
static_assert(SSID_PREDEFINITO >= 0 && SSID_PREDEFINITO <= 15, "segreti.h: SSID_PREDEFINITO deve essere tra 0 e 15");

// ---------------- configurazione ----------------
// Valori facoltativi: se non li scrivi in segreti.h valgono questi.
#ifndef NOME_RETE
#define NOME_RETE      "meteo-esp32-igate"   // nome dell'ESP32 in rete e nell'IDE (niente spazi ne' underscore)
#endif
#ifndef COMMENTO
#define COMMENTO       " Meteo ESP32 BME680"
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
#ifndef BME680_ADDR
#define BME680_ADDR    0x77                  // 0x76 se il modulo ha SDO a massa
#endif
#define VERSIONE       "1.8"

const unsigned long LETTURA_MS          = 10000UL;    // lettura sensore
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

// Telegram e' attivo solo se in segreti.h ci sono TG_TOKEN e TG_CHAT_ID.
#if defined(TG_TOKEN) && defined(TG_CHAT_ID)
#define TELEGRAM_DISPONIBILE 1
#endif

// ---------------- stato ----------------
Adafruit_BME680 bme;
WebServer server(80);
Preferences prefs;

float temp = NAN, hum = NAN, pres = NAN, qnh = NAN;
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
uint8_t ssidNum = SSID_PREDEFINITO;
String percorso = PERCORSO_PREDEFINITO;
bool telegramAttivo = true;
// ultime pressioni misurate (una ogni 10 minuti) per la tendenza a 3 ore; dopo un riavvio servono 3 ore
float storiaP[19];
int nStoria = 0;
unsigned long ultimoCampione = 0;
float quotaM = QUOTA_M;   // metri sul livello del mare, per la pressione ridotta al mare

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
  return ssidNum ? String(CHIAMATA) + "-" + String(ssidNum) : String(CHIAMATA);
}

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
  if (isnan(temp) || isnan(hum) || isnan(pres)) {
    esitoInvio = "nessun invio: il sensore non ha misure valide";
    return false;
  }
  if (WiFi.status() != WL_CONNECTED) {
    esitoInvio = "nessun invio: WiFi non connesso";
    return false;
  }

  char info[140];
  aprsMeteo(info, sizeof info, LATITUDINE, LONGITUDINE, temp, hum, qnh, COMMENTO);

  uint8_t frame[260];
  size_t n = aprsKiss(frame, sizeof frame, nominativo().c_str(), "APRS", percorso.c_str(), info);
  if (n == 0) {
    esitoInvio = "errore: pacchetto non valido";
    return false;
  }

  ultimoPacchetto = nominativo() + ">APRS" + (percorso.length() ? "," + percorso : String("")) + ":" + info;
  oraUltimoInvio = time(nullptr);

  WiFiClient c;
  if (!c.connect(IGATE_IP, IGATE_PORTA, 5000)) {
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
#ifdef TELEGRAM_DISPONIBILE
  telegramOk = false;
  if (isnan(temp) || isnan(hum) || isnan(pres)) {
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
  msg += String(emojiUmid(hum)) + " Umidità: " + String(hum, 1) + " %\n";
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
  if (!http.begin(client, "https://api.telegram.org/bot" TG_TOKEN "/sendMessage")) {
    esitoTelegram = "errore: connessione a Telegram non avviata";
    return false;
  }
  http.addHeader("Content-Type", "application/x-www-form-urlencoded");
  int code = http.POST("chat_id=" TG_CHAT_ID "&text=" + urlCodifica(msg));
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
#endif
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
  h += "<title>" + nominativo() + " Stazione Meteo</title>";
  h += F("<script>try{document.documentElement.setAttribute('data-tema',localStorage.getItem('tema')||'scuro')}catch(e){}"
         "function tema(){var r=document.documentElement,t=r.getAttribute('data-tema')=='scuro'?'chiaro':'scuro';"
         "r.setAttribute('data-tema',t);try{localStorage.setItem('tema',t)}catch(e){}}</script><style>");
  h += FPSTR(CSS);
  h += F("</style></head><body><header><h1>");
  h += nominativo();
  h += F(" &middot; Stazione Meteo</h1>"
         "<button onclick='tema()' title='Cambia tra tema scuro e chiaro'>Chiaro / Scuro</button></header>"
         "<div class='cont'><nav>");
  for (auto& v : VOCI) {
    h += "<a href='" + String(v[0]) + "'" + (strcmp(v[0], attiva) == 0 ? " class='at'" : "") + ">" + v[1] + "</a>";
  }
  h += F("</nav><main>");
  h += corpo;
  h += F("</main></div></body></html>");
  server.send(200, "text/html", h);
}

void paginaMeteo() {
  String c;
  c += F("<div class='dati'>");
  c += "<div class='dato'><span>Temperatura</span><b>" + valore(temp, 1, "&deg;C") + "</b></div>";
  c += "<div class='dato'><span>Umidit&agrave;</span><b>" + valore(hum, 0, "%") + "</b></div>";
  float rug = puntoRugiada(temp, hum);
  c += "<div class='dato'><span>Punto di rugiada</span><b>" + valore(rug, 1, "&deg;C") + "</b></div>";
  c += "<div class='dato'><span>Pressione (livello del mare)</span><b>" + valore(qnh, 1, "hPa") + "</b></div>";
  c += F("</div><div class='ri'><h2>Dettagli</h2><table>");
  c += riga("Pressione misurata", valore(pres, 1, "hPa") + " a " + String(quotaM, 0) + " m di quota");
  if (!isnan(rug)) {
    float dist = temp - rug;
    c += riga("Distanza dalla rugiada", String(dist, 1) + " &deg;C" +
              (dist <= 2.0f ? String(" &nbsp; <span class='no'>vicina: possibile nebbia") + (temp <= 3.0f ? " o brina" : "") + "</span>" : String("")));
  }
  c += riga("Sensore", isnan(temp) ? "<span class='no'>nessuna misura valida</span>"
                                    : "<span class='ok'>funziona</span>, ultima misura " +
                                      String((millis() - ultimaLetturaOk) / 1000) + " secondi fa");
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
  c += riga("Esito", "<span class='" + String(esitoOk ? "ok" : "no") + "'>" + esitoInvio + "</span>");
  c += riga("Pacchetti inviati", String(invii) + " (falliti: " + String(inviFalliti) + ")");
  c += riga("Prossimo invio", prossimo);
  c += F("</table></div><div class='ri'><h2>Ultimo pacchetto APRS</h2><code>");
  c += ultimoPacchetto.length() ? ultimoPacchetto : String("nessuno ancora");
  c += F("</code></div><div class='ri'><h2>Impostazioni</h2><table>");
  c += riga("Nominativo", nominativo());
  c += riga("Posizione", String(LATITUDINE, 6) + ", " + String(LONGITUDINE, 6) + " (quota " + String(quotaM, 0) + " m)");
  c += riga("Percorso", percorso.length() ? percorso : String("nessuno"));
  c += riga("Destinazione", "iGate " IGATE_NOMINATIVO ", " IGATE_IP ", porta KISS " + String(IGATE_PORTA));
  c += riga("Frequenza di invio", "ogni " + String(INVIO_MS / 60000) + " minuti");
  c += F("</table></div><div class='ri'><h2>Telegram</h2><table>");
#ifdef TELEGRAM_DISPONIBILE
  c += riga("Messaggi ogni 15 minuti", telegramAttivo ? "<span class='ok'>attivi</span>" : "<span class='no'>spenti</span>");
  c += riga("Ultimo messaggio", oraUltimoTelegram ? oraTesto(oraUltimoTelegram) : String("--"));
  c += riga("Esito", "<span class='" + String(telegramOk ? "ok" : "no") + "'>" + esitoTelegram + "</span>");
  c += riga("Messaggi inviati", String(telegramInviati));
#else
  c += riga("Stato", "<span class='no'>non configurato</span> (mancano TG_TOKEN e TG_CHAT_ID in segreti.h)");
#endif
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
  c += riga("Destinazione KISS", IGATE_IP ":" + String(IGATE_PORTA));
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
  c += riga("Ultimo invio riuscito all'iGate", durata((millis() - ultimoInvioRiuscito) / 1000) + " fa");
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

// ---------------- impostazioni (protette da password) ----------------
const char* PERCORSI[] = {"", "WIDE1-1", "WIDE2-1", "WIDE1-1,WIDE2-1"};

void paginaImpostazioni() {
  if (!server.authenticate(WEB_UTENTE, WEB_PASSWORD)) return server.requestAuthentication();
  String c;
  if (server.hasArg("ok")) c += F("<div class='ri'><p class='ok'>Impostazioni salvate. Valgono dal prossimo pacchetto.</p></div>");
  if (server.hasArg("errore")) c += F("<div class='ri'><p class='no'>Valore non valido: le impostazioni non sono state cambiate.</p></div>");
  c += F("<form method='post' action='/impostazioni'><div class='ri'><h2>Nominativo</h2>"
         "<p>Numero dopo il trattino (SSID) di " CHIAMATA ":</p><p><select name='ssid'>");
  for (int i = 0; i <= 15; i++) {
    c += "<option value='" + String(i) + "'" + (i == ssidNum ? " selected" : "") + ">" CHIAMATA +
         (i ? "-" + String(i) : String(" (senza numero)")) + "</option>";
  }
  c += F("</select></p><p class='pi'>Se lo cambi, su aprs.fi nasce una stazione nuova con il nuovo nome; "
         "quella vecchia resta visibile per un po' di tempo.</p></div>"
         "<div class='ri'><h2>Percorso del pacchetto</h2><p>Chi lo deve ripetere:</p><p><select name='via'>");
  bool trovato = false;
  for (auto v : PERCORSI) {
    bool sel = percorso == v;
    trovato |= sel;
    c += "<option value='" + String(v) + "'" + (sel ? " selected" : "") + ">" +
         (v[0] ? String(v) : String("nessuno (non chiedere ai digipeater di ripetere)")) + "</option>";
  }
  if (!trovato) c += "<option value='" + percorso + "' selected>" + percorso + "</option>";
  c += F("</select></p></div><div class='ri'><h2>Quota</h2>"
         "<p>Altezza del sensore sul livello del mare, in metri. Serve a portare la pressione al livello del mare "
         "(1 hPa ogni 8 metri circa). Regolala finch&eacute; il valore coincide con le stazioni vicine.</p>"
         "<p><input type='number' name='quota' min='0' max='3000' step='1' value='");
  c += String(quotaM, 0);
  c += F("' style='font-size:18px;width:110px'> m</p></div><div class='ri'><h2>Telegram</h2>"
         "<p><label><input type='checkbox' name='tg' value='1'");
  if (telegramAttivo) c += F(" checked");
  c += F("> Manda un messaggio ogni 15 minuti con temperatura, umidit&agrave; e pressione</label></p>");
#ifndef TELEGRAM_DISPONIBILE
  c += F("<p class='no'>Telegram non &egrave; configurato in segreti.h: finch&eacute; mancano TG_TOKEN e TG_CHAT_ID non parte niente.</p>");
#endif
  c += F("</div><input type='submit' value='Salva'></form>"
         "<p class='pi'>Il nome della rete WiFi e le password si cambiano in segreti.h e si caricano con l'aggiornamento.</p>");
  invia("/impostazioni", c, false);
}

void salvaImpostazioni() {
  if (!server.authenticate(WEB_UTENTE, WEB_PASSWORD)) return server.requestAuthentication();
  int nuovoSsid = server.arg("ssid").toInt();
  String nuovoVia = server.arg("via");
  nuovoVia.trim();
  nuovoVia.toUpperCase();
  bool validoSsid = server.arg("ssid").length() > 0 && nuovoSsid >= 0 && nuovoSsid <= 15;
  int nuovaQuota = server.arg("quota").toInt();   // metri interi (toFloat peserebbe circa 8 KB)
  bool validaQuota = server.arg("quota").length() > 0 && nuovaQuota >= 0 && nuovaQuota <= 3000;
  if (!validoSsid || !validaQuota || !aprsPercorsoValido(nuovoVia.c_str())) {
    server.sendHeader("Location", "/impostazioni?errore=1");
    server.send(303);
    return;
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
  server.sendHeader("Location", "/impostazioni?ok=1");
  server.send(303);
}

// ---------------- aggiornamento dalla pagina web (protetto da password) ----------------
bool otaAutorizzato = false, otaErrore = false;

void paginaAggiorna() {
  if (!server.authenticate(WEB_UTENTE, WEB_PASSWORD)) return server.requestAuthentication();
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
    otaAutorizzato = server.authenticate(WEB_UTENTE, WEB_PASSWORD);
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
  ssidNum = prefs.getUChar("ssid", SSID_PREDEFINITO);
  if (ssidNum > 15) ssidNum = SSID_PREDEFINITO;
  percorso = prefs.getString("via", PERCORSO_PREDEFINITO);
  if (!aprsPercorsoValido(percorso.c_str())) percorso = PERCORSO_PREDEFINITO;
  telegramAttivo = prefs.getBool("tg", true);
  quotaM = prefs.getFloat("quota", QUOTA_M);
  if (!(quotaM >= 0 && quotaM <= 3000)) quotaM = QUOTA_M;
  Wire.begin(SDA_PIN, SCL_PIN);

  if (!bme.begin(BME680_ADDR)) {
    Serial.println("BME680 non trovato! Controllare collegamenti e indirizzo.");
    delay(5000);
    ESP.restart();
  }
  bme.setTemperatureOversampling(BME680_OS_8X);
  bme.setHumidityOversampling(BME680_OS_2X);
  bme.setPressureOversampling(BME680_OS_4X);
  bme.setIIRFilterSize(BME680_FILTER_SIZE_3);
  bme.setGasHeater(0, 0);   // niente riscaldatore del gas: non serve e scalda il sensore

  WiFi.mode(WIFI_STA);
  WiFi.setSleep(false);   // niente risparmio energetico del WiFi: risponde meglio e perde meno pacchetti
  WiFi.setHostname(NOME_RETE);
  WiFi.setAutoReconnect(true);
  WiFi.begin(WIFI_SSID, WIFI_PASSWORD);
  unsigned long t0 = millis();
  while (WiFi.status() != WL_CONNECTED && millis() - t0 < 20000) delay(250);
  if (WiFi.status() == WL_CONNECTED) Serial.println("WiFi, IP: " + WiFi.localIP().toString());

  configTzTime("CET-1CEST,M3.5.0,M10.5.0/3", "it.pool.ntp.org", "time.google.com");

  ArduinoOTA.setHostname(NOME_RETE);
  ArduinoOTA.setPassword(OTA_PASSWORD);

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
  server.begin();
}

void loop() {
  server.handleClient();
  if (otaAvviato) ArduinoOTA.handle();
  unsigned long now = millis();
  ultimoGiroLoop = now;

  if (riavvioQuando && now >= riavvioQuando) ESP.restart();

  // nessun invio riuscito all'iGate da troppo tempo, anche se il WiFi sembra collegato
  // (al massimo 3 riavvii di fila per questo motivo: se l'iGate e' spento non si riavvia all'infinito)
  if (now - ultimoInvioRiuscito > SENZA_INVII_MAX && prefs.getUChar("rbInvii", 0) < 3) {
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
    if (now - ultimoTentativo > 15000) { ultimoTentativo = now; WiFi.reconnect(); }
    if (now - wifiGiuDa > WIFI_ASSENTE_MAX) riavvia("WiFi assente da 15 minuti");
  } else {
    wifiGiuDa = 0;
    if (!otaAvviato) { ArduinoOTA.begin(); otaAvviato = true; }   // parte alla prima connessione
  }

  if (ultimaLettura == 0 || now - ultimaLettura >= LETTURA_MS) {
    ultimaLettura = now;
    if (bme.performReading()) {
      temp = bme.temperature;
      hum  = bme.humidity;
      pres = bme.pressure / 100.0;
      qnh  = aprsQnh(pres, temp, quotaM);
      lettureFallite = 0;
      ultimaLetturaOk = now;
      if (ultimoCampione == 0 || now - ultimoCampione >= PRESSIONE_CAMP_MS) { ultimoCampione = now; registraPressione(pres); }
      Serial.printf("T %.1f C  U %.0f %%  P %.1f hPa  (mare %.1f)\n", temp, hum, pres, qnh);
      // misure identiche: sensore forse bloccato
      if (temp != tempPrec || hum != humPrec || pres != presPrec || ultimoCambio == 0) {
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

#ifdef TELEGRAM_DISPONIBILE
  if (telegramAttivo && !isnan(temp)) {
    bool tScaduto = primoTelegramFatto ? (now - ultimoTelegram >= TELEGRAM_MS) : (now >= PRIMO_TELEGRAM_MS);
    if (tScaduto) {
      primoTelegramFatto = true;
      ultimoTelegram = now;
      inviaTelegram();
    }
  }
#endif
}
