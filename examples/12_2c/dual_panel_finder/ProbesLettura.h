// =============================================================================
// ProbesLettura.h — la sonda W: registri e waveform dell'OTP, letti dal pin dati
//
// Le altre sonde guardano la waveform da fuori (le durate per banco della g, gli
// stadi della q) o la sostituiscono (la l e la y scrivono LUT proprie). Questa la
// LEGGE: il controller carica dall'OTP un waveform setting da 110 byte per range
// di temperatura, e 0x33 lo restituisce dal registro della LUT. Con quei byte un
// pieno più corto o un partial si costruiscono da dati veri invece che da una
// LUT presa in prestito da un altro pannello.
//
// ZERO REFRESH: nessuna passata tocca il vetro. La LUT di prova del passo 3 sta
// nel registro e non pilota mai il film, perchè nessuna master activation con
// display la segue. 0xB1 e 0x91 caricano senza bit analogici, quindi la sonda
// gira anche in sola logica, sul secondo connettore della fase 2.
//
// I passi dipendono l'uno dall'altro e la sonda si ferma al primo che fallisce:
//   1  percorso di lettura: 0x27 a testo noto, uno per modo di lettura
//   2  registri: status 0x2F, temperatura 0x1B, user ID 0x2E, opzioni OTP 0x2D
//   3  0x33 a testo noto: la LUT del registro torna indietro?
//   4  waveform di fabbrica alla temperatura attuale (0xB1 + 0x33)
//   5  waveform di fabbrica per banco di temperatura (0x18 = 0x48, 0x1A, 0x91)
//
// Porting ridotto delle fasi 1.1-1.5 di examples/097c/partial_refresh e della
// decodifica di quel Waveform.h: copia e non include, perchè la build copia la
// sola cartella dello sketch.
//
// Author: Mattia Alesi
// =============================================================================

#ifndef DUAL_PANEL_FINDER_PROBES_LETTURA_H
#define DUAL_PANEL_FINDER_PROBES_LETTURA_H

#include <Arduino.h>
#include "Config.h"
#include "Report.h"
#include "Controller.h"
#include "ProbesWaveform.h"

// ---------------------------------------------------------------------------
// Decodifica del waveform setting, datasheet SSD1677 §6.7 Figure 6-6 (layout in
// Controller.h, sopra LUT_PARTIAL_1160). Sul 12.2" il die non è dimostrato
// SSD1677: se le stime di durata non tornano con le misure della sonda g, è la
// decodifica a essere sbagliata per questo die, non le misure.
// ---------------------------------------------------------------------------
namespace Wf {

static const uint8_t  GROUPS = 10;
static const uint8_t  LUTS   = 5;
static const uint16_t BYTES  = 110;   // i 105 byte di 0x32 più VGH, VSH1, VSH2, VSL, VCOM

/** Rampa di clock e analog dentro la sequenza di 0x22, misurata a 82-83 ms. */
static const float RAMP_MS = 83.0f;

struct Table { uint8_t b[BYTES]; };

/** Livello di sorgente della fase p del gruppo g nella LUT lut: 0 VSS, 1 VSH1, 2 VSL, 3 VSH2. */
inline uint8_t level(const Table& t, uint8_t lut, uint8_t g, uint8_t p)
{
  return (uint8_t)((t.b[lut * 10 + g] >> (6 - 2 * p)) & 0x03);
}

inline uint8_t tp(const Table& t, uint8_t g, uint8_t p) { return t.b[50 + 5 * g + p]; }
inline uint8_t rp(const Table& t, uint8_t g)            { return t.b[50 + 5 * g + 4]; }

/**
 * Codice di frame rate del gruppo g, due gruppi per byte. L'ordine dei nibble
 * non è documentato: qui il gruppo pari sta nel nibble alto, come assume il 9.7".
 * Lo conferma o lo smentisce il confronto con le durate misurate dalla sonda g.
 */
inline uint8_t frCode(const Table& t, uint8_t g)
{
  const uint8_t v = t.b[100 + g / 2];
  return ((g & 1) == 0) ? (uint8_t)(v >> 4) : (uint8_t)(v & 0x0F);
}

/** Frame rate in Hz di un codice (SSD1683 Table 6-7), 0 se fuori tabella. */
inline float frHz(uint8_t code)
{
  switch (code)
  {
    case 0x1: return 25.0f;
    case 0x2: return 50.0f;
    case 0x3: return 75.0f;
    case 0x4: return 100.0f;
    case 0x5: return 125.0f;
    case 0x9: return 37.5f;
    case 0xA: return 62.5f;
    case 0xB: return 87.5f;
    case 0xC: return 112.5f;
    default:  return 0.0f;
  }
}

/** VSH1/VSH2 in volt dal codice di 0x04 (A[7] = 0: 9..17 V; A[7] = 1: 2,4..8,8 V). */
inline float vshVolts(uint8_t code)
{
  if (code & 0x80) return 2.4f + 0.1f * (float)(code - 0x8E);
  return 9.0f + 0.2f * (float)(code - 0x23);
}

/** VSL in volt, negativo, dal codice di 0x04 byte C: 0x1A = -9 V. */
inline float vslVolts(uint8_t code) { return -(9.0f + 0.25f * (float)(code - 0x1A)); }

/** Frame di un gruppo: somma delle quattro fasi per le ripetizioni (RP + 1). */
inline uint32_t groupFrames(const Table& t, uint8_t g)
{
  const uint32_t sum = (uint32_t)tp(t, g, 0) + tp(t, g, 1) + tp(t, g, 2) + tp(t, g, 3);
  return sum * ((uint32_t)rp(t, g) + 1);
}

inline uint32_t totalFrames(const Table& t)
{
  uint32_t n = 0;
  for (uint8_t g = 0; g < GROUPS; ++g) n += groupFrames(t, g);
  return n;
}

/** Durata stimata di un refresh con questa waveform, rampa compresa; -1 se un gruppo con frame ha un codice di frame rate fuori tabella. */
inline float durationMs(const Table& t)
{
  float ms = RAMP_MS;
  for (uint8_t g = 0; g < GROUPS; ++g)
  {
    const uint32_t n = groupFrames(t, g);
    if (n == 0) continue;
    const float hz = frHz(frCode(t, g));
    if (hz <= 0.0f) return -1.0f;
    ms += (float)n * 1000.0f / hz;
  }
  return ms;
}

} // namespace Wf

