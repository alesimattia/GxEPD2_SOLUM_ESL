// =============================================================================
// partial_refresh — capacità del SOLUM ESL 9.7" (SSD1677, BWR, 960x672) per il
// partial senza fantasmi e per un refresh pieno più veloce.
//
// A COSA SERVE. Il prodotto è un LOG: con le risposte date guardando il vetro,
// dice cosa il pannello sa fare, e solo dopo, dove le prove sono forti, si
// corregge il driver src/GxEPD2_SOLUM_097c_960x672.h. Lo sketch non usa il
// driver nè GxEPD2: parla al controller a SPI diretta (Bus.h), così nessuna
// misura eredita le scelte del driver.
//
// COME SI USA. Registrare il seriale con
//   python3 tools/registra_run.py /dev/cu.usbmodemXXXX -o <cartella>
// Lo sketch elenca le fasi e le esegue in ordine. Prima di ogni fase chiede:
// invio = esegui, s = salta, q = riepilogo, oppure il numero di una fase per
// ripeterla. Dopo ogni refresh da valutare stampa "guarda:" e si ferma finchè
// non si risponde: nessuna schermata viene sovrascritta prima.
//
// IL NUMERO DELLA FASE. Ogni riga del log comincia con il numero della fase,
// [2.3], quello della banda, [2.3-5], o quello della prova, [3.3-b]. Lo stesso
// numero è disegnato sul vetro: in alto a destra nelle schermate a bande, su
// ogni testimone rosso ("2.3" e "-5"), in alto nelle tavole della fase 3.
//
// LE FASI.
//   1.1  percorso di lettura: 0x27 Read RAM a testo noto, per modo di lettura
//   1.2  stato 0x2F, temperatura 0x1B, user ID 0x2E, opzioni OTP 0x2D
//   1.3  lettura della LUT del registro con 0x33 a testo noto
//   1.4  waveform di fabbrica della temperatura attuale (0xB1 + 0x33)
//   1.5  waveform di fabbrica per fascia di temperatura (0x18 = 0x48 + 0x1A)
//   1.6  frame rate per gruppo, ripetizioni e ordine dei nibble, col BUSY
//   2.1  partial: tensione del bianco (VSL)
//   2.2  partial: bianco a impulsi con spinte al nero
//   2.3  partial: attivazione alternata prima della formazione (Zhang 2022)
//   2.4  partial: scuotimento a due frequenze, pause a 0 V, ritocco dei bianchi fermi
//   2.5  partial: fine della passata e power off
//   2.6  partial: varianti scritte dal seriale
//   2.7  partial: pilotaggio della fabbrica sui soli pixel cambiati
//   2.8  partial: catena di 10 passate, anche a 5 minuti come sul dispositivo
//   2.9  RAM ping-pong di 0x37
//   3.1  pieno: replica della fabbrica dal registro (0xB1, 0x32, 0xC7)
//   3.2  pieno: un gruppo alla volta della waveform di fabbrica
//   3.3  pieno: frame rate 75 / 100 / 125 Hz
//   3.4  pieno: meno ripetizioni (tipo NO_REPEATS di OpenEPaperLink)
//   3.5  pieno B/N col rosso fermo (tipo FAST_NO_REDS)
//   3.6  pieno BWR scritto da zero, bilanciato per LUT
//   3.7  pieno B/N scritto da zero, senza rosso
//   4    riepilogo
// Le fasi che hanno bisogno di un'altra la eseguono da sole (es. la 3.x legge
// la waveform di fabbrica se la 1.4 non è stata fatta).
//
// SICUREZZA. Una waveform con carica sbilanciata può lasciare un fantasma
// PERMANENTE: andelf riporta pannelli BWR rovinati così, sullo stesso
// controller. Per questo ogni waveform passa un controllo prima dell'upload
// (Waveform.h: lintPartial e lintFull), le tensioni non superano mai i POR (VSH1
// 15 V, VSH2 5 V, VSL -15 V), VGH e VCOM restano dell'OTP, i comandi che
// programmano l'OTP non partono mai e ogni schermata si chiude con un refresh di
// fabbrica. Le varianti più spinte (2.3, 3.6, 3.7) vanno provate prima su un
// pannello di riserva, se c'è.
//
// FONTI. Idee e protocolli, nessun codice o tabella copiati: nlimper/
// LUT-playground (lettura dal pin dati, LUT dal registro, gruppo solo),
// OpenEPaperLink Tag_FW_ZBS243 (selectLUT, ruoli dei gruppi), jonasniesner/
// epaper-lut-research (replica, scuotimento ridotto, bilanciamento, budget),
// Zhang et al. 2022 e Yang et al. 2025 (attivazione e scuotimento), andelf
// (partial a una fase su una ESL BWR SSD1677). Dettaglio e link in
// docs/fonti_esterne.md, sezione 8.
//
// Hardware: Waveshare E-Paper ESP32 Driver Board V3 (CS 15, DC 27, RST 26,
// BUSY 25, SCK 13, MOSI 14).
//
// Author: Mattia Alesi
// =============================================================================

#include "Log.h"
#include "Waveform.h"
#include "Bus.h"
#include "Screens.h"

using namespace Wf;

// ---------------------------------------------------------------------------
// Capacità scoperte durante la sessione.
// ---------------------------------------------------------------------------
struct Capabilities
{
  int8_t  readMode   = -1;   // ReadMode trovato; -1 non cercato, -2 nessuno
  int32_t ramBitOff  = -1;   // scostamento in bit della lettura di 0x27
  int32_t regBitOff  = 0;    // scostamento per i registri senza byte dummy
  int8_t  lutRead    = -1;   // 0x33: -1 non provato, 0 no, 1 sì
  int32_t lutBitOff  = -1;
  bool    lutVoltages = false;
  bool    stockValid = false;
  Table   stock;
  bool    optValid   = false;
  uint8_t opt[11];           // 0x2D: A, VCOM, 0x37 B..F, versione G..J
  bool    frProbed   = false;
};
static Capabilities cap;

static uint8_t raw[320];

// ---------------------------------------------------------------------------
// Varianti del partial. LUT1 = nero->bianco, LUT2 = bianco->nero, LUT3 =
// bianco fermo. Frame a 50 Hz salvo dove indicato.
// ---------------------------------------------------------------------------
#define Z4 { S, S, S, S }
#define G_BASE0  { { 0, 0, 5, 5 }, 0, FR50, { S, S, S, H }, { S, S, L, L }, Z4 }
#define G_BASE1  { { 5, 3, 5, 5 }, 0, FR50, { S, L, L, L }, { H, H, H, H }, Z4 }
#define G_BASE1W { { 5, 3, 10, 10 }, 0, FR50, { S, L, L, L }, { H, H, H, H }, Z4 }
#define G_ACT(rp, fr) { { 1, 1, 1, 1 }, rp, fr, { H, L, H, L }, { H, L, H, L }, Z4 }
#define G_FAST(rp) { { 1, 1, 1, 1 }, rp, FR100, { L, H, H, L }, { L, H, H, L }, Z4 }
#define G_FORM(n) { { n, 0, 0, 0 }, 0, FR50, { L, S, S, S }, { H, S, S, S }, Z4 }
#define G_REST(n) { { n, 0, 0, 0 }, 0, FR50, Z4, Z4, Z4 }
#define G_LEADK   { { 18, 0, 0, 0 }, 0, FR50, { H, S, S, S }, { L, S, S, S }, Z4 }
#define G_PULSE(on, off, rp) { { on, off, on, off }, rp, FR50, { L, S, L, S }, { H, S, H, S }, Z4 }

