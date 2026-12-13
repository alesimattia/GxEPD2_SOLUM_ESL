# GxEPD2_SOLUM_122c_960x768: driver custom

> **Stato: una banda validata, le due bande insieme no.** Il command set del
> driver è della famiglia **SSD16xx**, con un die che non coincide con nessun
> datasheet noto, e lo split è per righe, 960×384 per controller: entrambi
> misurati e già nel codice. Con la sola coda lunga cablata si stampa
> correttamente la banda dal suo lato, che il driver mappa sulle righe
> 384..767.
>
> **Quello che resta aperto è la topologia del secondo controller.** La coda
> corta, muta anche nel connettore della Waveshare con BS1 a massa e il booster
> presente, esclude un controller indipendente con la piedinatura standard;
> restano uno slave in **cascade** (un solo CS, opcode `| 0x80`, clock e rail dal
> master), una piedinatura diversa con un CS o un enable proprio, o un chip
> guasto. Il driver supporta entrambi i modelli di indirizzamento a runtime e la
> scelta la decidono la mappa della scheda del tag e la fase 0 sul pannello.
> Come scoprirlo in [docs/122c/cable_linking.md](docs/122c/cable_linking.md),
> schema del cablaggio in [cable_linking.html](docs/122c/cable_linking.html), fonti in
> [docs/122c/web_sources](docs/122c/web_sources/README.md), stato punto per
> punto in [§5](#5-punti-todoverify-da-validare-al-bring-up).

L'esemplare del progetto è un **`EL122R2CRN`** (piattaforma R2, MCU del tag
RTL8762ESL, campo colore `R` = BWR). Lo stesso vetro è documentato nelle pratiche
FCC delle linee Newton PRO (`EL122H6W4A`, tag nRF52811) e Core / M3
(`EL122H5CRC`), da cui vengono le foto e le serigrafie citate qui. Il codice
modello si legge come `EL <taglia> <generazione> <colore scocca> <colore
display> <tipo tag>`: il `4` di `EL122H6W4A` **non** va letto come "BWRY", perchè
è costante su tutta la linea PRO e la serigrafia di quel vetro dice `Newton PRO
12.2" BWR normal`. Il colore lo decide il vetro; dettaglio in
[docs/fonti_esterne.md §2](docs/fonti_esterne.md).