// ---------------------------------------------------------------------------
// Stato della sonda e strumenti
// ---------------------------------------------------------------------------

/** Buffer grezzo delle letture lunghe (0x27, 0x33): la LUT può arrivare spostata fino a 200 byte. */
static uint8_t bufLettura[320];

static int8_t  lutReadable = -1;     // 0x33 restituisce la LUT del registro: -1 non provato, 0 no, 1 sì
static int32_t lutBitOff   = -1;     // scostamento in bit della LUT nella risposta di 0x33
static bool    lutVoltages = false;  // 0x33 restituisce anche le tensioni, byte 106..108

/** Primo scostamento in bit, fino a maxBitOff, a cui pat compare nel flusso letto; -1 se non c'è. */
static int32_t findPattern(const uint8_t* raw, uint16_t rawLen, const uint8_t* pat,
                           uint16_t patLen, uint32_t maxBitOff)
{
  if (rawLen <= patLen) return -1;
  const uint32_t limit = (uint32_t)(rawLen - patLen - 1) * 8;
  if (maxBitOff > limit) maxBitOff = limit;
  for (uint32_t off = 0; off <= maxBitOff; ++off)
  {
    uint16_t k = 0;
    while (k < patLen && byteAt(raw, off + (uint32_t)k * 8) == pat[k]) ++k;
    if (k == patLen) return (int32_t)off;
  }
  return -1;
}

/** Hash FNV-1a a 32 bit, per riconoscere i banchi di temperatura uguali. */
static uint32_t hashBytes(const uint8_t* d, uint16_t n)
{
  uint32_t h = 2166136261u;
  for (uint16_t i = 0; i < n; ++i) { h ^= d[i]; h *= 16777619u; }
  return h;
}

/** Byte in esadecimale, 32 per riga, con l'offset in testa. */
static void logHex(const char* label, const uint8_t* d, uint16_t n)
{
  for (uint16_t i = 0; i < n; i += 32)
  {
    char buf[160];
    int k = snprintf(buf, sizeof(buf), "HEX   %s +%03u:", label, (unsigned)i);
    for (uint16_t j = i; j < n && j < i + 32; ++j)
      k += snprintf(buf + k, sizeof(buf) - k, " %02X", d[j]);
    logLine("%s", buf);
  }
}

/**
 * 0x22 = seq e master activation, senza frame nè riquadro: è un load (0xB1
 * temperatura e LUT, 0x91 la sola LUT), non un refresh, quindi non passa da
 * runRefresh(). Se il BUSY non sale (lo slave in cascade lo lascia aperto) si
 * concede comunque il tempo del load, misurato in 1-5 ms.
 */