/** Il partial del driver al momento della scrittura (GxEPD2_1160_T91 lut_partial
 *  con le tensioni POR): il riferimento della banda 1 di ogni schermata. */
static const PartialSpec BASE = { "LUT del driver", 0x32, END_CC, 2, { G_BASE0, G_BASE1 } };

static const PartialSpec SPECS_21[] =
{
  BASE,
  { "come 1, VSL -13 V", 0x2A, END_CC, 2, { G_BASE0, G_BASE1 } },
  { "come 1, VSL -11 V", 0x22, END_CC, 2, { G_BASE0, G_BASE1 } },
  { "come 1, VSL -9 V",  0x1A, END_CC, 2, { G_BASE0, G_BASE1 } },
  { "bianco x2, VSL -11 V", 0x22, END_CC, 2, { G_BASE0, G_BASE1W } },
  { "bianco x2, VSL -9 V",  0x1A, END_CC, 2, { G_BASE0, G_BASE1W } },
  { "andelf: una fase da 15 frame", 0x32, END_CC, 1, { G_FORM(15) } },
};

static const PartialSpec SPECS_22[] =
{
  BASE,
  { "kick3_w10: bianco 10, spinte al nero 2, VSL -15", 0x32, END_CC, 2,
    { { { 10, 2, 10, 2 }, 0, FR50, { L, H, L, H }, { H, L, H, L }, Z4 },
      { { 10, 2, 10, 0 }, 0, FR50, { L, H, L, S }, { H, L, H, S }, Z4 } } },
  { "kick3_w10, VSL -11", 0x22, END_CC, 2,
    { { { 10, 2, 10, 2 }, 0, FR50, { L, H, L, H }, { H, L, H, L }, Z4 },
      { { 10, 2, 10, 0 }, 0, FR50, { L, H, L, S }, { H, L, H, S }, Z4 } } },
  { "nero 18, 8 impulsi 3+2, bianco 10, VSL -15", 0x32, END_CC, 3, { G_LEADK, G_PULSE(3, 2, 3), G_FORM(10) } },
  { "nero 18, 8 impulsi 3+2, bianco 10, VSL -11", 0x22, END_CC, 3, { G_LEADK, G_PULSE(3, 2, 3), G_FORM(10) } },
  { "8 impulsi 3+2, bianco 10, senza nero", 0x32, END_CC, 2, { G_PULSE(3, 2, 3), G_FORM(10) } },
  { "nero 18, 6 impulsi 5+3, bianco 10", 0x32, END_CC, 3, { G_LEADK, G_PULSE(5, 3, 2), G_FORM(10) } },
};

static const PartialSpec SPECS_23[] =
{
  BASE,
  { "attivazione 20 fr a 100 Hz, formazione 25", 0x32, END_CC, 2, { G_ACT(4, FR100), G_FORM(25) } },
  { "attivazione 40 fr a 100 Hz, formazione 25", 0x32, END_CC, 2, { G_ACT(9, FR100), G_FORM(25) } },
  { "attivazione 68 fr a 100 Hz, formazione 25", 0x32, END_CC, 2, { G_ACT(16, FR100), G_FORM(25) } },
  { "attivazione 68 fr a 50 Hz, formazione 25",  0x32, END_CC, 2, { G_ACT(16, FR50), G_FORM(25) } },
  { "attivazione 68 a 100 Hz, 4 impulsi, bianco 10", 0x32, END_CC, 3, { G_ACT(16, FR100), G_PULSE(3, 2, 1), G_FORM(10) } },
  { "attivazione 68 a 100 Hz, formazione 25, VSL -11", 0x22, END_CC, 2, { G_ACT(16, FR100), G_FORM(25) } },
};

static const PartialSpec SPECS_24[] =
{
  BASE,
  { "lento 5+5+4+4 x3, veloce x8, pausa 6, formazione 25", 0x32, END_CC, 4,
    { { { 5, 5, 4, 4 }, 2, FR50, { H, L, H, L }, { H, L, H, L }, Z4 }, G_FAST(7), G_REST(6), G_FORM(25) } },
  { "veloce x16 a 100 Hz, pausa 6, formazione 25", 0x32, END_CC, 3, { G_FAST(15), G_REST(6), G_FORM(25) } },
  { "attivazione 68, pausa 10, formazione 25", 0x32, END_CC, 3, { G_ACT(16, FR100), G_REST(10), G_FORM(25) } },
  { "driver + ritocco bianchi fermi H5 L5", 0x32, END_CC, 2,
    { G_BASE0, { { 5, 3, 5, 5 }, 0, FR50, { S, L, L, L }, { H, H, H, H }, { S, S, H, L } } } },
  { "attivazione 68 anche sui bianchi fermi, formazione 25", 0x32, END_CC, 2,
    { { { 1, 1, 1, 1 }, 16, FR100, { H, L, H, L }, { H, L, H, L }, { H, L, H, L } }, G_FORM(25) } },
  { "veloce x16, pausa 6, formazione 25, VSL -11", 0x22, END_CC, 3, { G_FAST(15), G_REST(6), G_FORM(25) } },
};

static const PartialSpec SPECS_25[] =
{
  BASE,
  { "driver, 0xCC e power off dopo 10 s", 0x32, END_CC_LATE, 2, { G_BASE0, G_BASE1 } },
  { "driver, 0xCF che spegne da se'", 0x32, END_CF, 2, { G_BASE0, G_BASE1 } },
};

static PartialSpec customSpecs[BANDS];
static char customNames[BANDS][24];
static uint8_t customCount = 0;
static PartialSpec stockSpecs[3];
static bool stockSpecsValid = false;

struct SpecSet { const char* id; const PartialSpec* specs; uint8_t count; };
static const SpecSet SETS[] =
{
  { "2.1", SPECS_21, sizeof(SPECS_21) / sizeof(SPECS_21[0]) },
  { "2.2", SPECS_22, sizeof(SPECS_22) / sizeof(SPECS_22[0]) },
  { "2.3", SPECS_23, sizeof(SPECS_23) / sizeof(SPECS_23[0]) },
  { "2.4", SPECS_24, sizeof(SPECS_24) / sizeof(SPECS_24[0]) },
  { "2.5", SPECS_25, sizeof(SPECS_25) / sizeof(SPECS_25[0]) },
};

// ---------------------------------------------------------------------------
// Stampa di una waveform.
// ---------------------------------------------------------------------------
static char levelChar(uint8_t lv) { return "SHLR"[lv & 3]; }

