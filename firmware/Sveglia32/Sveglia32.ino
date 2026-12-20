/*
  Sveglia32

 * ----------------------------------------------------------------------------
 * "THE BEER-WARE LICENSE" (Revision 42):
 * Massimo Mazzocca wrote this file. As long as you retain this notice
 * you can do whatever you want with this stuff. If we meet some day, and you
 * think this stuff is worth it, you can buy me a beer in return.

 * (Italiano, traduzione di cortesia senza valore legale)
 * LICENZA BIRRAWARE (Revisione 42): Massimo Mazzocca ha scritto questo
 * file. Finché mantieni questa nota puoi farne quello che vuoi. Se un giorno ci
 * incontriamo e pensi che ne sia valsa la pena, puoi offrirmi una birra in cambio.
 * ----------------------------------------------------------------------------
  
  Orologio WiFi con ora da internet (NTP), strip LED, sveglia e tasti touch
  Scheda: ESP32-1732S019 (ESP32-S3 + schermo ST7789 IPS 1,9" 170x320)

  COLLEGAMENTI
    Pin  6 : tasto touch "+"   (filo / nastro di rame)
    Pin  4 : tasto touch "-"   (filo / nastro di rame)
    Pin 21 : DATI della strip LED WS2812 (6 led), con resistenza da 330 ohm in serie
    Pin 40 : buzzer passivo (suoneria della sveglia)
    La strip si alimenta a 5V (pin 5V della scheda) e GND in comune.

  LINGUA / LANGUAGE
    Inglese (predefinita alla prima accensione) o italiano, dalla pagina web ("Language / Lingua").
    English (default at first power-on) or Italian, from the web page. The setup network and the
    address change with the language:  Clock-Setup / clock.local  -  Orologio-Setup / orologio.local

  FUNZIONI
  - Prima accensione: la scheda crea la rete WiFi "Orologio-Setup".
    Collegati (da telefono o PC), si apre la pagina per scegliere la tua
    rete e inserire la password (se non si apre da sola: http://192.168.4.1).
  - L'ora si aggiorna da sola via internet.
  - Impostazioni dal browser (indirizzo IP mostrato all'avvio, oppure
    http://orologio.local), su due pagine collegate tra loro:
      * "Orologio": font, grandezza e posizione di ora e data, luminosita',
        colori, fuso orario, modalita' notte, sveglia, soglie dei tasti touch
      * "LED": acceso/spento, bianco (caldo-freddo) o colore, luminosita'
    Le modifiche si vedono subito; premi "Salva" per mantenerle.
  - Modalita' notte automatica: luminosita' e colore del testo diversi di notte.
  - Per cambiare rete WiFi: pulsante "Cambia rete WiFi" nella pagina, oppure
    se la rete non e' raggiungibile per 10 minuti si riapre "Orologio-Setup".

  TASTI TOUCH
    Normale:
      "+" tocco breve ........ accende / spegne la strip LED
      "-" tocco breve ........ attiva / disattiva la sveglia (icona campana sul display, posizione regolabile dalla pagina web)
      "-" tocco lungo ........ entra nell'impostazione della sveglia
    Impostazione sveglia (le cifre da regolare lampeggiano):
      ORE:    "+" / "-" regolano   | "+" lungo: passa ai minuti | "-" lungo: esce senza salvare
      MINUTI: "+" / "-" regolano   | "+" lungo: SALVA e termina | "-" lungo: torna alle ore
      Dopo 30 secondi senza toccare si esce senza salvare.
    Quando la sveglia suona:  "+" = snooze   "-" = ferma
    (tocco lungo = circa 0,8 secondi)

  FILE NECESSARI nella stessa cartella dello sketch (orologio_wifi/):
    - orologio_wifi.ino
    - fonts_custom.h     (i font Bebas Neue e Creato Display, generato: non modificarlo)

  Librerie da installare (Gestione librerie):
    - LovyanGFX         (lovyan03)
    - WiFiManager       (tzapu)
    - Adafruit NeoPixel (Adafruit)

  Impostazioni Arduino IDE:
    Scheda: "ESP32S3 Dev Module"   Flash Size: 16MB
    Partition Scheme: uno con piu' spazio per l'app (es. "Minimal SPIFFS" o "16M Flash (3MB APP...)")
    Core ESP32: usa la 2.0.17 oppure la 3.3.x (NON la 4.0.0: touchRead dava sempre 0)
    Se il monitor seriale non mostra nulla: "USB CDC On Boot" = Enabled
*/

#include <Arduino.h>
#include <WiFi.h>
#include <WiFiManager.h>
#include <WebServer.h>
#include <ESPmDNS.h>
#include <Preferences.h>
#include <time.h>
#include <Adafruit_NeoPixel.h>

#define LGFX_USE_V1
#include <LovyanGFX.hpp>

#include <string.h>
#include <esp_heap_caps.h>
#include "fonts_custom.h"      // font personalizzati (generato)

// ------------------------------------------------------------
// Tipi usati nelle firme delle funzioni: vanno definiti QUI in alto
// (prima di ogni funzione), altrimenti l'Arduino IDE non li vede nei
// prototipi che genera da solo.
// ------------------------------------------------------------
struct VlwCache { uint8_t* buf = nullptr; size_t cap = 0; const uint8_t* src = nullptr; };
VlwCache timeCache, dateCache;

struct Pad {                 // un tasto touch
  uint8_t  pin = 0;
  uint32_t raw = 0;          // ultima lettura grezza
  bool     down = false;     // premuto (dopo antirimbalzo)
  bool     longFired = false;
  uint8_t  cnt = 0;
  uint32_t t0 = 0;           // istante di inizio pressione
};
Pad padP, padM;

struct Note { uint16_t f; uint16_t ms; };                       // frequenza (Hz, 0 = pausa) e durata (ms)
struct Ringtone { const char* nameIt; const char* nameEn; const Note* notes; uint8_t n; bool melody; };   // una suoneria

// ============================================================
//  PIN DELLO SCHERMO (ESP32-1732S019)
// ============================================================
static const int PIN_TFT_SCLK = 12;
static const int PIN_TFT_MOSI = 13;
static const int PIN_TFT_DC   = 11;
static const int PIN_TFT_CS   = 10;
static const int PIN_TFT_RST  = 1;
static const int PIN_TFT_BL   = 14;   // retroilluminazione (PWM)
static const int PIN_BOOT     = 0;    // pulsante BOOT

static const bool TFT_INVERT = true;  // se i colori sembrano "negativi" metti false

// (il nome della rete di configurazione e l'hostname dipendono dalla lingua: vedi apName() e hostName())

// Se il WiFi resta assente per tutto questo tempo l'orologio si riavvia e,
// non riuscendo a collegarsi, riapre la rete "Orologio-Setup" per cambiare rete.
static const uint32_t WIFI_LOST_RESTART_MS = 10UL * 60UL * 1000UL;   // 10 minuti

// ============================================================
//  Driver schermo
// ============================================================
class LGFX : public lgfx::LGFX_Device {
  lgfx::Panel_ST7789 _panel;
  lgfx::Bus_SPI      _bus;
  lgfx::Light_PWM    _light;

public:
  LGFX() {
    {
      auto c = _bus.config();
      c.spi_host   = SPI2_HOST;
      c.spi_mode   = 0;
      c.freq_write = 40000000;
      c.freq_read  = 16000000;
      c.spi_3wire  = true;
      c.pin_sclk   = PIN_TFT_SCLK;
      c.pin_mosi   = PIN_TFT_MOSI;
      c.pin_miso   = -1;
      c.pin_dc     = PIN_TFT_DC;
      _bus.config(c);
      _panel.setBus(&_bus);
    }
    {
      auto c = _panel.config();
      c.pin_cs           = PIN_TFT_CS;
      c.pin_rst          = PIN_TFT_RST;
      c.pin_busy         = -1;
      c.panel_width      = 170;
      c.panel_height     = 320;
      c.offset_x         = 35;     // il pannello 170x320 e' spostato di 35 pixel
      c.offset_y         = 0;
      c.offset_rotation  = 0;
      c.dummy_read_pixel = 8;
      c.dummy_read_bits  = 1;
      c.readable         = false;
      c.invert           = TFT_INVERT;
      c.rgb_order        = false;
      c.dlen_16bit       = false;
      c.bus_shared       = false;
      _panel.config(c);
    }
    {
      auto c = _light.config();
      c.pin_bl      = PIN_TFT_BL;
      c.invert      = false;
      c.freq        = 12000;
      c.pwm_channel = 7;
      _light.config(c);
      _panel.setLight(&_light);
    }
    setPanel(&_panel);
  }
};

LGFX tft;

// ============================================================
//  PIN E COSTANTI DI LED, BUZZER E TASTI
// ============================================================
static const int PIN_LED_DATA    = 21;     // dati strip WS2812 (resistenza 330 ohm in serie)
static const int LED_COUNT       = 6;      // numero di led della strip
static const int PIN_BUZZER      = 40;     // buzzer passivo
static const int PIN_TOUCH_PLUS  = 6;      // tasto "+"
static const int PIN_TOUCH_MINUS = 4;      // tasto "-"

static const uint32_t LONG_PRESS_MS  = 800;      // tocco lungo
static const uint32_t SET_TIMEOUT_MS = 30000;    // fine impostazione sveglia per inattivita'
static const uint32_t RING_MAX_MS    = 120000;   // la sveglia suona al massimo 2 minuti
static const int      BUZZER_CH      = 0;        // canale LEDC (solo core 2.x)

// ============================================================
//  Font disponibili
//    0  Sans (DejaVu)
//    1  7 segmenti sottile  (disegnato a segmenti dal codice)
//    2+ font personalizzati, incorporati da fonts_custom.h
// ============================================================
static const int NFONTS = 2 + NCFONTS;



// ============================================================
//  Impostazioni (salvate in memoria, restano dopo lo spegnimento)
// ============================================================
static const uint8_t DEF_FONT = 0, DEF_TS = 100, DEF_TX = 50, DEF_TY = 42;
static const uint8_t DEF_DS = 100, DEF_DX = 50, DEF_DY = 88;

// Lingua dell'interfaccia (pagine web, messaggi sullo schermo, data)
static const uint8_t LANG_EN = 0, LANG_IT = 1;

struct Settings {
  uint8_t  lang     = LANG_EN;   // lingua: 0 = inglese (predefinita), 1 = italiano
  uint8_t  bri      = 60;        // luminosita' 1-100 %
  uint32_t fg       = 0xFFFFFF;  // colore del testo (RGB)
  uint32_t bg       = 0x000000;  // colore dello sfondo (RGB)
  bool     h24      = true;      // formato 24 ore
  bool     showDate = true;      // mostra la data
  uint8_t  tz       = 0;         // indice fuso orario
  bool     flip     = false;     // schermo capovolto di 180 gradi
  uint8_t  font     = DEF_FONT;  // font (indice)
  uint8_t  tSize    = DEF_TS;    // grandezza ora, %
  uint8_t  tx       = DEF_TX;    // posizione orizzontale ora, % della larghezza
  uint8_t  ty       = DEF_TY;    // posizione verticale ora, % dell'altezza
  uint8_t  dSize    = DEF_DS;    // grandezza data, %
  uint8_t  dx       = DEF_DX;    // posizione orizzontale data, %
  uint8_t  dy       = DEF_DY;    // posizione verticale data, %
  bool     nightOn       = false;     // modalita' notte automatica
  uint16_t nightStart    = 23 * 60;   // inizio (minuti dalla mezzanotte)
  uint16_t nightEnd      = 7 * 60;    // fine
  uint8_t  nightBri      = 8;         // luminosita' di notte, %
  uint32_t nightFg       = 0xB00000;  // colore del testo di notte
  bool     nightHideDate = true;      // nascondi la data di notte
  // sveglia
  bool     alOn      = false;     // sveglia attiva
  uint8_t  alH       = 7;         // ora della sveglia
  uint8_t  alM       = 0;         // minuti della sveglia
  uint8_t  alSnooze  = 9;         // minuti di snooze (0 = niente snooze)
  bool     keyBeep   = true;      // piccolo beep alla pressione dei tasti
  uint8_t  alTone    = 0;         // suoneria scelta (indice)
  uint8_t  alIconX   = 6;         // posizione orizzontale dell'icona sveglia, % della larghezza
  uint8_t  alIconY   = 90;        // posizione verticale dell'icona sveglia, % dell'altezza
  uint16_t alTimeSize = 100;      // grandezza dell'ora accanto all'icona, % (100 = cifre alte 13 px)
  // tasti touch (su ESP32-S3 il valore SALE quando si tocca)
  uint32_t thPlus    = 28000;     // soglia tasto "+"
  uint32_t thMinus   = 28000;     // soglia tasto "-"
  // strip LED
  uint8_t  ledMode   = 0;         // 0 = bianco, 1 = colore
  uint8_t  ledTemp   = 30;        // bianco: 0 caldo ... 100 freddo
  uint16_t ledHue    = 30;        // colore: tonalita' 0-359
  uint8_t  ledSat    = 100;       // colore: saturazione 0-100
  uint8_t  ledBri    = 60;        // luminosita' strip 1-100
  uint16_t ledFade   = 800;       // durata della dissolvenza di accensione/spegnimento, ms (0 = istantanea)
} settings;