static int32_t loadFromOtp(uint8_t seq)
{
  writeCommand(0x22);
  writeData(seq);
  writeCommand(0x20);
  const int32_t ms = waitBusy(2000);
  if (ms == BUSY_NEVER_ROSE) delay(20);
  return ms;
}

/** Legge la waveform che è nel registro adesso, con lo scostamento trovato al passo 3. */
static void readRegisterLut(Wf::Table& t)
{
  readRaw(0x33, bufLettura, sizeof(bufLettura), (uint8_t)readMode);
  for (uint16_t i = 0; i < Wf::BYTES; ++i)
    t.b[i] = byteAt(bufLettura, (uint32_t)lutBitOff + 8u * i);
}

/** Riassunto decodificato di una waveform: totali e tensioni, poi un gruppo per riga. */
static void logWaveform(const Wf::Table& t, const char* label)
{
  const float ms = Wf::durationMs(t);
  char stima[48];
  if (ms < 0.0f) snprintf(stima, sizeof(stima), "stima impossibile, frame rate fuori tabella");
  else           snprintf(stima, sizeof(stima), "stima %.0f ms", (double)ms);
  if (lutVoltages)
    logLine("LUT   %s: %lu frame, %s; VGH %02X, VSH1 %.1f V, VSH2 %.1f V, VSL %.1f V, VCOM %02X",
            label, (unsigned long)Wf::totalFrames(t), stima, t.b[105],
            (double)Wf::vshVolts(t.b[106]), (double)Wf::vshVolts(t.b[107]),
            (double)Wf::vslVolts(t.b[108]), t.b[109]);
  else
    logLine("LUT   %s: %lu frame, %s; tensioni non restituite da 0x33",
            label, (unsigned long)Wf::totalFrames(t), stima);
  for (uint8_t g = 0; g < Wf::GROUPS; ++g)
  {
    if (Wf::groupFrames(t, g) == 0) continue;
    char lv[Wf::LUTS][5];
    for (uint8_t lut = 0; lut < Wf::LUTS; ++lut)
    {
      for (uint8_t p = 0; p < 4; ++p) lv[lut][p] = "SHLR"[Wf::level(t, lut, g, p)];
      lv[lut][4] = '\0';
    }
    logLine("LUT   g%u TP %3u %3u %3u %3u RP %3u FR %5.1f Hz %5lu fr | L0 %s L1 %s L2 %s L3 %s L4 %s",
            (unsigned)g, Wf::tp(t, g, 0), Wf::tp(t, g, 1), Wf::tp(t, g, 2), Wf::tp(t, g, 3),
            Wf::rp(t, g), (double)Wf::frHz(Wf::frCode(t, g)),
            (unsigned long)Wf::groupFrames(t, g), lv[0], lv[1], lv[2], lv[3], lv[4]);
  }
}

// ---------------------------------------------------------------------------
// I passi
// ---------------------------------------------------------------------------

/** Scrive 16 byte noti all'inizio della riga 0 del piano, a push SPI: 0x46/0x47 non riempiono la RAM su questo die. */
static void writeKnownRow(uint8_t plane, const uint8_t* pat)
{
  setRamWindow(0, 0, 128, 1);
  writeCommand(plane);
  for (uint8_t i = 0; i < 16; ++i) writeData(pat[i]);
}

/**
 * Passo 1: cerca il percorso di lettura. Scrive un testo noto in 0x24 e 0x26 e
 * lo rilegge con 0x27 in ogni modo; vince il primo modo su SDA che ritrova
 * entrambi i piani allo stesso scostamento. 0x27 ha un byte dummy in testa
 * (scostamento atteso 8), i registri no: il loro scostamento è 8 bit in meno.
 */
