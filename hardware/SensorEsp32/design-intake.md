# Design intake: SensorEsp32

Kamersensor met e-paper, wifi en twee aanraaktoetsen. Stand: schema klaar, geplaatst en gerouteerd (2026-12-31), nog niet besteld.

## scope
State: given — Source: vraag van de gebruiker
- Functional blocks: Seeed XIAO ESP32C6 (module met USB-C, 3,3 V-regelaar en antenne), GDEY0154D67 e-paper met eigen boost-driver, DS18B20 buiten de behuizing, 2 aanraaktoetsen (- / +) via metalen schroefjes en korte draden
- Interfaces: USB-C op de XIAO (5 V, flashen en debug), wifi, 24-polige FPC, 1-Wire (sensor), SPI (display)

## rails
- 5V: enkel op de XIAO; de 5V-pin wordt op deze print niet gebruikt
  State: decided — Source: 5 V gevraagd, XIAO gekozen door de gebruiker
- +3V3: 3,3 V; bron 3V3-pin van de XIAO (regelaar SGM6029 op de module)
  State: hypothesis — Seeed geeft geen maximumstroom voor de 3V3-pin; te meten tijdens het verversen van het display
- VTOUCH: +3V3 via 100 ohm / 1 uF, enkel voor de twee AT42QT1010
  State: decided — Source: ontstoring van de touchvoeding

## fab
State: hypothesis — te bevestigen door keuze van de fabrikant

## stackup
State: hypothesis — te bevestigen door de fabrikant
- 4 lagen: F.Cu signalen met GND-opvulling / In1 +3V3-vlak / In2 GND-vlak / B.Cu componenten; 1,6 mm. GND ligt op In2 omdat alle componenten op B.Cu zitten (boostlus en touch)

## mechanical
State: decided — Source: "zo klein mogelijk", datasheet display
- Print 33 x 42 mm met uitsparing van 15 x 4 mm in de onderrand; enkel de USB-connector steekt ca. 1,2 mm uit aan de linkerrand
- Boven: enkel display (flex vouwt door de uitsparing naar J2). Onder: XIAO (USB aan de linkerrand, antenne naar rechts), driver, touch. Onderrand: soldeergaten E1 (-), E2 (+) en U3 (DS18B20)
- Flex 14,3 mm: bocht ca. 6 mm, ca. 8 mm over tot in J2 (berekend; buigstraal niet bevestigd)
- Printomtrek zit in footprint BRD1 (Board_33x42_FlexNotch)
- State hypothesis: display op ca. 1 mm schuimtape; lengte en insteekdiepte van de displayflex te controleren met een 1:1-print; geen behuizing of bevestigingsgaten vastgelegd

## environment
State: hypothesis — binnenshuis; te bevestigen door de gebruiker

## compliance
State: missing

## assembly
State: decided — met de hand soldeerbaar (vraag van de gebruiker): 0603/0805, SOT-23-6 en SOD-323 met lange soldeervlakken, XIAO enkel aan de rand gesoldeerd. Moeilijkst: J2 (0,5 mm) en Q1 (SOT-323)

## test
State: decided
- Flashen via USB van de XIAO; de knoppen BOOT en RESET zitten op de module

## departures
Geen.

## circuit departures
| Block | Baseline | Departure | Reason and evidence |
|---|---|---|---|
| Sensor | DS18B20 datasheet | geen; pull-up R8 4k7, C8 100 nF | keuze van de gebruiker (SHT45-voorstel verworpen): kan makkelijk buiten de behuizing |
| E-paper | GDEY0154D67 datasheet, hfst. 9 | geen | |
| Touch | AT42QT1010 datasheet | SYNC naar GND; elektrode = metalen schroefje in de behuizing via korte draad op E1/E2; ESD-diode D4/D5 (CDSOD323-T05LC, ca. 1 pF) | low-power mode; 1010 i.p.v. 1011 wegens herkalibratie na ca. 60 s; schroefje wordt rechtstreeks aangeraakt |
| Voeding | regelaar op de XIAO | geen eigen regelaar meer; C5 10 uF en C6 100 nF op +3V3 | minder onderdelen, met de hand te solderen |
| ESP | Seeed XIAO ESP32C6 | geen; eigen footprint zonder de vlakken onder de module | MINI-1 is moeilijk met de hand te solderen |

