// =============================================================================
// Bus.h — il controller SSD1677 a SPI diretta: scrittura, lettura dei registri
// sul pin dati, init di fabbrica, refresh cronometrati e guardie.
//
// Nessuna dipendenza dal driver della libreria: comandi e sequenze vengono dal
// datasheet SSD1677 Rev 1.0 e dall'init di fabbrica della 9.7" ricostruito da
// OpenEPaperLink (docs/openepaperlink/oepl_display_driver_unissd.c).
//
// LETTURA. Sul connettore della Waveshare V3 non c'è una linea SDO, ma il
// datasheet (Table 6-1 nota 2, Figure 6-2) dice che SDI e SDO sono lo stesso
// pin SDA, bidirezionale: dopo il comando, con D/C alto, il controller fa
// uscire i bit sul fronte di discesa di SCL, a non più di 2,5 MHz. Si legge
// quindi da GPIO14 (MOSI) messo in ingresso, con SCK in bit-bang, come fanno
// LUT-playground e OpenEPaperLink. GPIO12, il MISO dichiarato a GxEPD2, è un
// pin fittizio: resta come controllo.
//
// GUARDIE.
//   - I comandi che programmano l'OTP non partono mai (0x2A, 0x30, 0x36, 0x38, 0x39).
//   - Fra l'upload di una waveform (0x32) e il suo refresh non passa nessun load
//     di LUT o temperatura nè uno SWRESET: altrimenti girerebbe la fabbrica al
//     posto della waveform provata. runFromRegister() rifiuta in quel caso.
//   - Dopo ogni refresh dal registro il chiamante spegne l'analogico.
//
// Hardware: Waveshare E-Paper ESP32 Driver Board V3 (CS 15, DC 27, RST 26,
// BUSY 25, SCK 13, MOSI 14). Il remap di SCK e MOSI rispetto all'HSPI di
// default è obbligatorio su questa board.
//
// Author: Mattia Alesi
// =============================================================================

#ifndef PARTIAL_REFRESH_BUS_H
#define PARTIAL_REFRESH_BUS_H

#include <Arduino.h>
#include <SPI.h>
#include "Log.h"
#include "Waveform.h"

static const int PIN_CS   = 15;
static const int PIN_DC   = 27;
static const int PIN_RST  = 26;
static const int PIN_BUSY = 25;
static const int PIN_SCK  = 13;
static const int PIN_MISO = 12;   // fittizio: il connettore non porta SDO
static const int PIN_MOSI = 14;   // SDA del controller, bidirezionale
static const int BUSY_ACTIVE = HIGH;

static const uint16_t SRC  = 960;            // source, asse X della RAM
static const uint16_t GATE = 672;            // gate, asse Y della RAM
static const uint16_t ROW_BYTES = SRC / 8;   // 120

SPIClass hspi(HSPI);
static SPISettings spiSettings(10000000, MSBFIRST, SPI_MODE0);

/** Clock e analog accesi dopo l'ultima sequenza di 0x22. */
static bool analogOn = false;
/** Nel registro della LUT c'è una waveform scritta dall'MCU e non ancora sovrascritta. */
static bool registerLutValid = false;
/** Un comando vietato è stato chiesto: la sessione non manda più niente al pannello. */
static bool busHalted = false;

// ---------------------------------------------------------------------------
// Scrittura.
// ---------------------------------------------------------------------------

static bool commandForbidden(uint8_t c)
{
  return c == 0x2A || c == 0x30 || c == 0x36 || c == 0x38 || c == 0x39;
}

static void writeCommand(uint8_t c)
{
  if (busHalted) return;
  if (commandForbidden(c))
  {
    logLine("RIFIUTATO il comando 0x%02X: programma l'OTP. Sessione ferma.", c);
    busHalted = true;
    return;
  }
  if (c == 0x12) registerLutValid = false;   // SWRESET rimette la LUT dell'OTP
  hspi.beginTransaction(spiSettings);
  digitalWrite(PIN_DC, LOW);
  digitalWrite(PIN_CS, LOW);
  hspi.transfer(c);
  digitalWrite(PIN_CS, HIGH);
  digitalWrite(PIN_DC, HIGH);
  hspi.endTransaction();
}