Preferences prefs;

bool     nightNow       = false;   // true = in questo momento vale la modalita' notte
uint32_t nightTestUntil = 0;       // fine della prova "modalita' notte" (millis)
uint32_t curFg          = 0xFFFFFF; // colore del testo effettivamente usato

// ---- Stato di LED, sveglia e tasti (non salvato) ----
Adafruit_NeoPixel strip(LED_COUNT, PIN_LED_DATA, NEO_GRB + NEO_KHZ800);
bool ledOn = false;                 // la strip parte sempre spenta
float ledLevel = 0.0f;              // livello attuale della dissolvenza: 0 = spenta ... 1 = accesa

static const int UI_NORMAL = 0, UI_SET_HOUR = 1, UI_SET_MIN = 2;
int      uiMode     = UI_NORMAL;    // normale / impostazione ore / impostazione minuti
int      setH       = 7, setM = 0;  // valori in modifica
uint32_t uiLastAct  = 0;            // ultimo tocco (per il timeout)

bool     alarmRinging   = false;    // la sveglia sta suonando
uint32_t ringStart      = 0;
uint32_t ringMaxMs      = RING_MAX_MS;
uint8_t  ringIdx        = 0;        // nota corrente della suoneria
uint32_t ringNoteEnd    = 0;        // fine della nota corrente
bool     snoozeActive   = false;    // snooze in corso
time_t   snoozeAt       = 0;
long     lastTriggerKey = -1;       // evita di far suonare due volte lo stesso minuto
uint32_t beepUntil      = 0;        // fine del beep di conferma

struct TzInfo { const char* it; const char* en; const char* posix; };
const TzInfo TZS[] = {
  { "Italia / Europa centrale", "Central Europe (Italy, Germany, France...)", "CET-1CEST,M3.5.0,M10.5.0/3" },
  { "Regno Unito / Portogallo", "UK / Portugal",                              "GMT0BST,M3.5.0/1,M10.5.0"    },
  { "Europa orientale",         "Eastern Europe",                             "EET-2EEST,M3.5.0/3,M10.5.0/4" },
  { "Mosca",                    "Moscow",                                     "MSK-3"                        },
  { "USA Est",                  "US Eastern",                                 "EST5EDT,M3.2.0,M11.1.0"       },
  { "USA Pacifico",             "US Pacific",                                 "PST8PDT,M3.2.0,M11.1.0"       },
  { "UTC",                      "UTC",                                        "UTC0"                         },
};
const int NTZ = sizeof(TZS) / sizeof(TZS[0]);

const char* GIORNI[]   = { "Dom", "Lun", "Mar", "Mer", "Gio", "Ven", "Sab" };
const char* DAYS_EN[]  = { "Sun", "Mon", "Tue", "Wed", "Thu", "Fri", "Sat" };
const char* MESI[]     = { "Gen", "Feb", "Mar", "Apr", "Mag", "Giu",
                           "Lug", "Ago", "Set", "Ott", "Nov", "Dic" };
const char* MONTHS_EN[] = { "Jan", "Feb", "Mar", "Apr", "May", "Jun",
                            "Jul", "Aug", "Sep", "Oct", "Nov", "Dec" };

// Traduzione: it = italiano, en = inglese (secondo la lingua scelta)
const char* tr(const char* it, const char* en) { return settings.lang == LANG_IT ? it : en; }
const char* apName()   { return settings.lang == LANG_IT ? "Orologio-Setup" : "Clock-Setup"; }
const char* hostName() { return settings.lang == LANG_IT ? "orologio" : "clock"; }

const char* fontName(int i) {
  if (i == 0) return "Sans (DejaVu)";
  if (i == 1) return tr("7 segmenti sottile", "Thin 7-segment");
  return CFONTS[i - 2].name;
}

void loadSettings() {
  prefs.begin("clock", true);
  // lingua: inglese alla prima accensione; chi aveva gia' salvato le impostazioni (prima che
  // esistesse la scelta) resta in italiano
  uint8_t defLang = (prefs.getUChar("fnt3", 255) == 255) ? LANG_EN : LANG_IT;
  settings.lang     = prefs.getUChar("lang", defLang);
  settings.bri      = prefs.getUChar("bri", 60);
  settings.fg       = prefs.getUInt("fg", 0xFFFFFF);
  settings.bg       = prefs.getUInt("bg", 0x000000);
  settings.h24      = prefs.getBool("h24", true);
  settings.showDate = prefs.getBool("date", true);
  settings.tz       = prefs.getUChar("tz", 0);
  settings.flip     = prefs.getBool("flip", false);
  settings.font     = prefs.getUChar("fnt3", DEF_FONT);
  settings.tSize    = prefs.getUChar("ts", DEF_TS);
  settings.tx       = prefs.getUChar("tx", DEF_TX);
  settings.ty       = prefs.getUChar("ty", DEF_TY);
  settings.dSize    = prefs.getUChar("ds", DEF_DS);
  settings.dx       = prefs.getUChar("dx", DEF_DX);
  settings.dy       = prefs.getUChar("dy", DEF_DY);
  settings.nightOn       = prefs.getBool("nOn", false);
  settings.nightStart    = prefs.getUShort("nS", 23 * 60);
  settings.nightEnd      = prefs.getUShort("nE", 7 * 60);
  settings.nightBri      = prefs.getUChar("nBri", 8);
  settings.nightFg       = prefs.getUInt("nFg", 0xB00000);
  settings.nightHideDate = prefs.getBool("nDate", true);
  settings.alOn     = prefs.getBool("alOn", false);
  settings.alH      = prefs.getUChar("alH", 7);
  settings.alM      = prefs.getUChar("alM", 0);
  settings.alSnooze = prefs.getUChar("alSn", 9);
  settings.keyBeep  = prefs.getBool("kBeep", true);
  settings.alTone   = prefs.getUChar("alTn", 0);
  settings.alIconX  = prefs.getUChar("aiX", 6);
  settings.alIconY  = prefs.getUChar("aiY", 90);
  settings.alTimeSize = prefs.getUShort("alTs", 100);
  settings.thPlus   = prefs.getUInt("thP", 28000);
  settings.thMinus  = prefs.getUInt("thM", 28000);
  settings.ledMode  = prefs.getUChar("lMode", 0);
  settings.ledTemp  = prefs.getUChar("lTemp", 30);
  settings.ledHue   = prefs.getUShort("lHue", 30);
  settings.ledSat   = prefs.getUChar("lSat", 100);
  settings.ledBri   = prefs.getUChar("lBri", 60);
  settings.ledFade  = prefs.getUShort("lFade", 800);
  prefs.end();
  if (settings.lang > 1) settings.lang = LANG_EN;
  if (settings.bri < 1 || settings.bri > 100) settings.bri = 60;
  if (settings.tz >= NTZ) settings.tz = 0;
  if (settings.font >= NFONTS) settings.font = DEF_FONT;
  settings.tSize = constrain(settings.tSize, 30, 200);
  settings.dSize = constrain(settings.dSize, 30, 200);
  settings.tx = constrain(settings.tx, 0, 100);
  settings.ty = constrain(settings.ty, 0, 100);
  settings.dx = constrain(settings.dx, 0, 100);
  settings.dy = constrain(settings.dy, 0, 100);
  if (settings.nightStart >= 1440) settings.nightStart = 23 * 60;
  if (settings.nightEnd >= 1440) settings.nightEnd = 7 * 60;
  settings.nightBri = constrain(settings.nightBri, 1, 100);
  if (settings.alH > 23) settings.alH = 7;
  if (settings.alM > 59) settings.alM = 0;
  if (settings.alSnooze > 30) settings.alSnooze = 9;
  if (settings.alTone >= 5) settings.alTone = 0;
  settings.alIconX = constrain(settings.alIconX, 0, 100);
  settings.alIconY = constrain(settings.alIconY, 0, 100);
  settings.alTimeSize = constrain(settings.alTimeSize, 50, 400);
  settings.ledFade = constrain(settings.ledFade, 0, 3000);
  settings.ledMode = (settings.ledMode > 1) ? 0 : settings.ledMode;
  settings.ledTemp = constrain(settings.ledTemp, 0, 100);
  if (settings.ledHue > 359) settings.ledHue = 30;
  settings.ledSat  = constrain(settings.ledSat, 0, 100);
  settings.ledBri  = constrain(settings.ledBri, 1, 100);
}

void saveSettings() {
  prefs.begin("clock", false);
  prefs.putUChar("lang", settings.lang);
  prefs.putUChar("bri", settings.bri);
  prefs.putUInt("fg", settings.fg);
  prefs.putUInt("bg", settings.bg);
  prefs.putBool("h24", settings.h24);
  prefs.putBool("date", settings.showDate);
  prefs.putUChar("tz", settings.tz);
  prefs.putBool("flip", settings.flip);
  prefs.putUChar("fnt3", settings.font);
  prefs.putUChar("ts", settings.tSize);
  prefs.putUChar("tx", settings.tx);
  prefs.putUChar("ty", settings.ty);
  prefs.putUChar("ds", settings.dSize);
  prefs.putUChar("dx", settings.dx);
  prefs.putUChar("dy", settings.dy);
  prefs.putBool("nOn", settings.nightOn);
  prefs.putUShort("nS", settings.nightStart);
  prefs.putUShort("nE", settings.nightEnd);
  prefs.putUChar("nBri", settings.nightBri);
  prefs.putUInt("nFg", settings.nightFg);
  prefs.putBool("nDate", settings.nightHideDate);
  prefs.putBool("alOn", settings.alOn);
  prefs.putUChar("alH", settings.alH);
  prefs.putUChar("alM", settings.alM);
  prefs.putUChar("alSn", settings.alSnooze);
  prefs.putBool("kBeep", settings.keyBeep);
  prefs.putUChar("alTn", settings.alTone);
  prefs.putUChar("aiX", settings.alIconX);
  prefs.putUChar("aiY", settings.alIconY);
  prefs.putUShort("alTs", settings.alTimeSize);
  prefs.putUInt("thP", settings.thPlus);
  prefs.putUInt("thM", settings.thMinus);
  prefs.putUChar("lMode", settings.ledMode);
  prefs.putUChar("lTemp", settings.ledTemp);
  prefs.putUShort("lHue", settings.ledHue);
  prefs.putUChar("lSat", settings.ledSat);
  prefs.putUChar("lBri", settings.ledBri);
  prefs.putUShort("lFade", settings.ledFade);
  prefs.end();
}

// ============================================================
//  Utilita'
// ============================================================
void needRedrawFlag();   // definita piu' sotto

uint16_t c565(uint32_t rgb) {
  return tft.color565((rgb >> 16) & 0xFF, (rgb >> 8) & 0xFF, rgb & 0xFF);
}

