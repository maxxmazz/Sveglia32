# Sveglia32
*[Read in English](README.md)*

<a href="https://www.paypal.me/maxmazz"><img align="left" src="images/birraware-it.svg" alt="Birraware - Offrimi una birra" width="230"></a>
 
**Birraware:** usalo, modificalo, condividilo. Se un giorno ci incontriamo e questo progetto ti è stato utile, offrimi una birra — oppure clicca sul boccale e mandamela con PayPal. 🍻
 
<br clear="left">

### Orologio WiFi con sveglia e luce LED RGB

Un orologio WiFi per **ESP32-S3** con schermo a colori da 1,9", sveglia con cinque suonerie, luce LED RGB e modalità notte automatica. Si configura tutto da una pagina web integrata (senza app e senza cloud) e le funzioni più usate si comandano anche con due tasti touch. Il case stampabile in 3D è pubblicato su [MakerWorld](https://makerworld.com/it/models/3869913-sveglia32#profileId-4480157).

![Sveglia32 Preview](images/preview.jpg)

## Caratteristiche

### Orologio e schermo
- Ora e data da internet (NTP): non serve un RTC. Ora legale gestita in automatico, con 7 fusi orari preimpostati.
- Schermo IPS ST7789 da 1,9" (170 × 320) pilotato con LovyanGFX, **con doppio buffer: nessuno sfarfallio** quando cambia l'ora.
- **4 font a scelta**: DejaVu, 7 segmenti sottile (disegnato dal codice, quindi nitido a qualsiasi grandezza), Bebas Neue e Creato Display (font con bordi sfumati incorporati nello sketch e compressi LZ4).
- **Grandezza (30–200 %) e posizione (orizzontale e verticale) di ora e data** regolabili dalla pagina web, con anteprima in tempo reale sullo schermo.
- Formato 24 o 12 ore, data visibile o nascosta, colori del testo e dello sfondo, luminosità, schermo capovolto (180°).
- Interfaccia e data in **italiano o inglese** (inglese di default alla prima accensione, poi viene ricordata).

### Modalità notte
- Automatica, con orario di inizio e fine (anche a cavallo di mezzanotte).
- Luminosità ridotta, colore del testo diverso (rosso scuro di serie) e data nascondibile.
- Un pulsante di prova la mostra per 30 secondi.

### Sveglia
- Sveglia giornaliera, impostabile dalla pagina web **o con i tasti touch** (cifre lampeggianti, senza pagina web).
- **5 suonerie** su buzzer passivo, riprodotte senza bloccare il resto del programma: Classica, Crescendo, Trillo, Ode alla gioia, Per Elisa.
- Snooze (0–30 minuti), arresto automatico dopo 2 minuti. Mentre suona lo schermo lampeggia a colori invertiti a luminosità piena, anche di notte.
- Icona a campana con l'ora impostata quando la sveglia è attiva; posizione dell'icona e grandezza dell'ora regolabili.
- Beep di conferma sui tasti, facoltativi.

### Luce LED
- Strip WS2812 (6 LED): bianco da caldo a freddo, oppure colore RGB (preimpostati, tonalità, saturazione), più luminosità.
- **Accensione e spegnimento graduali**, con durata regolabile.
- Parte sempre spenta all'accensione; modo, colore e luminosità vengono ricordati.

### Comandi
- Due tasti touch capacitivi (`+` e `−`) con azioni a tocco breve e lungo (vedi la tabella sotto).
- Sezione di taratura nella pagina web: letture grezze in tempo reale e soglie regolabili per ogni tasto.

### Interfaccia web e rete
- Server web integrato con due pagine collegate (**Orologio** e **LED**). Le modifiche si vedono subito; **Salva** le rende permanenti (memorizzate in flash).
- Raggiungibile dall'indirizzo IP o dal nome (`clock.local` / `orologio.local`).
- Prima configurazione tramite portale WiFi (WiFiManager). La rete si può cambiare poi **senza alcun pulsante**: dalla pagina web, oppure in automatico dopo 10 minuti senza WiFi; funziona anche tenere premuto BOOT per 3 s.
- Messaggi utili sul monitor seriale (115200 baud).

