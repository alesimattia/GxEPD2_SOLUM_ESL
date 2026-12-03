// =============================================================================
// Waveform.h — il waveform setting da 110 byte dell'SSD1677: decodifica,
// costruzione delle varianti del partial, trasformazioni della waveform di
// fabbrica e controlli prima dell'upload.
//
// Nessuna dipendenza da Arduino: si compila anche su host, così i conti di
// durata e di carica si verificano senza il pannello.
//
// Layout (SSD1677 §6.7, Figura 6-6):
//   byte   0.. 49   VS: dieci byte per LUT0..LUT4, fasi A..D da 2 bit, A nei bit 7..6
//   byte  50.. 99   dieci gruppi da { TP[A], TP[B], TP[C], TP[D], RP }
//   byte 100..104   frame rate, un nibble per gruppo
//   byte     105    VGH                                                  0x03
//   byte 106..108   VSH1, VSH2, VSL                                      0x04
//   byte     109    VCOM                                                 0x2C
// 0x32 scrive i byte 0..104; le tensioni hanno comandi propri.
//
// Indice di LUT = (bit di 0x26, bit di 0x24). Nel partial 0x26 porta il frame
// precedente e 0x24 il nuovo: LUT0 (0,0) nero fermo, LUT1 (0,1) nero->bianco,
// LUT2 (1,0) bianco->nero, LUT3 (1,1) bianco fermo. In un refresh pieno 0x26 è
// l'accent: LUT0 nero, LUT1 bianco, LUT2 e LUT3 rosso.
//
// Author: Mattia Alesi
// =============================================================================

#ifndef PARTIAL_REFRESH_WAVEFORM_H
#define PARTIAL_REFRESH_WAVEFORM_H

#include <stdint.h>
#include <string.h>
#include <stdio.h>
#include <math.h>

