# Stazione meteo APRS con ESP32 (BME680, BME280 o BMP280)

Questo programma trasforma un ESP32 con un sensore di pressione e temperatura in una stazione
meteo APRS.

Ogni 10 minuti l'ESP32 misura temperatura, pressione e (dove il sensore la misura) umidita, e
manda un pacchetto meteo al tuo iGate, che lo pubblica su APRS (si vede su aprs.fi).

**Non c'e niente da scrivere nel programma.** Nominativo, posizione, Wi-Fi, iGate e password si
impostano dal telefono o dal PC, con una pagina web che la scheda stessa ti mostra la prima volta
che l'accendi.

Ha anche delle pagine web per vedere i dati, si aggiorna senza cavo (OTA) e, se vuoi, manda un
messaggio Telegram ogni 15 minuti.


## Cosa serve

1. Una scheda **ESP32 DevKit** (quella a 30 o 38 pin, con Wi-Fi).
2. Un sensore **BME680**, **BME280** o **BMP280** (modulo con 4 fili: VCC, GND, SDA, SCL).
   Il BMP280 misura solo temperatura e pressione: non ha l'umidita (nel pacchetto APRS esce `h..`).
3. Un cavo USB **per dati** (non solo ricarica) giusto per la tua scheda (micro-USB o USB-C).
4. Un **iGate con firmware CA2RXU**, acceso e nella stessa rete Wi-Fi dell'ESP32.
5. Il tuo nominativo da radioamatore.
6. Per caricare il programma la prima volta: un PC con **esptool** (il modo piu semplice) oppure
   l'**IDE Arduino** (vedi piu sotto).


## Collegamenti del sensore

| Sensore | ESP32 |
|---------|-------|
| VCC (o VIN) | 3V3 |
| GND | GND |
| SDA | GPIO 21 |
| SCL | GPIO 22 |

Collega il sensore a **3,3 volt**, non a 5 volt.

Il sensore va tenuto **all'aperto, all'ombra e riparato dalla pioggia**, lontano da muri
caldi e dal sole diretto. Se sta dentro una scatola, deve prendere aria da fuori.

Il programma riconosce **da solo** il modello (BME680, BME280 o BMP280) e l'indirizzo (0x76 o 0x77).
Se non lo trova, la pagina web resta raggiungibile, dice "nessun sensore trovato" e lo cerca di
nuovo ogni minuto: controlla i 4 fili.

**Cambiare sensore:** spegni, sostituisci il modulo, riaccendi. Se vuoi forzare il modello o
l'indirizzo, c'e la sezione **Sensore** nella pagina Impostazioni (senza ricompilare).

**Tarare la temperatura (dalla versione 2.1):** i sensori economici possono leggere qualche decimo di
grado di troppo o di meno. Nella sezione **Sensore** di Impostazioni vedi la temperatura letta dal sensore
e quella corretta. Metti il sensore accanto a un buon termometro (per esempio a mercurio), aspetta qualche
minuto, poi scrivi come correzione *temperatura del termometro meno temperatura letta dal sensore*
(esempio: il termometro segna 19,8 e il sensore 20,2, scrivi -0,4). La correzione resta salvata anche
dopo il riavvio e vale per display, pagina web, invio APRS e Telegram. L'umidita non viene corretta.


## Prima di cominciare: impostare l'iGate

Sulla pagina web del tuo iGate (CA2RXU) vai su **Services** e poi **TNC**:

1. Accendi **Enable TNC server (Port 8001)**.
2. Accendi **Enable APRS Bridge**.
3. Salva. Se l'iGate lo chiede, riavvialo.
4. Annota l'**indirizzo IP** dell'iGate (per esempio 192.168.1.10). Meglio se e fisso
   (prenotato nel router).


## Caricare il programma (solo la prima volta)

### Modo semplice: file gia pronto

Se hai il file **`meteo-igate-v2.0.factory.bin`** (nella sezione *Releases* di GitHub o dato da chi ti
ha fornito la scheda):