Driver header-only per pannello e-paper **SOLUM 12.2"** (linee Newton PRO e
Newton Core / M3, stesso pannello)
(960×768 px, 3 colori nativi: bianco/nero/rosso, **2 controller SSD16xx**
da 960×384 ciascuno) su **ESP32**. Estende
[GxEPD2](https://github.com/ZinggJM/GxEPD2) di Jean-Marc Zingg, fornendo:

- **API `showImage()` unificata** come unico entry-point one-shot di
  stampa immagine. Due overload: descrittore generico (output dello
  script Python) e bitmap raw 1bpp B/N (formato
  [image2cpp](https://javl.github.io/image2cpp/));
- **2 API siblings uniformi** `writeImageBlack` / `writeImageRed` per
  scrittura single-channel. Le primitive del terzo piano
  (`writeImageYellow`, `preserveYellow`, `isYellowPreserved`) sono dichiarate
  senza corpo, per compatibilità di API: il pannello è a tre colori e non ha
  un piano giallo, vedi [§6](#6-convivenza-con-il-driver-solum-97);
- **sistema di descrittori universali** (`GxEPDImage::Descriptor`) condiviso
  con il driver 9.7", di cui qui sono utili i formati BW e BWR;
- **dispatch dual-controller master/slave** trasparente al chiamante: le due
  metà del pannello sono bande da 960×384 sull'asse corto e il codice le
  spartisce per righe, traslando lo slave di `y - M.HEIGHT`, vedi
  [§3](#3-architettura-dual-controller-masterslave).

Il driver 9.7" della stessa libreria è documentato in [README.md](README.md).
Per il contesto applicativo (sketch principale, moduli Weather/Calendar,
flussi di boot, OTA) vedi il progetto che la consuma:
[ePaper-weather-dashboard](https://github.com/alesimattia/ePaper-weather-dashboard).

---

## Installazione

Vale quella della libreria, in [README.md](README.md#installazione): questo
driver è un secondo header dello stesso pacchetto. Nello sketch:

```cpp
#define SOLUM_PANEL_122C
#include <GxEPD2_3C.h>
#include <GxEPD2_SOLUM.h>

// Globale, non locale a setup(): selectSPI() conserva il puntatore a hspi
SPIClass hspi(HSPI);

// Pinout: cs, dc, rst, busy, cs2, busy2
GxEPD2_3C<GxEPD2_SOLUM_DRIVER_CLASS, SOLUM_MAX_HEIGHT(GxEPD2_SOLUM_DRIVER_CLASS)>
    display(GxEPD2_SOLUM_DRIVER_CLASS(
        GxEPD2_SOLUM_Pins{ 15, 27, 26, 25, 32, 22 }));

void setup()
{
  // beginBus() apre il bus sui pin della board e restituisce le SPISettings;
  // l'overload nativo di init() le passa al driver con selectSPI() prima di init().
  display.init(115200, true, 10, false, hspi,
               GxEPD2_SOLUM::beginBus(hspi, 13, 12, 14, 15, 10000000));  // SCK, MISO, MOSI, SS, Hz
}
```

Sketch di esempio nella libreria:

- `examples/12_2c/dual_panel_finder`: **unico example del 12.2", in due fasi
  separabili**. La *fase probe* è una sonda a SPI diretta su una coda alla
  volta, che non usa nè questo driver nè GxEPD2: confronta tre candidate di
  init, misura le gate line reali col righello numerato, stabilisce il verso
  della banda, stampa le quattro combinazioni dei piani e i colori pieni, e
  senza guardare un pixel misura se le alte tensioni salgono (HV Ready
  Detection 0x14) tentando anche i registri in lettura. Verifica inoltre
  l'addressing a finestra parziale con x diverso da zero, cronometra power on e
  power off, prova entrambi i parametri di deep sleep e ripete il pattern a
  20 MHz per sapere se il pannello regge più dei 10 MHz di default del driver.
  Due sonde chiudono le domande che il resto non poteva porre, e lo fanno
  caricando una waveform via `0x32`, cioè scritta dall'MCU invece che presa
  dall'OTP: il **partial** con `0x22 = 0xCC` / `0xC4`, che hanno il bit 4
  *load LUT* spento e quindi non sovrascrivono la LUT custom (le passate
  `0xFC` e `0xF4` della sonda d'area ce l'hanno attivo, quindi misurano sempre
  la waveform dell'OTP e non possono dire niente su una breve); e il **quarto
  colore per livello di sorgente**, che pilota LUT2 a VSH1 e LUT3 a VSH2 per
  distinguere un film a tre pigmenti da una waveform che ne pilota solo tre,
  distinzione che il frame a bande non fa, perchè la Table 6-4 aliasa LUT3 su
  LUT2. Nessuna delle due tocca le tensioni: stanno ai byte 105..109 della LUT,
  e `0x32` scrive solo 0..104.
  La *fase driver* esercita invece **questo** driver
  attraverso l'ombrello di selezione: `clearScreen()` sui tre colori pieni,
  dispatch a due controller e un frame di tile a cavallo della giunzione fra le
  bande. Il vecchio `color_cycle` è stato assorbito qui.

---

## Indice

- [Installazione](#installazione)
- [Origine](#origine)
- [1. `GxEPDImage::showImage()`: unico entry-point pubblico](#1-gxepdimageshowimage-unico-entry-point-pubblico)
- [2. Due API siblings single-channel uniformi](#2-due-api-siblings-single-channel-uniformi)
- [3. Architettura dual-controller master/slave](#3-architettura-dual-controller-masterslave)
- [4. Sistema di descrittori universali (`namespace GxEPDImage`)](#4-sistema-di-descrittori-universali-namespace-gxepdimage)
- [5. Punti `TODO[VERIFY]` da validare al bring-up](#5-punti-todoverify-da-validare-al-bring-up)
- [6. Convivenza con il driver SOLUM 9.7"](#6-convivenza-con-il-driver-solum-97)
- [7. API completa](#7-api-completa)
- [8. Cablaggio hardware (Waveshare board / ESP32 Dev Board generica)](#8-cablaggio-hardware-waveshare-board--esp32-dev-board-generica)

---

## Origine

Il driver è **header-only** (`inline` nell'`.h`, nessuna `.cpp`) e nasce
come **strategia ibrida**: scheletro strutturale dual-controller dal
driver upstream
[`GxEPD2_1248c`](https://github.com/ZinggJM/GxEPD2/blob/master/src/epd3c/GxEPD2_1248c.cpp)
(pannello Good Display GDEY1248Z51 12.48" 3-colori, controller **UC8179**
master/slave), con porting integrale delle custom features dal driver
SOLUM 9.7" del progetto
[`GxEPD2_SOLUM_097c_960x672`](README.md)
(`namespace GxEPDImage`, bulk-SPI, `_cleanAccentIfDirty`, page-hint,
`setPaged()` override).

### Perchè 1248c e non 1330c

Il driver SOLUM 9.7" del progetto era stato fork dal
[`GxEPD2_1330c_GDEM133Z91`](https://github.com/ZinggJM/GxEPD2/blob/master/src/gdem3c/GxEPD2_1330c_GDEM133Z91.cpp)
(SSD1677, single-controller). Per il 12.2" la scelta del driver di
partenza è stata riconsiderata: il pannello presenta **2 cavi FFC**, cioè
un'architettura **dual-controller master/slave**, che il 1330c non gestisce
nativamente e il 1248c sì.

| Criterio | 1330c (base 9.7") | **1248c (base 12.2")** |
|---|---|---|
| Cavi FFC supportati nativamente | 1 | **2** (master + slave) |
| Costruttore | `(cs, dc, rst, busy)` | **`(cs_m, cs_s, dc, rst, busy_m, busy_s)`** |
| Pattern split-buffer | assente | **implementato** (`_writeCommandAll`, `_writeCommandMaster`, `_waitWhileAnyBusy`, `ScreenPart`) |
| Controller IC | SSD1677 | UC8179 |

La scelta è stata giusta per lo **scheletro** e sbagliata per il **command
set**: il pannello è a controller SSD16xx, quindi il 1248c resta il modello
della struttura a `ScreenPart` mentre le sequenze di init, power e refresh
vanno prese dal 9.7". Il perchè:
l'SSD1677 ha 960 source × 680 gate, e con 768 gate da coprire in due chip
nessuna spartizione sta dentro i 800×600 dell'UC8179.

### Sequenza comandi: SSD16xx, presa dal 9.7"

Del 1248c è rimasta solo la **struttura**. Tutti i comandi UC8179 sono stati
sostituiti con quelli SSD16xx del driver 9.7" della libreria, che gira sullo
stesso silicio:

> Nota storica, per chi ritrovasse la vecchia sequenza in un diff: quello che
> questo documento chiamava "sequenza UC8179" (`0x00` PSR, `0x06` BTST, `0x50`
> CDI, `0x60` TCON, `0x61` TRES `= 480 × 768`, `0xE0`) è in realtà una sequenza
> in stile **SSD2677**, il chip Solomon a 4 colori da 960 × 680 con command set
> UC, archiviato in `docs/`. Non è il nostro: il pannello risponde a SSD16xx.

| Cosa | Comando |
|---|---|
| soft reset | `0x12` + 200 ms |
| soft start | `0x0C = AE C7 C3 C0 80` |
| driver output control (MUX) | `0x01`, derivato da `PART_HEIGHT`: oggi 383 → 384 gate line |
| border waveform | `0x3C = 0x01` |
| sensore di temperatura interno | `0x18 = 0x80` |
| entry mode | `0x11 = 0x03` |
| finestra RAM e cursore | `0x44` / `0x45` / `0x4E` / `0x4F`, in pixel |
| piani immagine | `0x24` B/N, `0x26` accent |
| power on / power off | `0x22 = 0xC0` / `0xC3` + `0x20` |
| refresh | `0x22 = 0xF7` + `0x20` |
| deep sleep | `0x10 = 0x03` |

L'init non fa power on: su SSD16xx lo fa la display update sequence.

Rispetto ai driver stock di GxEPD2 per pannelli simili, questa versione
introduce le ottimizzazioni descritte nelle sezioni successive.

> Nota sulla scelta della base, con quello che si sa oggi: per un pannello a due
> controller **SSD16xx in cascade** il modello upstream più vicino non è il
> 1248c (UC8179, quattro CS separati) ma
> [`GxEPD2_579c_GDEY0579Z93`](https://github.com/ZinggJM/GxEPD2/blob/1.6.9/src/gdey3c/GxEPD2_579c_GDEY0579Z93.cpp),
> Good Display 5.79" 792×272, due controller SSD1683 su **un solo CS**, con lo
> slave indirizzato da `opcode | 0x80` e il mirror di una metà fatto con l'entry
> mode. Se il bring-up conferma la cascade è da lì che va ripreso il dispatch.

---

## 1. `GxEPDImage::showImage()`: unico entry-point pubblico

Free function template nel namespace `GxEPDImage` (vive nel driver `.h`):

```cpp
template<typename DisplayT>
void GxEPDImage::showImage(DisplayT& display,
                           const GxEPDImage::Descriptor& d,
                           int16_t x = 0, int16_t y = 0);
```

È **l'unica funzione pubblica per stampare un'immagine** sul pannello.
Va chiamata **dentro** un loop `firstPage()`/`nextPage()` del template
`GxEPD2_3C`, dopo `fillScreen()` e prima di `nextPage()`. Supporta i 2
formati del descrittore disponibili (BW / BWR, niente BWRY).

Pattern minimale one-shot:

```cpp
display.firstPage();
do {
  display.fillScreen(GxEPD_WHITE);
  GxEPDImage::showImage(display, *my_desc_ptr);
} while (display.nextPage());
display.hibernate();
```

Per immagini raw image2cpp B/N basta wrappare con la macro `GXEPD_BW_IMAGE`:

```cpp
GxEPDImage::showImage(display, GXEPD_BW_IMAGE(my_array, 960, 768));
```

Il chiamante è responsabile di: aprire il loop paged e chiamare
`hibernate()` se vuole spegnere il pannello.

**Multi-call per page.** `showImage` può essere chiamata 0, 1 o N volte
all'interno di una stessa iterazione del paged loop senza problemi: il
page-tracking interno avanza il counter solo quando il template chiude
la page (`writeImage(black, color)` chiamato da `nextPage()`), non a
ogni chiamata `showImage`. Utile per **compositing multi-immagine**:
sovrapporre più descrittori con offset `(x, y)` diversi, ognuno
disegnato correttamente nella sola porzione che intersecta la page
corrente. Vedi §3 "Loop pixel di `showImage` row-skip" per i dettagli
del meccanismo (identico al 9.7").

### Casi d'uso e firme

| # | Caso d'uso | Firma array (in `.h` incluso) | Firma chiamata |
|---|---|---|---|
| 1 | Bitmap **B/N raw** (image2cpp) | `const unsigned char img_xxx[] PROGMEM = { … };` | `GxEPDImage::showImage(display, GXEPD_BW_IMAGE(img_xxx, w, h));` |
| 2 | **BWR** da `epd_image_converter.pyw` | `const GxEPDImage::Descriptor img_xxx_desc;` *(auto-generato)* | `GxEPDImage::showImage(display, img_xxx_desc);` |
| 3 | **BWR raw inline** (2 piani separati) | `const unsigned char img_b[], img_r[] PROGMEM = { … };` | `GxEPDImage::showImage(display, GXEPD_BWR_IMAGE(img_b, img_r, w, h));` |
| 4 | **Single-channel diretto** (no GFX) | `const unsigned char img_b[], img_r[] PROGMEM = { … };` | `display.epd2.writeImageBlack(img_b, x, y, w, h, true);` + `…Red(…)` + `display.epd2.refresh(false);` |

Casi **1-3** vanno chiamati dentro un loop `firstPage()` / `nextPage()`
con `fillScreen()` prima, e seguiti da `display.hibernate()` se si vuole
spegnere il pannello.

Il caso **4** bypassa il template GFX e si chiama standalone (incluso
`refresh()` esplicito).

---

## 2. Due API siblings single-channel uniformi

I 2 piani RAM del controller SSD16xx sono esposti con shape identica per
scritture single-channel (no refresh):

```cpp
void writeImageBlack(const uint8_t* bitmap, int16_t x, int16_t y,
                     int16_t w, int16_t h, bool pgm = true);  // cmd 0x24
void writeImageRed  (const uint8_t* bitmap, int16_t x, int16_t y,
                     int16_t w, int16_t h, bool pgm = true);  // cmd 0x26
```

Convenzione bitmap input: bit=1 dove il pixel **non** appartiene a quel
canale (formato compatibile con lo script Python e image2cpp). Per
l'accent rosso il driver applica `~data` prima del transfer SPI per
allinearsi alla polarity nativa SSD16xx (bit=1 in RAM = accent acceso).

Differenza rispetto al 9.7": qui le primitive del terzo piano esistono, ma
**senza corpo**. Non le chiede il contratto della libreria, che è di due soli
metodi (`setPaged()` e `showImagePageHint()`) e in cui `showImage()` compone
black e red senza toccare un eventuale terzo piano: restano dichiarate per
compatibilità di API. Il pannello è a tre colori: il codice modello
`EL122H6W4A` ha campo colore `4`, cioè BWRY nominale, ma il campo colore non è
un dato per unità, e il vetro porta serigrafato `Newton PRO 12.2" BWR normal`.
Il 9.7" non le dichiara affatto. Vedi §6.

---

## 3. Architettura dual-controller master/slave

A differenza del 9.7" (single-controller SSD1677), il 12.2" è pilotato
da **2 controller SSD16xx** in configurazione master/slave, ciascuno
collegato a uno dei 2 cavi FFC del pannello e responsabile di **960×384**.

### ScreenPart inner class

Il driver introduce una inner class `ScreenPart` (pattern preso dal
1248c, dove sono 4 ScreenPart M1/S1/M2/S2; qui semplificato a 2 → M, S).
Ogni `ScreenPart` gestisce le scritture verso un singolo controller:

- proprio CS, DC condiviso col master (i 2 controller condividono SCK,
  MOSI, MISO, DC, RST a livello hardware);
- `WIDTH` e `HEIGHT` riferiti alla **metà** del pannello che gestisce;
- flag `_mirror_x` / `_mirror_y`, impostabili dallo sketch con
  `setMasterMirror()` / `setSlaveMirror()`, per ribaltare la banda che scandisce
  dal proprio bordo verso il centro nel verso opposto all'altra. Il
  ribaltamento è nel data path (ordine di righe, byte e bit), non nei registri:
  è una scelta di implementazione, non un obbligo: il contatore di indirizzo
  saprebbe decrementare da sè con `0x11`, ed è così che GxEPD2 tratta le due
  metà del GDEY0579Z93.

### Split del frame buffer

Lo split cade sull'**asse corto** del pannello: ogni controller pilota una
**banda 960×384**. Misurato al bring-up stampando un rettangolo 960×384 con
l'ESP32 su una sola coda FFC.

```
                       WIDTH = 960
   ┌───────────────────────────────────────────────────┐
   │   SLAVE  (coda corta)    960 × 384   righe 0..383     │
   ├───────────────────────────────────────────────────┤  HEIGHT = 768
   │   MASTER (coda lunga)    960 × 384   righe 384..767   │
   └───────────────────────────────────────────────────┘
```

I 960 px sono l'asse **source** (le due code si attaccano al centro dei bordi
lunghi, che sono i bordi dei source), i 768 px sono l'asse **gate**, spartito
384 + 384. La coda lunga dipinge la metà dal proprio lato, dritta, con il gate 0
alla giunzione: è la banda bassa del layout. La banda dello slave è ribaltata di
default in X e in Y (COF gemello ruotato di 180°), deduzione che si verifica con
i tile ad angolo marcato della fase `r` di `dual_panel_finder`.

### Dispatch outer-class

L'outer class `GxEPD2_SOLUM_122c_960x768` espone un'API GxEPD2 standard
(`writeImage`, `writeImagePart`, ecc.) e internamente fa dispatch verso
le 2 ScreenPart:

```cpp
S.writeImagePart(command, bitmap, ..., x, y, ...);
M.writeImagePart(command, bitmap, ..., x, y - S.HEIGHT, ...);
```

Le coordinate `y` per il master sono traslate di `-S.HEIGHT` per
riallinearle al sistema di coordinate locale della sua banda (righe 0..383
della RAM). Il clipping lo fa la `ScreenPart`, quindi la `y` negativa che il
master riceve per le righe alte, e viceversa, non produce scritture.

Per i comandi globali (init, power, refresh) il driver fornisce 2
helper `_writeCommandAll(uint8_t)` / `_writeDataAll(uint8_t)` che
abbassano simultaneamente CS_M e CS_S, in modo che entrambi i controller
ricevano lo stesso comando in parallelo; con un solo CS da abbassare
delegano a `_writeCommand()` / `_writeData()` della base. L'attesa
`_waitWhileAnyBusy` lascia il master a `_waitWhileBusy()` della base, con
timeout, diagnostica e busy callback, e poi attende lo slave: esce solo
quando NESSUNO dei due controller è busy.

> ⚠️ È qui che il modello potrebbe rivelarsi sbagliato. Se i due controller sono
> una coppia in cascade stanno su **un solo** chip select e si distinguono per
> il bit 7 dell'opcode: `_writeCommandAll` con due CS non avrebbe più senso, e
> `_cs_s` / `_busy_s` sparirebbero. Lo decide
> `examples/12_2c/dual_panel_finder`.

### Modalità single-CS per bring-up

Per il bring-up iniziale è disponibile una variante di costruttore
`(cs, dc, rst, busy)` che cabla solo il master (slave passato a `-1`).
In questa modalità la `ScreenPart S` ritorna `isActive() == false` e
tutte le scritture verso lo slave vengono saltate. Permette di
validare il primo controller in isolamento prima di cablare il secondo.

---

## 4. Sistema di descrittori universali (`namespace GxEPDImage`)

Il namespace è unico per la libreria e vive in
[`src/GxEPDImage.h`](src/GxEPDImage.h), incluso da tutti i driver:

```cpp
namespace GxEPDImage {
  enum Format : uint8_t {
    FORMAT_BW_1BPP   = 0,   // 1 buffer 1bpp (compat image2cpp)
    FORMAT_BWR_1BPP  = 1,   // buffer separati black + red
    FORMAT_BWRY_1BPP = 2,   // 3 buffer: showImage rende i primi due
  };

  struct Descriptor {
    Format format;
    uint16_t width, height;
    const uint8_t *data0, *data1, *data2;  // data2 ignorato su questo driver
  };
}
```

Il descrittore porta con sè formato e dimensioni. Per costruire
descrittori inline lo header espone le macro di comodo:

```cpp
GXEPD_BW_IMAGE(ptr, w, h)
GXEPD_BWR_IMAGE(black, red, w, h)
```

`GXEPD_BWRY_IMAGE` esiste, ma `showImage()` rende i soli `data0` e `data1`: il
terzo piano di un descrittore non viene scritto da nessuna parte, su nessun
driver. Per pilotarlo servirebbe una scrittura out-of-band del chiamante, prima
di `firstPage()`, con una primitiva del driver che abbia davvero un corpo.

Lo script Python [`tools/epd_image_converter.pyw`](tools/epd_image_converter.pyw) genera automaticamente una
variabile `img_<nome>_desc` ad ogni conversione, pronta per essere
passata a `showImage()`. Per il 12.2" lo script va invocato con il
flag BWR (no canale giallo).

---

## 5. Punti `TODO[VERIFY]` da validare al bring-up

I datasheet di prodotto sono materiale marketing e **non dichiarano** nè il
controller IC, nè come i 2 FFC si dividano i pixel, nè la sequenza di init.
Quello che si sa lo si sa dalle etichette di fabbrica, dalle foto del teardown
di certificazione e dalle misure di bring-up, riassunte nella tabella qui sotto; il collegamento della
seconda coda in [docs/122c/cable_linking.md](docs/122c/cable_linking.md).

Stato punto per punto, con il valore che il codice usa oggi:

| Punto | Nel codice oggi | Stato | Cosa fare |
|---|---|---|---|
| Controller IC | sequenza SSD16xx presa dal 9.7" | **chiuso** | niente |
| Split master/slave | slave righe 0..383, master (coda lunga) righe 384..767, `y - S.HEIGHT` al master | **chiuso** | niente |
| Geometria per controller | `0x01` MUX da `PART_HEIGHT` = 384, finestre `0x44`/`0x45` in pixel | **chiuso** | niente |
| Come si indirizza il secondo controller | runtime: `ADDRESSING_DUAL_CS` (default) o `ADDRESSING_CASCADE` (un CS, slave a `opcode \| 0x80`, init a una passata nuda più `0x91 = 03` e `0x21 = 00 10`) | **aperto, ed è il punto critico** | Lo decidono la mappa del tag e la fase 0 di [cable_linking.md](docs/122c/cable_linking.md); nel firmware si sceglie con `SECOND_CONTROLLER_CASCADE` in `Layout_122c.h`, che in cascade chiama `setAddressingMode(ADDRESSING_CASCADE)` e toglie CS e BUSY dello slave |
| Perchè la seconda coda non risponde | n/a | **aperto** | Esclusa la piedinatura standard con controller indipendente; restano slave in cascade, piedinatura diversa o enable, chip guasto, vedi [cable_linking.md](docs/122c/cable_linking.md#1-punto-di-partenza) |
| Perchè i controller sono due, e divisi per righe | `PART_HEIGHT` = 384 | **chiuso, per conto** | L'SSD1677 ha 960 source e **680 gate**. Nativi: 9.7" = 672 gate, 11.6" = 640, 12.2" = **768**. Il 12.2" sfora il limite di un chip solo, quindi due controller sono obbligati e lo split **deve** stare sull'asse gate: su quello source un chip solo basterebbe. Non è più un'osservazione, è una derivazione |
| Quale coda è quale banda | coda lunga = banda bassa | **chiuso** | Osservato: con la sola coda lunga l'immagine compare nella metà dal suo lato |
| Ribaltamento della banda | data path (righe, byte, bit) con `setSlaveMirror(true, true)` di default | aperto quale combinazione serva | Provare le quattro combinazioni dallo sketch. Alternativa da valutare: entry mode `0x11` con decremento, come fa GxEPD2 sul GDEY0579Z93 |
| Refresh time | `full_refresh_time = 25000` ms | da misurare | Allineare al tempo reale misurato sulla banda che stampa |
| Clock SPI | default 10 MHz nel driver, come il 9.7" | da verificare | Su alcuni pannelli SSD1677 il controller non tollera clock alti: 10 MHz è il valore prudente, e la sonda a 20 MHz di `dual_panel_finder` dice se il pannello regge di più |
| LUT | OTP del controller | da verificare | Se ghosting, LUT esplicite via `0x32` |

---

## 6. Convivenza con il driver SOLUM 9.7"

Il namespace `GxEPDImage` non è duplicato: sta in
[`src/GxEPDImage.h`](src/GxEPDImage.h) e lo includono tutti i driver della
libreria. Includere due header driver nella stessa translation unit non
ridefinisce niente, e il template `showImage()` è uno solo per entrambi i
pannelli.

Il contratto che quel namespace chiede sono **due soli metodi**, `setPaged()` e
`showImagePageHint()`: `showImage()` compone i piani black e red e non tocca un
eventuale terzo piano, quindi nessun driver deve dichiarare primitive che non
gli servono, e nessuno ha no-op imposti dal contratto. Il namespace dichiara
anche `FORMAT_BWRY_1BPP`, di cui `showImage()` rende i primi due piani: un
descrittore a tre piani è quindi stampabile su entrambi i driver, con il terzo
ignorato, e lo stesso firmware compila contro i due senza rami condizionali.

La scelta del pannello si fa a monte, con il define di selezione che
[`src/GxEPD2_SOLUM.h`](src/GxEPD2_SOLUM.h) traduce in include e nome della
classe, vedi [Selezione del driver](README.md#selezione-del-driver). Anche
l'arità del costruttore è uniforme: entrambi i driver accettano la struct
`GxEPD2_SOLUM_Pins`, e questo legge `cs2` / `busy2` per il secondo controller,
campi che sul 9.7" restano a -1. Uno sketch che cambia pannello non riscrive nè
l'include nè la riga di costruzione del display.

**Bus SPI**: come il 9.7", questo driver passa da `_pSPIx` / `_spi_settings`
della base `GxEPD2_EPD`. Le ScreenPart non ne tengono copie nè riferimenti: il
driver glieli passa a ogni scrittura, perchè `GxEPD2_3C` tiene il driver per
valore e lo copia, e un riferimento resterebbe legato all'oggetto d'origine. Il
default impostato dai costruttori è l'oggetto `SPI` globale a 10 MHz; un
`selectSPI(hspi, ...)` chiamato prima di `init()` lo sostituisce.

**Init e pin dalla base**: il driver non tiene copie dei pin del master, usa
`_cs`, `_dc`, `_rst` e `_busy` di `GxEPD2_EPD`. `init()` configura CS e BUSY
dello slave, chiama `GxEPD2_EPD::init()` per flag, diagnostica, pin del master
e impulso di reset. Il bus non lo tocca: lo sketch lo apre sui pin della propria
board con `GxEPD2_SOLUM::beginBus()` e lo passa con l'overload di `init()` che
riceve bus e impostazioni e fa `selectSPI()` prima di `init()`, e il `begin()`
della base su un bus già aperto non ne cambia i pin. Il default di `reset_duration` è quello
della base, 10 ms.

---

## 7. API completa

La lista degli overload `drawImage*` / `writeImage*` / `writeImagePart*`
ereditati dalla base class è documentata in
[drawImage_overloads_it.md](drawImage_overloads_it.md)
(o la versione inglese
[drawImage_overloads.md](drawImage_overloads.md)):
le firme sono identiche per i 2 driver, cambia solo l'implementazione
sottostante (single-controller nel 9.7", dual-controller qui).

Sono override di virtual del base class `GxEPD2_EPD` necessari al
contratto della libreria e non sono pensati per uso diretto: lo sketch
chiama `showImage()` per immagini singole, mentre nel flusso paged il
template `GxEPD2_3C` invoca `writeImage(black, color, ...)` una volta per
pagina.

Differenze API rispetto al 9.7":

| API | 9.7" | 12.2" |
|---|---|---|
| `clearScreen(value)` | ✓ | ✓ |
| `clearScreen(black, color)` | ✓ | ✓ |
| `clearScreen(black, color, yellow)` | **assente** | **assente** |
| `writeScreenBuffer(value)` | ✓ | ✓ |
| `writeScreenBuffer(black, color)` | ✓ | ✓ |
| `writeScreenBuffer(black, color, yellow)` | **assente** | **assente** |
| `writeImageBlack` | solo nella sottoclasse `GxEPD2_SOLUM_097c_PartialProbe` dell'esempio `panel_diagnostic` (cmd 0x24) | ✓ (cmd 0x24) |
| `writeImageRed` | solo nella sottoclasse `GxEPD2_SOLUM_097c_PartialProbe` dell'esempio `panel_diagnostic` (cmd 0x26) | ✓ (cmd 0x26) |
| `writeImageYellow` | **assente** (0x28 è VCOM Sense, misurato) | dichiarata, corpo vuoto |
| `preserveYellow` / `isYellowPreserved` | **assenti** | dichiarate, corpo vuoto |
| `setPaged()` override | ✓ | ✓ |
| `showImagePageHint()` getter | ✓ | ✓ |
| Bulk-SPI `writeBytes` | ✓ | ✓ |
| Dual-controller dispatch | n/a | ✓ (M + S) |
| Costruttore single-CS bring-up | n/a | ✓ |

---

## 8. Cablaggio hardware (Waveshare board / ESP32 Dev Board generica)

Il reverse engineering del collegamento della coda corta (incognite, misure, criteri di decisione,
prove di conferma) sta in [docs/122c/cable_linking.md](docs/122c/cable_linking.md); lo schema grafico
del cablaggio, con i pin della board, le varianti, le protezioni e la messa in servizio, in
[docs/122c/cable_linking.html](docs/122c/cable_linking.html).

Il costruttore con i due controller passa il pinout dalla struct uniforme della libreria (cs, dc,
rst, busy, cs2, busy2); con `cs2` e `busy2` a -1 le scritture verso la metà slave vengono saltate,
che è il bring-up a una sola coda:

```cpp
#define SOLUM_PANEL_122C
#include <GxEPD2_3C.h>
#include <GxEPD2_SOLUM.h>

GxEPD2_3C<GxEPD2_SOLUM_DRIVER_CLASS,
          SOLUM_MAX_HEIGHT(GxEPD2_SOLUM_DRIVER_CLASS)>
    display(GxEPD2_SOLUM_DRIVER_CLASS(GxEPD2_SOLUM_Pins{
        /*cs   */ 15, /*dc   */ 27, /*rst  */ 26, /*busy */ 25,
        /*cs2  */ 32, /*busy2*/ 22 }));   // coda corta su breakout, due CS
```