namespace Wf {

// Livelli di sorgente, Table 6-6: 00 VSS, 01 VSH1, 10 VSL, 11 VSH2.
static const uint8_t S = 0, H = 1, L = 2, R = 3;

static const uint8_t  GROUPS    = 10;
static const uint8_t  LUTS      = 5;
static const uint16_t BYTES     = 110;
static const uint16_t LUT_BYTES = 105;

// Codici di frame rate (SSD1683 Table 6-7; sull'SSD1677 li verifica la fase 1.6).
static const uint8_t FR25 = 0x1, FR50 = 0x2, FR75 = 0x3, FR100 = 0x4, FR125 = 0x5;

// Valori POR delle tensioni, i tetti di questo sketch.
static const uint8_t VSH1_POR = 0x41;   // 15 V
static const uint8_t VSH2_POR = 0xA8;   // 5 V
static const uint8_t VSL_POR  = 0x32;   // -15 V

/** Rampa di clock e analog dentro la sequenza di 0x22, misurata a 82-83 ms. */
static const float RAMP_MS = 83.0f;

/** Tetto di durata di un partial, scelto dall'utente: ~3 s. */
static const float PARTIAL_MAX_MS = 3000.0f + RAMP_MS;

/** Tolleranza di carica (V·frame a 50 Hz): un frame a 15 V, la soglia di
 *  epaper-lut-research per una coppia di transizioni o per una LUT piena. */
static const float DC_TOL = 15.0f;

/** Carica massima di una sola transizione del partial: 40 frame a 15 V. Il
 *  partial del driver ne porta 120, la variante a spinte più lunga 510. */
static const float DC_SINGLE_MAX = 600.0f;

/**
 * Ordine dei nibble del frame rate: true = il gruppo pari sta nel nibble alto.
 * Il datasheet non lo dice; la fase 1.6 lo misura col BUSY e lo aggiorna.
 */
static bool frHighFirst = true;

/** false se la fase 1.6 ha visto che il codice 100 Hz non accorcia i frame:
 *  i gruppi a 100 Hz delle varianti tornano a 50 Hz. */
static bool fr100Ok = true;

struct Table { uint8_t b[BYTES]; };

// ---------------------------------------------------------------------------
// Accesso ai campi.
// ---------------------------------------------------------------------------

inline uint8_t level(const Table& t, uint8_t lut, uint8_t g, uint8_t p)
{
  return (uint8_t)((t.b[lut * 10 + g] >> (6 - 2 * p)) & 0x03);
}

inline void setLevel(Table& t, uint8_t lut, uint8_t g, uint8_t p, uint8_t v)
{
  uint8_t& x = t.b[lut * 10 + g];
  const uint8_t sh = (uint8_t)(6 - 2 * p);
  x = (uint8_t)((x & ~(0x03 << sh)) | ((v & 0x03) << sh));
}

inline uint8_t tp(const Table& t, uint8_t g, uint8_t p) { return t.b[50 + 5 * g + p]; }
inline uint8_t rp(const Table& t, uint8_t g)            { return t.b[50 + 5 * g + 4]; }
inline void setTp(Table& t, uint8_t g, uint8_t p, uint8_t v) { t.b[50 + 5 * g + p] = v; }
inline void setRp(Table& t, uint8_t g, uint8_t v)            { t.b[50 + 5 * g + 4] = v; }

inline uint8_t frCode(const Table& t, uint8_t g)
{
  const uint8_t v = t.b[100 + g / 2];
  const bool high = ((g & 1) == 0) == frHighFirst;
  return high ? (uint8_t)(v >> 4) : (uint8_t)(v & 0x0F);
}

inline void setFr(Table& t, uint8_t g, uint8_t code)
{
  uint8_t& v = t.b[100 + g / 2];
  const bool high = ((g & 1) == 0) == frHighFirst;
  if (high) v = (uint8_t)((v & 0x0F) | (code << 4));
  else      v = (uint8_t)((v & 0xF0) | (code & 0x0F));
}

inline void setAllFr(Table& t, uint8_t code)
{
  for (uint8_t i = 100; i < 105; ++i) t.b[i] = (uint8_t)((code << 4) | code);
}

/** Frame rate in Hz di un codice, 0 se il codice non è nella tabella. */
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

inline bool vshValid(uint8_t code)
{
  return (code >= 0x23 && code <= 0x4B) || (code >= 0x8E && code <= 0xCE);
}

/** VSL in volt (negativo) dal codice di 0x04 byte C: 0x1A = -9 V, 0,5 V ogni 2 codici. */
inline float vslVolts(uint8_t code) { return -(9.0f + 0.25f * (float)(code - 0x1A)); }
inline bool  vslValid(uint8_t code) { return code >= 0x1A && code <= 0x3A; }

/** Codice VSL per una tensione in volt positivi (9..15). */
inline uint8_t vslCode(float volts)
{
  if (volts < 9.0f) volts = 9.0f;
  if (volts > 15.0f) volts = 15.0f;
  return (uint8_t)(0x1A + (int)lroundf((volts - 9.0f) * 4.0f));
}

// ---------------------------------------------------------------------------
// Durata e carica.
// ---------------------------------------------------------------------------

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

/** Durata di un gruppo in ms, -1 se il gruppo ha frame e un codice FR non valido. */
inline float groupMs(const Table& t, uint8_t g)
{
  const uint32_t n = groupFrames(t, g);
  if (n == 0) return 0.0f;
  const float hz = frHz(frCode(t, g));
  if (hz <= 0.0f) return -1.0f;
  return (float)n * 1000.0f / hz;
}

/** Durata stimata della passata: somma dei gruppi più la rampa. -1 se un FR non è valido. */
inline float durationMs(const Table& t)
{
  float ms = RAMP_MS;
  for (uint8_t g = 0; g < GROUPS; ++g)
  {
    const float m = groupMs(t, g);
    if (m < 0.0f) return -1.0f;
    ms += m;
  }
  return ms;
}

inline float levelVolts(const Table& t, uint8_t lvl)
{
  switch (lvl)
  {
    case H: return vshVolts(t.b[106]);
    case L: return vslVolts(t.b[108]);
    case R: return vshVolts(t.b[107]);
    default: return 0.0f;
  }
}

/** Carica netta di una LUT in V·frame a 50 Hz (V·ms / 20): con gruppi a frame
 *  rate diversi conta il tempo, non il numero di frame. */
inline float dc(const Table& t, uint8_t lut)
{
  float sum = 0.0f;
  for (uint8_t g = 0; g < GROUPS; ++g)
  {
    const float hz = frHz(frCode(t, g));
    if (hz <= 0.0f) continue;
    const float frameScale = 50.0f / hz;
    float grp = 0.0f;
    for (uint8_t p = 0; p < 4; ++p)
      grp += levelVolts(t, level(t, lut, g, p)) * (float)tp(t, g, p);
    sum += grp * frameScale * (float)(rp(t, g) + 1);
  }
  return sum;
}

inline bool lutIsZero(const Table& t, uint8_t lut)
{
  for (uint8_t g = 0; g < GROUPS; ++g)
    if (t.b[lut * 10 + g]) return false;
  return true;
}

/** true se la LUT usa il livello lvl in una fase che ha frame. */
inline bool usesLevel(const Table& t, uint8_t lut, uint8_t lvl)
{
  for (uint8_t g = 0; g < GROUPS; ++g)
  {
    if (groupFrames(t, g) == 0) continue;
    for (uint8_t p = 0; p < 4; ++p)
      if (tp(t, g, p) && level(t, lut, g, p) == lvl) return true;
  }
  return false;
}

// ---------------------------------------------------------------------------
// Ruolo dei gruppi di una waveform piena, per la mappa della fase 3.2.
// I nomi di OpenEPaperLink (NEGATIVE, FASTBLINK, SLOWBLINK, SET,
// IMPROVE_SHARPNESS, IMPROVE_REDS) sono un'ipotesi da confermare sul vetro.
// ---------------------------------------------------------------------------
enum Role : uint8_t { ROLE_EMPTY, ROLE_RED, ROLE_SHAKE, ROLE_PAUSE, ROLE_DRIVE };

inline const char* roleName(Role r)
{
  switch (r)
  {
    case ROLE_EMPTY: return "vuoto";
    case ROLE_RED:   return "rosso";
    case ROLE_SHAKE: return "scuotimento";
    case ROLE_PAUSE: return "pausa";
    default:         return "pilotaggio";
  }
}

inline Role groupRole(const Table& t, uint8_t g)
{
  if (groupFrames(t, g) == 0) return ROLE_EMPTY;
  bool red = false, anyDrive = false, shake = false;
  for (uint8_t lut = 0; lut < 4; ++lut)
  {
    bool hasH = false, hasL = false;
    for (uint8_t p = 0; p < 4; ++p)
    {
      if (!tp(t, g, p)) continue;
      const uint8_t lv = level(t, lut, g, p);
      if (lv == R) red = true;
      if (lv == H) hasH = true;
      if (lv == L) hasL = true;
      if (lv != S) anyDrive = true;
    }
    if (hasH && hasL && rp(t, g) > 0) shake = true;
  }
  if (red) return ROLE_RED;
  if (shake) return ROLE_SHAKE;
  if (!anyDrive) return ROLE_PAUSE;
  return ROLE_DRIVE;
}

// ---------------------------------------------------------------------------
// Varianti del partial: gruppi scritti a mano, con LUT1, LUT2 e LUT3.
// LUT0 e LUT4 restano sempre a zero.
// ---------------------------------------------------------------------------
struct GroupSpec
{
  uint8_t tp[4];
  uint8_t rp;
  uint8_t fr;
  uint8_t l1[4];   // LUT1, nero -> bianco
  uint8_t l2[4];   // LUT2, bianco -> nero
  uint8_t l3[4];   // LUT3, bianco fermo: di solito tutto VSS
};

/** Come finisce la passata: 0 = 0xCC e power off subito (driver), 1 = 0xCC e
 *  power off dopo 10 s, 2 = 0xCF che spegne da sè. */
static const uint8_t END_CC = 0, END_CC_LATE = 1, END_CF = 2;

struct PartialSpec
{
  const char* name;
  uint8_t     vsl;
  uint8_t     endMode;
  uint8_t     n;
  GroupSpec   g[GROUPS];
};

/** Scrive in t i gruppi della spec, senza bilanciamento. Ritorna false se i
 *  gruppi sono troppi. */
inline bool writeGroups(Table& t, const PartialSpec& s, const GroupSpec* lead)
{
  memset(t.b, 0, sizeof(t.b));
  setAllFr(t, FR50);
  const uint8_t offset = lead ? 1 : 0;
  if (s.n + offset > GROUPS) return false;
  for (uint8_t i = 0; i < s.n + offset; ++i)
  {
    const GroupSpec& gs = (lead && i == 0) ? *lead : s.g[i - offset];
    for (uint8_t p = 0; p < 4; ++p)
    {
      setTp(t, i, p, gs.tp[p]);
      setLevel(t, 1, i, p, gs.l1[p]);
      setLevel(t, 2, i, p, gs.l2[p]);
      setLevel(t, 3, i, p, gs.l3[p]);
    }
    setRp(t, i, gs.rp);
    uint8_t fr = gs.fr ? gs.fr : FR50;
    if (fr == FR100 && !fr100Ok) fr = FR50;
    setFr(t, i, fr);
  }
  t.b[105] = 0x00;          // VGH: non si scrive, resta quello dell'OTP
  t.b[106] = VSH1_POR;
  t.b[107] = VSH2_POR;
  t.b[108] = s.vsl ? s.vsl : VSL_POR;
  t.b[109] = 0x00;          // VCOM: non si scrive, resta quello dell'OTP
  return true;
}

/**
 * Costruisce il partial della spec e lo bilancia: se la coppia LUT1 + LUT2 porta
 * più di mezzo frame di carica, aggiunge in testa un gruppo a 50 Hz in cui LUT2
 * spinge verso il bianco (carica positiva in eccesso) o LUT1 verso il nero
 * (negativa in eccesso). È il "lead-in" di epaper-lut-research: la traccia resta
 * allineata a destra perchè il gruppo sta in testa.
 */
inline bool buildPartial(Table& t, const PartialSpec& s)
{
  if (!writeGroups(t, s, nullptr)) return false;
  const float pair = dc(t, 1) + dc(t, 2);
  if (fabsf(pair) <= DC_TOL / 2.0f) return true;
  GroupSpec lead;
  memset(&lead, 0, sizeof(lead));
  lead.fr = FR50;
  uint16_t frames;
  if (pair > 0.0f)
  {
    frames = (uint16_t)lroundf(pair / fabsf(vslVolts(s.vsl ? s.vsl : VSL_POR)));
    for (uint8_t p = 0; p < 4; ++p) lead.l2[p] = L;
  }
  else
  {
    frames = (uint16_t)lroundf(-pair / vshVolts(VSH1_POR));
    for (uint8_t p = 0; p < 4; ++p) lead.l1[p] = H;
  }
  for (uint8_t p = 0; p < 4 && frames > 0; ++p)
  {
    const uint8_t f = frames > 255 ? 255 : (uint8_t)frames;
    lead.tp[p] = f;
    frames = (uint16_t)(frames - f);
  }
  return writeGroups(t, s, &lead);
}

// ---------------------------------------------------------------------------
// Composizione da parametri, per le varianti scritte dal seriale (fase 2.6).
// ---------------------------------------------------------------------------
struct ComposeParams
{
  uint8_t vsl;           // codice VSL
  uint8_t leadBlack;     // frame VSH1 iniziali su LUT1 (e VSL su LUT2)
  uint8_t actFrames;     // frame di attivazione alternata, multiplo di 4
  uint8_t actFr;         // codice FR dell'attivazione
  uint8_t pulses;        // impulsi di bianco
  uint8_t pulseOn;       // frame di ogni impulso
  uint8_t pulseOff;      // frame di pausa dopo ogni impulso
  uint8_t restFrames;    // pausa a 0 V prima della formazione
  uint8_t formFrames;    // formazione finale
};

inline void compose(PartialSpec& s, const ComposeParams& c, const char* name)
{
  memset(&s, 0, sizeof(s));
  s.name = name;
  s.vsl = c.vsl;
  s.endMode = END_CC;
  uint8_t n = 0;
  if (c.leadBlack)
  {
    GroupSpec& g = s.g[n++];
    g.tp[0] = c.leadBlack; g.fr = FR50; g.l1[0] = H; g.l2[0] = L;
  }
  if (c.actFrames >= 4)
  {
    GroupSpec& g = s.g[n++];
    g.tp[0] = g.tp[1] = g.tp[2] = g.tp[3] = 1;
    g.rp = (uint8_t)(c.actFrames / 4 - 1);
    g.fr = c.actFr ? c.actFr : FR100;
    g.l1[0] = H; g.l1[1] = L; g.l1[2] = H; g.l1[3] = L;
    g.l2[0] = H; g.l2[1] = L; g.l2[2] = H; g.l2[3] = L;
  }
  if (c.pulses && c.pulseOn)
  {
    GroupSpec& g = s.g[n++];
    g.tp[0] = c.pulseOn; g.tp[1] = c.pulseOff;
    g.rp = (uint8_t)(c.pulses - 1);
    g.fr = FR50;
    g.l1[0] = L; g.l2[0] = H;
  }
  if (c.restFrames)
  {
    GroupSpec& g = s.g[n++];
    g.tp[0] = c.restFrames; g.fr = FR50;
  }
  if (c.formFrames)
  {
    GroupSpec& g = s.g[n++];
    g.tp[0] = c.formFrames; g.fr = FR50; g.l1[0] = L; g.l2[0] = H;
  }
  s.n = n;
}

// ---------------------------------------------------------------------------
// Controllo di un partial prima dell'upload. Ritorna nullptr se va bene,
// altrimenti il motivo del rifiuto.
// ---------------------------------------------------------------------------
inline const char* lintPartial(const Table& t)
{
  static char why[96];
  if (!lutIsZero(t, 0)) return "LUT0 non a zero: i pixel neri fermi verrebbero pilotati";
  if (!lutIsZero(t, 4)) return "LUT4 (VCOM) non a zero";
  for (uint8_t lut = 0; lut < 4; ++lut)
    if (usesLevel(t, lut, R)) return "contiene VSH2, che su questo film muove il rosso";
  if (t.b[106] & 0x80 || !vshValid(t.b[106]) || t.b[106] > VSH1_POR) return "VSH1 oltre 15 V o non valido";
  if (!vslValid(t.b[108]) || t.b[108] > VSL_POR) return "VSL oltre -15 V o non valido";
  const float ms = durationMs(t);
  if (ms < 0.0f) return "frame rate non valido in un gruppo usato";
  if (ms > PARTIAL_MAX_MS)
  {
    snprintf(why, sizeof(why), "durata %.0f ms oltre il tetto di %.0f", (double)ms, (double)PARTIAL_MAX_MS);
    return why;
  }
  const float d1 = dc(t, 1), d2 = dc(t, 2), d3 = dc(t, 3);
  if (fabsf(d1 + d2) > DC_TOL)
  {
    snprintf(why, sizeof(why), "coppia LUT1+LUT2 sbilanciata: %.0f V*frame", (double)(d1 + d2));
    return why;
  }
  if (fabsf(d1) > DC_SINGLE_MAX || fabsf(d2) > DC_SINGLE_MAX)
  {
    snprintf(why, sizeof(why), "transizione oltre %.0f V*frame (%.0f / %.0f)",
             (double)DC_SINGLE_MAX, (double)d1, (double)d2);
    return why;
  }
  if (fabsf(d3) > DC_TOL)
  {
    snprintf(why, sizeof(why), "LUT3 (bianco fermo) sbilanciata: %.0f V*frame", (double)d3);
    return why;
  }
  return nullptr;
}

/**
 * Controllo di una waveform piena. Con stock, le tensioni devono restare quelle
 * di fabbrica e la carica di ogni LUT non può peggiorare oltre un frame; senza,
 * tensioni entro i POR e ogni LUT bilanciata entro un frame.
 */
inline const char* lintFull(const Table& t, const Table* stock)
{
  static char why[96];
  const float ms = durationMs(t);
  if (ms < 0.0f) return "frame rate non valido in un gruppo usato";
  if (ms > 60000.0f) return "durata oltre 60 s";
  if (stock)
  {
    for (uint8_t lut = 0; lut < LUTS; ++lut)
    {
      const float now = fabsf(dc(t, lut)), was = fabsf(dc(*stock, lut));
      if (now > was + DC_TOL)
      {
        snprintf(why, sizeof(why), "LUT%u peggiora la carica: %.0f contro %.0f V*frame",
                 (unsigned)lut, (double)now, (double)was);
        return why;
      }
    }
    return nullptr;
  }
  if (t.b[106] & 0x80 || !vshValid(t.b[106]) || t.b[106] > VSH1_POR) return "VSH1 oltre 15 V";
  if (!(t.b[107] & 0x80) || !vshValid(t.b[107]) || t.b[107] > VSH2_POR) return "VSH2 oltre 5 V";
  if (!vslValid(t.b[108]) || t.b[108] > VSL_POR) return "VSL oltre -15 V";
  if (!lutIsZero(t, 4)) return "LUT4 (VCOM) non a zero";
  for (uint8_t lut = 0; lut < 4; ++lut)
  {
    const float d = dc(t, lut);
    if (fabsf(d) > DC_TOL)
    {
      snprintf(why, sizeof(why), "LUT%u sbilanciata: %.0f V*frame", (unsigned)lut, (double)d);
      return why;
    }
  }
  return nullptr;
}

// ---------------------------------------------------------------------------
// Trasformazioni di una waveform di fabbrica letta con 0x33.
// ---------------------------------------------------------------------------

/** Lascia vivo il solo gruppo g ("solo" di LUT-playground). */
inline void soloGroup(Table& t, uint8_t g)
{
  for (uint8_t i = 0; i < GROUPS; ++i)
    if (i != g) for (uint8_t p = 0; p < 5; ++p) t.b[50 + 5 * i + p] = 0;
}

inline void disableGroup(Table& t, uint8_t g)
{
  for (uint8_t p = 0; p < 5; ++p) t.b[50 + 5 * g + p] = 0;
}

/** Fasi divise per k come lutGroupSpeedup() di OpenEPaperLink: 1 + tp / k. */
inline void speedupGroup(Table& t, uint8_t g, uint8_t k)
{
  for (uint8_t p = 0; p < 4; ++p)
  {
    const uint8_t v = tp(t, g, p);
    if (v) setTp(t, g, p, (uint8_t)(1 + v / k));
  }
}

/** Tipo NO_REPEATS: step 1 = scuotimento a una ripetizione; 2 = anche i gruppi
 *  del rosso a fasi e ripetizioni dimezzate; 3 = anche il pilotaggio a fasi dimezzate. */
inline void noRepeats(Table& t, uint8_t step)
{
  for (uint8_t g = 0; g < GROUPS; ++g)
  {
    const Role r = groupRole(t, g);
    if (r == ROLE_SHAKE) setRp(t, g, 0);
    if (step >= 2 && r == ROLE_RED) { speedupGroup(t, g, 2); setRp(t, g, (uint8_t)(rp(t, g) / 2)); }
    if (step >= 3 && r == ROLE_DRIVE) speedupGroup(t, g, 2);
  }
}

/** Tipo FAST_NO_REDS col rosso fermo: via i gruppi che usano VSH2, LUT2 e LUT3
 *  a zero (i pixel rossi non si pilotano), scuotimento a una ripetizione; con
 *  halve anche il pilotaggio a fasi dimezzate. */
inline void bwHoldRed(Table& t, bool halve)
{
  for (uint8_t g = 0; g < GROUPS; ++g)
  {
    const Role r = groupRole(t, g);
    if (r == ROLE_RED) disableGroup(t, g);
    else if (r == ROLE_SHAKE) setRp(t, g, 0);
    else if (halve && r == ROLE_DRIVE) speedupGroup(t, g, 2);
  }
  for (uint8_t g = 0; g < GROUPS; ++g) { t.b[20 + g] = 0; t.b[30 + g] = 0; }
}

/**
 * Partial confinato dal pilotaggio della fabbrica: i gruppi di pilotaggio della
 * waveform letta, con LUT1 (nero->bianco) = la LUT del bianco di fabbrica e LUT2
 * (bianco->nero) = quella del nero; LUT0, LUT3 e LUT4 a zero, tensioni POR. Esce
 * come PartialSpec, così buildPartial() lo bilancia come le altre varianti.
 * Ritorna false se la waveform non ha gruppi di pilotaggio.
 */
inline bool specFromStock(PartialSpec& s, const Table& stock, bool halve, const char* name)
{
  memset(&s, 0, sizeof(s));
  s.name = name;
  s.vsl = VSL_POR;
  s.endMode = END_CC;
  uint8_t n = 0;
  for (uint8_t g = 0; g < GROUPS && n < GROUPS - 1; ++g)
  {
    if (groupRole(stock, g) != ROLE_DRIVE) continue;
    GroupSpec& gs = s.g[n++];
    for (uint8_t p = 0; p < 4; ++p)
    {
      uint8_t v = tp(stock, g, p);
      if (halve && v) v = (uint8_t)(1 + v / 2);
      gs.tp[p] = v;
      gs.l1[p] = level(stock, 1, g, p);
      gs.l2[p] = level(stock, 0, g, p);
    }
    gs.rp = rp(stock, g);
    gs.fr = frCode(stock, g);
  }
  s.n = n;
  return n > 0;
}

// ---------------------------------------------------------------------------
// Waveform piene scritte da zero (fasi 3.6 e 3.7).
// ---------------------------------------------------------------------------

/**
 * BWR sintetica, bilanciata per LUT, con la struttura della quickwaveform di
 * LUT-playground: lampeggio lento, scuotimento, preparazione, poi k ripetizioni
 * di rosso (VSH2 4 + VSL 2 + pausa 2) mentre il nero riceve VSH1 2 e il bianco
 * VSL 2. La preparazione dà al nero VSL 2k e al bianco VSH1 2k, al rosso VSH1 a
 * frame con a = 10k/15: così ogni LUT torna a zero. VSH2 al POR (5 V).
 */
inline void syntheticBwr(Table& t, uint8_t k, uint8_t fr)
{
  memset(t.b, 0, sizeof(t.b));
  setAllFr(t, fr);
  const uint8_t a = (uint8_t)lroundf((float)k * 10.0f / 15.0f);
  // g0 lampeggio lento: H18 L1 L18 H1, tre volte, uguale per le quattro LUT.
  const uint8_t slow[4] = { H, L, L, H };
  setTp(t, 0, 0, 18); setTp(t, 0, 1, 1); setTp(t, 0, 2, 18); setTp(t, 0, 3, 1); setRp(t, 0, 2);
  // g1 scuotimento: 2+2+2+2, sei volte.
  const uint8_t fast[4] = { H, L, H, L };
  for (uint8_t p = 0; p < 4; ++p) setTp(t, 1, p, 2);
  setRp(t, 1, 5);
  for (uint8_t lut = 0; lut < 4; ++lut)
    for (uint8_t p = 0; p < 4; ++p) { setLevel(t, lut, 0, p, slow[p]); setLevel(t, lut, 1, p, fast[p]); }
  // g2 preparazione.
  const uint16_t pre = (uint16_t)(2 * k);
  setTp(t, 2, 0, (uint8_t)(pre > 255 ? 255 : pre)); setTp(t, 2, 1, a);
  setLevel(t, 0, 2, 0, L); setLevel(t, 1, 2, 0, H);
  setLevel(t, 2, 2, 1, H); setLevel(t, 3, 2, 1, H);
  // g3 rosso: R4 L2 S2, k volte; nero H2 nella terza fase, bianco L2.
  setTp(t, 3, 0, 4); setTp(t, 3, 1, 2); setTp(t, 3, 2, 2); setRp(t, 3, (uint8_t)(k - 1));
  setLevel(t, 2, 3, 0, R); setLevel(t, 2, 3, 1, L);
  setLevel(t, 3, 3, 0, R); setLevel(t, 3, 3, 1, L);
  setLevel(t, 0, 3, 2, H); setLevel(t, 1, 3, 2, L);
  t.b[106] = VSH1_POR; t.b[107] = VSH2_POR; t.b[108] = VSL_POR;
}

/**
 * Pieno B/N senza rosso: attivazione alternata a actFr per actFrames frame
 * (multiplo di 4, 0 = niente), poi inversione e formazione da m frame a 50 Hz:
 * nero = VSL m + VSH1 m, bianco = VSH1 m + VSL m. LUT2 e LUT3 a zero.
 */
inline void bwFull(Table& t, uint8_t actFrames, uint8_t actFr, uint8_t m)
{
  memset(t.b, 0, sizeof(t.b));
  setAllFr(t, FR50);
  uint8_t g = 0;
  if (actFrames >= 4)
  {
    for (uint8_t p = 0; p < 4; ++p) setTp(t, g, p, 1);
    setRp(t, g, (uint8_t)(actFrames / 4 - 1));
    uint8_t fr = actFr;
    if (fr == FR100 && !fr100Ok) fr = FR50;
    setFr(t, g, fr);
    const uint8_t alt[4] = { H, L, H, L };
    for (uint8_t p = 0; p < 4; ++p) { setLevel(t, 0, g, p, alt[p]); setLevel(t, 1, g, p, alt[p]); }
    ++g;
  }
  setTp(t, g, 0, m); setTp(t, g, 1, m);
  setLevel(t, 0, g, 0, L); setLevel(t, 0, g, 1, H);
  setLevel(t, 1, g, 0, H); setLevel(t, 1, g, 1, L);
  t.b[106] = VSH1_POR; t.b[107] = VSH2_POR; t.b[108] = VSL_POR;
}

// ---------------------------------------------------------------------------
// Ricerca di una sequenza di byte dentro un flusso di bit letto dal pannello.
// ---------------------------------------------------------------------------

/** Byte che parte dal bit bitOff del flusso (bit 0 = MSB del primo byte). */
inline uint8_t byteAt(const uint8_t* raw, uint32_t bitOff)
{
  const uint32_t i = bitOff / 8;
  const uint8_t sh = (uint8_t)(bitOff % 8);
  if (sh == 0) return raw[i];
  return (uint8_t)((raw[i] << sh) | (raw[i + 1] >> (8 - sh)));
}

/** Cerca pat nei primi rawLen byte, a qualunque scostamento di bit fino a
 *  maxBitOff. Ritorna lo scostamento, -1 se non c'è. */
inline int32_t findPattern(const uint8_t* raw, uint16_t rawLen, const uint8_t* pat,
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

/** Hash FNV-1a a 32 bit, per riconoscere le fasce di temperatura uguali. */
inline uint32_t hash(const uint8_t* d, uint16_t n)
{
  uint32_t h = 2166136261u;
  for (uint16_t i = 0; i < n; ++i) { h ^= d[i]; h *= 16777619u; }
  return h;
}

} // namespace Wf

#endif // PARTIAL_REFRESH_WAVEFORM_H