/** Riassunto decodificato: totali, tensioni, carica per LUT, poi un gruppo per riga. */
static void logTableSummary(const Table& t, const char* label)
{
  logLine("LUT   %s: %lu frame, %.0f ms stimati; VSH1 %.1f V, VSH2 %.1f V, VSL %.1f V; "
          "carica L0 %.0f L1 %.0f L2 %.0f L3 %.0f L4 %.0f V*frame",
          label, (unsigned long)totalFrames(t), (double)durationMs(t),
          (double)vshVolts(t.b[106]), (double)vshVolts(t.b[107]), (double)vslVolts(t.b[108]),
          (double)dc(t, 0), (double)dc(t, 1), (double)dc(t, 2), (double)dc(t, 3), (double)dc(t, 4));
  for (uint8_t g = 0; g < GROUPS; ++g)
  {
    if (groupFrames(t, g) == 0) continue;
    char lv[5][5];
    for (uint8_t lut = 0; lut < LUTS; ++lut)
    {
      for (uint8_t p = 0; p < 4; ++p) lv[lut][p] = levelChar(level(t, lut, g, p));
      lv[lut][4] = '\0';
    }
    logLine("LUT   g%u %-11s TP %3u %3u %3u %3u RP %3u FR %5.1f Hz %5lu fr | L0 %s L1 %s L2 %s L3 %s L4 %s",
            (unsigned)g, roleName(groupRole(t, g)),
            tp(t, g, 0), tp(t, g, 1), tp(t, g, 2), tp(t, g, 3), rp(t, g),
            (double)frHz(frCode(t, g)), (unsigned long)groupFrames(t, g),
            lv[0], lv[1], lv[2], lv[3], lv[4]);
  }
}

// ---------------------------------------------------------------------------
// Fase 1: lettura.
// ---------------------------------------------------------------------------

/** Byte di un registro letto senza byte dummy, alla posizione k. */
static uint8_t regByte(uint16_t k) { return byteAt(raw, (uint32_t)cap.regBitOff + 8u * k); }

static void phase11()
{
  static const uint8_t PAT_BW[16]  = { 0xA5, 0x3C, 0x0F, 0xF0, 0x96, 0x69, 0x5A, 0xC3, 0x81, 0x7E, 0x12, 0x34, 0x56, 0x78, 0x9A, 0xBC };
  static const uint8_t PAT_RED[16] = { 0x5C, 0xE1, 0x2D, 0x87, 0x33, 0xCC, 0x0E, 0x71, 0xB4, 0x4B, 0xFE, 0x01, 0x6A, 0x95, 0xD2, 0x2D };
  initPanel();
  writeRect(0x24, 0, 0, 128, 1, PAT_BW);
  writeRect(0x26, 0, 0, 128, 1, PAT_RED);
  logLine("scritti 16 byte noti in 0x24 e 0x26, riga 0; li rileggo con 0x27 in %u modi", (unsigned)RM_COUNT);
  cap.readMode = -2;
  for (uint8_t m = 0; m < RM_COUNT; ++m)
  {
    int32_t off[2] = { -1, -1 };
    for (uint8_t plane = 0; plane < 2; ++plane)
    {
      setRamWindow(0, 0, 128, 1);
      writeCommand(0x41); writeData(plane);
      readRaw(0x27, raw, 24, m);
      off[plane] = findPattern(raw, 24, plane ? PAT_RED : PAT_BW, 16, 48);
      char label[40];
      snprintf(label, sizeof(label), "%s 0x%s", readModeName(m), plane ? "26" : "24");
      logHex(label, raw, 24);
    }
    logLine("%s: 0x24 %s, 0x26 %s", readModeName(m),
            off[0] >= 0 ? "ritrovato" : "assente", off[1] >= 0 ? "ritrovato" : "assente");
    if (cap.readMode == -2 && m != RM_MISO && off[0] >= 0 && off[0] == off[1])
    {
      cap.readMode = (int8_t)m;
      cap.ramBitOff = off[0];
    }
  }
  if (cap.readMode >= 0)
  {
    cap.regBitOff = cap.ramBitOff >= 8 ? cap.ramBitOff - 8 : cap.ramBitOff;
    logCap("lettura", "%s", readModeName(cap.readMode));
    logCap("ram_bit_offset", "%ld (8 = il byte dummy del datasheet)", (long)cap.ramBitOff);
  }
  else logCap("lettura", "nessuna: le fasi che leggono verranno saltate");
}

static bool needReadPath()
{
  if (cap.readMode == -1) phase11();
  return cap.readMode >= 0;
}

/** Temperatura del registro 0x1B, già caricata da un 0xF7 o da un 0xB1. */
static bool readPanelTemp(float* out)
{
  if (cap.readMode < 0) return false;
  readRaw(0x1B, raw, 4, (uint8_t)cap.readMode);
  int16_t v = (int16_t)((((uint16_t)regByte(0) << 8) | regByte(1)) >> 4);
  if (v & 0x0800) v = (int16_t)(v - 4096);
  *out = (float)v / 16.0f;
  return true;
}

static void logPanelTemp()
{
  float tc;
  if (readPanelTemp(&tc)) logLine("temperatura del pannello %.1f C (sensore interno, +-2 C)", (double)tc);
}

static void readOptions()
{
  readRaw(0x2D, raw, 14, (uint8_t)cap.readMode);
  for (uint8_t i = 0; i < 11; ++i) cap.opt[i] = regByte(i);
  cap.optValid = true;
  logHex("0x2D", cap.opt, 11);
  logCap("modo_display_ws", "%02X %02X %02X %02X %02X", cap.opt[2], cap.opt[3], cap.opt[4], cap.opt[5], cap.opt[6]);
  logCap("pingpong_otp", "%s", (cap.opt[6] & 0x40) ? "acceso" : "spento");
  logCap("versione_waveform", "%02X %02X %02X %02X", cap.opt[7], cap.opt[8], cap.opt[9], cap.opt[10]);
}

static void phase12()
{
  if (!needReadPath()) { logLine("nessun percorso di lettura: fase saltata"); return; }
  const uint8_t m = (uint8_t)cap.readMode;
  uint8_t first = 0;
  bool same = true;
  for (uint8_t i = 0; i < 5; ++i)
  {
    readRaw(0x2F, raw, 3, m);
    const uint8_t st = regByte(0);
    if (i == 0) first = st; else if (st != first) same = false;
    logLine("0x2F lettura %u: 0x%02X", (unsigned)(i + 1), st);
  }
  logCap("stato_0x2F", "0x%02X chip_id %u%s", first, (unsigned)(first & 0x03), same ? "" : " (letture diverse)");
  runSequence(0xB1, 2000);
  float tc;
  if (readPanelTemp(&tc)) logCap("temperatura_pannello", "%.1f C", (double)tc);
  readRaw(0x2E, raw, 12, m);
  uint8_t id[10];
  for (uint8_t i = 0; i < 10; ++i) id[i] = regByte(i);
  logHex("0x2E", id, 10);
  logCap("user_id", "%02X%02X%02X%02X%02X%02X%02X%02X%02X%02X",
         id[0], id[1], id[2], id[3], id[4], id[5], id[6], id[7], id[8], id[9]);
  readOptions();
}

static bool needOptions()
{
  if (!needReadPath()) return false;
  if (!cap.optValid) readOptions();
  return cap.optValid;
}

static void phase13()
{
  if (!needReadPath()) { logLine("nessun percorso di lettura: fase saltata"); return; }
  Table ref;
  buildPartial(ref, BASE);
  initPanel();
  loadWaveform(ref, 0xC0, true);
  readRaw(0x33, raw, sizeof(raw), (uint8_t)cap.readMode);
  const int32_t off = findPattern(raw, sizeof(raw), ref.b, LUT_BYTES, 200 * 8);
  logHex("0x33", raw, 160);
  if (off < 0)
  {
    cap.lutRead = 0;
    logCap("lettura_lut_0x33", "no: i 105 byte scritti non compaiono nella risposta");
  }
  else
  {
    cap.lutRead = 1;
    cap.lutBitOff = off;
    cap.lutVoltages = byteAt(raw, off + 106 * 8) == ref.b[106] &&
                      byteAt(raw, off + 107 * 8) == ref.b[107] &&
                      byteAt(raw, off + 108 * 8) == ref.b[108];
    logCap("lettura_lut_0x33", "si', scostamento %ld bit", (long)off);
    logCap("lettura_lut_tensioni", "%s", cap.lutVoltages ? "si', byte 106..108" : "no");
  }
  writeCommand(0x3C); writeData(0x01);
}