static void writeData(uint8_t d)
{
  if (busHalted) return;
  hspi.beginTransaction(spiSettings);
  digitalWrite(PIN_CS, LOW);
  hspi.transfer(d);
  digitalWrite(PIN_CS, HIGH);
  hspi.endTransaction();
}

static void writeDataBytes(const uint8_t* d, uint16_t n)
{
  if (busHalted) return;
  digitalWrite(PIN_DC, HIGH);
  hspi.beginTransaction(spiSettings);
  digitalWrite(PIN_CS, LOW);
  hspi.writeBytes(d, n);
  digitalWrite(PIN_CS, HIGH);
  hspi.endTransaction();
}

// ---------------------------------------------------------------------------
// BUSY e sequenze di 0x22.
// ---------------------------------------------------------------------------

/** Attende la discesa del BUSY. Ritorna i ms, -1 al timeout. */
static int32_t waitBusy(uint32_t timeoutMs)
{
  const uint32_t t0 = millis();
  while (digitalRead(PIN_BUSY) == BUSY_ACTIVE)
  {
    if ((millis() - t0) > timeoutMs) return -1;
    delay(1);
  }
  return (int32_t)(millis() - t0);
}

/**
 * Manda 0x22 = seq e 0x20, poi misura il BUSY. Il bit 4 (load LUT) invalida la
 * waveform del registro; i bit 1 e 0 spengono l'analogico alla fine.
 * Ritorna i ms dalla master activation alla discesa, -1 se il BUSY non sale o
 * va in timeout.
 */
static int32_t runSequence(uint8_t seq, uint32_t timeoutMs)
{
  if (busHalted) return -1;
  if (seq & 0x10) registerLutValid = false;
  waitBusy(5000);
  writeCommand(0x22);
  writeData(seq);
  writeCommand(0x20);
  const uint32_t t0 = millis();
  while (digitalRead(PIN_BUSY) != BUSY_ACTIVE && (millis() - t0) < 200) delay(1);
  const bool rose = digitalRead(PIN_BUSY) == BUSY_ACTIVE;
  const int32_t ms = waitBusy(timeoutMs);
  if ((seq & 0x03) == 0x03) analogOn = false;
  else if (seq & 0x40) analogOn = true;
  if (ms < 0) { logLine("TIMEOUT di 0x22 = 0x%02X dopo %lu ms", seq, (unsigned long)timeoutMs); return -1; }
  if (!rose) return 0;
  return (int32_t)(millis() - t0);
}

static void powerOn()
{
  if (!analogOn) runSequence(0xC0, 2000);
  analogOn = true;
}

static void powerOff()
{
  if (analogOn) runSequence(0xC3, 2000);
  analogOn = false;
}

// ---------------------------------------------------------------------------
// Reset, init e finestra.
// ---------------------------------------------------------------------------

static void setRamWindow(uint16_t x, uint16_t y, uint16_t w, uint16_t h)
{
  const uint16_t x1 = (uint16_t)(x + w - 1), y1 = (uint16_t)(y + h - 1);
  writeCommand(0x11); writeData(0x03);   // X++ Y++
  writeCommand(0x44); writeData(x % 256); writeData(x / 256); writeData(x1 % 256); writeData(x1 / 256);
  writeCommand(0x45); writeData(y % 256); writeData(y / 256); writeData(y1 % 256); writeData(y1 / 256);
  writeCommand(0x4E); writeData(x % 256); writeData(x / 256);
  writeCommand(0x4F); writeData(y % 256); writeData(y / 256);
}

