# e-CzasPL ferrite receiver — hardware (variant A)

Two boards. HEAD is the small analog head (DCF ferrite, 225 kHz tank, BF545A follower). MAIN is the RF amplifier, 74HC4053 mixer, audio filter, analog supply, LEDs, and two sockets for an off-the-shelf ESP32-DevKitC V4. The DevKit is not a custom MCU footprint.

Sheets are `HEAD` and `MAIN` (`kicad/head.kicad_sch`, `kicad/main.kicad_sch`), opened from `kicad/esp32_eczas_ferrite.kicad_sch`. Blocks on the sheets: HEAD, RF, MIX, AF, PWR, MCU, OUT.

There is no PCB. KiCad is the schematic, the netlist check, the BOM, the PDF, and the PNG renders in `png/`.

## Sheets

Root is the hierarchy and the build notes. HEAD is the ferrite tank and the BF545A follower. MAIN is the amplifier, mixer, filter, supply, DevKit sockets, and the outputs.

![Root sheet](png/01-root.png)

![HEAD sheet](png/02-head.png)

![MAIN sheet](png/03-main.png)

## ESP32-DevKitC V4 connectors

Pin order is the current Espressif user guide (headers **J2** and **J3**, pin 1 at the antenna end, USB at the other end):

https://docs.espressif.com/projects/esp-dev-kits/en/latest/esp32/esp32-devkitc/user_guide.html

Older IDF v4.4 pages called the left header J1. The pin order is the same. This schematic uses J3 for Espressif J2 and J4 for Espressif J3, because J1 and J2 are the head cable.

Use an ESP32-WROOM-32 or ESP32-SOLO DevKit. A WROVER module reserves GPIO16 and GPIO17 for PSRAM, and those two pins are NMEA RX and NMEA TX.

Schematic J3 = Espressif J2 (left header). The DevKit silkscreen on pin 1 says 3V3; this schematic leaves that pin open.

| Pin | Silkscreen | Net |
| --- | --- | --- |
| 1 | 3V3 | NC |
| 2 | EN | NC |
| 3 | VP / GPIO36 | NC |
| 4 | VN / GPIO39 | NC |
| 5 | IO34 | ADC_IN |
| 6 | IO35 | NC |
| 7 | IO32 | NC |
| 8 | IO33 | NC |
| 9 | IO25 | NC |
| 10 | IO26 | LED_PPS |
| 11 | IO27 | NC |
| 12 | IO14 | NC |
| 13 | IO12 | NC |
| 14 | GND | GND |
| 15 | IO13 | NC |
| 16 | D2 / GPIO9 | NC |
| 17 | D3 / GPIO10 | NC |
| 18 | CMD / GPIO11 | NC |
| 19 | 5V | +5V |

Schematic J4 = Espressif J3 (right header). Pin 1 is GND.

| Pin | Silkscreen | Net |
| --- | --- | --- |
| 1 | GND | GND |
| 2 | IO23 | PPS_ESP |
| 3 | IO22 | LED_DCD |
| 4 | TX / GPIO1 | NC |
| 5 | RX / GPIO3 | NC |
| 6 | IO21 | LED_FRM |
| 7 | GND | GND |
| 8 | IO19 | LED_FIX |
| 9 | IO18 | LO_ESP |
| 10 | IO5 | NC |
| 11 | IO17 | NMEA_TX |
| 12 | IO16 | NMEA_RX |
| 13 | IO4 | NC |
| 14 | IO0 | NC |
| 15 | IO2 | NC |
| 16 | IO15 | NC |
| 17 | D1 / GPIO8 | NC |
| 18 | D0 / GPIO7 | NC |
| 19 | CLK / GPIO6 | NC |

Names on the right of each header are the silkscreen. Labels on the left are the nets. An X is a pin left open. Strapping pins 0, 2, 5, 12, 15 and flash pins 6–11 are open, matching plan §4.5. J3 pin 1 is the DevKit 3V3 pin and is open on this board. The module's own red power LED shows that 3.3 V is up.

D1–D4 are optional. The firmware runs without them.

Sockets J3 and J4 have 38 pins. Solder the 13 that are electrically used, plus one pin at each outer end of each strip so the DevKit is held mechanically, and leave the other socket pins unsoldered. The used pins are J3 pin 19 (5V), J3 pin 14 and J4 pins 1 and 7 (GND), J3 pin 5 (IO34), J3 pin 10 (IO26), J4 pin 2 (IO23), J4 pin 3 (IO22), J4 pin 6 (IO21), J4 pin 8 (IO19), J4 pin 9 (IO18), J4 pin 11 (IO17), and J4 pin 12 (IO16). J3 pin 19 and J4 pin 1 are already outer ends, so the two added pins are J3 pin 1 and J4 pin 19. Those two are soldered only to hold the module. J3 pin 1 stays electrically open.

Firmware pinout (`ESP32/firmware/README.md`): GPIO18 LO, GPIO34 ADC, GPIO23 1PPS, GPIO17 NMEA TX, GPIO16 NMEA RX, GPIO21/22/19/26 LEDs. UART0 diagnostics stay on the DevKit USB (GPIO1/GPIO3), which are not wired on J4.