static bool needLutRead()
{
  if (!needReadPath()) return false;
  if (cap.lutRead == -1) phase13();
  return cap.lutRead == 1;
}

/** Legge la waveform che è nel registro adesso. */
static void readRegisterLut(Table& t)
{
  readRaw(0x33, raw, sizeof(raw), (uint8_t)cap.readMode);
  for (uint16_t i = 0; i < BYTES; ++i) t.b[i] = byteAt(raw, (uint32_t)cap.lutBitOff + 8u * i);
  if (!cap.lutVoltages)
  {
    // Tensioni non leggibili: per i conti di durata e carica si usano i POR.
    t.b[105] = 0; t.b[106] = VSH1_POR; t.b[107] = VSH2_POR; t.b[108] = VSL_POR; t.b[109] = 0;
  }
}

static void phase14()
{
  if (!needLutRead()) { logLine("0x33 non leggibile: fase saltata"); return; }
  initPanel();
  runSequence(0xB1, 2000);
  logPanelTemp();
  readRegisterLut(cap.stock);
  cap.stockValid = true;
  logHex("LUT fabbrica", cap.stock.b, BYTES);
  logTableSummary(cap.stock, "fabbrica, temperatura attuale");
  logCap("fabbrica_frame", "%lu", (unsigned long)totalFrames(cap.stock));
  logCap("fabbrica_ms_stimati", "%.0f (il pieno misura ~24000 a 20 C)", (double)durationMs(cap.stock));
}

static bool needStock()
{
  if (!cap.stockValid) phase14();
  return cap.stockValid;
}

static void phase15()
{
  if (!needLutRead()) { logLine("0x33 non leggibile: fase saltata"); return; }
  static const int8_t TEMPS[] = { 0, 5, 10, 15, 18, 20, 22, 25, 28, 30, 35, 40 };
  uint32_t hashes[sizeof(TEMPS)];
  initPanel();
  for (uint8_t i = 0; i < sizeof(TEMPS); ++i)
  {
    const int16_t r = (int16_t)(TEMPS[i] * 16);
    writeCommand(0x18); writeData(0x48);
    writeCommand(0x1A); writeData((uint8_t)((r >> 4) & 0xFF)); writeData((uint8_t)((r << 4) & 0xF0));
    runSequence(0x91, 2000);
    Table t;
    readRegisterLut(t);
    hashes[i] = hash(t.b, LUT_BYTES);
    int8_t same = -1;
    for (uint8_t j = 0; j < i; ++j) if (hashes[j] == hashes[i]) { same = (int8_t)j; break; }
    if (same >= 0)
    {
      logLine("%d C: uguale a %d C", (int)TEMPS[i], (int)TEMPS[same]);
      continue;
    }
    char label[24];
    snprintf(label, sizeof(label), "fabbrica %d C", (int)TEMPS[i]);
    logHex(label, t.b, BYTES);
    logTableSummary(t, label);
  }
  writeCommand(0x18); writeData(0x80);
  runSequence(0xB1, 2000);
}

/** Una passata di prova con LUT nulla: nessun pixel pilotato, conta solo il BUSY. */
static int32_t nullProbe(Table& t, const char* caption)
{
  loadWaveform(t, 0xC0, true);
  const int32_t ms = runFromRegister(0xCC, 20000);
  powerOff();
  measure(caption, 0xCC, ms, durationMs(t));
  return ms;
}

static void phase16()
{
  initPanel();
  fillPlane(0x24, true);
  fillPlane(0x26, true);   // tutti i pixel (1,1): LUT3, a zero
  Table t;
  memset(t.b, 0, sizeof(t.b));
  t.b[106] = VSH1_POR; t.b[107] = VSH2_POR; t.b[108] = VSL_POR;
  setAllFr(t, FR50);
  setTp(t, 0, 0, 50);
  const int32_t ms50 = nullProbe(t, "50 frame a 50 Hz");
  setTp(t, 0, 0, 100);
  const int32_t ms100 = nullProbe(t, "100 frame a 50 Hz");
  if (ms50 <= 0 || ms100 <= ms50) { logLine("BUSY non attendibile: fase interrotta"); return; }
  const float slope = (float)(ms100 - ms50) / 50.0f;
  const float icpt = (float)ms50 - 50.0f * slope;
  logCap("ms_per_frame_50hz", "%.2f", (double)slope);
  logCap("intercetta_ms", "%.0f", (double)icpt);
  // Ripetizioni: TP 10 con RP 4 vale 50 frame se il totale è RP + 1.
  setTp(t, 0, 0, 10); setRp(t, 0, 4);
  const int32_t msRp = nullProbe(t, "10 frame, RP 4");
  const float framesRp = ((float)msRp - icpt) / slope;
  logCap("ripetizioni", "%.1f frame per TP 10 e RP 4: %s", (double)framesRp,
         fabsf(framesRp - 50.0f) < 5.0f ? "totale = RP + 1" : (fabsf(framesRp - 40.0f) < 5.0f ? "totale = RP" : "da capire"));
  setRp(t, 0, 0);
  // Codici di frame rate, 100 frame ciascuno.
  static const uint8_t CODES[] = { 0x1, 0x3, 0x4, 0x5, 0x9, 0xA, 0xB, 0xC };
  setTp(t, 0, 0, 100);
  for (uint8_t i = 0; i < sizeof(CODES); ++i)
  {
    setAllFr(t, CODES[i]);
    char caption[32];
    snprintf(caption, sizeof(caption), "100 frame, codice FR %X", CODES[i]);
    const int32_t ms = nullProbe(t, caption);
    const float hz = ms > icpt ? 100000.0f / ((float)ms - icpt) : 0.0f;
    char key[24];
    snprintf(key, sizeof(key), "fr_codice_%X", CODES[i]);
    logCap(key, "%.1f Hz (atteso %.1f)", (double)hz, (double)frHz(CODES[i]));
    if (CODES[i] == FR100) fr100Ok = fabsf(hz - 100.0f) < 15.0f;
  }
  logCap("fr_100hz_usabile", "%s", fr100Ok ? "si'" : "no, i gruppi a 100 Hz tornano a 50");
  // Ordine dei nibble: gruppo 0 da 100 frame, nibble alto 100 Hz e basso 25 Hz.
  setAllFr(t, FR50);
  t.b[100] = 0x41;
  const int32_t msOrd = nullProbe(t, "ordine dei nibble FR");
  const float perFrame = ((float)msOrd - icpt) / 100.0f;
  if (fabsf(perFrame - 10.0f) < 3.0f) { frHighFirst = true; logCap("fr_ordine_nibble", "alto = gruppo pari"); }
  else if (fabsf(perFrame - 40.0f) < 8.0f) { frHighFirst = false; logCap("fr_ordine_nibble", "basso = gruppo pari"); }
  else logCap("fr_ordine_nibble", "ignoto (%.1f ms per frame): resta alto", (double)perFrame);
  cap.frProbed = true;
}