// pctA % del colore a + il resto del colore b
uint32_t mixRGB(uint32_t a, uint32_t b, int pctA) {
  uint32_t out = 0;
  for (int sh = 16; sh >= 0; sh -= 8) {
    int ca = (a >> sh) & 0xFF, cb = (b >> sh) & 0xFF;
    out |= (uint32_t)((ca * pctA + cb * (100 - pctA)) / 100) << sh;
  }
  return out;
}

String hexColor(uint32_t c) {
  char b[8];
  snprintf(b, sizeof(b), "#%06X", (unsigned)(c & 0xFFFFFF));
  return String(b);
}

uint32_t parseHex(const String& s, uint32_t def) {
  if (s.length() == 7 && s[0] == '#') return (uint32_t)strtoul(s.c_str() + 1, nullptr, 16);
  return def;
}

void applyDisplaySettings() {
  tft.setRotation(settings.flip ? 3 : 1);                  // orizzontale
  int b = (nightNow && !alarmRinging) ? settings.nightBri : settings.bri;   // se suona la sveglia: luminosita' normale
  tft.setBrightness(map(b, 1, 100, 3, 255));
}

void applyTimezone() {
  configTzTime(TZS[settings.tz].posix, "pool.ntp.org", "time.google.com", "time.cloudflare.com");
}

uint16_t parseTime(const String& s, uint16_t def) {
  int h, m;
  if (sscanf(s.c_str(), "%d:%d", &h, &m) == 2 && h >= 0 && h < 24 && m >= 0 && m < 60) return h * 60 + m;
  return def;
}

String fmtTime(uint16_t mins) {
  char b[8];
  snprintf(b, sizeof(b), "%02d:%02d", mins / 60, mins % 60);
  return String(b);
}

bool computeNight() {
  if (millis() < nightTestUntil) return true;          // prova di 30 secondi
  if (!settings.nightOn) return false;
  struct tm t;
  if (!getLocalTime(&t, 0)) return false;              // ora non ancora sincronizzata
  int now = t.tm_hour * 60 + t.tm_min;
  int s = settings.nightStart, e = settings.nightEnd;
  if (s == e) return false;
  return (s < e) ? (now >= s && now < e) : (now >= s || now < e);   // anche a cavallo di mezzanotte
}

void updateNight(bool force) {
  bool n = computeNight();
  if (n != nightNow || force) {
    nightNow = n;
    applyDisplaySettings();
    needRedrawFlag();
  }
}

void showMsg(const String& l1, const String& l2 = "", const String& l3 = "") {
  tft.fillScreen(TFT_BLACK);
  tft.setTextColor(TFT_WHITE, TFT_BLACK);
  tft.setTextDatum(lgfx::middle_center);
  tft.setFont(&fonts::DejaVu18);
  tft.setTextSize(1);
  int W = tft.width(), H = tft.height();
  tft.drawString(l1, W / 2, H / 2 - 32);
  tft.drawString(l2, W / 2, H / 2);
  tft.drawString(l3, W / 2, H / 2 + 32);
}

// ============================================================
//  Disegno: testo con font normali
//  Ogni font parte dalla stessa larghezza di riferimento (quella del
//  DejaVu a 100%), poi si applicano grandezza e posizione scelte.
// ============================================================
// Doppio buffer: si disegna tutto in memoria e si invia allo schermo in un colpo
// solo, cosi' non c'e' sfarfallio quando cambia l'ora.
LGFX_Sprite canvas(&tft);
bool canvasOk = false;
lgfx::LovyanGFX* gfx = &tft;

bool initCanvas() {
  canvas.setColorDepth(16);
  canvas.setPsram(false);                       // prima la RAM interna (piu' veloce)
  if (canvas.createSprite(tft.width(), tft.height())) return true;
  canvas.setPsram(true);                        // altrimenti PSRAM, se abilitata
  return canvas.createSprite(tft.width(), tft.height()) != nullptr;
}

float refTimeW = 213;   // larghezza di "88:88" in DejaVu72
float refDateW = 200;   // larghezza della data di prova in DejaVu24

void initRefs() {
  gfx->setTextSize(1);
  gfx->setFont(&fonts::DejaVu72);
  refTimeW = gfx->textWidth("88:88");
  gfx->setFont(&fonts::DejaVu24);
  refDateW = gfx->textWidth("Mer 28 Mag 2026");
  if (refTimeW < 50) refTimeW = 213;
  if (refDateW < 50) refDateW = 200;
}

float baseScale(const lgfx::IFont* f, const char* sample, float ref) {
  gfx->setFont(f);
  gfx->setTextSize(1);
  int w = gfx->textWidth(sample);
  return (w > 0) ? ref / w : 1.0f;
}

void drawFontText(const String& s, const lgfx::IFont* f, float base,
                  int sizePct, int xPct, int yPct) {
  int W = gfx->width(), H = gfx->height();
  gfx->setFont(f);
  float sz = base * sizePct / 100.0f;
  gfx->setTextSize(sz);
  int tw = gfx->textWidth(s);
  if (tw > W - 2) {                       // non uscire dallo schermo
    sz *= (W - 2.0f) / tw;
    gfx->setTextSize(sz);
    tw = gfx->textWidth(s);
  }
  int th = gfx->fontHeight();
  if (th > H - 2) {
    sz *= (H - 2.0f) / th;
    gfx->setTextSize(sz);
    tw = gfx->textWidth(s);
    th = gfx->fontHeight();
  }
  int cx = constrain(W * xPct / 100, tw / 2, W - tw / 2);
  int cy = constrain(H * yPct / 100, th / 2, H - th / 2);
  gfx->setTextDatum(lgfx::middle_center);
  gfx->drawString(s, cx, cy);
  gfx->setTextSize(1);
}

// ============================================================
//  Disegno: font personalizzati (VLW compressi LZ4 in fonts_custom.h)
//  Si decomprime solo il font in uso, in PSRAM se c'e', altrimenti in RAM.
// ============================================================
static size_t lz4Decode(const uint8_t* src, size_t srcLen, uint8_t* dst, size_t dstCap) {
  const uint8_t* s = src;
  const uint8_t* se = src + srcLen;
  uint8_t* d = dst;
  uint8_t* de = dst + dstCap;
  while (s < se) {
    uint8_t token = *s++;
    size_t lit = token >> 4;
    if (lit == 15) { uint8_t b; do { if (s >= se) return 0; b = *s++; lit += b; } while (b == 255); }
    if ((size_t)(de - d) < lit || (size_t)(se - s) < lit) return 0;
    memcpy(d, s, lit); d += lit; s += lit;
    if (s >= se) break;                       // l'ultima sequenza ha solo letterali
    if (se - s < 2) return 0;
    size_t off = s[0] | (s[1] << 8); s += 2;
    size_t ml = token & 15;
    if (ml == 15) { uint8_t b; do { if (s >= se) return 0; b = *s++; ml += b; } while (b == 255); }
    ml += 4;
    if (off == 0 || (size_t)(d - dst) < off || (size_t)(de - d) < ml) return 0;
    for (size_t i = 0; i < ml; i++) d[i] = d[(ptrdiff_t)i - (ptrdiff_t)off];
    d += ml;
  }
  return (size_t)(d - dst);
}