/**
 * Reset hardware, SWRESET e init di fabbrica della 9.7" (soft start con quinto
 * byte 0x80, MUX 671 = 672 gate, border LUT1, sensore interno), con entry mode
 * 0x03 invece dello 0x02 di fabbrica: X crescente, nessuna specchiatura.
 */
static void initPanel()
{
  digitalWrite(PIN_RST, HIGH); delay(10);
  digitalWrite(PIN_RST, LOW);  delay(2);
  digitalWrite(PIN_RST, HIGH); delay(10);
  writeCommand(0x12);
  delay(2);
  waitBusy(1000);
  delay(10);
  writeCommand(0x0C); writeData(0xAE); writeData(0xC7); writeData(0xC3); writeData(0xC0); writeData(0x80);
  writeCommand(0x01); writeData(0x9F); writeData(0x02); writeData(0x00);
  writeCommand(0x3C); writeData(0x01);
  writeCommand(0x18); writeData(0x80);
  setRamWindow(0, 0, SRC, GATE);
  analogOn = false;
  registerLutValid = false;
}

/** Riempie un piano col generatore di pattern (0x47 = 0x24, 0x46 = 0x26): 0xF7
 *  porta tutto a 1, 0x77 a 0, in 8-9 ms invece di 73 di push SPI. */
static void fillPlane(uint8_t plane, bool ones)
{
  setRamWindow(0, 0, SRC, GATE);
  writeCommand(plane == 0x24 ? 0x47 : 0x46);
  writeData(ones ? 0xF7 : 0x77);
  delay(2);
  waitBusy(2000);
}

/** Scrive un rettangolo di un piano da righe già pronte: rows punta a h righe
 *  da w/8 byte. x e w multipli di 8. */
static void writeRect(uint8_t plane, uint16_t x, uint16_t y, uint16_t w, uint16_t h, const uint8_t* rows)
{
  setRamWindow(x, y, w, h);
  writeCommand(plane);
  writeDataBytes(rows, (uint16_t)((w / 8) * h));
}

// ---------------------------------------------------------------------------
// Waveform del registro.
// ---------------------------------------------------------------------------

/**
 * Carica una waveform nel registro: border, i 105 byte di 0x32 e, con
 * voltages, le tre tensioni di sorgente via 0x04. VGH e VCOM non si scrivono
 * mai: restano quelli dell'OTP. L'analogico va spento prima, o le tensioni
 * nuove arriverebbero ad alte tensioni già accese.
 */
static void loadWaveform(const Wf::Table& t, uint8_t border, bool voltages)
{
  powerOff();
  writeCommand(0x3C); writeData(border);
  writeCommand(0x32);
  writeDataBytes(t.b, Wf::LUT_BYTES);
  if (voltages)
  {
    writeCommand(0x04); writeData(t.b[106]); writeData(t.b[107]); writeData(t.b[108]);
  }
  registerLutValid = true;
}

/**
 * Refresh con la waveform del registro: seq è 0xCC (Mode 2, l'analogico resta
 * acceso; power on prima, come il driver), 0xCF (Mode 2, spegne da sè) o 0xC7
 * (Mode 1, spegne da sè). Rifiuta se nel frattempo la LUT è stata ricaricata.
 */
static int32_t runFromRegister(uint8_t seq, uint32_t timeoutMs)
{
  if (!registerLutValid)
  {
    logLine("RIFIUTATO: la waveform del registro è stata ricaricata dopo l'upload");
    return -1;
  }
  if ((seq & 0x03) != 0x03) powerOn();
  return runSequence(seq, timeoutMs);
}

/** Refresh di fabbrica: border di produzione e 0xF7 (load di temperatura e LUT). */
static int32_t factoryRefresh()
{
  powerOff();
  writeCommand(0x3C); writeData(0x01);
  setRamWindow(0, 0, SRC, GATE);
  return runSequence(0xF7, 120000);
}