static void needFrProbe()
{
  if (!cap.frProbed) phase16();
}

// ---------------------------------------------------------------------------
// Fase 2: schermate a bande.
// ---------------------------------------------------------------------------
struct BandJob { char name[64]; Table t; uint8_t endMode; bool built; };
static BandJob jobs[BANDS];
static uint8_t jobCount = 0;

static void setJob(uint8_t b, const PartialSpec& s)
{
  strncpy(jobs[b].name, s.name, sizeof(jobs[b].name) - 1);
  jobs[b].name[sizeof(jobs[b].name) - 1] = '\0';
  jobs[b].endMode = s.endMode;
  jobs[b].built = buildPartial(jobs[b].t, s);
}

static void jobsFromSet(const PartialSpec* specs, uint8_t count)
{
  jobCount = count > BANDS ? BANDS : count;
  for (uint8_t b = 0; b < jobCount; ++b) setJob(b, specs[b]);
}

/** Una passata della banda: RAM già scritta, waveform già caricata. */
static int32_t runPass(uint8_t endMode)
{
  int32_t ms;
  if (endMode == END_CF) ms = runFromRegister(0xCF, 10000);
  else
  {
    ms = runFromRegister(0xCC, 10000);
    if (endMode == END_CC_LATE) delay(10000);
    powerOff();
  }
  return ms;
}

/** Controlla e carica la waveform della banda. false se rifiutata. */
static bool loadJob(uint8_t b, bool verbose)
{
  const char* why = jobs[b].built ? lintPartial(jobs[b].t) : "troppi gruppi dopo il bilanciamento";
  if (why) { logLine("LINT  rifiutata: %s", why); return false; }
  if (verbose)
  {
    logLine("LINT  ok");
    logTableSummary(jobs[b].t, jobs[b].name);
    logHex("LUT", jobs[b].t.b, BYTES);
  }
  loadWaveform(jobs[b].t, 0xC0, true);
  return true;
}

/** Scena iniziale col refresh di fabbrica. */
static bool startBandScreen(const char* phase, uint8_t passes, bool withRed, uint8_t* state)
{
  if (!prepareBands(phase, passes)) { logLine("memoria insufficiente per le schermate"); return false; }
  initPanel();
  for (uint8_t b = 0; b < BANDS; ++b) state[b] = 0;
  writeBandScene(state, withRed);
  measure("scena iniziale, fabbrica", 0xF7, factoryRefresh());
  logPanelTemp();
  return true;
}

static void rateBands(uint8_t count, bool withRed, const char* suffix)
{
  char key[24];
  look("ogni banda: zone 1, 3 e griglia bianche, cifre nuove nere; il confronto e' fra bande");
  snprintf(key, sizeof(key), "grigio_z1%s", suffix);
  askDigits(key, "grigio sul blocco della zona 1 (0 nessuno, 1 appena, 2 evidente, 3 forte)", count, 3);
  snprintf(key, sizeof(key), "fantasma_z2%s", suffix);
  askDigits(key, "fantasma delle cifre e alone sulle linee, zona 2 (0..3)", count, 3);
  snprintf(key, sizeof(key), "grigio_z3%s", suffix);
  askDigits(key, "grigio sul blocco alternato, zona 3 (0..3)", count, 3);
  snprintf(key, sizeof(key), "griglia_z4%s", suffix);
  askDigits(key, "celle mai pilotate della griglia ingrigite, zona 4 (0..3)", count, 3);
  snprintf(key, sizeof(key), "nero_z2%s", suffix);
  askDigits(key, "nero delle cifre contro il nero di riferimento a sinistra (0 uguale .. 3 molto piu' chiaro)", count, 3);
  snprintf(key, sizeof(key), "colore%s", suffix);
  askChoice(key, "colore del grigio peggiore: n neutro, r rosato, x nessun grigio", "nrx");
  if (withRed)
  {
    snprintf(key, sizeof(key), "rosso_intatto%s", suffix);
    askYesNo(key, "i testimoni rossi sono intatti in tutte le bande?");
  }
}

/** Schermata standard: una variante per banda, passes passate ciascuna. */
static void runBandScreen(const char* phase, uint8_t passes)
{
  uint8_t state[BANDS];
  if (!startBandScreen(phase, passes, true, state)) return;
  for (uint8_t b = 0; b < jobCount; ++b)
  {
    setBand((uint8_t)(b + 1));
    logLine("variante: %s", jobs[b].name);
    if (!loadJob(b, true)) continue;
    for (uint8_t p = 1; p <= passes; ++p)
    {
      writePartialPass(b, (uint8_t)(p - 1), p);
      char caption[32];
      snprintf(caption, sizeof(caption), "passata %u/%u", (unsigned)p, (unsigned)passes);
      measure(caption, jobs[b].endMode == END_CF ? 0xCF : 0xCC, runPass(jobs[b].endMode), durationMs(jobs[b].t));
      state[b] = p;
    }
  }
  setBand(0);
  rateBands(jobCount, true, "");
}

static void runSetScreen(const char* id, const PartialSpec* specs, uint8_t count)
{
  needFrProbe();
  setPhase(id);
  jobsFromSet(specs, count);
  runBandScreen(id, 5);
}

static void phase21() { runSetScreen("2.1", SPECS_21, sizeof(SPECS_21) / sizeof(SPECS_21[0])); }
static void phase22() { runSetScreen("2.2", SPECS_22, sizeof(SPECS_22) / sizeof(SPECS_22[0])); }
static void phase23() { runSetScreen("2.3", SPECS_23, sizeof(SPECS_23) / sizeof(SPECS_23[0])); }
static void phase24() { runSetScreen("2.4", SPECS_24, sizeof(SPECS_24) / sizeof(SPECS_24[0])); }
static void phase25() { runSetScreen("2.5", SPECS_25, sizeof(SPECS_25) / sizeof(SPECS_25[0])); }

static void phase26()
{
  needFrProbe();
  setPhase("2.6");
  customCount = (uint8_t)askNumber("quante varianti", 1, BANDS, 3);
  for (uint8_t k = 0; k < customCount; ++k)
  {
    setBand((uint8_t)(k + 1));
    ComposeParams c;
    c.vsl        = vslCode((float)askNumber("VSL in volt (positivo)", 9, 15, 15));
    c.leadBlack  = (uint8_t)askNumber("frame di nero iniziale", 0, 60, 0);
    c.actFrames  = (uint8_t)(askNumber("frame di attivazione alternata (multiplo di 4)", 0, 200, 68) & ~3);
    c.actFr      = askNumber("frequenza dei frame di attivazione in Hz", 50, 100, 100) >= 100 ? FR100 : FR50;
    c.pulses     = (uint8_t)askNumber("impulsi di bianco", 0, 12, 0);
    c.pulseOn    = (uint8_t)askNumber("frame di ogni impulso", 1, 20, 3);
    c.pulseOff   = (uint8_t)askNumber("frame di pausa dopo ogni impulso", 0, 20, 2);
    c.restFrames = (uint8_t)askNumber("pausa a 0 V prima della formazione", 0, 30, 0);
    c.formFrames = (uint8_t)askNumber("frame di formazione finale", 0, 80, 25);
    snprintf(customNames[k], sizeof(customNames[k]), "personalizzata %u", (unsigned)(k + 1));
    compose(customSpecs[k], c, customNames[k]);
  }
  setBand(0);
  jobsFromSet(customSpecs, customCount);
  runBandScreen("2.6", 5);
}

