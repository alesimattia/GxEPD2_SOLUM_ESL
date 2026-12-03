// =============================================================================
// Log.h — righe del log col numero di fase in testa, input seriale bloccante e
// raccolta delle righe per il riepilogo della fase 4.
//
// Ogni riga comincia con il numero della fase in corso fra parentesi quadre,
// lo stesso che è disegnato sul vetro: [2.3] per la schermata, [2.3-5] per la
// banda 5, [3.3-b] per la seconda prova di un pieno. Tag in colonna fissa:
//   MEAS     una misura: descrizione, parametro di 0x22, durata del BUSY
//   guarda:  cosa cercare sul pannello
//   SEEN     la risposta dell'operatore, registrata accanto alla misura
//   CAP      una capacità del pannello, chiave=valore
//   LUT/HEX  byte di una waveform o di una lettura, per l'analisi a posteriori
//   LINT     esito del controllo di una waveform prima dell'upload
//
// L'input è sempre bloccante e senza timeout, come in panel_diagnostic: una
// schermata va guardata prima che la successiva la sovrascriva.
//
// Author: Mattia Alesi
// =============================================================================

#ifndef PARTIAL_REFRESH_LOG_H
#define PARTIAL_REFRESH_LOG_H

#include <Arduino.h>
#include <stdarg.h>

// ---------------------------------------------------------------------------
// Numero di fase corrente.
// ---------------------------------------------------------------------------
static char phaseId[8]  = "0";
static char phaseTag[16] = "0";

/** Imposta la fase, es. "2.3". Azzera banda e prova. */
static void setPhase(const char* id)
{
  strncpy(phaseId, id, sizeof(phaseId) - 1);
  phaseId[sizeof(phaseId) - 1] = '\0';
  strncpy(phaseTag, phaseId, sizeof(phaseTag) - 1);
  phaseTag[sizeof(phaseTag) - 1] = '\0';
}

/** Banda della schermata: il tag diventa "2.3-5". 0 torna al tag della fase. */
static void setBand(uint8_t band)
{
  if (band == 0) snprintf(phaseTag, sizeof(phaseTag), "%s", phaseId);
  else snprintf(phaseTag, sizeof(phaseTag), "%s-%u", phaseId, (unsigned)band);
}

/** Prova di una fase di pieni: il tag diventa "3.3-a". */
static void setTrial(char letter)
{
  snprintf(phaseTag, sizeof(phaseTag), "%s-%c", phaseId, letter);
}

// ---------------------------------------------------------------------------
// Raccolta per il riepilogo.
// ---------------------------------------------------------------------------
struct LogEntry { char tag[12]; char text[72]; };

static const uint8_t CAP_MAX  = 64;
static const uint8_t SEEN_MAX = 160;
static const uint8_t MEAS_MAX = 200;
static LogEntry caps[CAP_MAX];
static LogEntry seens[SEEN_MAX];
static LogEntry meas[MEAS_MAX];
static uint8_t capCount = 0, seenCount = 0, measCount = 0;

static void remember(LogEntry* list, uint8_t& count, uint8_t max, const char* text)
{
  if (count >= max) return;
  strncpy(list[count].tag, phaseTag, sizeof(list[count].tag) - 1);
  list[count].tag[sizeof(list[count].tag) - 1] = '\0';
  strncpy(list[count].text, text, sizeof(list[count].text) - 1);
  list[count].text[sizeof(list[count].text) - 1] = '\0';
  ++count;
}

// ---------------------------------------------------------------------------
// Righe.
// ---------------------------------------------------------------------------

/** Riga normale col tag della fase. */
static void logLine(const char* fmt, ...)
{
  char buf[200];
  va_list ap;
  va_start(ap, fmt);
  vsnprintf(buf, sizeof(buf), fmt, ap);
  va_end(ap);
  Serial.printf("[%s] %s\n", phaseTag, buf);
}

/** Capacità del pannello: finisce anche nel riepilogo. */
static void logCap(const char* key, const char* fmt, ...)
{
  char val[64];
  va_list ap;
  va_start(ap, fmt);
  vsnprintf(val, sizeof(val), fmt, ap);
  va_end(ap);
  char line[96];
  snprintf(line, sizeof(line), "%s=%s", key, val);
  Serial.printf("[%s] CAP   %s\n", phaseTag, line);
  remember(caps, capCount, CAP_MAX, line);
}

/** Misura: descrizione, parametro di 0x22 (0 = non è un refresh), ms del BUSY. */
static void measure(const char* caption, uint8_t seq22, int32_t ms, float expectedMs = -1.0f)
{
  char line[96];
  if (expectedMs >= 0.0f)
    snprintf(line, sizeof(line), "%-30s 22=%02X %6ld ms (stima %.0f)", caption, seq22, (long)ms, (double)expectedMs);
  else if (seq22)
    snprintf(line, sizeof(line), "%-30s 22=%02X %6ld ms", caption, seq22, (long)ms);
  else
    snprintf(line, sizeof(line), "%-30s        %6ld ms", caption, (long)ms);
  Serial.printf("[%s] MEAS  %s\n", phaseTag, line);
  remember(meas, measCount, MEAS_MAX, line);
}

/** Byte in esadecimale, 32 per riga, con l'offset in testa. */
static void logHex(const char* label, const uint8_t* d, uint16_t n)
{
  for (uint16_t i = 0; i < n; i += 32)
  {
    char buf[110];
    int k = snprintf(buf, sizeof(buf), "%s +%03u:", label, (unsigned)i);
    for (uint16_t j = i; j < n && j < i + 32; ++j)
      k += snprintf(buf + k, sizeof(buf) - k, " %02X", d[j]);
    Serial.printf("[%s] HEX   %s\n", phaseTag, buf);
  }
}