1. Installa esptool: `pip install esptool` (serve Python).
2. Collega l'ESP32 al PC col cavo USB.
3. Scrivi:

   `esptool --chip esp32 write-flash 0x0 meteo-igate-v2.0.factory.bin`

4. Se compare `Connecting....` e non parte, **tieni premuto il tasto BOOT** sulla scheda finche
   inizia a scrivere.

### Modo con l'IDE Arduino: compilare da soli

1. Installa l'IDE Arduino 2.x da arduino.cc.
2. In **File > Preferenze**, nel campo "URL aggiuntivi per il Gestore schede", scrivi:
   `https://espressif.github.io/arduino-esp32/package_esp32_index.json`
3. In **Strumenti > Scheda > Gestore schede** cerca **esp32** (di Espressif) e installa.
4. In **Strumenti > Gestione librerie** cerca e installa:
   - **Adafruit BME680 Library**
   - **Adafruit BME280 Library**
   - **Adafruit BMP280 Library**
   - **Adafruit Unified Sensor**

   Se l'IDE chiede altre librerie collegate, rispondi **Installa tutto**.
5. Scarica il progetto da **GitHub** (pulsante verde *Code*, poi *Download ZIP*), estrai lo ZIP e
   apri `meteo-esp32-igate.ino` dalla cartella **interna** `meteo-esp32-igate` (non da quella esterna,
   che ha `-main` nel nome). Dentro devono esserci `meteo-esp32-igate.ino`, `aprs.h` ed `emoji.h`.
6. In **Strumenti** scegli:
   - Scheda: **ESP32 Dev Module**
   - **Partition Scheme: Minimal SPIFFS (1.9MB APP with OTA/190KB SPIFFS)**
     (importante: con lo schema "Default" il programma non entra)
   - Porta: quella che compare quando colleghi l'ESP32
7. Premi **Carica**. La prima compilazione e lenta (anche qualche minuto): e normale.

`segreti.h` **non serve piu**: e facoltativo, solo per chi vuole compilare con dei valori di
partenza gia scritti (vedi `segreti.h.example`).


## Prima accensione: configurare la stazione

La scheda nuova non ha ancora nessun dato, quindi **non trasmette niente**. Si configura cosi:

1. Alimenta l'ESP32. Dopo qualche secondo compare una rete Wi-Fi che si chiama
   **`Meteo-Setup-XXXX`** (4 cifre o lettere). Non ha password.
2. Col telefono (o il PC) collegati a quella rete. La pagina di configurazione si apre da sola;
   se non succede, apri il browser e scrivi **`192.168.4.1`**.
3. Compila:
   - **Wi-Fi**: scegli la tua rete dall'elenco (o scrivi il nome) e la password. Serve una rete a
     2,4 GHz: la 5 GHz l'ESP32 non la vede.
   - **La tua stazione**: nominativo (senza trattino), numero dopo il trattino (SSID, per esempio 13),
     latitudine e longitudine (gradi con il punto, per esempio `43.7695604` e `11.2558136`) e quota in metri.
   - **iGate**: indirizzo IP del tuo iGate (per esempio `192.168.1.10`) e la casella per far partire l'invio.
   - **Password per aggiornare il programma**: scegline una (almeno 4 caratteri) e **scrivila**.
4. Premi **Salva** in fondo alla pagina. Il programma controlla i dati e, se qualcosa non va,
   te lo dice senza salvare niente.
5. Compare "Collegata!" con l'**indirizzo della stazione** (per esempio `http://192.168.1.135`).
   Scrivilo. Poi ricollega il telefono al tuo Wi-Fi di casa e apri quell'indirizzo.
   La rete `Meteo-...` della stazione si spegne da sola.

Si puo anche usare `http://meteo-esp32-igate.local` (non funziona su tutti i telefoni Android).

Se sbagli la password del Wi-Fi, la rete `Meteo-...` resta accesa e puoi riprovare.

