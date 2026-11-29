# Stazione meteo APRS con ESP32 e BME680

Questo programma trasforma un ESP32 con un sensore BME680 in una stazione meteo APRS.

Ogni 10 minuti l'ESP32 misura temperatura, umidita e pressione e manda un pacchetto
meteo al tuo iGate, che lo pubblica su APRS (si vede su aprs.fi).

Ha anche delle pagine web per vedere i dati e cambiare le impostazioni, e si puo
aggiornare senza cavo (OTA). Se vuoi, manda un messaggio Telegram ogni 15 minuti.


## Cosa serve

1. Una scheda **ESP32 DevKit** (quella a 30 o 38 pin, con Wi-Fi).
2. Un sensore **BME680** (modulo con 4 fili: VCC, GND, SDA, SCL).
3. Un cavo USB **per dati** (non solo ricarica) giusto per la tua scheda (micro-USB o USB-C).
4. Un **iGate con firmware CA2RXU**, acceso e collegato alla stessa rete Wi-Fi (o alla
   stessa rete di casa) dell'ESP32.
5. Un PC con l'**IDE Arduino** (versione 2.x).
6. Il tuo nominativo da radioamatore.


## Collegamenti del sensore

| BME680 | ESP32 |
|--------|-------|
| VCC (o VIN) | 3V3 |
| GND | GND |
| SDA | GPIO 21 |
| SCL | GPIO 22 |

Collega il sensore a **3,3 volt**, non a 5 volt.

Il sensore va tenuto **all'aperto, all'ombra e riparato dalla pioggia**, lontano da muri
caldi e dal sole diretto. Se sta dentro una scatola, deve prendere aria da fuori.

Se il sensore non viene trovato, il modulo puo avere l'indirizzo 0x76 invece di 0x77:
vedi in fondo al file `segreti.h.example` la riga `BME680_ADDR`.


## Prima di cominciare: impostare l'iGate

Sulla pagina web del tuo iGate (CA2RXU) vai su **Services** e poi **TNC**:

1. Accendi **Enable TNC server (Port 8001)**.
2. Accendi **Enable APRS Bridge**.
3. Salva. Se l'iGate lo chiede, riavvialo.
4. Annota l'**indirizzo IP** dell'iGate (per esempio 192.168.1.10). Meglio se e fisso
   (prenotato nel router).


## Installazione, passo per passo

### 1. Preparare la cartella

La cartella dello sketch **deve chiamarsi `meteo-esp32-igate`**, come il file `.ino`.

- Se scarichi da **GitHub** (pulsante verde *Code*, poi *Download ZIP*): estrai lo ZIP e usa la
  cartella **interna** `meteo-esp32-igate` (non quella esterna, che ha `-main` nel nome).
- Se hai i file sciolti: crea tu una cartella con quel nome e mettici dentro i file.

Dentro la cartella dello sketch devono esserci questi file:

- `meteo-esp32-igate.ino`
- `aprs.h`
- `emoji.h`
- `segreti.h` (lo crei al punto 2)

### 2. Scrivere i tuoi dati

1. Copia `segreti.h.example` e chiama la copia **`segreti.h`** (stessa cartella).
2. Aprilo con il Blocco note.
3. Scrivi i tuoi dati **solo nelle righe con `<== SCRIVI`**: nominativo, posizione, quota,
   nome e password del Wi-Fi, indirizzo dell'iGate, password.
4. Salva.

Se lasci un valore d'esempio, il programma **non si compila** e ti dice quale manca.

`segreti.h` contiene le tue password: **non darlo a nessuno e non metterlo su internet**.

### 3. Installare l'IDE e il supporto ESP32

1. Installa l'IDE Arduino 2.x da arduino.cc.
2. In **File > Preferenze**, nel campo "URL aggiuntivi per il Gestore schede", scrivi:
   `https://espressif.github.io/arduino-esp32/package_esp32_index.json`
3. In **Strumenti > Scheda > Gestore schede** cerca **esp32** (di Espressif) e installa.

### 4. Installare le librerie

In **Strumenti > Gestione librerie** cerca e installa:

