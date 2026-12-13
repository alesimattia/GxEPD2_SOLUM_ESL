# Reverse engineering del collegamento della coda corta

Obiettivo: scoprire come la scheda del tag collega la coda corta (`FPC-7716`) del SOLUM 12.2", per
rifare lo stesso collegamento dalla Waveshare ESP32 Driver Board e pilotare tutto il vetro. Lo schema
grafico del cablaggio, con i pin della board, sta in [`cable_linking.html`](cable_linking.html).

## 1. Punto di partenza

- Il pannello ha **due controller da 384 righe**, uno per coda. Il controller della coda lunga
  indirizza 680 righe, ma sul vetro ne arrivano 384: una coda sola non basta.
- **Coda lunga = master**: in J1 funziona e dipinge la metà dal proprio lato.
- **Coda corta da sola è muta**: in J1, con booster, BS1 a GND e reset da 2 a 50 ms, il BUSY segue il
  pull e nessun comando ha risposta. Un controller indipendente con la stessa piedinatura della lunga
  avrebbe risposto: quel caso è escluso.
- **Scheda del tag** ([lato componenti](my_panel/solum_driver_board2.png),
  [lato rame](my_panel/solum_driver_board1.png)): booster accanto al connettore della coda lunga, in
  basso sulla gamba destra; connettore della coda corta nudo, in alto, con le piste che vanno verso il
  lato del booster; piazzole di test dorate sul lato rame accanto a entrambi.

**Ipotesi di lavoro: la coda corta è uno slave in cascade.** Nella cascade SSD16xx (datasheet SSD1683
§6.12) lo slave, selezionato dallo strap `M/S#` a VSS, ha oscillatore e booster spenti e prende dal
master il clock `CL` e le tensioni VDD, VGH, VGL, VSH1, VSH2, VSL, VCOM; i due chip condividono il CS
e lo slave si indirizza con opcode | 0x80. Senza master resta muto, come misurato. Alternative ancora
aperte: piedinatura diversa con un enable su un pad che J1 non collega, oppure chip danneggiato.

## 2. Cosa bisogna scoprire

| # | Incognita | La risolve |
|---|---|---|
| 1 | Quali pad della coda corta il tag collega al connettore con il booster, cioè il ponte da rifare | Misura A |
| 2 | Su quale pad passa `CL` (candidati 1, 4, 6, 7) | Misura A |
| 3 | Dove sta lo strap `M/S#` e a cosa va | Misura A, poi B |
| 4 | Quanti CS e quanti BUSY usa l'MCU del tag: la topologia | Misura A (tabella B), o C |
| 5 | Se la coda corta ha la stessa piedinatura della lunga, o rovesciata | Misura B |
| 6 | Che il chip della coda corta sia vivo | Prove elettriche (§6) |

Ordine: **A → B → (C) → prove elettriche**. A e B non alimentano niente. Nessun filo alimentato verso
la coda corta prima di A e B: un rail fino a ±20 V su un pin logico distrugge il controller.

## 3. Misura A · Scheda del tag, in continuità

Pannello staccato, batterie tolte. Multimetro in continuità, poi in Ω. **Mai sui piedini da 0,5 mm**:
misura sulle piazzole di test e sulle vie del lato rame, oppure con una prolunga FFC a 24 poli e una
breakout in ciascun connettore del tag (prolunghe dello **stesso tipo**, altrimenti una rovescia la
numerazione).

**Pin 1 di ogni connettore** (segno rosso e triangolo in serigrafia all'estremità destra, da
confermare): il pad 17 (VSS) deve suonare verso il negativo del portabatterie. Se suona l'8 (= 25 − 17)
la numerazione di quella prolunga è rovesciata.

| Connettore | Pin 1 | Pad che suona verso massa |
|---|---|---|
| con booster (coda lunga) | | |
| nudo (coda corta) | | |