// ---------------------------------------------------------------------------
// Lettura dal pin dati.
// ---------------------------------------------------------------------------
enum ReadMode : uint8_t
{
  RM_HELD_HIGH,   // CS basso per tutta la lettura, campione con SCK alto (OpenEPaperLink)
  RM_HELD_LOW,    // CS basso, campione prima del fronte di salita (datasheet, FreeInk)
  RM_TOGGLED,     // CS rialzato dopo il comando e riabbassato (LUT-playground)
  RM_MISO,        // controllo: stesso protocollo, ma si legge GPIO12
  RM_COUNT
};

static const char* readModeName(uint8_t m)
{
  switch (m)
  {
    case RM_HELD_HIGH: return "sda_cs_basso_campione_alto";
    case RM_HELD_LOW:  return "sda_cs_basso_campione_basso";
    case RM_TOGGLED:   return "sda_cs_ripreso";
    default:           return "gpio12_controllo";
  }
}

/**
 * Legge n byte dopo il comando cmd. Il comando parte con l'SPI hardware; poi il
 * periferico si stacca dai pin, GPIO14 diventa ingresso PRIMA che D/C salga (il
 * controller pilota SDA dal primo clock dopo il comando) e SCK va in bit-bang a
 * ~400 kHz, sotto i 2,5 MHz di targa. Alla fine il periferico si riaggancia.
 */
static void readRaw(uint8_t cmd, uint8_t* out, uint16_t n, uint8_t mode)
{
  memset(out, 0, n);
  if (busHalted) return;
  hspi.beginTransaction(spiSettings);
  digitalWrite(PIN_DC, LOW);
  digitalWrite(PIN_CS, LOW);
  hspi.transfer(cmd);
  hspi.endTransaction();
  hspi.end();
  pinMode(PIN_MOSI, INPUT);
  pinMode(PIN_MISO, INPUT);
  pinMode(PIN_SCK, OUTPUT);
  digitalWrite(PIN_SCK, LOW);
  if (mode == RM_TOGGLED)
  {
    digitalWrite(PIN_CS, HIGH);
    delayMicroseconds(2);
    digitalWrite(PIN_CS, LOW);
  }
  digitalWrite(PIN_DC, HIGH);
  delayMicroseconds(2);
  const int in = (mode == RM_MISO) ? PIN_MISO : PIN_MOSI;
  for (uint16_t i = 0; i < n; ++i)
  {
    uint8_t v = 0;
    for (uint8_t b = 0; b < 8; ++b)
    {
      if (mode == RM_HELD_LOW)
      {
        delayMicroseconds(1);
        v = (uint8_t)((v << 1) | (digitalRead(in) ? 1 : 0));
        digitalWrite(PIN_SCK, HIGH);
        delayMicroseconds(1);
        digitalWrite(PIN_SCK, LOW);
      }
      else
      {
        digitalWrite(PIN_SCK, HIGH);
        delayMicroseconds(1);
        v = (uint8_t)((v << 1) | (digitalRead(in) ? 1 : 0));
        digitalWrite(PIN_SCK, LOW);
        delayMicroseconds(1);
      }
    }
    out[i] = v;
  }
  digitalWrite(PIN_CS, HIGH);
  hspi.begin(PIN_SCK, PIN_MISO, PIN_MOSI, -1);
}

/** Apre bus e pin. Una volta sola, da setup(). */
static void busBegin()
{
  pinMode(PIN_CS, OUTPUT);  digitalWrite(PIN_CS, HIGH);
  pinMode(PIN_DC, OUTPUT);  digitalWrite(PIN_DC, HIGH);
  pinMode(PIN_RST, OUTPUT); digitalWrite(PIN_RST, HIGH);
  pinMode(PIN_BUSY, INPUT);
  hspi.begin(PIN_SCK, PIN_MISO, PIN_MOSI, -1);
}

#endif // PARTIAL_REFRESH_BUS_H