static bool buildStockSpecs()
{
  if (!needStock()) return false;
  stockSpecs[0] = BASE;
  const bool a = specFromStock(stockSpecs[1], cap.stock, false, "pilotaggio di fabbrica, fasi intere");
  const bool b = specFromStock(stockSpecs[2], cap.stock, true, "pilotaggio di fabbrica, fasi dimezzate");
  stockSpecsValid = a && b;
  return stockSpecsValid;
}

static void phase27()
{
  needFrProbe();
  setPhase("2.7");
  if (!buildStockSpecs()) { logLine("waveform di fabbrica non disponibile o senza pilotaggio: fase saltata"); return; }
  jobsFromSet(stockSpecs, 3);
  runBandScreen("2.7", 5);
}

/** Variante per numero, es. "2.3-4". */
static bool specById(const char* id, PartialSpec& out)
{
  const char* dash = strchr(id, '-');
  if (!dash) return false;
  const uint8_t band = (uint8_t)atoi(dash + 1);
  char set[8];
  const size_t len = (size_t)(dash - id);
  if (band < 1 || len >= sizeof(set)) return false;
  memcpy(set, id, len); set[len] = '\0';
  for (uint8_t i = 0; i < sizeof(SETS) / sizeof(SETS[0]); ++i)
    if (strcmp(set, SETS[i].id) == 0 && band <= SETS[i].count) { out = SETS[i].specs[band - 1]; return true; }
  if (strcmp(set, "2.6") == 0 && band <= customCount) { out = customSpecs[band - 1]; return true; }
  if (strcmp(set, "2.7") == 0 && band <= 3 && (stockSpecsValid || buildStockSpecs())) { out = stockSpecs[band - 1]; return true; }
  return false;
}

static void phase28()
{
  needFrProbe();
  setPhase("2.8");
  char line[64];
  jobCount = 0;
  while (jobCount == 0)
  {
    flushInput();
    Serial.printf("[2.8] varianti da confrontare, numeri separati da spazio (es. 2.3-4 2.1-1), al massimo 7: ");
    readLine(line, sizeof(line));
    Serial.println(line);
    char* save = nullptr;
    for (char* tok = strtok_r(line, " ", &save); tok && jobCount < BANDS; tok = strtok_r(nullptr, " ", &save))
    {
      PartialSpec s;
      if (specById(tok, s)) { setJob(jobCount, s); ++jobCount; }
      else logLine("variante %s sconosciuta: ignorata", tok);
    }
  }
  const long interval = askNumber("minuti fra un passo e l'altro (5 come sul dispositivo)", 0, 10, 0);
  const bool withRed = askYesNo("con_rosso", "scena col testimone rosso? (n = tutta in bianco e nero)");
  const uint8_t passes = 10;
  uint8_t state[BANDS];
  if (!startBandScreen("2.8", passes, withRed, state)) return;
  bool ok[BANDS];
  for (uint8_t step = 1; step <= passes; ++step)
  {
    for (uint8_t b = 0; b < jobCount; ++b)
    {
      setBand((uint8_t)(b + 1));
      if (step == 1) { logLine("variante: %s", jobs[b].name); ok[b] = loadJob(b, true); }
      else if (ok[b]) ok[b] = loadJob(b, false);
      if (!ok[b]) continue;
      writePartialPass(b, (uint8_t)(step - 1), step);
      char caption[32];
      snprintf(caption, sizeof(caption), "passo %u/%u", (unsigned)step, (unsigned)passes);
      measure(caption, jobs[b].endMode == END_CF ? 0xCF : 0xCC, runPass(jobs[b].endMode), durationMs(jobs[b].t));
      state[b] = step;
    }
    setBand(0);
    if (step == 3 || step == 6 || step == 10)
    {
      char suffix[8];
      snprintf(suffix, sizeof(suffix), "_p%u", (unsigned)step);
      logLine("controllo dopo %u passi", (unsigned)step);
      rateBands(jobCount, withRed, suffix);
    }
    if (step < passes && interval > 0) countdown((uint32_t)interval * 60u, "attesa prima del passo successivo");
  }
}

static void phase29()
{
  needFrProbe();
  setPhase("2.9");
  if (!needOptions()) { logLine("opzioni 0x2D non leggibili: senza i valori di fabbrica 0x37 non si riscrive"); return; }
  uint8_t state[BANDS];
  if (!startBandScreen("2.9", 2, true, state)) return;
  jobCount = 2;
  setJob(0, BASE);
  setJob(1, BASE);
  const uint8_t f = cap.opt[6];
  const uint8_t reg37[10] = { cap.opt[0], cap.opt[2], cap.opt[3], cap.opt[4], cap.opt[5],
                              (uint8_t)(f | 0x40), cap.opt[7], cap.opt[8], cap.opt[9], cap.opt[10] };
  // Banda 1: ping-pong acceso, la seconda passata scrive solo 0x24.
  setBand(1);
  writeCommand(0x37);
  for (uint8_t i = 0; i < 10; ++i) writeData(reg37[i]);
  if (loadJob(0, true))
  {
    writePartialPass(0, 0, 1);
    measure("passata 1, ping-pong acceso", 0xCC, runPass(END_CC));
    writeNewOnly(0, 2);
    measure("passata 2, solo 0x24", 0xCC, runPass(END_CC));
  }
  // Banda 2: ping-pong come da fabbrica, due passate normali.
  setBand(2);
  writeCommand(0x37);
  for (uint8_t i = 0; i < 10; ++i) writeData(i == 5 ? f : reg37[i]);
  if (loadJob(1, false))
  {
    writePartialPass(1, 0, 1);
    measure("passata 1, controllo", 0xCC, runPass(END_CC));
    writePartialPass(1, 1, 2);
    measure("passata 2, controllo", 0xCC, runPass(END_CC));
  }
  setBand(0);
  look("banda 1 = ping-pong, banda 2 = controllo: la zona 3 deve essere nera in entrambe");
  const bool same = askYesNo("pingpong_uguale", "la banda 1 e' uguale alla banda 2?");
  logCap("ram_pingpong", "%s", same ? "funziona: 0x26 si aggiorna da sola" : "no");
}

// ---------------------------------------------------------------------------
// Fase 3: refresh pieni.
// ---------------------------------------------------------------------------
static uint8_t sceneIdx = 0;

/**
 * Una prova di pieno: scena precedente col refresh di fabbrica (foto), scena
 * nuova con la waveform in prova, voti, poi recupero col refresh di fabbrica.
 * fromStock: la waveform viene da quella letta, quindi 0xB1 carica le tensioni di
 * fabbrica e 0x32 sovrascrive solo i 105 byte; altrimenti si scrivono anche le
 * tre tensioni di sorgente.
 */