const uint8_t* getVlw(VlwCache& c, const CFSize& z) {
  if (c.src == z.data && c.buf) return c.buf;           // gia' decompresso
  if (c.cap < z.raw) {
    if (c.buf) free(c.buf);
    c.buf = (uint8_t*)heap_caps_malloc(z.raw, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (!c.buf) c.buf = (uint8_t*)malloc(z.raw);
    c.cap = c.buf ? z.raw : 0;
    c.src = nullptr;
  }
  if (!c.buf) return nullptr;
  if (lz4Decode(z.data, z.comp, c.buf, z.raw) != z.raw) { c.src = nullptr; return nullptr; }
  c.src = z.data;
  return c.buf;
}

// Ora: le cifre stanno in celle di larghezza fissa, cosi' non "balla" quando cambia.
void drawVlwTime(const String& s, const CFont& cf) {
  int W = gfx->width(), H = gfx->height();
  float k = settings.tSize / 100.0f;
  int idx = cf.nSizes - 1;                               // la dimensione piu' vicina (>= richiesta)
  for (int i = 0; i < cf.nSizes; i++) if (cf.sizes[i].scale >= k) { idx = i; break; }
  const CFSize& z = cf.sizes[idx];
  const uint8_t* data = getVlw(timeCache, z);
  if (!data || !gfx->loadFont(data)) {                   // problema: ripiego su DejaVu
    drawFontText(s, &fonts::DejaVu72, baseScale(&fonts::DejaVu72, "88:88", refTimeW),
                 settings.tSize, settings.tx, settings.ty);
    return;
  }
  float r = k / z.scale;
  gfx->setTextSize(r);

  float total = 0, cell = 0, colon = 0;
  auto layout = [&]() {
    cell = 0;
    for (char c = '0'; c <= '9'; c++) {
      float w = gfx->textWidth(String(c));
      if (w > cell) cell = w;
    }
    colon = gfx->textWidth(":");
    total = 0;
    for (unsigned i = 0; i < s.length(); i++) total += (s[i] == ':') ? colon : cell;
  };
  layout();
  if (total > W - 2) { r *= (W - 2.0f) / total; gfx->setTextSize(r); layout(); }
  int th = gfx->fontHeight();
  if (th > H - 2) { r *= (H - 2.0f) / th; gfx->setTextSize(r); layout(); th = gfx->fontHeight(); }

  float x = W * settings.tx / 100.0f - total / 2;
  if (x < 0) x = 0;
  if (x > W - total) x = W - total;
  int cy = constrain(H * settings.ty / 100, th / 2, H - th / 2);

  gfx->setTextDatum(lgfx::middle_center);
  for (unsigned i = 0; i < s.length(); i++) {
    float w = (s[i] == ':') ? colon : cell;
    gfx->drawString(String(s[i]), (int)(x + w / 2), cy);
    x += w;
  }
  gfx->unloadFont();
  gfx->setTextSize(1);
}

void drawVlwDate(const String& s, const CFont& cf) {
  int W = gfx->width(), H = gfx->height();
  const uint8_t* data = getVlw(dateCache, cf.date);
  if (!data || !gfx->loadFont(data)) {
    drawFontText(s, &fonts::DejaVu24, baseScale(&fonts::DejaVu24, "Mer 28 Mag 2026", refDateW),
                 settings.dSize, settings.dx, settings.dy);
    return;
  }
  float r = (settings.dSize / 100.0f) / cf.date.scale;
  gfx->setTextSize(r);
  int tw = gfx->textWidth(s);
  if (tw > W - 2) { r *= (W - 2.0f) / tw; gfx->setTextSize(r); tw = gfx->textWidth(s); }
  int th = gfx->fontHeight();
  if (th > H - 2) { r *= (H - 2.0f) / th; gfx->setTextSize(r); tw = gfx->textWidth(s); th = gfx->fontHeight(); }
  int cx = constrain(W * settings.dx / 100, tw / 2, W - tw / 2);
  int cy = constrain(H * settings.dy / 100, th / 2, H - th / 2);
  gfx->setTextDatum(lgfx::middle_center);
  gfx->drawString(s, cx, cy);
  gfx->unloadFont();
  gfx->setTextSize(1);
}

// ============================================================
//  Disegno: cifre a 7 segmenti (LED, spesso o sottile)
// ============================================================
static float gYb = 0, gSlant = 0;
const uint8_t SEG_MASK[10] = { 0x3F, 0x06, 0x5B, 0x4F, 0x66, 0x6D, 0x7D, 0x07, 0x7F, 0x6F };

void fillHex(const float p[6][2], uint16_t col) {
  int X[6], Y[6];
  for (int i = 0; i < 6; i++) {
    X[i] = (int)(p[i][0] + (gYb - p[i][1]) * gSlant + 0.5f);
    Y[i] = (int)(p[i][1] + 0.5f);
  }
  for (int i = 1; i < 5; i++) gfx->fillTriangle(X[0], Y[0], X[i], Y[i], X[i + 1], Y[i + 1], col);
}

void hSeg(float x0, float x1, float yc, float hh, uint16_t col) {
  const float p[6][2] = { {x0, yc}, {x0 + hh, yc - hh}, {x1 - hh, yc - hh},
                          {x1, yc}, {x1 - hh, yc + hh}, {x0 + hh, yc + hh} };
  fillHex(p, col);
}

void vSeg(float xc, float y0, float y1, float hh, uint16_t col) {
  const float p[6][2] = { {xc, y0}, {xc + hh, y0 + hh}, {xc + hh, y1 - hh},
                          {xc, y1}, {xc - hh, y1 - hh}, {xc - hh, y0 + hh} };
  fillHex(p, col);
}

void drawSegDigit(float x, float y, float w, float h, float th, int digit,
                  uint16_t on, uint16_t off, bool ghost) {
  float hh = th / 2;
  float gp = th * 0.12f;
  if (gp < 1.0f) gp = 1.0f;
  float xl = x + hh, xr = x + w - hh;
  float yt = y + hh, ym = y + h / 2, yB = y + h - hh;
  gYb = y + h;
  uint8_t m = SEG_MASK[digit];
  uint16_t c;
  #define SEGCOL(bit) ((m & (bit)) ? (c = on, true) : (ghost ? (c = off, true) : false))
  if (SEGCOL(1))  hSeg(xl + gp, xr - gp, yt, hh, c);        // a
  if (SEGCOL(2))  vSeg(xr, yt + gp, ym - gp, hh, c);        // b
  if (SEGCOL(4))  vSeg(xr, ym + gp, yB - gp, hh, c);        // c
  if (SEGCOL(8))  hSeg(xl + gp, xr - gp, yB, hh, c);        // d
  if (SEGCOL(16)) vSeg(xl, ym + gp, yB - gp, hh, c);        // e
  if (SEGCOL(32)) vSeg(xl, yt + gp, ym - gp, hh, c);        // f
  if (SEGCOL(64)) hSeg(xl + gp, xr - gp, ym, hh, c);        // g
  #undef SEGCOL
}

void drawSegColon(float x, float y, float h, float side, uint16_t col) {
  for (int k = 0; k < 2; k++) {
    float yc = y + h * (k == 0 ? 0.33f : 0.67f);
    int X = (int)(x + (gYb - yc) * gSlant + 0.5f);
    gfx->fillRect(X, (int)(yc - side / 2), (int)side + 1, (int)side + 1, col);
  }
}

// Disegna una stringa di cifre e due punti a 7 segmenti, centrata in (cx, cy).
// hideA..hideB: indici dei caratteri da NON disegnare (per far lampeggiare le cifre).
void drawSegText(const String& s, float Hd, float cx, float cy, float thK,
                 uint16_t on, int hideA, int hideB) {
  int W = gfx->width(), H = gfx->height();
  const float dwK = 0.56f, gapK = 0.14f, colK = 0.30f;

  auto totalW = [&](float hd) {
    float t = 0;
    for (unsigned i = 0; i < s.length(); i++) t += (s[i] == ':') ? colK * hd : (dwK + gapK) * hd;
    return t - gapK * hd;
  };
  float tw = totalW(Hd);
  if (tw > W - 2) { Hd *= (W - 2.0f) / tw; tw = totalW(Hd); }
  if (Hd > H - 2) { Hd = H - 2.0f; tw = totalW(Hd); }

  float th = Hd * thK, dw = Hd * dwK, gap = Hd * gapK;
  float x0 = cx - tw / 2;
  if (x0 < 0) x0 = 0;
  if (x0 > W - tw) x0 = W - tw;
  float y0 = cy - Hd / 2;
  if (y0 < 0) y0 = 0;
  if (y0 > H - Hd) y0 = H - Hd;

  gSlant = 0.0f;                             // cifre dritte
  gYb = y0 + Hd;

  float x = x0;
  for (unsigned i = 0; i < s.length(); i++) {
    char ch = s[i];
    bool hidden = ((int)i >= hideA && (int)i <= hideB);
    if (ch == ':') {
      drawSegColon(x + (colK * Hd - th) / 2, y0, Hd, th, on);
      x += colK * Hd;
    } else if (ch >= '0' && ch <= '9') {
      if (!hidden) drawSegDigit(x, y0, dw, Hd, th, ch - '0', on, on, false);
      x += dw + gap;
    }
  }
}

// Ora normale a 7 segmenti sottili (font n. 1 della lista)
void drawSegTime(const String& s, bool thin) {
  float Hd = (refTimeW / 3.08f) * settings.tSize / 100.0f;   // altezza cifra
  drawSegText(s, Hd, gfx->width() * settings.tx / 100.0f, gfx->height() * settings.ty / 100.0f,
              thin ? 0.08f : 0.15f, c565(curFg), -1, -1);
}

// ============================================================
//  Disegno dell'orologio
// ============================================================
String lastKey = "";
bool needRedraw = true;
void needRedrawFlag() { needRedraw = true; }

// Piccola campana (icona "sveglia attiva"), 22 x 22 pixel con angolo in alto a sinistra (x, y)
void drawBell(int x, int y, uint16_t col) {
  gfx->fillRect(x + 10, y, 2, 3, col);                                  // attacco
  gfx->fillCircle(x + 11, y + 9, 7, col);                               // cupola
  gfx->fillTriangle(x + 4, y + 9, x + 18, y + 9, x + 21, y + 17, col);  // corpo
  gfx->fillTriangle(x + 4, y + 9, x + 21, y + 17, x + 1, y + 17, col);
  gfx->fillCircle(x + 11, y + 19, 2, col);                              // batacchio
}

// Schermata di impostazione della sveglia: le cifre che si stanno regolando lampeggiano
void drawAlarmSetScreen(int phase, uint16_t fg, uint16_t bg) {
  int W = gfx->width();
  char buf[8];
  snprintf(buf, sizeof(buf), "%02d:%02d", setH, setM);

  gfx->setTextColor(fg, bg);
  gfx->setTextSize(1);
  gfx->setFont(&fonts::DejaVu24);
  gfx->setTextDatum(lgfx::middle_center);
  gfx->drawString(tr("IMPOSTA SVEGLIA", "SET ALARM"), W / 2, 20);

  int hideA = -1, hideB = -1;
  if (phase) {                                   // meta' del tempo le cifre spariscono
    if (uiMode == UI_SET_HOUR) { hideA = 0; hideB = 1; }
    else                       { hideA = 3; hideB = 4; }
  }
  // cifre in DejaVu, in celle di larghezza fissa
  gfx->setFont(&fonts::DejaVu72);
  gfx->setTextSize(1);
  float cell = 0;
  for (char c = '0'; c <= '9'; c++) {
    float w = gfx->textWidth(String(c));
    if (w > cell) cell = w;
  }
  float colon = gfx->textWidth(":");
  float total = 4 * cell + colon;
  float x = W / 2 - total / 2;
  gfx->setTextDatum(lgfx::middle_center);
  for (int i = 0; i < 5; i++) {
    char ch = buf[i];
    float w = (ch == ':') ? colon : cell;
    bool hidden = (i >= hideA && i <= hideB);
    if (!hidden) gfx->drawString(String(ch), (int)(x + w / 2), 84);
    x += w;
  }

  gfx->setFont(&fonts::DejaVu12);
  gfx->setTextDatum(lgfx::middle_center);
  if (uiMode == UI_SET_HOUR) {
    gfx->drawString(tr("Regola le ORE con  +  e  -", "Adjust the HOURS with  +  and  -"), W / 2, 134);
    gfx->drawString(tr("+ lungo: minuti      - lungo: esci", "+ hold: minutes      - hold: exit"), W / 2, 154);
  } else {
    gfx->drawString(tr("Regola i MINUTI con  +  e  -", "Adjust the MINUTES with  +  and  -"), W / 2, 134);
    gfx->drawString(tr("+ lungo: salva      - lungo: ore", "+ hold: save      - hold: hours"), W / 2, 154);
  }
}

void render() {
  struct tm t;
  bool synced = getLocalTime(&t, 0);
  bool wifiOk = (WiFi.status() == WL_CONNECTED);

  String timeStr = "", dateStr = "", ampm = "";
  if (synced) {
    char buf[8];
    int h = t.tm_hour;
    if (settings.h24) {
      snprintf(buf, sizeof(buf), "%02d:%02d", h, t.tm_min);
    } else {
      ampm = (h < 12) ? "AM" : "PM";
      h = h % 12;
      if (h == 0) h = 12;
      snprintf(buf, sizeof(buf), "%d:%02d", h, t.tm_min);
    }
    timeStr = buf;
    char d[32];
    if (settings.lang == LANG_IT) snprintf(d, sizeof(d), "%s %d %s", GIORNI[t.tm_wday], t.tm_mday, MESI[t.tm_mon]);
    else                          snprintf(d, sizeof(d), "%s %d %s", DAYS_EN[t.tm_wday], t.tm_mday, MONTHS_EN[t.tm_mon]);
    dateStr = d;
  }

  // lampeggio (ogni mezzo secondo) solo durante l'impostazione o la suoneria
  int phase = (uiMode != UI_NORMAL || alarmRinging) ? (int)((millis() / 500) % 2) : 0;

  String key = timeStr + "|" + dateStr + "|" + ampm + "|" + (wifiOk ? "1" : "0") + "|" + (synced ? "1" : "0") +
               "|" + (nightNow ? "N" : "D") + "|" + (settings.alOn ? "A" : "a") + "|" + String((int)uiMode) +
               "|" + String(setH) + ":" + String(setM) + "|" + (alarmRinging ? "R" : "-") + String(phase);
  if (!needRedraw && key == lastKey) return;
  lastKey = key;
  needRedraw = false;

  gfx = canvasOk ? (lgfx::LovyanGFX*)&canvas : (lgfx::LovyanGFX*)&tft;

  // colori: di notte quelli notturni; quando suona la sveglia lampeggiano a colori invertiti
  bool useNight = nightNow && !alarmRinging;
  uint32_t fgc = useNight ? settings.nightFg : settings.fg;
  uint32_t bgc = settings.bg;
  if (alarmRinging && phase) { uint32_t tmp = fgc; fgc = bgc; bgc = tmp; }
  curFg = fgc;
  uint16_t fg = c565(fgc);
  uint16_t bg = c565(bgc);
  int W = gfx->width(), H = gfx->height();

  gfx->fillScreen(bg);
  gfx->setTextColor(fg, bg);
  gfx->setTextSize(1);

  if (uiMode != UI_NORMAL) {                       // impostazione della sveglia
    drawAlarmSetScreen(phase, fg, bg);
    if (canvasOk) canvas.pushSprite(0, 0);
    return;
  }

  if (!synced) {
    gfx->setFont(&fonts::DejaVu24);
    gfx->setTextDatum(lgfx::middle_center);
    gfx->drawString(tr("Sincronizzo l'ora...", "Syncing time..."), W / 2, H / 2);
  } else {
    int f = settings.font;
    bool custom = (f >= 2 && f - 2 < NCFONTS);
    if (f == 1) {
      drawSegTime(timeStr, true);
    } else if (custom) {
      drawVlwTime(timeStr, CFONTS[f - 2]);
    } else {
      drawFontText(timeStr, &fonts::DejaVu72, baseScale(&fonts::DejaVu72, "88:88", refTimeW),
                   settings.tSize, settings.tx, settings.ty);
    }

    if (alarmRinging) {                            // al posto della data
      drawFontText(tr("SVEGLIA!", "ALARM!"), &fonts::DejaVu24, baseScale(&fonts::DejaVu24, "Mer 28 Mag 2026", refDateW),
                   settings.dSize, settings.dx, settings.dy);
    } else if (settings.showDate && !(nightNow && settings.nightHideDate)) {
      if (custom) {
        drawVlwDate(dateStr, CFONTS[f - 2]);
      } else {
        drawFontText(dateStr, &fonts::DejaVu24, baseScale(&fonts::DejaVu24, "Mer 28 Mag 2026", refDateW),
                     settings.dSize, settings.dx, settings.dy);
      }
    }
    if (ampm.length()) {
      gfx->setFont(&fonts::DejaVu18);
      gfx->setTextSize(1);
      gfx->setTextColor(fg, bg);
      gfx->setTextDatum(lgfx::top_left);
      gfx->drawString(ampm, 8, 8);
    }
  }
  if (settings.alOn) {                                     // icona: sveglia attiva
    int bx = constrain(W * settings.alIconX / 100 - 11, 0, W - 22);
    int by = constrain(H * settings.alIconY / 100 - 11, 0, H - 22);
    drawBell(bx, by, fg);

    // ora impostata, di fianco all'icona (nello stesso formato dell'orologio)
    char ab[12];
    if (settings.h24) {
      snprintf(ab, sizeof(ab), "%02d:%02d", settings.alH, settings.alM);
    } else {
      int h12 = settings.alH % 12;
      if (h12 == 0) h12 = 12;
      snprintf(ab, sizeof(ab), "%d:%02d %s", h12, settings.alM, settings.alH < 12 ? "AM" : "PM");
    }
    // grandezza: 100% = cifre alte 13 px; si sceglie il DejaVu piu' vicino e si scala di poco
    const lgfx::IFont* afont[7] = { &fonts::DejaVu9, &fonts::DejaVu12, &fonts::DejaVu18, &fonts::DejaVu24,
                                    &fonts::DejaVu40, &fonts::DejaVu56, &fonts::DejaVu72 };
    const int ah[7] = { 7, 9, 13, 18, 30, 43, 54 };        // altezza delle cifre di ciascun font
    float hpx = 13.0f * settings.alTimeSize / 100.0f;      // altezza desiderata delle cifre
    int k = 0;
    for (int i = 0; i < 7; i++) if (ah[i] <= hpx * 1.08f) k = i;
    gfx->setFont(afont[k]);
    gfx->setTextSize(hpx / ah[k]);
    gfx->setTextColor(fg, bg);
    int atw = gfx->textWidth(ab);
    int atx = bx + 22 + 6;                       // a destra dell'icona
    if (atx + atw > W) atx = bx - 6 - atw;       // se non c'e' spazio, a sinistra
    if (atx < 0) atx = 0;
    gfx->setTextDatum(lgfx::baseline_left);      // si allinea alla riga di base delle cifre...
    gfx->drawString(ab, atx, by + 11 + (int)(hpx / 2 + 0.5f));   // ...cosi' le cifre sono centrate sull'icona
    gfx->setTextSize(1);
  }
  if (!wifiOk) gfx->fillCircle(W - 10, 10, 5, TFT_RED);    // pallino rosso: WiFi assente
  if (canvasOk) canvas.pushSprite(0, 0);
}

// ============================================================
//  Strip LED (WS2812)
// ============================================================
void hsvToRgb(float h, float s, float v, uint8_t& r, uint8_t& g, uint8_t& b) {
  float c = v * s;
  float hh = h / 60.0f;
  float x = c * (1 - fabsf(fmodf(hh, 2.0f) - 1));
  float rr = 0, gg = 0, bb = 0;
  if (hh < 1)      { rr = c; gg = x; }
  else if (hh < 2) { rr = x; gg = c; }
  else if (hh < 3) { gg = c; bb = x; }
  else if (hh < 4) { gg = x; bb = c; }
  else if (hh < 5) { rr = x; bb = c; }
  else             { rr = c; bb = x; }
  float m = v - c;
  r = (uint8_t)((rr + m) * 255 + 0.5f);
  g = (uint8_t)((gg + m) * 255 + 0.5f);
  b = (uint8_t)((bb + m) * 255 + 0.5f);
}

// Bianco: 0 = caldo ... 50 = neutro ... 100 = freddo (valori da regolare a gusto)
void whiteRgb(int temp, uint8_t& r, uint8_t& g, uint8_t& b) {
  const int W0[3] = { 255, 120,  25 };    // caldo
  const int W1[3] = { 255, 190, 120 };    // neutro
  const int W2[3] = { 255, 255, 255 };    // freddo
  const int* a = (temp < 50) ? W0 : W1;
  const int* c = (temp < 50) ? W1 : W2;
  int t = (temp < 50) ? temp : temp - 50;                 // 0..50
  r = (uint8_t)(a[0] + (c[0] - a[0]) * t / 50);
  g = (uint8_t)(a[1] + (c[1] - a[1]) * t / 50);
  b = (uint8_t)(a[2] + (c[2] - a[2]) * t / 50);
}

void applyLed() {
  if (ledLevel <= 0.001f) {
    strip.clear();
  } else {
    uint8_t r, g, b;
    if (settings.ledMode == 0) whiteRgb(settings.ledTemp, r, g, b);
    else hsvToRgb(settings.ledHue, settings.ledSat / 100.0f, 1.0f, r, g, b);
    // luminosita' scelta x dissolvenza (al quadrato: all'occhio la salita risulta piu' regolare)
    float k = (settings.ledBri / 100.0f) * ledLevel * ledLevel;
    uint8_t rr = (uint8_t)(r * k + 0.5f), gg = (uint8_t)(g * k + 0.5f), bb = (uint8_t)(b * k + 0.5f);
    for (int i = 0; i < LED_COUNT; i++) strip.setPixelColor(i, strip.Color(rr, gg, bb));
  }
  strip.show();
}

// Dissolvenza: da chiamare di continuo nel loop. Porta il livello verso 1 (acceso) o 0 (spento).
void ledFadeTick() {
  static uint32_t last = 0;
  float target = ledOn ? 1.0f : 0.0f;
  uint32_t now = millis();
  if (ledLevel == target) { last = now; return; }
  if (now - last < 12) return;                       // ~80 aggiornamenti al secondo bastano
  uint32_t dt = now - last;
  last = now;
  if (dt > 100) dt = 100;                            // niente salti dopo una pausa
  if (settings.ledFade == 0) {
    ledLevel = target;
  } else {
    float step = (float)dt / (float)settings.ledFade;
    if (ledLevel < target) { ledLevel += step; if (ledLevel > target) ledLevel = target; }
    else                   { ledLevel -= step; if (ledLevel < target) ledLevel = target; }
  }
  applyLed();
}

// ============================================================
//  Buzzer passivo (funziona con core 2.x e 3.x)
// ============================================================
#if defined(ESP_ARDUINO_VERSION_MAJOR) && (ESP_ARDUINO_VERSION_MAJOR >= 3)
  #define BUZ_ATTACH()  ledcAttach(PIN_BUZZER, 2000, 10)
  #define BUZ_TONE(f)   ledcWriteTone(PIN_BUZZER, (f))
#else
  #define BUZ_ATTACH()  do { ledcSetup(BUZZER_CH, 2000, 10); ledcAttachPin(PIN_BUZZER, BUZZER_CH); } while (0)
  #define BUZ_TONE(f)   ledcWriteTone(BUZZER_CH, (f))
#endif

void buzzerInit()          { BUZ_ATTACH(); BUZ_TONE(0); }
void buzzerTone(int freq)  { BUZ_TONE(freq); }
void buzzerOff()           { BUZ_TONE(0); }

// beep breve di conferma (non bloccante)
void beep(int freq, int ms) {
  if (!settings.keyBeep || alarmRinging) return;
  buzzerTone(freq);
  beepUntil = millis() + ms;
}

void beepTick() {
  if (beepUntil && (int32_t)(millis() - beepUntil) >= 0) {
    beepUntil = 0;
    if (!alarmRinging) buzzerOff();
  }
}

// ============================================================
//  Sveglia
// ============================================================
void startRinging(bool test) {
  uiMode = UI_NORMAL;
  alarmRinging = true;
  ringStart = millis();
  ringMaxMs = test ? 8000 : RING_MAX_MS;
  ringIdx = 0;
  ringNoteEnd = millis();
  beepUntil = 0;
  applyDisplaySettings();              // luminosita' piena mentre suona
  needRedraw = true;
  Serial.println(test ? tr("Sveglia: prova suoneria", "Alarm: ringtone test") : tr("Sveglia: suona!", "Alarm: ringing!"));
}

void stopRinging() {
  alarmRinging = false;
  snoozeActive = false;
  buzzerOff();
  applyDisplaySettings();
  needRedraw = true;
  Serial.println(tr("Sveglia fermata", "Alarm stopped"));
}

void snoozeRinging() {
  if (settings.alSnooze == 0) { stopRinging(); return; }
  alarmRinging = false;
  buzzerOff();
  snoozeActive = true;
  snoozeAt = time(nullptr) + (time_t)settings.alSnooze * 60;
  applyDisplaySettings();
  needRedraw = true;
  Serial.println(String(tr("Sveglia: snooze di ", "Alarm: snooze for ")) + String((int)settings.alSnooze) + tr(" minuti", " minutes"));
}

// ============================================================
//  Suonerie: sequenze di note (frequenza Hz, durata ms), frequenza 0 = pausa.
//  Si ripetono finche' la sveglia suona. Le melodie sono scritte in una
//  ottava piu' bassa e vengono alzate di MELODY_MUL (2 = un'ottava sopra) perche'
//  un buzzer piccolo suona piu' forte verso i 2-3 kHz. Cambia MELODY_MUL a gusto.
// ============================================================
static const float MELODY_MUL = 2.0f;

// 1) Classica: 4 beep
const Note TONE_CLASSIC[] = {
  {2700,100},{0,100},{2700,100},{0,100},{2700,100},{0,100},{2700,100},{0,900}
};
// 2) Crescendo: note che salgono
const Note TONE_CRESCENDO[] = {
  {1400,120},{0,60},{1700,120},{0,60},{2000,120},{0,60},{2400,120},{0,60},{2700,350},{0,900}
};
// 3) Trillo: due toni alternati velocemente, come un vecchio telefono
const Note TONE_TRILLO[] = {
  {2400,60},{3000,60},{2400,60},{3000,60},{2400,60},{3000,60},{2400,60},{3000,60},{2400,60},{3000,60},
  {2400,60},{3000,60},{2400,60},{3000,60},{2400,60},{3000,60},{2400,60},{3000,60},{2400,60},{3000,60},
  {0,600}
};
// 4) Ode alla gioia (Beethoven), note in ottava 6: Mi Mi Fa Sol Sol Fa Mi Re Do Do Re Mi Mi Re Re
const Note TONE_ODE[] = {
  {1319,280},{0,20},{1319,280},{0,20},{1397,280},{0,20},{1568,280},{0,20},
  {1568,280},{0,20},{1397,280},{0,20},{1319,280},{0,20},{1175,280},{0,20},
  {1047,280},{0,20},{1047,280},{0,20},{1175,280},{0,20},{1319,280},{0,20},
  {1319,420},{0,30},{1175,130},{0,20},{1175,580},{0,20},{0,900}
};
// 5) Per Elisa (Beethoven), inizio: ottava 5-6
const Note TONE_ELISA[] = {
  {1319,150},{1245,150},{1319,150},{1245,150},{1319,150},{988,150},{1175,150},{1047,150},{880,450},{0,150},
  {523,150},{659,150},{880,150},{988,450},{0,150},
  {659,150},{831,150},{988,150},{1047,450},{0,1000}
};

#define ARRLEN(a) ((uint8_t)(sizeof(a) / sizeof((a)[0])))
const Ringtone RINGTONES[] = {
  { "Classica (4 beep)",          "Classic (4 beeps)",       TONE_CLASSIC,   ARRLEN(TONE_CLASSIC),   false },
  { "Crescendo",                  "Crescendo",               TONE_CRESCENDO, ARRLEN(TONE_CRESCENDO), false },
  { "Trillo (telefono)",          "Trill (phone)",           TONE_TRILLO,    ARRLEN(TONE_TRILLO),    false },
  { "Ode alla gioia (Beethoven)", "Ode to Joy (Beethoven)",  TONE_ODE,       ARRLEN(TONE_ODE),       true  },
  { "Per Elisa (Beethoven)",      "Fur Elise (Beethoven)",   TONE_ELISA,     ARRLEN(TONE_ELISA),     true  },
};
const int NTONES = sizeof(RINGTONES) / sizeof(RINGTONES[0]);

// suoneria: passa da una nota alla successiva senza bloccare il resto
void ringTick() {
  if (!alarmRinging) return;
  uint32_t now = millis();
  if (now - ringStart > ringMaxMs) { stopRinging(); return; }
  if ((int32_t)(now - ringNoteEnd) < 0) return;            // la nota corrente non e' finita

  const Ringtone& rt = RINGTONES[settings.alTone < NTONES ? settings.alTone : 0];
  const Note& nt = rt.notes[ringIdx];
  if (nt.f) buzzerTone(rt.melody ? (int)(nt.f * MELODY_MUL) : (int)nt.f);
  else buzzerOff();
  // niente accumulo di ritardo, ma senza perdere il tempo se il ciclo e' stato solo un po' lento
  uint32_t base = ((int32_t)(now - ringNoteEnd) > 100) ? now : ringNoteEnd;
  ringNoteEnd = base + nt.ms;
  ringIdx++;
  if (ringIdx >= rt.n) ringIdx = 0;
}

// da chiamare ogni mezzo secondo
void alarmCheck() {
  if (alarmRinging) return;
  struct tm t;
  if (!getLocalTime(&t, 0)) return;                       // ora non ancora sincronizzata
  if (snoozeActive && time(nullptr) >= snoozeAt) {
    snoozeActive = false;
    startRinging(false);
    return;
  }
  if (settings.alOn && t.tm_hour == settings.alH && t.tm_min == settings.alM) {
    long key = ((long)t.tm_year * 366 + t.tm_yday) * 1440L + t.tm_hour * 60 + t.tm_min;
    if (key != lastTriggerKey) {
      lastTriggerKey = key;
      startRinging(false);
    }
  }
}

// ============================================================
//  Tasti touch
// ============================================================
// Restituisce 0 = niente, 1 = tocco breve, 2 = tocco lungo (scatta mentre si tiene premuto)
int padUpdate(Pad& p, uint32_t thr) {
  p.raw = touchRead(p.pin);
  bool above = p.down ? (p.raw > thr - thr / 20) : (p.raw > thr);   // isteresi 5%
  uint32_t now = millis();
  if (above != p.down) {
    if (++p.cnt >= 2) {                      // conferma su 2 letture consecutive (~40 ms)
      p.cnt = 0;
      p.down = above;
      if (p.down) {
        p.t0 = now;
        p.longFired = false;
      } else {
        if (!p.longFired && now - p.t0 >= 60) return 1;   // rilascio dopo tocco breve
        return 0;
      }
    }
  } else {
    p.cnt = 0;
  }
  if (p.down && !p.longFired && now - p.t0 >= LONG_PRESS_MS) {
    p.longFired = true;
    return 2;
  }
  return 0;
}

void toggleLed() {
  ledOn = !ledOn;                          // la dissolvenza la fa ledFadeTick()
  Serial.println(ledOn ? tr("LED acceso", "LED on") : tr("LED spento", "LED off"));
}

void toggleAlarmEnabled() {
  settings.alOn = !settings.alOn;
  if (!settings.alOn) snoozeActive = false;
  saveSettings();
  Serial.println(settings.alOn ? tr("Sveglia attivata", "Alarm enabled") : tr("Sveglia disattivata", "Alarm disabled"));
  beep(settings.alOn ? 2400 : 1400, 120);
  needRedraw = true;
}

void enterSetMode() {
  setH = settings.alH;
  setM = settings.alM;
  uiMode = UI_SET_HOUR;
  Serial.println(tr("Impostazione sveglia: ore", "Alarm setup: hours"));
  beep(2000, 150);
}

void cancelSet() {
  if (uiMode == UI_NORMAL) return;
  uiMode = UI_NORMAL;
  Serial.println(tr("Impostazione sveglia annullata", "Alarm setup cancelled"));
  beep(1200, 150);
  needRedraw = true;
}

void saveAlarmFromSet() {
  settings.alH = setH;
  settings.alM = setM;
  settings.alOn = true;                    // impostare la sveglia la attiva
  snoozeActive = false;
  lastTriggerKey = -1;
  saveSettings();
  uiMode = UI_NORMAL;
  char b[8];
  snprintf(b, sizeof(b), "%02d:%02d", setH, setM);
  Serial.println(String(tr("Sveglia impostata alle ", "Alarm set for ")) + String(b));
  beep(2600, 250);
  needRedraw = true;
}

void handleButtons() {
  static uint32_t last = 0;
  if (millis() - last < 20) return;        // lettura ogni 20 ms
  last = millis();

  int ep = padUpdate(padP, settings.thPlus);
  int em = padUpdate(padM, settings.thMinus);
  if (millis() < 1500) return;             // ignora i primi istanti dopo l'accensione

  if (!ep && !em) {
    if (uiMode != UI_NORMAL && millis() - uiLastAct > SET_TIMEOUT_MS) cancelSet();
    return;
  }
  uiLastAct = millis();

  if (alarmRinging) {                      // sveglia in corso: "+" snooze, "-" ferma
    if (ep == 1) snoozeRinging();
    else if (em == 1 || ep == 2 || em == 2) stopRinging();
    return;
  }

  if (uiMode == UI_NORMAL) {
    if (ep == 1) toggleLed();
    if (em == 1) toggleAlarmEnabled();
    if (em == 2) enterSetMode();
  } else if (uiMode == UI_SET_HOUR) {
    if (ep == 1) { setH = (setH + 1) % 24;  beep(1800, 30); }
    if (em == 1) { setH = (setH + 23) % 24; beep(1500, 30); }
    if (ep == 2) { uiMode = UI_SET_MIN; Serial.println(tr("Impostazione sveglia: minuti", "Alarm setup: minutes")); beep(2000, 150); }
    if (em == 2) cancelSet();
  } else {                                 // minuti
    if (ep == 1) { setM = (setM + 1) % 60;  beep(1800, 30); }
    if (em == 1) { setM = (setM + 59) % 60; beep(1500, 30); }
    if (ep == 2) saveAlarmFromSet();
    if (em == 2) { uiMode = UI_SET_HOUR; Serial.println(tr("Impostazione sveglia: ore", "Alarm setup: hours")); beep(2000, 150); }
  }
  needRedraw = true;
}

// ============================================================
//  Pagine web: "Orologio" (/) e "LED" (/led)
// ============================================================
WebServer server(80);

String slider(const char* name, const char* label, int mn, int mx, int val, const char* suf, int step = 1) {
  String h = "<label>";
  h += label;
  h += ": <b>";
  h += String(val);
  h += suf;
  h += "</b></label><input type='range' name='";
  h += name;
  h += "' min='" + String(mn) + "' max='" + String(mx) + "' step='" + String(step) + "' value='" + String(val);
  h += "' data-s='";
  h += suf;
  h += "' oninput='u(this)'>";
  return h;
}

int argInt(const char* name, int cur, int lo, int hi) {
  if (!server.hasArg(name)) return cur;
  return constrain(server.arg(name).toInt(), lo, hi);
}

// Intestazione comune: stile, titolo e collegamenti tra le due pagine
String pageHead(const char* title, int active, bool saved) {
  String h;
  h.reserve(6000);
  h += "<!DOCTYPE html><html lang=\"";
  h += tr("it", "en");
  h += "\"><head><meta charset=\"utf-8\">\n";
  h += R"HTML(<meta name="viewport" content="width=device-width,initial-scale=1">
<title>Clock</title>
<style>
body{font-family:system-ui,-apple-system,Segoe UI,Roboto,sans-serif;background:#111;color:#eee;margin:0;padding:16px}
.card{max-width:420px;margin:auto;background:#1c1c1e;border-radius:14px;padding:20px}
h1{margin:0 0 8px;font-size:22px}
h2{margin:26px 0 0;font-size:16px;color:#0a84ff;border-top:1px solid #333;padding-top:16px}
label{display:block;margin:16px 0 6px;font-size:14px;color:#aaa}
input[type=range],select,input[type=time],input[type=number]{width:100%}
select,input[type=time],input[type=number]{box-sizing:border-box;background:#2a2a2d;color:#eee;border:1px solid #444;border-radius:8px;padding:10px;font-size:15px}
input[type=color]{width:100%;height:44px;background:#2a2a2d;border:1px solid #444;border-radius:8px;padding:2px}
.row{display:flex;align-items:center;gap:10px;margin-top:16px}
.row label{margin:0;color:#eee;font-size:15px}
input[type=checkbox],input[type=radio]{width:20px;height:20px}
button{width:100%;margin-top:14px;padding:13px;border:0;border-radius:10px;background:#0a84ff;color:#fff;font-size:16px}
.ok{background:#1f6b3a;padding:8px 12px;border-radius:8px;margin:10px 0}
.small{color:#777;font-size:12px;margin-top:18px}
.nav{display:flex;gap:8px;margin:0 0 14px}
.nav a{flex:1;text-align:center;padding:10px;border-radius:10px;background:#2a2a2d;color:#aaa;text-decoration:none;font-size:15px}
.nav a.on{background:#0a84ff;color:#fff}
.hue{background:linear-gradient(90deg,#f00,#ff0,#0f0,#0ff,#00f,#f0f,#f00);height:10px;border-radius:5px;margin-bottom:-6px}
.tmp{background:linear-gradient(90deg,#ff7a19,#ffbe78,#fff);height:10px;border-radius:5px;margin-bottom:-6px}
.sws{display:flex;gap:10px;flex-wrap:wrap;margin-top:12px}
.sw{width:38px;height:38px;border-radius:50%;border:2px solid #444;cursor:pointer}
</style></head><body><div class="card">
<div class="nav"><a href="/")HTML";
  if (active == 0) h += " class='on'";
  h += ">";
  h += tr("Orologio", "Clock");
  h += "</a><a href='/led'";
  if (active == 1) h += " class='on'";
  h += ">LED</a></div><h1>";
  h += title;
  h += "</h1>";
  if (saved) {
    h += "<div class='ok'>";
    h += tr("Impostazioni salvate", "Settings saved");
    h += "</div>";
  }
  return h;
}

// Coda comune: script per aggiornare le etichette e applicare subito le modifiche
String pageTail(const char* action) {
  String h = "<script>\nfunction u(e){e.previousElementSibling.querySelector('b').textContent=e.value+(e.dataset.s||'');}\n";
  h += "var f=document.getElementById('f'),t=null;\n";
  h += "function live(){var d=new URLSearchParams(new FormData(f));d.append('live','1');fetch('";
  h += action;
  h += "',{method:'POST',body:d});}\n";
  h += "f.addEventListener('input',function(){clearTimeout(t);t=setTimeout(live,250);});\n";
  h += "f.addEventListener('change',live);\n</script>";
  return h;
}

// ---------------- Pagina Orologio ----------------
String buildClockPage(bool saved) {
  String h = pageHead(tr("Orologio", "Clock"), 0, saved);
  h += "<div class='small' style='margin:0'>";
  h += tr("Le modifiche si vedono subito sullo schermo. Premi Salva per mantenerle.",
          "Changes show up on the screen right away. Press Save to keep them.");
  h += "</div>";
  h += "<form id='f' method='POST' action='/save'>";

  // ---- Lingua ----
  h += "<label>Language / Lingua</label><select name='lang'>";
  h += "<option value='0'";
  if (settings.lang == LANG_EN) h += " selected";
  h += ">English</option><option value='1'";
  if (settings.lang == LANG_IT) h += " selected";
  h += ">Italiano</option></select>";

  // ---- Orario ----
  h += "<h2>";
  h += tr("Orario", "Time");
  h += "</h2><label>Font</label><select name='font'>";
  for (int i = 0; i < NFONTS; i++) {
    h += "<option value='" + String(i) + "'";
    if (i == settings.font) h += " selected";
    h += ">";
    h += fontName(i);
    h += "</option>";
  }
  h += "</select>";
  h += slider("ts", tr("Grandezza", "Size"), 30, 200, settings.tSize, "%");
  h += slider("tx", tr("Posizione orizzontale", "Horizontal position"), 0, 100, settings.tx, "%");
  h += slider("ty", tr("Posizione verticale", "Vertical position"), 0, 100, settings.ty, "%");
  h += "<div class='row'><input type='checkbox' id='h24' name='h24' value='1'";
  if (settings.h24) h += " checked";
  h += "><label for='h24'>";
  h += tr("Formato 24 ore", "24-hour format");
  h += "</label></div>";

  // ---- Data ----
  h += "<h2>";
  h += tr("Data", "Date");
  h += "</h2><div class='row'><input type='checkbox' id='dt' name='date' value='1'";
  if (settings.showDate) h += " checked";
  h += "><label for='dt'>";
  h += tr("Mostra la data", "Show the date");
  h += "</label></div>";
  h += slider("ds", tr("Grandezza", "Size"), 30, 200, settings.dSize, "%");
  h += slider("dx", tr("Posizione orizzontale", "Horizontal position"), 0, 100, settings.dx, "%");
  h += slider("dy", tr("Posizione verticale", "Vertical position"), 0, 100, settings.dy, "%");

  // ---- Aspetto ----
  h += "<h2>";
  h += tr("Aspetto", "Appearance");
  h += "</h2>";
  h += slider("bri", tr("Luminosit&agrave;", "Brightness"), 1, 100, settings.bri, "%");
  h += "<label>";
  h += tr("Colore del testo", "Text color");
  h += "</label><input type='color' name='fg' value='" + hexColor(settings.fg) + "'>";
  h += "<label>";
  h += tr("Colore dello sfondo", "Background color");
  h += "</label><input type='color' name='bg' value='" + hexColor(settings.bg) + "'>";
  h += "<label>";
  h += tr("Fuso orario", "Time zone");
  h += "</label><select name='tz'>";
  for (int i = 0; i < NTZ; i++) {
    h += "<option value='" + String(i) + "'";
    if (i == settings.tz) h += " selected";
    h += ">";
    h += tr(TZS[i].it, TZS[i].en);
    h += "</option>";
  }
  h += "</select>";
  h += "<div class='row'><input type='checkbox' id='fl' name='flip' value='1'";
  if (settings.flip) h += " checked";
  h += "><label for='fl'>";
  h += tr("Schermo capovolto (180&deg;)", "Screen upside down (180&deg;)");
  h += "</label></div>";

  // ---- Modalita' notte ----
  h += "<h2>";
  h += tr("Modalit&agrave; notte", "Night mode");
  h += "</h2><div class='row'><input type='checkbox' id='non' name='non' value='1'";
  if (settings.nightOn) h += " checked";
  h += "><label for='non'>";
  h += tr("Attiva automaticamente", "Turn on automatically");
  h += "</label></div>";
  h += "<label>";
  h += tr("Dalle", "From");
  h += "</label><input type='time' name='ns' value='" + fmtTime(settings.nightStart) + "'>";
  h += "<label>";
  h += tr("Alle", "To");
  h += "</label><input type='time' name='ne' value='" + fmtTime(settings.nightEnd) + "'>";
  h += slider("nbri", tr("Luminosit&agrave; di notte", "Night brightness"), 1, 100, settings.nightBri, "%");
  h += "<label>";
  h += tr("Colore del testo di notte", "Night text color");
  h += "</label><input type='color' name='nfg' value='" + hexColor(settings.nightFg) + "'>";
  h += "<div class='row'><input type='checkbox' id='nhd' name='nhd' value='1'";
  if (settings.nightHideDate) h += " checked";
  h += "><label for='nhd'>";
  h += tr("Nascondi la data di notte", "Hide the date at night");
  h += "</label></div>";

  // ---- Sveglia ----
  h += "<h2>";
  h += tr("Sveglia", "Alarm");
  h += "</h2><div class='row'><input type='checkbox' id='al' name='al' value='1'";
  if (settings.alOn) h += " checked";
  h += "><label for='al'>";
  h += tr("Sveglia attiva", "Alarm on");
  h += "</label></div>";
  h += "<label>";
  h += tr("Ora della sveglia", "Alarm time");
  h += "</label><input type='time' name='at' value='" + fmtTime(settings.alH * 60 + settings.alM) + "'>";
  h += "<label>";
  h += tr("Suoneria", "Ringtone");
  h += "</label><select name='atone'>";
  for (int i = 0; i < NTONES; i++) {
    h += "<option value='" + String(i) + "'";
    if (i == settings.alTone) h += " selected";
    h += ">";
    h += tr(RINGTONES[i].nameIt, RINGTONES[i].nameEn);
    h += "</option>";
  }
  h += "</select>";
  h += slider("asn", tr("Snooze (0 = disattivato)", "Snooze (0 = off)"), 0, 30, settings.alSnooze, " min");
  h += slider("aix", tr("Icona sveglia: posizione orizzontale", "Alarm icon: horizontal position"), 0, 100, settings.alIconX, "%");
  h += slider("aiy", tr("Icona sveglia: posizione verticale", "Alarm icon: vertical position"), 0, 100, settings.alIconY, "%");
  h += slider("ats", tr("Grandezza dell'ora accanto all'icona", "Size of the time next to the icon"), 50, 400, settings.alTimeSize, "%");
  h += "<div class='row'><input type='checkbox' id='kb' name='kb' value='1'";
  if (settings.keyBeep) h += " checked";
  h += "><label for='kb'>";
  h += tr("Beep alla pressione dei tasti", "Beep when pressing the buttons");
  h += "</label></div>";

  // ---- Tasti touch ----
  h += "<h2>";
  h += tr("Tasti touch", "Touch buttons");
  h += "</h2>";
  h += "<div class='small' style='margin-top:8px'>";
  h += tr("Valore letto adesso (sale quando si tocca): ", "Current reading (rises when touched): ");
  h += "<b>+</b> <span id='tp'>-</span> &nbsp; <b>&minus;</b> <span id='tm'>-</span><br>";
  h += tr("Imposta la soglia a met&agrave; tra il valore a riposo e quello al tocco.",
          "Set the threshold halfway between the idle value and the touched value.");
  h += "</div>";
  h += "<label>";
  h += tr("Soglia tasto + (pin ", "Threshold of the + button (pin ");
  h += String(PIN_TOUCH_PLUS);
  h += ")";
  h += "</label><input type='number' name='thp' min='0' max='200000' step='100' value='" + String((unsigned)settings.thPlus) + "'>";
  h += "<label>";
  h += tr("Soglia tasto &minus; (pin ", "Threshold of the &minus; button (pin ");
  h += String(PIN_TOUCH_MINUS);
  h += ")";
  h += "</label><input type='number' name='thm' min='0' max='200000' step='100' value='" + String((unsigned)settings.thMinus) + "'>";

  h += "<button type='submit'>";
  h += tr("Salva", "Save");
  h += "</button></form>";

  h += "<form method='POST' action='/alarm-test'><button type='submit' style='background:#3a3a3c'>";
  h += tr("Prova la suoneria (8 secondi)", "Test the ringtone (8 seconds)");
  h += "</button></form>";
  h += "<form method='POST' action='/night-test'><button type='submit' style='background:#3a3a3c'>";
  h += tr("Prova modalit&agrave; notte (30 secondi)", "Test night mode (30 seconds)");
  h += "</button></form>";
  h += "<form method='POST' action='/layout-reset' onsubmit=\"return confirm('";
  h += tr("Ripristinare font, grandezze e posizioni predefiniti?", "Reset fonts, sizes and positions to the defaults?");
  h += "')\"><button type='submit' style='background:#3a3a3c'>";
  h += tr("Ripristina font e posizioni", "Reset fonts and positions");
  h += "</button></form>";
  h += "<form method='POST' action='/wifi' onsubmit=\"return confirm('";
  h += tr("Riavviare in modalit&agrave; configurazione WiFi?", "Restart in WiFi setup mode?");
  h += "')\"><button type='submit' style='background:#3a3a3c'>";
  h += tr("Cambia rete WiFi", "Change WiFi network");
  h += "</button></form>";
  h += "<div class='small'>IP: " + WiFi.localIP().toString() + "</div></div>";

  h += pageTail("/save");
  h += "<script>var PR=' (";
  h += tr("premuto", "pressed");
  h += ")';\n";
  h += R"HTML(setInterval(function(){fetch('/touch').then(function(r){return r.json();}).then(function(d){
document.getElementById('tp').textContent=d.p+(d.dp?PR:'');
document.getElementById('tm').textContent=d.m+(d.dm?PR:'');}).catch(function(){});},700);
</script></body></html>)HTML";
  return h;
}

// ---------------- Pagina LED ----------------
String buildLedPage(bool saved) {
  String h = pageHead("LED", 1, saved);
  h += "<div class='small' style='margin:0'>";
  h += tr("Le modifiche si vedono subito sulla strip. Premi Salva per ricordare modo, colore e luminosit&agrave;; "
          "all'accensione della scheda la strip parte sempre spenta.",
          "Changes show up on the strip right away. Press Save to remember mode, color and brightness; "
          "the strip always starts off when the board is powered on.");
  h += "</div>";
  h += "<form id='f' method='POST' action='/led-save'>";

  h += "<div class='row'><input type='checkbox' id='on' name='on' value='1'";
  if (ledOn) h += " checked";
  h += "><label for='on'>";
  h += tr("Strip accesa", "Strip on");
  h += "</label></div>";

  h += "<h2>";
  h += tr("Modo", "Mode");
  h += "</h2><div class='row'><input type='radio' id='m0' name='mode' value='0'";
  if (settings.ledMode == 0) h += " checked";
  h += "><label for='m0'>";
  h += tr("Bianco", "White");
  h += "</label><input type='radio' id='m1' name='mode' value='1'";
  if (settings.ledMode == 1) h += " checked";
  h += "><label for='m1'>";
  h += tr("Colore", "Color");
  h += "</label></div>";

  h += "<h2>";
  h += tr("Bianco", "White");
  h += "</h2><div class='tmp' style='margin-top:18px'></div>";
  h += slider("lt", tr("Temperatura (caldo &rarr; freddo)", "Temperature (warm &rarr; cool)"), 0, 100, settings.ledTemp, "");

  h += "<h2>";
  h += tr("Colore", "Color");
  h += "</h2><div class='sws'>";
  const int SW_HUE[9] = { 0, 25, 55, 120, 180, 220, 275, 320, 0 };
  const int SW_SAT[9] = { 100, 100, 100, 100, 100, 100, 100, 100, 0 };
  for (int i = 0; i < 9; i++) {
    h += "<span class='sw' onclick='sw(" + String(SW_HUE[i]) + "," + String(SW_SAT[i]) + ")' style='background:hsl(" +
         String(SW_HUE[i]) + "," + String(SW_SAT[i]) + "%," + String(SW_SAT[i] ? 50 : 100) + "%)'></span>";
  }
  h += "</div><div class='hue' style='margin-top:18px'></div>";
  h += slider("lh", tr("Tonalit&agrave;", "Hue"), 0, 359, settings.ledHue, "");
  h += slider("ls", tr("Saturazione", "Saturation"), 0, 100, settings.ledSat, "%");

  h += "<h2>";
  h += tr("Luminosit&agrave;", "Brightness");
  h += "</h2>";
  h += slider("lb", tr("Luminosit&agrave;", "Brightness"), 1, 100, settings.ledBri, "%");
  h += slider("lf", tr("Dissolvenza di accensione/spegnimento (0 = istantanea)", "Fade on/off time (0 = instant)"), 0, 3000, settings.ledFade, " ms", 100);

  h += "<button type='submit'>";
  h += tr("Salva", "Save");
  h += "</button></form>";
  h += "<div class='small'>IP: " + WiFi.localIP().toString() + "</div></div>";

  h += pageTail("/led-save");
  h += R"HTML(<script>
function sw(h,s){f.lh.value=h;f.ls.value=s;f.mode.value='1';u(f.lh);u(f.ls);f.on.checked=true;live();}
</script></body></html>)HTML";
  return h;
}

// ---------------- Gestori ----------------
void handleRoot()    { server.send(200, "text/html; charset=utf-8", buildClockPage(server.hasArg("ok"))); }
void handleLedPage() { server.send(200, "text/html; charset=utf-8", buildLedPage(server.hasArg("ok"))); }

void handleTouchJson() {
  String j = "{\"p\":" + String((unsigned)padP.raw) + ",\"m\":" + String((unsigned)padM.raw) +
             ",\"dp\":" + (padP.down ? "true" : "false") + ",\"dm\":" + (padM.down ? "true" : "false") + "}";
  server.send(200, "application/json", j);
}

void handleSave() {
  bool live = server.hasArg("live");     // anteprima: si applica ma non si salva
  uint8_t oldTz = settings.tz;

  settings.lang     = argInt("lang", settings.lang, 0, 1);
  settings.bri      = argInt("bri", settings.bri, 1, 100);
  settings.fg       = parseHex(server.arg("fg"), settings.fg);
  settings.bg       = parseHex(server.arg("bg"), settings.bg);
  settings.h24      = server.hasArg("h24");
  settings.showDate = server.hasArg("date");
  settings.flip     = server.hasArg("flip");
  settings.tz       = argInt("tz", settings.tz, 0, NTZ - 1);
  settings.font     = argInt("font", settings.font, 0, NFONTS - 1);
  settings.tSize    = argInt("ts", settings.tSize, 30, 200);
  settings.tx       = argInt("tx", settings.tx, 0, 100);
  settings.ty       = argInt("ty", settings.ty, 0, 100);
  settings.dSize    = argInt("ds", settings.dSize, 30, 200);
  settings.dx       = argInt("dx", settings.dx, 0, 100);
  settings.dy       = argInt("dy", settings.dy, 0, 100);

  settings.nightOn       = server.hasArg("non");
  if (server.hasArg("ns")) settings.nightStart = parseTime(server.arg("ns"), settings.nightStart);
  if (server.hasArg("ne")) settings.nightEnd   = parseTime(server.arg("ne"), settings.nightEnd);
  settings.nightBri      = argInt("nbri", settings.nightBri, 1, 100);
  settings.nightFg       = parseHex(server.arg("nfg"), settings.nightFg);
  settings.nightHideDate = server.hasArg("nhd");

  // sveglia
  bool wasOn = settings.alOn;
  uint8_t oldH = settings.alH, oldM = settings.alM;
  settings.alOn = server.hasArg("al");
  if (server.hasArg("at")) {
    uint16_t m = parseTime(server.arg("at"), settings.alH * 60 + settings.alM);
    settings.alH = m / 60;
    settings.alM = m % 60;
  }
  settings.alTone   = argInt("atone", settings.alTone, 0, NTONES - 1);
  settings.alSnooze = argInt("asn", settings.alSnooze, 0, 30);
  settings.alIconX  = argInt("aix", settings.alIconX, 0, 100);
  settings.alIconY  = argInt("aiy", settings.alIconY, 0, 100);
  settings.alTimeSize = argInt("ats", settings.alTimeSize, 50, 400);
  settings.keyBeep  = server.hasArg("kb");
  if (!settings.alOn) snoozeActive = false;
  if (settings.alOn != wasOn || settings.alH != oldH || settings.alM != oldM) lastTriggerKey = -1;

  // tasti touch
  settings.thPlus  = (uint32_t)argInt("thp", settings.thPlus, 0, 200000);
  settings.thMinus = (uint32_t)argInt("thm", settings.thMinus, 0, 200000);

  if (!live) saveSettings();
  if (settings.tz != oldTz) applyTimezone();
  updateNight(true);     // ricalcola giorno/notte, applica luminosita' e ridisegna

  if (live) {
    server.send(204);
  } else {
    server.sendHeader("Location", "/?ok=1");
    server.send(303);
  }
}

void handleLedSave() {
  bool live = server.hasArg("live");
  ledOn              = server.hasArg("on");
  settings.ledMode   = argInt("mode", settings.ledMode, 0, 1);
  settings.ledTemp   = argInt("lt", settings.ledTemp, 0, 100);
  settings.ledHue    = argInt("lh", settings.ledHue, 0, 359);
  settings.ledSat    = argInt("ls", settings.ledSat, 0, 100);
  settings.ledBri    = argInt("lb", settings.ledBri, 1, 100);
  settings.ledFade   = argInt("lf", settings.ledFade, 0, 3000);
  if (!live) saveSettings();
  applyLed();                              // colore/luminosita' subito; accensione e spegnimento con dissolvenza
  if (live) {
    server.send(204);
  } else {
    server.sendHeader("Location", "/led?ok=1");
    server.send(303);
  }
}

void handleLayoutReset() {
  settings.font = DEF_FONT;
  settings.tSize = DEF_TS; settings.tx = DEF_TX; settings.ty = DEF_TY;
  settings.dSize = DEF_DS; settings.dx = DEF_DX; settings.dy = DEF_DY;
  saveSettings();
  needRedraw = true;
  server.sendHeader("Location", "/?ok=1");
  server.send(303);
}

void handleNightTest() {
  nightTestUntil = millis() + 30000;     // 30 secondi di prova
  updateNight(true);
  server.sendHeader("Location", "/");
  server.send(303);
}

void handleAlarmTest() {
  startRinging(true);                    // 8 secondi di suoneria
  server.sendHeader("Location", "/");
  server.send(303);
}

// ============================================================
//  WiFi
// ============================================================
WiFiManager wm;

// Al prossimo avvio apre la rete "Orologio-Setup" per scegliere un'altra rete.
// Le credenziali attuali restano salvate: se non fai nulla entro 5 minuti
// l'orologio si riavvia e torna alla rete di prima.
void requestPortalAndRestart() {
  prefs.begin("clock", false);
  prefs.putBool("portal", true);
  prefs.end();
  showMsg(tr("Riavvio in modalita'", "Restarting in"), tr("configurazione WiFi...", "WiFi setup mode..."));
  delay(800);
  ESP.restart();
}

void handleWifi() {
  String page = "<!DOCTYPE html><html lang='";
  page += tr("it", "en");
  page += "'><head><meta charset='utf-8'>"
          "<meta name='viewport' content='width=device-width,initial-scale=1'>"
          "<style>body{font-family:system-ui,sans-serif;background:#111;color:#eee;padding:20px}</style></head><body><h2>";
  page += tr("Configurazione WiFi", "WiFi setup");
  page += "</h2><p>";
  page += tr("L'orologio si sta riavviando. Collegati alla rete WiFi <b>", "The clock is restarting. Connect to the WiFi network <b>");
  page += apName();
  page += "</b> ";
  page += tr("e apri <b>192.168.4.1</b> per scegliere la nuova rete.", "and open <b>192.168.4.1</b> to choose the new network.");
  page += "</p><p>";
  page += tr("Se non fai nulla per 5 minuti torna alla rete di prima.", "If you do nothing for 5 minutes it goes back to the previous network.");
  page += "</p></body></html>";
  server.send(200, "text/html; charset=utf-8", page);
  delay(800);
  requestPortalAndRestart();
}

// ============================================================
//  setup / loop
// ============================================================
void setup() {
  Serial.begin(115200);
  pinMode(PIN_BOOT, INPUT_PULLUP);

  loadSettings();

  strip.begin();                         // strip LED: parte sempre spenta
  strip.clear();
  strip.show();
  buzzerInit();
  padP.pin = PIN_TOUCH_PLUS;
  padM.pin = PIN_TOUCH_MINUS;
  {
    uint32_t a = touchRead(PIN_TOUCH_PLUS), b = touchRead(PIN_TOUCH_MINUS);
    Serial.println(String(tr("Touch a riposo: + = ", "Touch idle: + = ")) + String((unsigned)a) + ", - = " + String((unsigned)b));
    if (a == 0 && b == 0) Serial.println(tr("ATTENZIONE: touchRead = 0. Usa il core ESP32 2.0.17 o 3.3.x (non la 4.0.0).", "WARNING: touchRead = 0. Use ESP32 core 2.0.17 or 3.3.x (not 4.0.0)."));
  }

  tft.init();
  applyDisplaySettings();
  canvasOk = initCanvas();
  Serial.println(canvasOk ? tr("Doppio buffer: OK", "Double buffer: OK") : tr("Doppio buffer non disponibile (possibile sfarfallio)", "Double buffer not available (possible flicker)"));
  initRefs();
  showMsg(tr("Avvio...", "Starting..."));

  WiFi.mode(WIFI_STA);
  wm.setHostname(hostName());
  wm.setConfigPortalTimeout(300);
  wm.setAPCallback([](WiFiManager*) {
    showMsg(tr("Collegati al WiFi:", "Connect to WiFi:"), apName(), tr("poi apri 192.168.4.1", "then open 192.168.4.1"));
  });

  // Richiesta di cambio rete (dalla pagina web o dal pulsante BOOT)?
  prefs.begin("clock", false);
  bool forcePortal = prefs.getBool("portal", false);
  if (forcePortal) prefs.putBool("portal", false);   // vale una sola volta
  prefs.end();

  String savedSsid = wm.getWiFiSSID();
  if (forcePortal) showMsg(tr("Configurazione WiFi...", "WiFi setup..."));
  else if (savedSsid.length()) showMsg(tr("Connessione a:", "Connecting to:"), savedSsid);
  else showMsg(tr("Nessuna rete salvata", "No saved network"), String(tr("apro ", "opening ")) + apName() + "...");
  Serial.println(String(tr("Rete salvata: '", "Saved network: '")) + savedSsid + "'");

  bool connected = forcePortal ? wm.startConfigPortal(apName()) : wm.autoConnect(apName());
  if (!connected) {
    showMsg(tr("WiFi non connesso", "WiFi not connected"), tr("Riavvio tra 5 s...", "Restarting in 5 s..."));
    delay(5000);
    ESP.restart();
  }

  String ip = WiFi.localIP().toString();
  Serial.println(String(tr("Connesso, IP: ", "Connected, IP: ")) + ip);
  showMsg(tr("Connesso!", "Connected!"), String(tr("Impostazioni: ", "Settings: ")) + ip, String(hostName()) + ".local");

  if (MDNS.begin(hostName())) MDNS.addService("http", "tcp", 80);
  server.on("/", HTTP_GET, handleRoot);
  server.on("/save", HTTP_POST, handleSave);
  server.on("/led", HTTP_GET, handleLedPage);
  server.on("/led-save", HTTP_POST, handleLedSave);
  server.on("/touch", HTTP_GET, handleTouchJson);
  server.on("/alarm-test", HTTP_POST, handleAlarmTest);
  server.on("/layout-reset", HTTP_POST, handleLayoutReset);
  server.on("/wifi", HTTP_POST, handleWifi);
  server.on("/night-test", HTTP_POST, handleNightTest);
  server.begin();

  applyTimezone();
  delay(3500);
  needRedraw = true;
}

void loop() {
  server.handleClient();

  // BOOT premuto 3 secondi = apre la configurazione WiFi
  static bool btnDown = false;
  static uint32_t btnT = 0;
  if (digitalRead(PIN_BOOT) == LOW) {
    if (!btnDown) { btnDown = true; btnT = millis(); }
    else if (millis() - btnT > 3000) requestPortalAndRestart();
  } else {
    btnDown = false;
  }

  // WiFi assente da troppo tempo: riavvia (se la rete salvata non c'e' piu'
  // si apre il portale "Orologio-Setup" per sceglierne un'altra)
  static uint32_t wifiLostSince = 0;
  if (WiFi.status() == WL_CONNECTED) {
    wifiLostSince = 0;
  } else {
    if (wifiLostSince == 0) wifiLostSince = millis();
    else if (millis() - wifiLostSince > WIFI_LOST_RESTART_MS) ESP.restart();
  }

  handleButtons();       // tasti touch (ogni 20 ms)
  ledFadeTick();         // dissolvenza della strip LED
  ringTick();            // suoneria della sveglia
  beepTick();            // fine dei beep di conferma

  static uint32_t lastSlow = 0;
  if (millis() - lastSlow >= 500) {
    lastSlow = millis();
    updateNight(false);
    alarmCheck();
  }

  static uint32_t lastRender = 0;
  if (needRedraw || millis() - lastRender >= 100) {
    lastRender = millis();
    render();
  }
}
