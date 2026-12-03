// =============================================================================
// Screens.h — le schermate dello sketch: le sette bande della fase 2 e le
// tavole dei refresh pieni della fase 3.
//
// FASE 2, sette bande da 96 righe, una variante per banda. Colonne (x in pixel
// della RAM, 960 source):
//     0..191  nero di riferimento, dipinto dal refresh di fabbrica
//   192..767  area di lavoro, quattro zone da 144 px:
//               Z1 blocco nero che diventa bianco solo all'ultima passata
//                  (una sola transizione partendo dalla fabbrica: grigio d'area)
//               Z2 cifre e linee da 1 e 2 px che cambiano a ogni passata
//                  (fantasma del testo e alone sui bordi)
//               Z3 blocco che alterna nero e bianco a ogni passata
//                  (dipendenza dalla storia)
//               Z4 griglia a scacchi: metà celle alternano, metà restano
//                  sempre bianche (disturbo laterale sui pixel fermi)
//   768..863  bianco di riferimento; nella banda 1 il numero della fase
//   864..959  testimone rosso col numero di variante, es. "2.3-5"
// Con un numero dispari di passate Z1, Z3 e Z4 finiscono bianche: il grigio
// residuo è quello che si vede alla fine.
//
// Polarità: nelle tele di Adafruit GFX il bit 1 è l'inchiostro. Nel piano 0x24
// il bit 1 è il bianco, quindi le righe si scrivono invertite; nel piano 0x26
// di un refresh pieno il bit 1 è il rosso.
//
// Author: Mattia Alesi
// =============================================================================

#ifndef PARTIAL_REFRESH_SCREENS_H
#define PARTIAL_REFRESH_SCREENS_H

#include <Arduino.h>
#include <Adafruit_GFX.h>
#include <Fonts/FreeSansBold12pt7b.h>
#include <Fonts/FreeSansBold18pt7b.h>
#include <Fonts/FreeSansBold24pt7b.h>
#include <Fonts/FreeSans12pt7b.h>
#include "Bus.h"

static const uint8_t  BANDS   = 7;
static const uint16_t BAND_H  = 96;
static const uint16_t REF_W   = 192;
static const uint16_t WORK_X  = 192;
static const uint16_t WORK_W  = 576;
static const uint16_t WHITE_X = 768;
static const uint16_t WIT_X   = 864;
static const uint16_t SIDE_W  = 96;
static const uint16_t ZONE_W  = 144;
static const uint8_t  MAX_PASSES = 10;

static_assert(BANDS * BAND_H == GATE, "le bande devono coprire le 672 gate");

/** Testi della zona 2, uno per stato: cambiano a ogni passata come le cifre del
 *  riquadro Interno del firmware. */
static const char* const DIGITS[MAX_PASSES + 1] =
{
  "88.8", "11.1", "47.0", "20.5", "63.9", "05.2", "91.4", "38.6", "72.3", "14.7", "56.0"
};

/** Stati dell'area di lavoro, uno per passata (0 = scena iniziale). */
static GFXcanvas1* workState[MAX_PASSES + 1] = { nullptr };
static uint8_t workStates = 0;
static GFXcanvas1* bandLabel[BANDS] = { nullptr };
static GFXcanvas1* phaseBadge = nullptr;

static uint8_t* rowBuf = nullptr;   // una banda di un piano: 96 righe da 120 byte

/** Righe da 72 byte di uno stato, partendo dalla riga y della banda. */
static const uint8_t* workRow(uint8_t state, uint16_t y)
{
  return workState[state]->getBuffer() + (uint32_t)y * (WORK_W / 8);
}