static void fullTrial(char letter, const char* name, const Table& t, bool fromStock, bool withRed)
{
  setTrial(letter);
  logLine("prova: %s", name);
  const char* why = lintFull(t, fromStock ? &cap.stock : nullptr);
  if (why) { logLine("LINT  rifiutata: %s", why); return; }
  logLine("LINT  ok");
  logTableSummary(t, name);
  logHex("LUT", t.b, BYTES);
  if (!rowBuf) rowBuf = (uint8_t*)malloc((size_t)ROW_BYTES * BAND_H);
  initPanel();
  writeChart((uint8_t)(sceneIdx % 3), phaseTag, withRed);
  measure("scena precedente, fabbrica", 0xF7, factoryRefresh());
  logPanelTemp();
  look("scena di riferimento: fotografala se vuoi confrontare il rosso");
  waitKey();
  ++sceneIdx;
  writeChart((uint8_t)(sceneIdx % 3), phaseTag, withRed);
  runSequence(0xB1, 2000);
  loadWaveform(t, 0x01, !fromStock);
  measure(name, 0xC7, runFromRegister(0xC7, 120000), durationMs(t));
  look("la scena nuova: blocchi, testo e linee; restano tracce della precedente?");
  if (withRed) askDigits("rosso_perso", "perdita di rosso del blocco rosso (0 nessuna, 1 lieve, 2 evidente, 3 oltre il 25%)", 1, 3);
  askDigits("fantasmi", "fantasmi della scena precedente (0 nessuno .. 3 forti)", 1, 3);
  askDigits("nero", "nero del blocco e del testo (0 pieno .. 3 grigio)", 1, 3);
  askDigits("bianco", "bianco del fondo (0 pulito .. 3 sporco)", 1, 3);
  measure("recupero, fabbrica", 0xF7, factoryRefresh());
  askYesNo("recupero", "dopo il refresh di fabbrica il vetro e' pulito?");
}

static bool needStockOrSay()
{
  if (needStock()) return true;
  logLine("waveform di fabbrica non leggibile: fase saltata");
  return false;
}

static void phase31()
{
  setPhase("3.1");
  if (!needStockOrSay()) return;
  fullTrial('a', "replica della fabbrica, 0xC7", cap.stock, true, true);
  const bool same = askYesNo("replica_identica", "la prova e' uguale a un refresh di fabbrica?");
  logCap("replica", "%s", same ? "uguale" : "diversa");
}

static void phase32()
{
  setPhase("3.2");
  if (!needStockOrSay()) return;
  if (!rowBuf) rowBuf = (uint8_t*)malloc((size_t)ROW_BYTES * BAND_H);
  for (uint8_t g = 0; g < GROUPS; ++g)
  {
    if (groupFrames(cap.stock, g) == 0) continue;
    setTrial((char)('a' + g));
    Table t = cap.stock;
    soloGroup(t, g);
    bool ok = true;
    for (uint8_t lut = 0; lut < 4; ++lut)
      if (fabsf(dc(t, lut)) > DC_SINGLE_MAX) ok = false;
    logLine("gruppo %u da solo, ruolo stimato %s", (unsigned)g, roleName(groupRole(cap.stock, g)));
    if (!ok) { logLine("LINT  rifiutato: carica di una LUT oltre %.0f V*frame", (double)DC_SINGLE_MAX); continue; }
    logTableSummary(t, "gruppo solo");
    initPanel();
    writeChart((uint8_t)(sceneIdx % 3), phaseTag, true);
    measure("scena precedente, fabbrica", 0xF7, factoryRefresh());
    ++sceneIdx;
    writeChart((uint8_t)(sceneIdx % 3), phaseTag, true);
    runSequence(0xB1, 2000);
    loadWaveform(t, 0x01, false);
    measure("gruppo solo", 0xC7, runFromRegister(0xC7, 120000), durationMs(t));
    char key[16];
    snprintf(key, sizeof(key), "gruppo_%u", (unsigned)g);
    const char c = askChoice(key, "cosa ha fatto: l lampeggio, n nero, b bianco, r rosso, m misto, 0 niente", "lnbrm0");
    char capKey[20];
    snprintf(capKey, sizeof(capKey), "ruolo_gruppo_%u", (unsigned)g);
    logCap(capKey, "stimato %s, visto %c", roleName(groupRole(cap.stock, g)), c);
  }
  setBand(0);
  measure("chiusura, fabbrica", 0xF7, factoryRefresh());
}

static void phase33()
{
  setPhase("3.3");
  if (!needStockOrSay()) return;
  static const uint8_t CODES[] = { FR75, FR100, FR125 };
  static const char* const NAMES[] = { "fabbrica a 75 Hz", "fabbrica a 100 Hz", "fabbrica a 125 Hz" };
  for (uint8_t i = 0; i < 3; ++i)
  {
    Table t = cap.stock;
    setAllFr(t, CODES[i]);
    fullTrial((char)('a' + i), NAMES[i], t, true, true);
  }
}

static void phase34()
{
  setPhase("3.4");
  if (!needStockOrSay()) return;
  static const char* const NAMES[] = { "scuotimento a una ripetizione", "+ rosso dimezzato", "+ pilotaggio dimezzato" };
  for (uint8_t step = 1; step <= 3; ++step)
  {
    Table t = cap.stock;
    noRepeats(t, step);
    fullTrial((char)('a' + step - 1), NAMES[step - 1], t, true, true);
  }
}

static void phase35()
{
  setPhase("3.5");
  if (!needStockOrSay()) return;
  for (uint8_t i = 0; i < 2; ++i)
  {
    Table t = cap.stock;
    bwHoldRed(t, i == 1);
    fullTrial((char)('a' + i), i ? "B/N rosso fermo, pilotaggio dimezzato" : "B/N rosso fermo", t, true, true);
  }
}

static void phase36()
{
  needFrProbe();
  setPhase("3.6");
  struct Trial { uint8_t k; uint8_t fr; const char* name; };
  static const Trial TRIALS[] =
  {
    { 10, FR50,  "BWR sintetica, rosso x10, 50 Hz" },
    { 20, FR50,  "BWR sintetica, rosso x20, 50 Hz" },
    { 40, FR50,  "BWR sintetica, rosso x40, 50 Hz" },
    { 20, FR100, "BWR sintetica, rosso x20, 100 Hz" },
  };
  for (uint8_t i = 0; i < sizeof(TRIALS) / sizeof(TRIALS[0]); ++i)
  {
    Table t;
    syntheticBwr(t, TRIALS[i].k, (TRIALS[i].fr == FR100 && !fr100Ok) ? FR50 : TRIALS[i].fr);
    fullTrial((char)('a' + i), TRIALS[i].name, t, false, true);
  }
}

static void phase37()
{
  needFrProbe();
  setPhase("3.7");
  struct Trial { uint8_t act; uint8_t m; const char* name; };
  static const Trial TRIALS[] =
  {
    {  40, 14, "B/N, attivazione 40, inversione 14+14 (~1,0 s)" },
    {  60, 22, "B/N, attivazione 60, inversione 22+22 (~1,5 s)" },
    {  80, 28, "B/N, attivazione 80, inversione 28+28 (~2,0 s)" },
    { 120, 45, "B/N, attivazione 120, inversione 45+45 (~3,0 s)" },
    {   0, 25, "B/N, senza attivazione, inversione 25+25 (~1,1 s)" },
  };
  for (uint8_t i = 0; i < sizeof(TRIALS) / sizeof(TRIALS[0]); ++i)
  {
    Table t;
    bwFull(t, TRIALS[i].act, FR100, TRIALS[i].m);
    fullTrial((char)('a' + i), TRIALS[i].name, t, false, false);
  }
  setTrial('f');
  if (!askYesNo("deriva_eseguita", "eseguire 10 pieni B/N di fila con la prova c (circa 4 minuti)?")) return;
  Table t;
  bwFull(t, TRIALS[2].act, FR100, TRIALS[2].m);
  if (lintFull(t, nullptr)) return;
  initPanel();
  for (uint8_t i = 0; i < 10; ++i)
  {
    ++sceneIdx;
    writeChart((uint8_t)(sceneIdx % 3), phaseTag, false);
    runSequence(0xB1, 2000);
    loadWaveform(t, 0x01, true);
    char caption[24];
    snprintf(caption, sizeof(caption), "pieno B/N %u/10", (unsigned)(i + 1));
    measure(caption, 0xC7, runFromRegister(0xC7, 120000), durationMs(t));
  }
  look("dopo 10 pieni B/N: il nero e il bianco sono ancora neutri?");
  askYesNo("nero_rossastro", "il nero o il fondo hanno preso una tinta rossastra?");
  measure("chiusura, fabbrica", 0xF7, factoryRefresh());
}