## Assembly

- Build HEAD and MAIN separately. Keep the head 0.5–2 m from the ESP32 and from power supplies.
- Cable between J1 and J2 is shielded, 3 wires, same pin order at both ends: 1 = +5V_HEAD, 2 = signal (HEAD_OUT on the head, SIG_IN on the main board), 3 = GND. The shield is GND at both ends.
- Power comes only from the DevKit USB connector. Do not also feed the 5V header pin. USB 5 V enters MAIN as +5V, through FB1 to +5V_F. U4 (MCP1700-3302E) makes +3V3A for the analog ICs. Do not tie the DevKit 3V3 pin to +3V3A.
- One ground net. On the board, star the analog ground at U4. LED and ESP32 current must not return through the ground of U1–U3 (plan §5.9 rule 2).
- R15 (100 Ω) sits at the ESP32 end of the LO wire (GPIO18 → R15 → U2 pin 11), away from U1 and SIG_IN.
- Each IC gets its 100 nF next to the supply pins (C28 at U1, C29 at U2, C30 at U3). C26 and C27 decouple VREF; keep them near U1 and U3.
- C1, C2, C13, and C14 are C0G/NP0, film, or mica.
- Leave Wi-Fi and Bluetooth off. The firmware already compiles them out.
- Point the rod perpendicular to the bearing of Solec Kujawski. Do not put metal along the rod.
- Above about 100 dBµV/m, fit R11 as 0 Ω. The sheet carries the sentence `R11 = 0 ohm above 100 dBuV/m`. The default value on the schematic is 10 kΩ (gain 11).

### Footprints

0805 passives and LEDs, SOT-23 for Q1 and U4, SOIC-8 for U1 and U3, SOIC-16 for U2. These parts are not 0805 or SOT-23 or SOIC, and the footprint is a stand-in or a through-hole pattern:

| Ref | Fitted part | Footprint on the sheet |
| --- | --- | --- |
| L1 | salvaged DCF rod, two leads | PinHeader 1x02, 2.54 mm |
| CT1 | trimmer 5–30 pF | Murata TZC3 pattern, 2 pads. The TZC3 series itself is not a 5–30 pF part; the pattern is only a 2-pad outline |
| C4, C25, C26 | 10 µF electrolytic | SMD electrolytic 6.3×5.4 mm, pad 1 positive |
| C20, C22 | 100 µF / 10 V electrolytic | SMD electrolytic 10×10 mm, pad 1 positive |
| FB1 | chip bead 600 Ω at 100 MHz | 0805 inductor |
| RV1 | 100 kΩ trimmer, wired as a rheostat | Bourns 3296W vertical, through-hole |
| J1, J2, J5, J3, J4 | pin headers | vertical 2.54 mm, 1x03 / 1x03 / 1x04 / 1x19 / 1x19 |
| TP1–TP4 | test pads | 1.5 mm round pad |

The plus mark on `Device:C_Polarized` is on pin 1. LED pin 1 is the cathode (pad 1 of LED_0805).

## Measure L, pick C2, tune CT1, set RV1

Desolder the ferrite from the DCF module before measuring it.

1. LCR meter at 100 kHz, or
2. resonate it with a 1 nF C0G capacitor. Drive the tank through 1 MΩ and read the peak on a scope. `L = 1 / ((2 π f)² C)`.

`C_tot = 1 / ((2 π · 225 kHz)² L)`. Allow about 10 pF of stray (coil, JFET, board). Fixed C is C1+C2, with the trimmer centered (~15 pF) and that 10 pF already subtracted:

| L (mH) | C_tot (pF) | C1+C2 |
| --- | --- | --- |
| 1.0 | 500.4 | 475 (for example 470 pF + 4.7 pF) |
| 1.2 | 417.0 | 392 (390 pF) |
| 1.5 | 333.6 | 309 (270 pF + 39 pF), the values drawn |
| 1.8 | 278.0 | 253 (220 pF + 33 pF) |
| 2.2 | 227.4 | 202 (180 pF + 22 pF) |

For the drawn 1.5 mH example, 270 + 39 + (5 to 30) + 10 pF covers 324–349 pF, which is 228.3–220.0 kHz. Change C2 (and C1 if needed) when the measured L is not 1.5 mH. Leave CT1 as 5–30 pF.

Tune CT1 for the highest `adc_rms` or `cnr_dB` on the `STS` line, or for a 225 kHz peak on TP1 (RF_AMP). `adc_rms` is the RMS after the DC block, in ADC code units, so the reading follows the AC level at the converter.

Set RV1 for **0.8 V peak-to-peak** (about 280 mV rms) at the ADC. Scope TP3 or the top of C16. `adc_min` and `adc_max` are the raw 12-bit codes, 0..4095, not volts. The bias is about 1.65 V (around code 2048). Attenuation is `ADC_ATTEN_DB_12`; the useful window is about 150–2450 mV, so the codes must not sit on 0 or 4095. 0.8 Vpp around 1.65 V is about 1.25–2.05 V. `adc_rms` is the AC part of that swing on the same code scale, with the mid-scale bias removed.