/** Disegna lo stato p di N dell'area di lavoro. */
static void drawWorkState(GFXcanvas1& c, uint8_t p, uint8_t n)
{
  c.fillScreen(0);
  // Z1: nero fino alla penultima passata.
  if (p < n) c.fillRect(8, 8, ZONE_W - 16, BAND_H - 16, 1);
  // Z2: cifre e due linee sottili che si spostano.
  c.setFont(&FreeSansBold24pt7b);
  c.setTextColor(1);
  c.setCursor(ZONE_W + 6, 56);
  c.print(DIGITS[p % (MAX_PASSES + 1)]);
  const int16_t l1 = (int16_t)(70 + (p % 2) * 6);
  const int16_t l2 = (int16_t)(82 + (p % 2) * 4);
  c.drawFastHLine(ZONE_W + 8, l1, ZONE_W - 16, 1);
  c.fillRect(ZONE_W + 8, l2, ZONE_W - 16, 2, 1);
  // Z3: alterna, nero negli stati pari.
  if ((p % 2) == 0) c.fillRect(2 * ZONE_W + 8, 8, ZONE_W - 16, BAND_H - 16, 1);
  // Z4: griglia 8 x 5 di celle da 16 px; le celle attive alternano come Z3.
  if ((p % 2) == 0)
    for (uint8_t i = 0; i < 8; ++i)
      for (uint8_t j = 0; j < 5; ++j)
        if (((i + j) % 2) == 0) c.fillRect(3 * ZONE_W + 8 + 16 * i, 8 + 16 * j, 16, 16, 1);
}

/** Testo centrato in una tela, sulla baseline y. */
static void centerText(GFXcanvas1& c, const GFXfont* f, const char* s, int16_t y)
{
  int16_t bx, by; uint16_t bw, bh;
  c.setFont(f);
  c.getTextBounds(s, 0, y, &bx, &by, &bw, &bh);
  c.setCursor((int16_t)((c.width() - (int16_t)bw) / 2 - bx), y);
  c.print(s);
}

static void freeScreens()
{
  for (uint8_t i = 0; i <= MAX_PASSES; ++i) { delete workState[i]; workState[i] = nullptr; }
  for (uint8_t i = 0; i < BANDS; ++i) { delete bandLabel[i]; bandLabel[i] = nullptr; }
  delete phaseBadge; phaseBadge = nullptr;
  workStates = 0;
}

/**
 * Prepara gli stati 0..passes dell'area di lavoro, le etichette delle bande e il
 * numero della fase. Ritorna false se manca memoria.
 */
static bool prepareBands(const char* phase, uint8_t passes)
{
  freeScreens();
  if (!rowBuf) rowBuf = (uint8_t*)malloc((size_t)ROW_BYTES * BAND_H);
  if (!rowBuf) return false;
  if (passes > MAX_PASSES) passes = MAX_PASSES;
  for (uint8_t p = 0; p <= passes; ++p)
  {
    workState[p] = new GFXcanvas1(WORK_W, BAND_H);
    if (!workState[p] || !workState[p]->getBuffer()) return false;
    drawWorkState(*workState[p], p, passes);
  }
  workStates = (uint8_t)(passes + 1);
  for (uint8_t b = 0; b < BANDS; ++b)
  {
    bandLabel[b] = new GFXcanvas1(SIDE_W, BAND_H);
    if (!bandLabel[b] || !bandLabel[b]->getBuffer()) return false;
    bandLabel[b]->fillScreen(0);
    char l2[8];
    snprintf(l2, sizeof(l2), "-%u", (unsigned)(b + 1));
    centerText(*bandLabel[b], &FreeSansBold12pt7b, phase, 40);
    centerText(*bandLabel[b], &FreeSansBold18pt7b, l2, 78);
  }
  phaseBadge = new GFXcanvas1(SIDE_W, BAND_H);
  if (!phaseBadge || !phaseBadge->getBuffer()) return false;
  phaseBadge->fillScreen(0);
  centerText(*phaseBadge, &FreeSansBold18pt7b, phase, 60);
  return true;
}

/**
 * Scena completa per il refresh di fabbrica: ogni banda nel suo stato, nero e
 * bianco di riferimento, testimone rosso con l'etichetta. withRed false lascia
 * l'accent spento (scena tutta B/N).
 */