## Hardware

| Parte | Pin | Note |
|---|---|---|
| ESP32-1732S019 (ESP32-S3 + IPS ST7789 da 1,9") | – | i pin dello schermo sono fissi sulla scheda |
| Tasto touch `+` | GPIO 6 | filo o nastro di rame |
| Tasto touch `−` | GPIO 4 | filo o nastro di rame |
| Strip WS2812, dati | GPIO 21 | resistenza da 330 Ω in serie, vicino al primo LED |
| Strip WS2812, alimentazione | 5 V + GND | GND in comune con la scheda |
| Buzzer passivo | GPIO 40 | l'altro terminale a GND |

I 6 LED assorbono circa 360 mA al massimo del bianco (basta l'USB). Se il primo LED sfarfalla, metti un diodo 1N4001 in serie al 5 V della strip oppure usa un adattatore di livello. Un condensatore da 100–470 µF tra 5 V e GND all'inizio della strip è consigliato. Un buzzer magnetico da pochi ohm richiede una resistenza da 100–150 Ω o un transistor.

## Tasti touch

| Situazione | `+` | `−` |
|---|---|---|
| Normale | breve: accende/spegne la strip LED | breve: attiva/disattiva la sveglia · lungo: impostazione sveglia |
| Impostazione ore | breve: +1 · lungo: passa ai minuti | breve: −1 · lungo: esci senza salvare |
| Impostazione minuti | breve: +1 · lungo: salva e termina | breve: −1 · lungo: torna alle ore |
| Sveglia che suona | snooze | ferma |

Tocco lungo ≈ 0,8 s. Dopo 30 s senza toccare, l'impostazione esce senza salvare.

## Compilazione e installazione

1. Installa l'Arduino IDE e il **core ESP32 2.0.17 oppure 3.3.x** (⚠️ non la 4.0.0: `touchRead` restituisce 0).
2. Installa le librerie: **LovyanGFX** (lovyan03), **WiFiManager** (tzapu), **Adafruit NeoPixel**.
3. Metti `orologio_wifi.ino` e `fonts_custom.h` nella stessa cartella (`orologio_wifi/`).
4. Scegli la scheda **ESP32S3 Dev Module**, Flash 16 MB e uno schema di partizioni con più spazio per l'app (es. *Minimal SPIFFS*). Se il monitor seriale è vuoto, attiva *USB CDC On Boot*.
5. Carica via USB.

## Primo utilizzo

1. Alimenta la scheda. Una scheda nuova parte in inglese e crea la rete WiFi **Clock-Setup** (senza password).
2. Collegati, scegli la tua rete a 2,4 GHz e inserisci la password (se la pagina non si apre: `192.168.4.1`).
3. Lo schermo mostra per qualche secondo l'indirizzo IP. Aprilo (o `http://clock.local`) con un browser sulla stessa rete.
4. Scegli fuso orario, lingua e il resto, poi premi **Salva**.

## Documentazione

Istruzioni di funzionamento in PDF formato A5: [Italiano](docs/Sveglia32_Istruzioni_IT_A5.pdf) · [English](docs/Sveglia32_Instructions_EN_A5.pdf).

## Case stampato in 3D

File STL/3MF e impostazioni di stampa su [MakerWorld](https://makerworld.com/it/models/3869913-sveglia32#profileId-4480157).

## Note e crediti

- Librerie: [LovyanGFX](https://github.com/lovyan03/LovyanGFX), [WiFiManager](https://github.com/tzapu/WiFiManager), [Adafruit NeoPixel](https://github.com/adafruit/Adafruit_NeoPixel).
- `fonts_custom.h` è generato da **Bebas Neue** e **Creato Display**, i cui file dichiarano la SIL Open Font License. Controlla la licenza di ogni font che aggiungi prima di ridistribuirlo. DejaVu è incluso in LovyanGFX.
- Le suonerie *Ode alla gioia* e *Per Elisa* (Beethoven) sono di pubblico dominio.

## Licenza

**Birraware** ("Beerware", Revisione 42) — vedi [LICENSE](LICENSE). Vale per il codice di questo progetto; i font e le librerie mantengono le loro licenze.