// ---------------------------------------------------------------------------
// Input.
// ---------------------------------------------------------------------------

static void flushInput()
{
  while (Serial.available()) Serial.read();
}

/** Legge una riga fino all'a capo. Ritorna i caratteri letti, 0 per riga vuota. */
static uint8_t readLine(char* buf, uint8_t max)
{
  uint8_t n = 0;
  while (true)
  {
    if (!Serial.available()) { delay(10); continue; }
    const int c = Serial.read();
    if (c == '\r' || c == '\n')
    {
      if (c == '\r')
      {
        const uint32_t t0 = millis();
        while ((millis() - t0) < 20 && !Serial.available()) delay(1);
        if (Serial.available() && Serial.peek() == '\n') Serial.read();
      }
      break;
    }
    if (n < max - 1) buf[n++] = (char)c;
  }
  buf[n] = '\0';
  return n;
}

/** Cosa guardare sul vetro: una riga. */
static void look(const char* text)
{
  Serial.printf("[%s] guarda: %s\n", phaseTag, text);
}

/** Attende un tasto qualunque, senza timeout, e lo registra. */
static char waitKey()
{
  flushInput();
  Serial.printf("[%s] tasto per proseguire...\n", phaseTag);
  while (!Serial.available()) delay(20);
  const char c = (char)Serial.read();
  flushInput();
  char line[16];
  snprintf(line, sizeof(line), "tasto %c", c);
  Serial.printf("[%s] SEEN  %s\n", phaseTag, line);
  return c;
}

/** Domanda o/n. Ripete finchè la risposta non è valida. */
static bool askYesNo(const char* key, const char* question)
{
  char buf[8];
  while (true)
  {
    flushInput();
    Serial.printf("[%s] %s [o/n]: ", phaseTag, question);
    readLine(buf, sizeof(buf));
    Serial.println(buf);
    if (buf[0] == 'o' || buf[0] == 'O' || buf[0] == 's' || buf[0] == 'S' || buf[0] == 'y')
    {
      char line[48]; snprintf(line, sizeof(line), "%s=o", key);
      Serial.printf("[%s] SEEN  %s\n", phaseTag, line);
      remember(seens, seenCount, SEEN_MAX, line);
      return true;
    }
    if (buf[0] == 'n' || buf[0] == 'N')
    {
      char line[48]; snprintf(line, sizeof(line), "%s=n", key);
      Serial.printf("[%s] SEEN  %s\n", phaseTag, line);
      remember(seens, seenCount, SEEN_MAX, line);
      return false;
    }
    Serial.printf("[%s] risposta non valida, scrivi o oppure n\n", phaseTag);
  }
}

/**
 * Una cifra da 0 a maxDigit per ciascuno di count elementi, es. una per banda.
 * La scala va scritta dentro question. Ripete finchè la risposta non è valida.
 */
static void askDigits(const char* key, const char* question, uint8_t count, uint8_t maxDigit, char* out = nullptr)
{
  char buf[24];
  while (true)
  {
    flushInput();
    Serial.printf("[%s] %s, %u cifre: ", phaseTag, question, (unsigned)count);
    const uint8_t n = readLine(buf, sizeof(buf));
    Serial.println(buf);
    bool ok = (n == count);
    for (uint8_t i = 0; ok && i < n; ++i)
      if (buf[i] < '0' || buf[i] > (char)('0' + maxDigit)) ok = false;
    if (ok)
    {
      char line[48]; snprintf(line, sizeof(line), "%s=%s", key, buf);
      Serial.printf("[%s] SEEN  %s\n", phaseTag, line);
      remember(seens, seenCount, SEEN_MAX, line);
      if (out) strcpy(out, buf);
      return;
    }
    Serial.printf("[%s] servono %u cifre da 0 a %u\n", phaseTag, (unsigned)count, (unsigned)maxDigit);
  }
}

/** Una lettera fra quelle ammesse in allowed. */
static char askChoice(const char* key, const char* question, const char* allowed)
{
  char buf[8];
  while (true)
  {
    flushInput();
    Serial.printf("[%s] %s: ", phaseTag, question);
    readLine(buf, sizeof(buf));
    Serial.println(buf);
    if (buf[0] && strchr(allowed, buf[0]))
    {
      char line[48]; snprintf(line, sizeof(line), "%s=%c", key, buf[0]);
      Serial.printf("[%s] SEEN  %s\n", phaseTag, line);
      remember(seens, seenCount, SEEN_MAX, line);
      return buf[0];
    }
    Serial.printf("[%s] scegli fra: %s\n", phaseTag, allowed);
  }
}

/** Numero intero con limiti; riga vuota = valore di default. */
static long askNumber(const char* question, long lo, long hi, long def)
{
  char buf[16];
  while (true)
  {
    flushInput();
    Serial.printf("[%s] %s [%ld..%ld, invio = %ld]: ", phaseTag, question, lo, hi, def);
    const uint8_t n = readLine(buf, sizeof(buf));
    Serial.println(buf);
    if (n == 0) return def;
    char* end = nullptr;
    const long v = strtol(buf, &end, 10);
    if (end != buf && v >= lo && v <= hi) return v;
    Serial.printf("[%s] valore fuori dai limiti\n", phaseTag);
  }
}

/** Attesa lunga con conto alla rovescia sul seriale, un messaggio ogni 30 s. */
static void countdown(uint32_t seconds, const char* what)
{
  for (uint32_t left = seconds; left > 0; --left)
  {
    if (left == seconds || left % 30 == 0)
      Serial.printf("[%s] %s: %lu s\n", phaseTag, what, (unsigned long)left);
    delay(1000);
  }
}

#endif // PARTIAL_REFRESH_LOG_H