static void writeBandScene(const uint8_t* bandState, bool withRed)
{
  for (uint8_t b = 0; b < BANDS; ++b)
  {
    // Piano B/N: bit 1 = bianco.
    for (uint16_t y = 0; y < BAND_H; ++y)
    {
      uint8_t* r = rowBuf + (uint32_t)y * ROW_BYTES;
      memset(r, 0x00, REF_W / 8);
      const uint8_t* w = workRow(bandState[b], y);
      for (uint16_t i = 0; i < WORK_W / 8; ++i) r[REF_W / 8 + i] = (uint8_t)~w[i];
      const uint8_t* badge = phaseBadge->getBuffer() + (uint32_t)y * (SIDE_W / 8);
      for (uint16_t i = 0; i < SIDE_W / 8; ++i)
        r[WHITE_X / 8 + i] = (b == 0) ? (uint8_t)~badge[i] : 0xFF;
      // Sotto il rosso il piano B/N è indifferente; con withRed false
      // l'etichetta va in nero su bianco.
      const uint8_t* lab = bandLabel[b]->getBuffer() + (uint32_t)y * (SIDE_W / 8);
      for (uint16_t i = 0; i < SIDE_W / 8; ++i)
        r[WIT_X / 8 + i] = withRed ? 0xFF : (uint8_t)~lab[i];
    }
    writeRect(0x24, 0, (uint16_t)(b * BAND_H), SRC, BAND_H, rowBuf);
    // Piano accent: bit 1 = rosso, solo nella colonna del testimone.
    for (uint16_t y = 0; y < BAND_H; ++y)
    {
      uint8_t* r = rowBuf + (uint32_t)y * ROW_BYTES;
      memset(r, 0x00, ROW_BYTES);
      if (!withRed) continue;
      const uint8_t* lab = bandLabel[b]->getBuffer() + (uint32_t)y * (SIDE_W / 8);
      for (uint16_t i = 0; i < SIDE_W / 8; ++i) r[WIT_X / 8 + i] = (uint8_t)~lab[i];
    }
    writeRect(0x26, 0, (uint16_t)(b * BAND_H), SRC, BAND_H, rowBuf);
  }
}

/**
 * RAM di una passata di partial sulla banda b: fuori dall'area di lavoro di b
 * entrambi i piani a 0, cioè LUT0, che nel partial è a zero e non pilota. Così
 * le altre bande, i riferimenti e il testimone rosso non vengono toccati, e se
 * una variante usa LUT3 la usano solo i bianchi fermi di quell'area.
 * 0x26 porta lo stato precedente, 0x24 il nuovo, entrambi in polarità B/N.
 */
static void writePartialPass(uint8_t b, uint8_t prevState, uint8_t newState)
{
  fillPlane(0x24, false);
  fillPlane(0x26, false);
  for (uint8_t plane = 0; plane < 2; ++plane)
  {
    const uint8_t st = plane == 0 ? prevState : newState;
    const uint8_t* src = workState[st]->getBuffer();
    const uint16_t wb = WORK_W / 8;
    for (uint32_t i = 0; i < (uint32_t)wb * BAND_H; ++i) rowBuf[i] = (uint8_t)~src[i];
    writeRect(plane == 0 ? 0x26 : 0x24, WORK_X, (uint16_t)(b * BAND_H), WORK_W, BAND_H, rowBuf);
  }
}

/** Solo il piano 0x24 dell'area di lavoro di b, per la prova del ping-pong. */
static void writeNewOnly(uint8_t b, uint8_t newState)
{
  const uint8_t* src = workState[newState]->getBuffer();
  for (uint32_t i = 0; i < (uint32_t)(WORK_W / 8) * BAND_H; ++i) rowBuf[i] = (uint8_t)~src[i];
  writeRect(0x24, WORK_X, (uint16_t)(b * BAND_H), WORK_W, BAND_H, rowBuf);
}