static bool findReadPath()
{
  static const uint8_t PAT_BW[16]  = { 0xA5, 0x3C, 0x0F, 0xF0, 0x96, 0x69, 0x5A, 0xC3, 0x81, 0x7E, 0x12, 0x34, 0x56, 0x78, 0x9A, 0xBC };
  static const uint8_t PAT_RED[16] = { 0x5C, 0xE1, 0x2D, 0x87, 0x33, 0xCC, 0x0E, 0x71, 0xB4, 0x4B, 0xFE, 0x01, 0x6A, 0x95, 0xD2, 0x2D };
  initPanel(CAND_DRIVER, cfg.gate);
  scriviEntryMode(0x03);   // X e Y crescenti, qualunque entry mode abbia scelto il menu
  writeKnownRow(0x24, PAT_BW);
  writeKnownRow(0x26, PAT_RED);
  logLine("scritti 16 byte noti in 0x24 e 0x26, riga 0; li rileggo con 0x27 in %u modi", (unsigned)RM_COUNT);

  readMode = -2;
  for (uint8_t m = 0; m < RM_COUNT; ++m)
  {
    int32_t off[2] = { -1, -1 };
    for (uint8_t plane = 0; plane < 2; ++plane)
    {
      setRamWindow(0, 0, 128, 1);
      writeCommand(0x41);   // quale RAM legge 0x27: 0 = 0x24, 1 = 0x26
      writeData(plane);
      readRaw(0x27, bufLettura, 24, m);
      off[plane] = findPattern(bufLettura, 24, plane ? PAT_RED : PAT_BW, 16, 48);
      if (cfg.verbose)
      {
        char label[40];
        snprintf(label, sizeof(label), "%s 0x%s", readModeName(m), plane ? "26" : "24");
        logHex(label, bufLettura, 24);
      }
    }
    logLine("%-28s 0x24 %s, 0x26 %s", readModeName(m),
            off[0] >= 0 ? "ritrovato" : "assente", off[1] >= 0 ? "ritrovato" : "assente");
    if (readMode == -2 && m != RM_MISO && off[0] >= 0 && off[0] == off[1])
    {
      readMode  = (int8_t)m;
      ramBitOff = off[0];
    }
  }
  if (readMode < 0)
  {
    verdict("nessun percorso di lettura: il testo noto non torna da SDA in nessun modo, la sonda si ferma");
    return false;
  }
  regBitOff = (ramBitOff >= 8) ? ramBitOff - 8 : ramBitOff;
  verdict("lettura da SDA: %s, scostamento %ld bit (8 = il byte dummy del datasheet)",
          readModeName((uint8_t)readMode), (long)ramBitOff);
  return true;
}

/** Passo 2: status, temperatura, user ID e opzioni dell'OTP, coi registri senza byte dummy. */
static void readStatusRegisters()
{
  uint8_t first = 0, st = 0;
  bool same = true;
  for (uint8_t i = 0; i < 5; ++i)
  {
    readRegister(0x2F, &st, 1);
    if (i == 0) first = st; else if (st != first) same = false;
  }
  statusRead = first;
  logLine("status 0x2F 0x%02X, chip ID %u%s", first, (unsigned)(first & 0x03),
          same ? ", stabile su 5 letture" : ", letture DIVERSE fra loro");

  measure("load OTP 0xB1", 0xB1, loadFromOtp(0xB1));
  uint8_t t[2];
  readRegister(0x1B, t, 2);
  int16_t v = (int16_t)((((uint16_t)t[0] << 8) | t[1]) >> 4);
  if (v & 0x0800) v = (int16_t)(v - 4096);
  logLine("temperatura 0x1B %.1f C (sensore interno, +-2 C)", (double)v / 16.0);

  uint8_t id[10];
  readRegister(0x2E, id, sizeof(id));
  logHex("user ID 0x2E", id, sizeof(id));

  /** 0x2D: A selezione VCOM dell'OTP, B VCOM, C..G display mode (0x37 B..F), H..K versione della waveform (0x37 G..J). */
  uint8_t opt[11];
  readRegister(0x2D, opt, sizeof(opt));
  logHex("opzioni OTP 0x2D", opt, sizeof(opt));
  logLine("VCOM OTP %02X registro %02X; display mode WS %02X %02X %02X %02X %02X; versione waveform %02X %02X %02X %02X",
          opt[0], opt[1], opt[2], opt[3], opt[4], opt[5], opt[6], opt[7], opt[8], opt[9], opt[10]);
}

/**
 * Passo 3: carica nel registro una LUT nota (quella della sonda l, con le
 * tensioni di 0x04 se cfg.lutTensioni) e cerca i suoi 105 byte nella risposta
 * di 0x33. Senza questo riscontro qualunque byte letto da 0x33 sarebbe rumore
 * scambiato per una waveform.
 */