**Ricominciare da capo:** tieni premuto il tasto **BOOT** mentre alimenti la scheda, per 6 secondi.
Cancella tutta la configurazione.

Se la scheda perde il Wi-Fi per piu di 2 minuti (per esempio il router e spento), riaccende da sola
la rete `Meteo-...` e intanto continua a cercare il tuo Wi-Fi.


## Controllare che funzioni

1. Apri la pagina **Meteo** (indirizzo della stazione): vedi le misure.
2. Entro 1-2 minuti parte il primo pacchetto. Nella pagina **Invio APRS** deve comparire
   "inviato all'iGate".
3. Su **aprs.fi** cerca il tuo nominativo con l'SSID (per esempio `IU5XYZ-13`). Puo servire qualche minuto.


## Le pagine web

Si aprono scrivendo l'indirizzo della stazione nel browser.

| Pagina | Cosa mostra |
|--------|-------------|
| Meteo | temperatura, umidita (se il sensore la misura), **punto di rugiada**, pressione (misurata e al livello del mare) |
| Invio APRS | ultimo pacchetto, esito, prossimo invio, pulsante "Invia adesso" |
| Rete | Wi-Fi, segnale, iGate, riconnessioni |
| Sistema | versione, tempo acceso, sensore trovato, motivo dell'ultimo avvio, riavvii automatici, ultimo invio riuscito, aggiornamento |
| Impostazioni | tutto quello che hai scritto alla prima accensione, piu percorso, sensore e Telegram |

La pagina **Impostazioni** serve anche a **regolare la quota**: se la pressione al livello
del mare e diversa da quella delle stazioni vicine, cambia la quota di qualche metro finche
coincide.

La pagina Impostazioni e aperta a chi sta nella tua rete di casa. Chi vuole la password anche li
puo scrivere `#define IMPOSTAZIONI_CON_PASSWORD` in `segreti.h` prima di compilare.

**La pagina di aggiornamento chiede sempre la password** (nome utente `admin` e la password che hai
scelto): da li si puo caricare un programma nuovo sulla scheda.


## Aggiornare senza cavo (OTA)

Dopo la prima volta non serve piu il cavo, se la scheda e accesa e in rete.

**Dal browser:**

1. Scarica il nuovo file **`meteo-igate-vX.Y.bin`** (quello senza `factory`) oppure, nell'IDE:
   **Sketch > Esporta Binario compilato** e scegli il file `.ino.bin`.
2. Apri la pagina `/aggiorna` della stazione (nome utente `admin` e la tua password).
3. Scegli il file e invia. La scheda si riavvia da sola e **tiene tutte le impostazioni**.

**Dall'IDE Arduino:** Strumenti > Porta: scegli la porta **di rete** con il nome della stazione,
poi Carica. Chiede la stessa password.


## Se qualcosa non va

| Problema | Cosa fare |
|----------|-----------|
| `Connecting....` e non carica | Tieni premuto BOOT. Prova un altro cavo (deve essere per dati) o un'altra porta USB. |
| Non vedo la rete `Meteo-Setup-XXXX` | Aspetta 30 secondi dopo l'accensione. Se la scheda era gia configurata, la rete compare solo quando non trova il Wi-Fi: per ricominciare tieni premuto BOOT 6 secondi all'accensione. |
| La pagina non si apre da sola | Scrivi a mano `192.168.4.1` (con `http://`, senza `https`). Su alcuni telefoni conviene spegnere i dati mobili. |
| "Non riesco a collegarmi" dopo Salva | Controlla nome e password del Wi-Fi (maiuscole comprese). Serve una rete a 2,4 GHz. |
| "Nessun sensore trovato" | Controlla i 4 fili (SDA, SCL, 3V3, GND). Il programma riprova ogni minuto. Se hai un modulo strano, scegli modello e indirizzo in Impostazioni. |
| "stazione non configurata" | Mancano nominativo o posizione: compilali in Impostazioni. |
| "iGate non raggiungibile" | Controlla l'indirizzo IP e che il TNC server (porta 8001) sia acceso. L'ESP32 e l'iGate devono stare nella stessa rete. |
| "invio all'iGate disattivato" | In Impostazioni, sezione iGate, metti la spunta su "Manda il pacchetto meteo all'iGate". |
| I pacchetti non compaiono su aprs.fi | Accendi anche "Enable APRS Bridge" sull'iGate. Se continua, prova ad accendere "Accept own frames via KISS". |
| Ho dimenticato la password di aggiornamento | Tieni premuto BOOT 6 secondi all'accensione (cancella tutto) e riconfigura. |
| La pressione non coincide con le stazioni vicine | Regola la quota nella pagina Impostazioni. |
| La scheda si riavvia da sola ogni tanto | E una protezione: se il sensore o il Wi-Fi si bloccano a lungo, si riavvia. In "Sistema" vedi quanti riavvii e il motivo. Un alimentatore debole fa peggiorare le cose. |