// ---------------------------------------------------------------------------
// Fase 4: riepilogo.
// ---------------------------------------------------------------------------
static void phase4()
{
  setPhase("4");
  Serial.println();
  Serial.println("== riepilogo: capacita' ==");
  for (uint8_t i = 0; i < capCount; ++i) Serial.printf("  [%s] %s\n", caps[i].tag, caps[i].text);
  Serial.println("== riepilogo: risposte ==");
  for (uint8_t i = 0; i < seenCount; ++i) Serial.printf("  [%s] %s\n", seens[i].tag, seens[i].text);
  Serial.println("== riepilogo: misure ==");
  for (uint8_t i = 0; i < measCount; ++i) Serial.printf("  [%s] %s\n", meas[i].tag, meas[i].text);
  initPanel();
  fillPlane(0x24, true);
  fillPlane(0x26, false);
  measure("schermo bianco, fabbrica", 0xF7, factoryRefresh());
  powerOff();
}

// ---------------------------------------------------------------------------
// Percorso guidato.
// ---------------------------------------------------------------------------
struct Phase { const char* id; const char* title; const char* cost; void (*fn)(); };

static const Phase PHASES[] =
{
  { "1.1", "percorso di lettura (0x27 a testo noto)",                     "~5 s",     phase11 },
  { "1.2", "stato, temperatura, user ID, opzioni OTP",                    "~5 s",     phase12 },
  { "1.3", "lettura della LUT con 0x33 a testo noto",                     "~2 s",     phase13 },
  { "1.4", "waveform di fabbrica della temperatura attuale",              "~2 s",     phase14 },
  { "1.5", "waveform di fabbrica per fascia di temperatura",              "~10 s",    phase15 },
  { "1.6", "frame rate per gruppo e ripetizioni, col BUSY",               "~40 s",    phase16 },
  { "2.1", "partial: tensione del bianco (VSL)",                          "~3 min",   phase21 },
  { "2.2", "partial: bianco a impulsi",                                   "~4 min",   phase22 },
  { "2.3", "partial: attivazione alternata (Zhang)",                      "~4 min",   phase23 },
  { "2.4", "partial: scuotimento, pause, ritocco dei bianchi fermi",      "~4 min",   phase24 },
  { "2.5", "partial: fine passata e power off",                           "~2 min",   phase25 },
  { "2.6", "partial: varianti scritte dal seriale",                       "variabile", phase26 },
  { "2.7", "partial: pilotaggio della fabbrica sui soli pixel cambiati",  "~2 min",   phase27 },
  { "2.8", "partial: catena di 10 passate",                               "2-60 min", phase28 },
  { "2.9", "RAM ping-pong di 0x37",                                       "~1 min",   phase29 },
  { "3.1", "pieno: replica della fabbrica dal registro",                  "~2 min",   phase31 },
  { "3.2", "pieno: un gruppo alla volta della fabbrica",                  "~6 min",   phase32 },
  { "3.3", "pieno: frame rate 75 / 100 / 125 Hz",                         "~5 min",   phase33 },
  { "3.4", "pieno: meno ripetizioni (tipo NO_REPEATS)",                   "~5 min",   phase34 },
  { "3.5", "pieno B/N col rosso fermo (tipo FAST_NO_REDS)",               "~4 min",   phase35 },
  { "3.6", "pieno BWR scritto da zero",                                   "~6 min",   phase36 },
  { "3.7", "pieno B/N scritto da zero, senza rosso",                      "~7 min",   phase37 },
  { "4",   "riepilogo",                                                   "~1 min",   phase4  },
};
static const uint8_t PHASE_COUNT = sizeof(PHASES) / sizeof(PHASES[0]);
static uint8_t nextPhase = 0;

static void printPhaseList()
{
  Serial.println();
  Serial.println("== partial_refresh: fasi ==");
  for (uint8_t i = 0; i < PHASE_COUNT; ++i)
    Serial.printf("  %-4s %-58s %s\n", PHASES[i].id, PHASES[i].title, PHASES[i].cost);
}

static int8_t phaseIndex(const char* id)
{
  for (uint8_t i = 0; i < PHASE_COUNT; ++i) if (strcmp(id, PHASES[i].id) == 0) return (int8_t)i;
  return -1;
}

static void runPhase(uint8_t i)
{
  setPhase(PHASES[i].id);
  Serial.printf("\n== %s  %s ==\n", PHASES[i].id, PHASES[i].title);
  PHASES[i].fn();
  setPhase(PHASES[i].id);
  powerOff();
  Serial.printf("[%s] fase conclusa\n", PHASES[i].id);
}

void setup()
{
  Serial.begin(115200);
  delay(1500);
  busBegin();
  Serial.println();
  Serial.println("partial_refresh - SOLUM 9.7\" SSD1677: capacita' del partial e del refresh pieno");
  Serial.println("Registrare il seriale con tools/registra_run.py. Ogni riga porta il numero di fase,");
  Serial.println("lo stesso disegnato sul vetro. Le waveform passano un controllo di carica e tensione");
  Serial.println("prima dell'upload; ogni schermata si chiude con un refresh di fabbrica.");
  printPhaseList();
}

void loop()
{
  if (busHalted) { delay(1000); return; }
  char line[16];
  if (nextPhase >= PHASE_COUNT)
  {
    flushInput();
    Serial.printf("\n[fine] numero di una fase da ripetere, oppure invio per rivedere l'elenco: ");
    readLine(line, sizeof(line));
    Serial.println(line);
    const int8_t i = phaseIndex(line);
    if (i >= 0) { runPhase((uint8_t)i); nextPhase = PHASE_COUNT; }
    else { printPhaseList(); nextPhase = 0; }
    return;
  }
  const Phase& ph = PHASES[nextPhase];
  flushInput();
  Serial.printf("\n[%s] %s (%s): invio = esegui, s = salta, q = riepilogo, oppure il numero di una fase: ",
                ph.id, ph.title, ph.cost);
  readLine(line, sizeof(line));
  Serial.println(line);
  if (line[0] == '\0') { runPhase(nextPhase); ++nextPhase; return; }
  if (strcmp(line, "s") == 0) { Serial.printf("[%s] saltata\n", ph.id); ++nextPhase; return; }
  if (strcmp(line, "q") == 0) { nextPhase = (uint8_t)(PHASE_COUNT - 1); return; }
  const int8_t i = phaseIndex(line);
  if (i >= 0) { runPhase((uint8_t)i); nextPhase = (uint8_t)(i + 1); return; }
  Serial.printf("[%s] risposta non riconosciuta\n", ph.id);
}