## calculations
| Ref | Quantity | Formula | Result |
|---|---|---|---|
| L2 | Isat | SRN4018-470M volgens Farnell | 0,62 A (nodig: 0,5 A) |

## electrical checks
| Block | Check | Result |
|---|---|---|
| Alles | ERC | 0 fouten, 0 waarschuwingen |
| Alles | Netlijst van de XIAO tegen de pin map van Seeed | in orde |
| Touch | C11/C13 10 nF, R11/R12 10k | hypothesis: afstemmen met de echte behuizing |
| L2 | Bourns SRN4018-470M | gekozen; past op de NR-40xx-footprint |

## placement checkpoint
| Board revision | Evidence | Accepted by and when |
|---|---|---|
| Eerste plaatsing (33 x 55) | vervallen | - |
| Tweede plaatsing (33 x 42, MINI-1) | vervallen | - |
| Derde plaatsing (33 x 42, XIAO) | DRC: 0 fouten buiten de nog te routeren verbindingen; score_placement leest de omtrek uit een footprint niet | aanvaard door gebruiker 2026-12-31; C16-C23 daarna op y = 75,05 met 1,75 mm steek gezet om te kunnen routeren |

DRC na routeren (2026-12-31): 0 fouten, 0 onverbonden. 126 waarschuwingen, vooral opdruk (referentieteksten over elkaar en over pads) en veldverschillen met schema of bibliotheek. Konnect kan referentieteksten niet verplaatsen: dat moet in KiCad zelf.

## routeerregels
- Sporen naar E1 en E2 kort en weg van andere sporen
- Geen koper op alle lagen rond de antenne van de XIAO (rechts van x = 119, boven y = 70); het display ligt daar wel achter, dus het wifi-bereik testen
- Kleine lus C14, L2, Q1, C15, D1-D3
- Silkscreen opruimen (overlappende namen, BRD1)

## firmware
- Sensor-id: het DS18B20-id, zoals in de bestaande firmware (12 hex)
- De ESP laten slapen tussen metingen om de opwarming in de behuizing laag te houden

## pinnen XIAO
| Pin | GPIO | Net |
|---|---|---|
| D0 | 0 | TOUCH_DN (kan wekken) |
| D1 | 1 | TOUCH_UP (kan wekken) |
| D2 | 2 | ONEWIRE |
| D3 | 21 | EPD_CS |
| D4 | 22 | EPD_RST |
| D5 | 23 | EPD_BUSY |
| D6 | 16 | EPD_DC (is ook TX: tijdens het opstarten komt hier logtekst op; onschadelijk zolang CS hoog is) |
| D8 | 19 | EPD_SCK |
| D10 | 18 | EPD_MOSI |
| D7, D9 | 17, 20 | vrij |

- GPIO3 en GPIO14 schakelen de antenne op de module: GPIO3 laag en GPIO14 laag = ingebouwde antenne

## routering

- 272 sporen en 78 via's (0,6/0,3 mm), sporen 0,2 mm; 3,3 V, VGH, VGL en RESE 0,3 mm; schakelknopen van de boost 0,4 mm
- Onder de XIAO lopen enkele sporen en via's onder soldeermasker. De module heeft onderaan blanke pads: leg er isolatietape (Kapton) tussen
- De DS18B20 krijgt 3,3 V via een spoor; het 3V3-vlak stopt op y = 87,5 om minder warmte naar de sensor te leiden. Het GND-vlak loopt wel door

## 3D-modellen

- U2: model van de XIAO ESP32-C3 (`3dmodels/`, uit het project stroommeter-xiao), zelfde vorm als de C6 maar niet het echte C6-model
- J2: Hirose FH12-24S als benadering van de Amphenol F32Q; niet gebruiken om de behuizing exact op te meten
- L2: Bourns SRN4018, juiste model