// ---------------------------------------------------------------------------
// Tavola dei refresh pieni (fase 3). Metà sinistra: tre blocchi da 224 righe,
// nero, rosso e bianco, che ruotano con la scena; metà destra: il numero della
// prova, testo nero e rosso, linee sottili. Cambiando scena ogni elemento
// cambia posto, quindi i fantasmi della scena precedente restano visibili.
// ---------------------------------------------------------------------------

/** Disegna la striscia di 96 righe che parte da yTop della scena sc. */
static void drawChartStrip(GFXcanvas1& bw, GFXcanvas1& red, uint16_t yTop, uint8_t sc,
                           const char* label, bool withRed)
{
  bw.fillScreen(0);
  red.fillScreen(0);
  const int16_t oy = -(int16_t)yTop;
  // Blocchi: 0 nero, 1 rosso, 2 bianco, ruotati della scena.
  for (uint8_t k = 0; k < 3; ++k)
  {
    const uint8_t kind = (uint8_t)((k + sc) % 3);
    const int16_t y0 = (int16_t)(oy + k * 224);
    if (kind == 0) bw.fillRect(0, y0, 480, 224, 1);
    if (kind == 1)
    {
      if (withRed) red.fillRect(0, y0, 480, 224, 1);
      else for (int16_t yy = 0; yy < 224; yy += 16)
        for (int16_t xx = (int16_t)((yy / 16) % 2 * 16); xx < 480; xx += 32)
          bw.fillRect(xx, (int16_t)(y0 + yy), 16, 16, 1);
    }
  }
  // Numero della prova, grande.
  bw.setTextColor(1);
  bw.setFont(&FreeSansBold24pt7b);
  bw.setCursor(520, (int16_t)(oy + 60));
  bw.print(label);
  // Testo che cambia con la scena.
  static const char* const lines[3][3] =
  {
    { "Interno 21.5 C", "Mercoledi 3 dicembre", "Pioggia 12 mm" },
    { "Esterno 08.1 C", "Venerdi 14 marzo",     "Vento 34 km/h" },
    { "Umidita 47 %",   "Domenica 27 luglio",   "Sereno 0 mm"   },
  };
  red.setTextColor(1);
  for (uint8_t i = 0; i < 3; ++i)
  {
    GFXcanvas1& c = (i == 1 && withRed) ? red : bw;
    c.setFont(i == 0 ? &FreeSansBold24pt7b : &FreeSans12pt7b);
    c.setCursor(500, (int16_t)(oy + 150 + 70 * i + sc * 18));
    c.print(lines[sc % 3][i]);
  }
  // Linee da 1 e 2 px, a passo diverso per scena.
  for (int16_t y = 420; y < 660; y += (int16_t)(20 + 4 * sc))
  {
    bw.drawFastHLine(500, (int16_t)(oy + y), 440, 1);
    bw.drawFastHLine(500, (int16_t)(oy + y + 8), 440, 1);
    bw.drawFastHLine(500, (int16_t)(oy + y + 9), 440, 1);
  }
}

/** Scrive i due piani della tavola per un refresh pieno (0x26 = accent). */
static bool writeChart(uint8_t sc, const char* label, bool withRed)
{
  GFXcanvas1 bw(SRC, BAND_H), red(SRC, BAND_H);
  if (!bw.getBuffer() || !red.getBuffer() || !rowBuf) return false;
  for (uint8_t s = 0; s < BANDS; ++s)
  {
    const uint16_t yTop = (uint16_t)(s * BAND_H);
    drawChartStrip(bw, red, yTop, sc, label, withRed);
    const uint8_t* src = bw.getBuffer();
    for (uint32_t i = 0; i < (uint32_t)ROW_BYTES * BAND_H; ++i) rowBuf[i] = (uint8_t)~src[i];
    writeRect(0x24, 0, yTop, SRC, BAND_H, rowBuf);
    writeRect(0x26, 0, yTop, SRC, BAND_H, red.getBuffer());
  }
  return true;
}

#endif // PARTIAL_REFRESH_SCREENS_H