static bool checkLutRead()
{
  initPanel(CAND_DRIVER, cfg.gate);
  loadWaveformLut(LUT_PARTIAL_1160, 0xC0);
  readRaw(0x33, bufLettura, sizeof(bufLettura), (uint8_t)readMode);
  const int32_t off = findPattern(bufLettura, sizeof(bufLettura), LUT_PARTIAL_1160, LUT_BYTES, 200 * 8);
  if (off < 0)
  {
    lutReadable = 0;
    logHex("0x33 testo noto", bufLettura, 160);
    verdict("0x33 non restituisce la LUT appena scritta: la waveform di fabbrica non si legge, la sonda si ferma");
    return false;
  }
  lutReadable = 1;
  lutBitOff   = off;
  lutVoltages = cfg.lutTensioni
             && byteAt(bufLettura, (uint32_t)off + 106 * 8) == cfg.lutVsh1
             && byteAt(bufLettura, (uint32_t)off + 107 * 8) == cfg.lutVsh2
             && byteAt(bufLettura, (uint32_t)off + 108 * 8) == cfg.lutVsl;
  verdict("0x33 legge la LUT del registro, scostamento %ld bit; tensioni %s", (long)off,
          lutVoltages ? "restituite (byte 106..108)"
                      : (cfg.lutTensioni ? "non restituite" : "non verificate: 0x04 spento dal menu"));
  return true;
}

/** Passo 4: la waveform che l'OTP carica alla temperatura attuale, cioè quella di ogni refresh del driver. */
static void readFactoryWaveform()
{
  initPanel(CAND_DRIVER, cfg.gate);
  measure("load OTP 0xB1", 0xB1, loadFromOtp(0xB1));
  Wf::Table t;
  readRegisterLut(t);
  logHex("LUT fabbrica", t.b, Wf::BYTES);
  logWaveform(t, "fabbrica, temperatura attuale");
  if (refreshMs > 0)
    logLine("refresh pieno misurato in questa sessione: %ld ms", (long)refreshMs);
  else
    logLine("nessun refresh pieno misurato in questa sessione: il riferimento e' il pieno 0xF7 del driver");
}

/**
 * Passo 5: un load per temperatura forzata, e la waveform di ogni banco
 * distinto. Poi le temperature della sonda g che hanno una durata misurata:
 * stima e misura a confronto sono la verifica della decodifica.
 */
static void readTemperatureBanks()
{
  static const int8_t TEMPS[] = { 0, 5, 10, 15, 18, 20, 22, 25, 28, 30, 35, 40 };
  static const uint8_t N = sizeof(TEMPS) / sizeof(TEMPS[0]);
  uint32_t hashes[N];
  uint8_t distinti = 0;
  initPanel(CAND_DRIVER, cfg.gate);
  for (uint8_t i = 0; i < N; ++i)
  {
    setForcedTemperature(TEMPS[i]);
    loadFromOtp(0x91);
    Wf::Table t;
    readRegisterLut(t);
    hashes[i] = hashBytes(t.b, LUT_BYTES);
    int8_t same = -1;
    for (uint8_t j = 0; j < i; ++j)
      if (hashes[j] == hashes[i]) { same = (int8_t)j; break; }
    if (same >= 0)
    {
      logLine("%d C: stesso banco di %d C", (int)TEMPS[i], (int)TEMPS[same]);
      continue;
    }
    ++distinti;
    char label[24];
    snprintf(label, sizeof(label), "banco %d C", (int)TEMPS[i]);
    logHex(label, t.b, Wf::BYTES);
    logWaveform(t, label);
  }
  verdict("%u banchi distinti fra 0 e 40 C", (unsigned)distinti);

  for (uint8_t k = 0; k < TEMP_PASSES; ++k)
  {
    if (tempSweepMs[k] <= 0 || tempFuoriRange(cfg.temp[k])) continue;
    setForcedTemperature(cfg.temp[k]);
    loadFromOtp(0x91);
    Wf::Table t;
    readRegisterLut(t);
    logLine("%d C: stima %.0f ms contro %ld ms misurati dalla sonda g",
            (int)cfg.temp[k], (double)Wf::durationMs(t), (long)tempSweepMs[k]);
  }

  restoreInternalTemperature();
  loadFromOtp(0xB1);
}

/** La sonda W: registri e waveform dell'OTP del controller bersaglio, letti da SDA. */
static void probeWaveformRead()
{
  if (!findReadPath()) return;
  readStatusRegisters();
  if (!checkLutRead()) return;
  readFactoryWaveform();
  readTemperatureBanks();
}

#endif // DUAL_PANEL_FINDER_PROBES_LETTURA_H