## Bring-up

1. No antenna yet. USB only. The red power LED on the DevKit lights. +3V3A at U4 pin 2 is about 3.3 V. VREF is about 1.65 V.
2. Flash `ESP32/firmware`. On UART0 a good boot shows divider `0xb100`, fraction 0, tick 1, and no `EVT,LO` line. The info log may still show `get_freq` 225989; that number is not a failure. Hardware frequency is 80 MHz / 354 = 225988.70 Hz.
3. ADC sample rate. One line `EVT,adc fs <whole>.<tenth> Hz` is printed after about 2 s. It is not a 60 s average. Compare it with 40000 Hz. More than about 100 ppm (4 Hz) means the runtime rate is the measured one (plan §8 R5). eFuse ADC calibration is not required.
4. Connect the head. Tune CT1 and RV1 as above. A usable signal is `cnr_dB` above 20 on `STS`, and frames marked OK (`FRM` lines, LED1).
5. GPS 1PPS, plan §8 R1. Put ESP32 GPIO23 (J4 pin 2, or J5 pin 3 after R26) and a GPS PPS on two scope or logic channels for at least 1 hour. The mean difference is `ECZAS_T0_OFFSET_US`. Without a GPS, NTP on a PC (±5 ms) only shows errors of about 10 ms or more.
6. NMEA `$` on GPIO17 (J5 pin 2) should leave within 2 ms of the 1PPS rising edge. J5 is GND, NMEA_TX, PPS_OUT, NMEA_RX.

## ERC

KiCad 8.0.9, `kicad-cli sch erc --severity-error`, reports **0 errors**.

Six warnings, all the same check, all on MAIN:

`[pin_to_pin] Pins of type Power output and Bidirectional are connected`

`#FLG2` is a `PWR_FLAG` (power output) on GND. U2 pins 1, 2, 3, 4, 5, and 15 are the unused 74HC4053 sections (B, C, and their commons). Plan §5.8 ties those pins to GND, and the library symbol types them as bidirectional. KiCad warns when a power-output pin shares a net with a bidirectional pin. The ground connection is what the plan asks for. `#FLG1` on +5V_F does not warn, because that net has no bidirectional pin. U4 pin 2 is already the power output for +3V3A, so that rail has no flag.

A KiCad install with no symbol library table also warns, once per symbol, that the configuration does not include `Device`, `Connector`, `Connector_Generic`, `Amplifier_Operational`, `Analog_Switch`, `Transistor_FET`, `Regulator_Linear`, or `power`. The symbols are embedded in the sheets, so the warning is the empty table, not a missing part. Copying `/usr/share/kicad/template/sym-lib-table` into the KiCad 8 configuration removes it. Those warnings are not part of the six above.

ERC writes `esp32_eczas_ferrite.rpt` next to the project. That file is gitignored.

## Regenerate

```
cd ESP32/hardware
python3 verify_hardware.py
python3 gen_schematic.py
python3 gen_schematic.py
git diff --exit-code -- kicad
kicad-cli sch erc --severity-error --exit-code-violations kicad/esp32_eczas_ferrite.kicad_sch
kicad-cli sch export netlist -o /tmp/n.net kicad/esp32_eczas_ferrite.kicad_sch
python3 check_netlist.py /tmp/n.net netlist_spec.csv
kicad-cli sch export pdf -o schematic.pdf kicad/esp32_eczas_ferrite.kicad_sch
mkdir -p png
pdftoppm -png -r 200 schematic.pdf png/sheet
mv png/sheet-1.png png/01-root.png
mv png/sheet-2.png png/02-head.png
mv png/sheet-3.png png/03-main.png
kicad-cli sch export bom -o bom.csv \
  --fields 'Reference,Value,Footprint,${QUANTITY}' \
  --labels 'Reference,Value,Footprint,Qty' \
  --group-by Value,Footprint --sort-field Reference --sort-asc --exclude-dnp \
  kicad/esp32_eczas_ferrite.kicad_sch
```

`verify_hardware.py` uses only the Python 3 standard library (no KiCad installation needed) and checks `bom.csv`, `netlist_spec.csv`, `kicad/*.kicad_sch`, and the ESP32 GPIO definitions in `ESP32/firmware/src/hal_esp32.c` (`+ app/include/eczas_app/hal.h`) for consistency, duplicate/conflicting assignments, and removed designators/nets (`D5`, `R34`, `+3V3D`, `LED_PWR_A`). It runs in CI alongside `gen_schematic.py`.

`check_netlist.py` prints `0 differences` when the export matches `netlist_spec.csv`. It ignores `PWR_FLAG` (references starting with `#`) and KiCad's `unconnected-` nets on the NC header pins. The second generator run must not change `kicad/`. Do not run `kicad-cli pcb`.