**Tabella A · Connettore nudo.** Per ogni pad: quale pad del connettore con il booster suona; se va a
massa o a 3,3 V; se non suona niente, dove va la pista (pin dell'MCU, componente, nessuna). Sui pad
verso massa o 3,3 V misura in Ω nei due versi: valori uguali = resistenza (uno strap), diversi = diodo.

| Pad | Presunto (piedinatura di J1) | Atteso se cascade | Suona verso il pad booster | Massa / 3,3 V / Ω | Altro (MCU, componente) |
|---|---|---|---|---|---|
| 1 | NC | candidato CL o M/S# | | | |
| 2 | GDR | nessuna pista | | | |
| 3 | RESE | nessuna pista | | | |
| 4 | NC | candidato CL o M/S# | | | |
| 5 | VSH2 | 5 | | | |
| 6 | TSCL | candidato CL o M/S# | | | |
| 7 | TSDA | candidato CL o M/S# | | | |
| 8 | BS1 | massa, o come il pad 8 | | | |
| 9 | BUSY | aperto | | | |
| 10 | RES# | 10 | | | |
| 11 | D/C# | 11 | | | |
| 12 | CS# | 12 | | | |
| 13 | SCK | 13 | | | |
| 14 | MOSI | 14 | | | |
| 15 | VDDIO | 15 | | | |
| 16 | VCI | 16 | | | |
| 17 | VSS | 17 e massa | | | |
| 18 | VDD | 18 | | | |
| 19 | VPP | nessuna pista | | | |
| 20 | VSH1 | 20 | | | |
| 21 | VGH | 21 | | | |
| 22 | VSL | 22 | | | |
| 23 | VGL | 23 | | | |
| 24 | VCOM | 24 | | | |

**Tabella B · Linee dell'MCU.** Segui le piste dei pad logici fino all'RTL8762. [inferenza] Se vale la
piedinatura del 9.7" R2 (`web_sources/atc1441_README_EL097R2CRN.md`): RST P0_0, D/C P0_1, CS P0_2,
CLK P0_4, MOSI P0_6, BS P3_2, BUSY P3_3.

| Pad | Segnale | Connettore booster → pin MCU | Connettore nudo → pin MCU, o "come il booster" |
|---|---|---|---|
| 8 | BS1 | | |
| 9 | BUSY | | |
| 10 | RES# | | |
| 11 | D/C# | | |
| 12 | CS# | | |
| 13 | SCK | | |
| 14 | MOSI | | |

## 4. Misura B · Le due code sul pannello, a board spenta

Dice se la coda corta ha la stessa piedinatura della lunga. Coda corta nella breakout FPC-24P, USB
scollegato. Modalità diodo, puntale rosso sulla massa, nero sui fori (ogni pin del controller ha un
diodo di protezione verso VSS):

| Lettura | Significato |
|---|---|
| 0,4-0,7 V | pin logico |
| ~0 V, bip | massa o strap |
| sale piano | alimentazione o rail (condensatore che si carica) |
| OL | nessuna pista, o resistenza alta (rileggi in Ω nei due versi) |

1. **Massa**: coda lunga in J1, pinza rossa su J3-14 (GND), nero sul foro 17 della breakout. Bip = la
   massa arriva alla coda corta attraverso il pannello. OL: da qui la pinza va sul foro 17.
2. **Coda corta**: fori da 1 a 24, colonna "Corta".
3. **Coda lunga, il riferimento**: scambia le code (corta in J1, lunga nella breakout), colonna
   "Lunga". I fori da 8 a 14 devono dare 0,4-0,7 V. Poi rimetti le code come prima.
4. **Continuità fra le code**: pinza su J3-9..J3-15, J4-16 (i pin logici della lunga) e sui condensatori
   attorno a J1, puntale sui fori della corta. Atteso: suonano solo 17 e forse 24 (VCOM).

| Pad | 1 | 2 | 3 | 4 | 5 | 6 | 7 | 8 | 9 | 10 | 11 | 12 | 13 | 14 | 15 | 16 | 17 | 18 | 19 | 20 | 21 | 22 | 23 | 24 |
|---|---|---|---|---|---|---|---|---|---|---|---|---|---|---|---|---|---|---|---|---|---|---|---|---|
| Lunga | | | | | | | | | | | | | | | | | | | | | | | | |
| Corta | | | | | | | | | | | | | | | | | | | | | | | | |

## 5. Misura C · Cattura logica, se il tag funziona ancora

Con il tag alimentato a batterie e il pannello collegato, un analizzatore logico a 3,3 V sulle piazzole
delle linee dei due connettori mostra quanti CS usa, la sequenza dei comandi (opcode | 0x80 = cascade),
i livelli di BS e `M/S#` e il clock su `CL`. È la misura più informativa ed è a rischio nullo.

## 6. Come si decide

| Risultato | Topologia | Cosa fare |
|---|---|---|
| A: rail del nudo sugli stessi numeri del booster, un pad fra 1/4/6/7 verso il booster, un altro verso massa, CS comune | **cascade** | ponte di `CL` e dei rail fra le code, CS unico su GPIO15, `SECOND_CONTROLLER_CASCADE = true` in `Layout_122c.h` |
| A: pad 12 e pad 9 del nudo verso altri pin dell'MCU, in comune al più VGH e VGL | **due CS** | CS su GPIO32, BUSY su GPIO22, ponte dei soli VGH e VGL, condensatori propri sugli altri rail, `SECOND_CONTROLLER_CASCADE = false` |
| B: colonne uguali fra lunga e corta | stessa piedinatura | lo schema di `cable_linking.html` vale |
| B: uguali leggendo la corta al contrario (k contro 25 − k) | coda specchiata | rifare lo schema con la numerazione rovesciata prima di collegare |
| B: diverse solo su 1, 4, 6, 7 | lì passano `CL`, `M/S#` o un enable | incrociare con A |
| B: diverse altrove | piedinatura diversa | ricostruirla da A, non collegare niente |

## 7. Prove elettriche di conferma

Con lo sketch `dual_panel_finder` (`c` = LUNGA, `f` = sì, poi `t`), una fase per volta. Fili verso la
coda corta sempre a board scollegata, 100-330 Ω in serie su ogni segnale, VCI e VDDIO dalla net
EPD_3.3V vicino a J1 (mai dal 3V3 dell'header), pad 2, 3 e 19 sempre aperti, ponticelli 15-16 e 8-17
sulla breakout.

| Fase | Collegamento | Cosa dice |
|---|---|---|
| `t` stato 2, sola logica | GND, VCI/VDDIO, RST, D/C, CS su GPIO32, SCK, MOSI, BUSY su GPIO22; nessun rail. Strap debole 4,7-10 kΩ, un candidato e un livello alla volta | BUSY che sale dopo SWRESET = il chip risponde da sè (due CS, o enable trovato). Nessuna risposta = non conclude, si passa alla cascade |
| `t` stato 3, ponte cascade | CS della corta su GPIO15, `CL` e VDD, poi i rail uno alla volta (VCOM, VSH1, VSH2, VSL, per ultimi VGH e VGL) da una seconda breakout sulla coda lunga | **compaiono le due bande** = cascade dimostrata; la scheda DRV dà la specchiatura dello slave |
| `t` stato 4, ponte a due CS | VGH e VGL dalla lunga, 1 µF/50 V sugli altri rail della corta | compaiono le due bande = due CS dimostrati |

Dopo ogni spostamento del pannello la sonda `4` verifica che il master risponda ancora (SWRESET 2 ms):
il contatto della coda lunga in J1 è fragile.

## 8. Esito

| Voce | Valore |
|---|---|
| Topologia | cascade / due CS / da chiarire |
| Pad di `CL` sul connettore nudo | |
| Pad di `M/S#` e collegamento | |
| Pad in comune fra i due connettori | |
| Piedinatura della coda corta | uguale / rovesciata / diversa |
| Pin MCU di CS e BUSY (ed eventuali CS2, BUSY2) | |