- **Adafruit BME680 Library**
- **Adafruit Unified Sensor**

Se l'IDE chiede di installare anche altre librerie collegate, rispondi **Installa tutto**.

### 5. Scegliere scheda e impostazioni

In **Strumenti**:

- Scheda: **ESP32 Dev Module**
- Partition Scheme: **Default 4MB with spiffs** (lascialo cosi: serve per l'aggiornamento senza cavo)
- Porta: quella che compare quando colleghi l'ESP32

### 6. Compilare e caricare

1. Apri `meteo-esp32-igate.ino` nell'IDE.
2. Premi **Carica** (la freccia).
3. La prima compilazione e lenta (anche qualche minuto): e normale.
4. Quando compare `Connecting....`, se non parte **tieni premuto il tasto BOOT** sulla
   scheda finche inizia a scrivere.

La **prima volta** si carica sempre con il cavo USB.

### 7. Controllare che funzioni

1. Apri **Strumenti > Monitor seriale** a **115200 baud**.
2. Dopo qualche secondo vedi l'indirizzo IP dell'ESP32 e le misure.
3. Scrivi quell'indirizzo nel browser (stessa rete Wi-Fi): si apre la pagina **Meteo**.
4. Entro 1-2 minuti parte il primo pacchetto. Nella pagina **Invio APRS** deve comparire
   "inviato all'iGate".
5. Su **aprs.fi** cerca il tuo nominativo con l'SSID (per esempio `NOCALL-13`).
   Puo servire qualche minuto.


## Le pagine web

Si aprono scrivendo l'indirizzo IP dell'ESP32 nel browser.

| Pagina | Cosa mostra |
|--------|-------------|
| Meteo | temperatura, umidita, **punto di rugiada**, pressione (misurata e al livello del mare) |
| Invio APRS | ultimo pacchetto, esito, prossimo invio, pulsante "Invia adesso" |
| Rete | Wi-Fi, segnale, iGate, riconnessioni |
| Sistema | versione, tempo acceso, motivo dell'ultimo avvio, riavvii automatici, ultimo invio riuscito, aggiornamento |
| Impostazioni | SSID, percorso, quota, Telegram (con nome utente e password) |

La pagina **Impostazioni** serve anche a **regolare la quota**: se la pressione al livello
del mare e diversa da quella delle stazioni vicine, cambia la quota di qualche metro finche
coincide.


## Aggiornare senza cavo (OTA)

Dopo la prima volta non serve piu il cavo, se la scheda e accesa e in rete.

**Dall'IDE Arduino:**

1. Strumenti > Porta: scegli la porta **di rete** con il nome della stazione.
2. Premi Carica. Ti chiede la password OTA (quella di `segreti.h`).

**Dal browser:**

1. Nell'IDE: **Sketch > Esporta Binario compilato**.
2. Apri la pagina `/aggiorna` della stazione (nome utente e password web).
3. Scegli il file `.ino.bin` e invia. La scheda si riavvia da sola.


## Se qualcosa non va

| Problema | Cosa fare |
|----------|-----------|
| La compilazione si ferma con "segreti.h" | Manca un dato o e rimasto un valore d'esempio: leggi il messaggio, dice quale. |
| `Connecting....` e non carica | Tieni premuto BOOT. Prova un altro cavo (deve essere per dati) o un'altra porta USB. |
| "BME680 non trovato" nel monitor seriale | Controlla i 4 fili e prova l'indirizzo 0x76 (`BME680_ADDR`). |
| Non si collega al Wi-Fi | Serve una rete a 2,4 GHz. Controlla nome e password (maiuscole comprese). |
| "iGate non raggiungibile" | Controlla l'indirizzo IP e che il TNC server (porta 8001) sia acceso. L'ESP32 e l'iGate devono stare nella stessa rete. |
| I pacchetti non compaiono su aprs.fi | Accendi anche "Enable APRS Bridge" sull'iGate. Se continua, prova ad accendere "Accept own frames via KISS". |
| La pressione non coincide con le stazioni vicine | Regola la quota nella pagina Impostazioni. |
| La scheda si riavvia da sola ogni tanto | E una protezione: se il sensore o il Wi-Fi si bloccano a lungo, si riavvia. In "Sistema" vedi quanti riavvii e il motivo. Un alimentatore debole fa peggiorare le cose. |


## Punto di rugiada

La stazione calcola anche il **punto di rugiada** (la temperatura a cui l'aria diventa satura e
si forma nebbia o brina), partendo da temperatura e umidita. Lo trovi nella pagina Meteo, nei dati
`/dati` e nel messaggio Telegram. Quando e a meno di 2 gradi dalla temperatura, compare l'avviso
"possibile nebbia" (e "brina" se la temperatura e sotto i 3 gradi).

Nota: nei pacchetti APRS il punto di rugiada non viene inviato. Il grafico "Dew point" su aprs.fi
lo calcola aprs.fi stesso con la stessa formula.


## Se la stazione si blocca: riavvio automatico

Se la scheda sta in un posto scomodo (un palo, un tetto), deve ripartire da sola. Dalla versione 1.7
si riavvia da sola in questi casi:

| Situazione | Cosa succede |
|------------|--------------|
| Il programma si pianta (non gira piu per 2 minuti) | un controllo separato riavvia la scheda |
| Nessun invio riuscito all'iGate per 30 minuti, anche se il Wi-Fi sembra collegato | riavvio (al massimo 3 volte di fila: se l'iGate e spento non si riavvia all'infinito) |
| 8 riconnessioni Wi-Fi in 10 minuti (collegamento instabile) | riavvio (non nei primi 20 minuti dopo l'avvio) |
| Nessun Wi-Fi per 15 minuti, sensore bloccato | riavvio |

Nella pagina **Sistema** vedi il **motivo dell'ultimo avvio** (accensione, calo di tensione, errore
del programma, blocco rilevato dal controllo software) e quanto tempo fa e riuscito l'ultimo invio.
Lo stesso motivo e nei dati `/dati` (`"avvio"`).

Questo non risolve un'alimentazione che manca o un contatto che salta: se la scheda resta senza
tensione non puo riavviarsi. Controlla anche i cavi, i morsetti e il convertitore di tensione.

Il risparmio energetico del Wi-Fi e spento: la scheda risponde meglio e perde meno pacchetti, ma
consuma qualche decina di milliampere in piu.


## Cose da sapere

- Ogni stazione deve avere il **proprio nominativo**, con un SSID che non usi gia altrove
  (per esempio -13). Non usare il nominativo di un altro.

- Se hai **piu stazioni** nella stessa rete, dai a ognuna un `NOME_RETE` diverso in `segreti.h`.
- Con Telegram attivo il programma occupa circa il 96% della memoria disponibile per
  l'aggiornamento senza cavo. Non cambiare lo schema delle partizioni e non aggiungere
  molto altro codice.

- La previsione ("pioggia in arrivo", "tempo stabile") e solo una stima indicativa, fatta
  da pressione e umidita.

- La posizione che scrivi in `segreti.h` e quella che compare su APRS: scegli tu quanto
  essere preciso.


## Telegram (facoltativo)

Se vuoi un messaggio ogni 15 minuti con temperatura, umidita, pressione e tendenza:

1. Su Telegram scrivi a **@BotFather**, crea un bot con `/newbot` e copia il **token**.
2. Scrivi a **@userinfobot** per leggere il tuo **chat id**.
3. Scrivi un messaggio qualsiasi al tuo bot (altrimenti non puo scriverti).
4. In `segreti.h` togli le `//` dalle righe `TG_TOKEN` e `TG_CHAT_ID` e scrivi i tuoi valori.

Il token e come una password: non darlo a nessuno.


## Licenza e contatti

Programma libero, per uso radioamatoriale, con licenza **GPL-3.0** (vedi il file `LICENSE`):
puoi usarlo, copiarlo e modificarlo; se lo ridistribuisci, anche le modifiche devono restare libere.

Problemi e proposte di miglioramento: su GitHub, nella sezione *Issues* del progetto.