## Punto di rugiada

Con i sensori che misurano l'umidita (BME280 e BME680) la stazione calcola anche il **punto di
rugiada** (la temperatura a cui l'aria diventa satura e si forma nebbia o brina). Lo trovi nella
pagina Meteo, nei dati `/dati` e nel messaggio Telegram. Quando e a meno di 2 gradi dalla
temperatura, compare l'avviso "possibile nebbia" (e "brina" se la temperatura e sotto i 3 gradi).

Nota: nei pacchetti APRS il punto di rugiada non viene inviato. Il grafico "Dew point" su aprs.fi
lo calcola aprs.fi stesso con la stessa formula.


## Se la stazione si blocca: riavvio automatico

Se la scheda sta in un posto scomodo (un palo, un tetto), deve ripartire da sola. Si
riavvia da sola in questi casi:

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
- Se hai **piu stazioni** nella stessa rete, dai a ognuna un nome diverso con `NOME_RETE` in `segreti.h`
  (serve compilare). Il nome della rete `Meteo-...` e gia diverso per ogni scheda.
- La rete `Meteo-...` e **aperta, senza password**, ma resta accesa solo se la scheda non e collegata
  al Wi-Fi. Chi e nel raggio puo vedere la pagina di configurazione in quel momento: non lasciare
  la scheda in quello stato.
- Le password (Wi-Fi, Telegram, aggiornamento) restano nella memoria della scheda e **non si leggono
  da nessuna pagina**. Chi ha la scheda in mano col cavo potrebbe leggerle: non regalarla configurata.
- La previsione ("pioggia in arrivo", "tempo stabile") e solo una stima indicativa, fatta
  da pressione e umidita.
- La posizione che scrivi e quella che compare su APRS: scegli tu quanto essere preciso.
- Lo schema di partizioni **Minimal SPIFFS** lascia circa un terzo di spazio libero per il programma:
  con quello gli aggiornamenti senza cavo funzionano. Con lo schema "Default" il programma non entra.


## Telegram (facoltativo)

Se vuoi un messaggio ogni 15 minuti con temperatura, umidita, pressione e tendenza:

1. Su Telegram scrivi a **@BotFather**, crea un bot con `/newbot` e copia il **token**.
2. Scrivi a **@userinfobot** per leggere il tuo **chat id**.
3. Scrivi un messaggio qualsiasi al tuo bot (altrimenti non puo scriverti).
4. Nella pagina **Impostazioni**, sezione Telegram, scrivi token e chat id e metti la spunta.

Il token e come una password: non darlo a nessuno. Per cancellarlo scrivi `-` nel campo token.


## Licenza e contatti

Programma libero, per uso radioamatoriale, con licenza **GPL-3.0** (vedi il file `LICENSE`):
puoi usarlo, copiarlo e modificarlo; se lo ridistribuisci, anche le modifiche devono restare libere.

Problemi e proposte di miglioramento: su GitHub, nella sezione *Issues* del progetto.
