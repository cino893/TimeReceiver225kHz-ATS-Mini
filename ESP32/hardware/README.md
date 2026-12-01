# e-CzasPL ferrite receiver — hardware (Rev 2.0, KiCad 10)

Two standalone KiCad 10 projects with 2-layer production PCBs and ready-to-order Gerbers:

- **`head/`** (`45 × 28 mm`, 2-layer PCB): 225 kHz ferrite rod tank (`L1`, `C1`, `C2`, `CT1`) and `BF545A` JFET source follower (`Q1`), with a full-height copper pour keepout under `L1` (`x = 0..13.5 mm`) so the ferrite rod Q-factor is undamped.
- **`main/`** (`94 × 56 mm`, 2-layer PCB): `MCP6022` RF amplifier/inverter (`U1`), `SN74LV4053AD` synchronous mixer (`U2`), `MCP6022` MFB audio low-pass filter and gain stage (`U3` + `RV1`), `MCP1700-3302E/TT` dedicated `+3.3VA` analog LDO (`U4`), status LEDs (`D1–D4`), 1PPS/NMEA output header (`J5`), and a socketed/solderable **Seeed Studio XIAO ESP32-S3** (`U5`).

Analog sections (`U1–U4`, `J2`) are placed on the left half of `main` and digital/MCU sections (`U5`, `D1–D4`, `J5`) on the right half over a solid bottom-layer `GND` plane, keeping digital return currents away from the analog front end (star ground reference at `U4`).

> **Legacy Rev 1.0 compatibility:** The firmware (`ESP32/firmware`) still maintains the `[env:esp32dev]` build environment for hand-wired ESP32-DevKitC V4 setups (GPIO18 LO, GPIO34 ADC, GPIO23 1PPS, GPIO17/16 UART2 NMEA). All Rev 2.0 KiCad 10 schematics, PCBs, and Gerbers target **Seeed Studio XIAO ESP32-S3** (`[env:seeed_xiao_esp32s3]`).

## Board previews

### HEAD board (`45 × 28 mm`)

![HEAD schematic](head/eczas_head_sch.png)

| Top (`F.Cu` + silkscreen) | Bottom (`B.Cu` GND plane outside L1 keepout) |
| --- | --- |
| ![HEAD PCB top](head/eczas_head_top.png) | ![HEAD PCB bottom](head/eczas_head_bot.png) |

### MAIN board (`94 × 56 mm`)

![MAIN schematic](main/eczas_main_sch.png)

| Top (`F.Cu` + silkscreen) | Bottom (`B.Cu` solid GND plane) |
| --- | --- |
| ![MAIN PCB top](main/eczas_main_top.png) | ![MAIN PCB bottom](main/eczas_main_bot.png) |

## Seeed Studio XIAO ESP32-S3 (`U5`) pinout

Pin numbering matches the custom symbol/footprint (`lib/eczas.kicad_sym`, `lib/eczas.pretty/Seeed_XIAO_ESP32S3.kicad_mod`), `main/eczas_main.net`, and `ESP32/firmware/src/hal_esp32.c`:

| U5 Pin | XIAO Label / GPIO | Schematic Net | Firmware Macro (`hal_esp32.c`) | Function |
| --- | --- | --- | --- | --- |
| 1 | `D0` / `GPIO1` (`ADC1_CH0`) | `/ADC_IN` | `PIN_ADC` (`GPIO_NUM_1`, `ADC_CHANNEL_0`) | 40 kS/s 12-bit continuous ADC input (from `AF_OUT` via `R25`/`C16`) |
| 2 | `D1` / `GPIO2` | `/LED_FRM` | `PIN_LED1_FRM` (`GPIO_NUM_2`) | `D1` orange frame-decoded LED (active high) |
| 3 | `D2` / `GPIO3` (strap) | `NC` | — | Intentionally unconnected (strapping pin) |
| 4 | `D3` / `GPIO4` | `/LED_DCD` | `PIN_LED2_DCD` (`GPIO_NUM_4`) | `D2` blue carrier-detect LED (active high) |
| 5 | `D4` / `GPIO5` | `/LED_FIX` | `PIN_LED3_FIX` (`GPIO_NUM_5`) | `D3` green time-fix LED (active high) |
| 6 | `D5` / `GPIO6` | `/LED_PPS` | `PIN_LED4` (`6`) | `D4` yellow 1PPS LED (driven in same W1TS/W1TC write as 1PPS) |
| 7 | `D6` / `GPIO43` | `/NMEA_TX` | `PIN_NMEA_TX` (`GPIO_NUM_43`, `UART_NUM_1`) | NMEA `$GPRMC` TX (`J5` pin 2) |
| 8 | `D7` / `GPIO44` | `/NMEA_RX` | `PIN_NMEA_RX` (`GPIO_NUM_44`, `UART_NUM_1`) | NMEA RX, internally pulled up (`J5` pin 4) |
| 9 | `D8` / `GPIO7` | `/PPS_ESP` | `PIN_PPS` (`7`) | 1PPS output (100 ms high) via `R26` (100 Ω) to `J5` pin 3 |
| 10 | `D9` / `GPIO8` | `NC` | — | Intentionally unconnected (spare) |
| 11 | `D10` / `GPIO9` | `/LO_ESP` | `LO_GPIO` (`9`) | 225.989 kHz LEDC LO via `R15` (100 Ω) to `U2` pin 11 |
| 12 | `3V3_OUT` | `NC` | — | Intentionally open — do **not** tie to `+3.3VA` |
| 13 | `GND` | `GND` | — | Common digital/system ground |
| 14 | `5V_VBUS` | `+5V` | — | USB-C 5 V supply into MAIN (`FB1` → `/+5V_F` → `U4` and `+5V_HEAD`) |

Diagnostics (`STS` / `FRM` / `EVT` and `ESP_LOG`) use the XIAO ESP32-S3 native **USB-Serial/JTAG** interface over USB-C, leaving `UART_NUM_1` (`D6`/`D7`) exclusively for NMEA output.

### External connectors

| Connector | Board | Pin 1 | Pin 2 | Pin 3 | Pin 4 |
| --- | --- | --- | --- | --- | --- |
| `J1` (`HEAD_CABLE`) | `head` | `+5V_HEAD` | `/HEAD_OUT` | `GND` | — |
| `J2` (`FROM_HEAD`) | `main` | `+5V_HEAD` | `/SIG_IN` | `GND` | — |
| `J5` (`PPS_NMEA`) | `main` | `GND` | `/NMEA_TX` | `1PPS` (after `R26`) | `/NMEA_RX` |

## Fabrication & Gerber ordering

Ready-to-manufacture 2-layer Gerbers and Excellon drill files are committed in `head/gerbers/` and `main/gerbers/`. Zip the contents of each `gerbers/` directory directly for JLCPCB, PCBWay, OSH Park, or AISLER:

- **Layers:** 2 layers (`F.Cu`, `B.Cu`)
- **Board sizes:** `head` = `45 × 28 mm`; `main` = `94 × 56 mm`
- **Substrate / finish:** FR-4, `1.6 mm` thickness, `1 oz` copper, green (or preferred) soldermask, HASL lead-free or ENIG
- **Design rules:** `0.20 mm` min trace / clearance (`0.45 mm` power tracks, `0.25 mm` signal tracks), `0.60 mm` via OD / `0.30 mm` drill
- **Included files per board (`<board>` = `head` or `main`):**
  - `eczas_<board>-F_Cu.gtl`, `eczas_<board>-B_Cu.gbl`
  - `eczas_<board>-F_Mask.gts`, `eczas_<board>-B_Mask.gbs`
  - `eczas_<board>-F_Silkscreen.gto`, `eczas_<board>-B_Silkscreen.gbo`
  - `eczas_<board>-Edge_Cuts.gm1`, `eczas_<board>.drl`
  - Plus `eczas_<board>-job.gbrjob` and `eczas_<board>-drl_map.pdf`

## BOM summary

Complete per-board bills of materials are in [`head/bom_head.csv`](head/bom_head.csv) (12 electrical components + 2× M3 mounting holes `H1–H2` = 14 PCB footprints) and [`main/bom_main.csv`](main/bom_main.csv) (54 electrical components + 4× M3 mounting holes `H1–H4` = 58 PCB footprints).

Standard passives and status LEDs (`D1–D4`) are `0805` SMD. `Q1` and `U4` are `SOT-23`, `U1` and `U3` are `SOIC-8`, and `U2` (`SN74LV4053AD`) is `SOIC-16`. Non-standard / mechanical footprints:

| Ref | Board | Part | Footprint |
| --- | --- | --- | --- |
| `L1` | `head` | Salvaged DCF ferrite rod (~1.5 mH, 2 leads) | `PinHeader_1x02_P2.54mm_Vertical` (inside L1 keepout) |
| `CT1` | `head` | 5–30 pF trimmer capacitor | `C_Trimmer_Murata_TZB4-A` |
| `C4`, `C20`, `C22`, `C25`, `C26` | `head` / `main` | 10 µF / 100 µF electrolytic | `CP_Elec_6.3x5.4` (pad 1 = `+`) |
| `FB1` | `main` | Ferrite bead 600 Ω @ 100 MHz | `L_0805_2012Metric` |
| `RV1` | `main` | 100 kΩ multi-turn trimmer (rheostat) | `Potentiometer_Bourns_3296W_Vertical` |
| `U5` | `main` | Seeed Studio XIAO ESP32-S3 | `eczas:Seeed_XIAO_ESP32S3` (2×7 2.54 mm THT/castellated) |
| `J1`, `J2`, `J5` | `head` / `main` | 2.54 mm vertical pin headers | `PinHeader_1x03` / `PinHeader_1x04` |
| `TP1–TP4` | `main` | Test pads (`RF`, `LO`, `AF`, `GND`) | `TestPoint_Pad_D1.5mm` |
| `H1–H2`, `H1–H4` | `head` / `main` | M3 mounting holes (`in_bom=no`) | `MountingHole_3.2mm_M3` |

## Assembly notes

- Mount `HEAD` 0.5–2 m away from `MAIN`, USB cables, and switching power supplies. Connect `J1` to `J2` with a 3-conductor shielded cable (`1 = +5V_HEAD`, `2 = signal`, `3 = GND` + shield).
- Power `MAIN` only via the XIAO ESP32-S3 USB-C port. `5V_VBUS` enters `+5V`, passes through `FB1` into `/+5V_F`, and feeds `U4` (`MCP1700-3302E/TT`) for clean `+3.3VA` analog power. Never short `U5` pin 12 (`3V3_OUT`) to `+3.3VA`.
- Keep `C1`, `C2`, `C13`, and `C14` as **C0G/NP0** dielectric for phase/temperature stability.
- `U2` is a `SN74LV4053AD` (low-voltage 3.3 V analog switch) so its `R_on` stays low and linear at `+3.3VA` with `VREF` (~1.65 V) bias on unused sections.
- In very strong fields (> 100 dBµV/m), reduce RF stage gain by fitting `R11 = 0 Ω` instead of the default `10 kΩ` (gain 11).
- Point the ferrite rod perpendicular to the bearing of Solec Kujawski and keep metal away from the left keepout zone of `head`.
- `D1–D4` are optional; firmware runs identically if omitted. Wi-Fi and Bluetooth are compiled out in firmware.

## Measure L1, pick C1/C2, tune CT1, set RV1

Desolder the ferrite coil from its donor DCF module before measuring inductance (LCR meter at 100 kHz, or resonate with a known 1 nF C0G cap driven through 1 MΩ and compute `L = 1 / ((2πf)² C)`).

Target capacitance for 225 kHz is `C_tot = 1 / ((2π · 225 kHz)² L)`. Allowing ~10 pF stray capacitance and ~15 pF mid-range trimmer (`CT1`):

| `L1` (mH) | `C_tot` (pF) | Fixed `C1 + C2` (pF) |
| --- | --- | --- |
| 1.0 | 500.4 | 475 (e.g. 470 pF + 4.7 pF) |
| 1.2 | 417.0 | 392 (390 pF) |
| 1.5 | 333.6 | 309 (270 pF + 39 pF — schematic default) |
| 1.8 | 278.0 | 253 (220 pF + 33 pF) |
| 2.2 | 227.4 | 202 (180 pF + 22 pF) |

1. **Tune `CT1`** for maximum `adc_rms` / `cnr_dB` on `STS` lines, or peak 225 kHz amplitude on `TP1` (`RF_AMP`).
2. **Adjust `RV1`** for **0.8 Vpp** (~280 mVrms) centered around `VREF` (~1.65 V) at `TP3` (`AF_OUT`) / top of `C16`. With `ADC_ATTEN_DB_12` (~150–2450 mV linear range), `adc_min`/`adc_max` raw 12-bit codes must stay well away from `0` and `4095`.

## Bring-up

1. **Power check (no head connected):** Plug USB-C into the XIAO ESP32-S3. Verify `+3.3VA` at `U4` pin 2 is ~3.3 V and `/VREF` is ~1.65 V.
2. **Flash firmware:** Run `cd ESP32/firmware && pio run -e seeed_xiao_esp32s3 -t upload && pio device monitor`. On the native USB-Serial/JTAG console verify divider `0xb100`, fraction `0`, `tick=1`, `ADC1 ch0 GPIO1 40 kHz frame 400`, and no `EVT,LO` line. (`get_freq=225989` is expected rounding of `80 MHz / 354 = 225988.70 Hz`.)
3. **Sample rate check:** Confirm `EVT,adc fs <whole>.<tenth> Hz` prints after ~2 s near `40000.0 Hz`.
4. **Connect `HEAD`:** Tune `CT1` and `RV1` as above; expect `cnr_dB > 20` on `STS`, `FRM,...,OK,...` lines, and `D1`–`D4` activity.
5. **1PPS & NMEA check:** Compare `J5` pin 3 (`1PPS`) against a GPS 1PPS over ≥ 1 h to calibrate `ECZAS_T0_OFFSET_US`, and confirm `$GPRMC` on `J5` pin 2 (`NMEA_TX`) starts within 2 ms of the 1PPS rising edge.

## Verification, ERC/DRC status, and regeneration

Both boards pass **KiCad 10** (`kicad-cli` 10.0.8) with zero violations:

| Board | ERC (`--severity-all`) | DRC (`--severity-all`) | Unconnected pads |
| --- | --- | --- | --- |
| `head` (`eczas_head`) | **0 errors, 0 warnings** | **0 errors, 0 warnings** | **0** |
| `main` (`eczas_main`) | **0 errors, 0 warnings** | **0 errors, 0 warnings** | **0** |

Automated verification runs in CI using only Python 3 stdlib (no KiCad installation required):

```sh
python3 ESP32/hardware/verify_hardware.py
```

`verify_hardware.py` checks both `head/` and `main/` for:
- Presence of all KiCad 10 project/schematic/PCB/netlist/PDF/BOM/PNG/lib-table files and 8/8 Gerber+drill fabrication files per board.
- Exact 1:1 component, value, and footprint parity between netlist, BOM (excluding mechanical M3 mounting holes), and PCB footprints.
- Cable pinout parity (`J1` ↔ `J2`), `L1` copper pour keepout zone on `head`, analog stage integrity (`U3B` inverting node, `SN74LV4053AD`, `MCP1700`, `XIAO_ESP32S3`), and routed copper tracks.
- Exact 1:1 pinout parity between `main/eczas_main.net` (`U5`) and `ESP32/firmware/src/hal_esp32.c` (plus legacy `esp32dev` macros and PlatformIO environments/sdkconfig defaults).

To regenerate schematics, PCBs, Gerbers, BOMs, and PNGs locally with KiCad 10 installed:

```sh
python3 ESP32/hardware/gen_schematics.py
python3 ESP32/hardware/gen_pcbs.py
kicad-cli sch erc --severity-all --exit-code-violations ESP32/hardware/head/eczas_head.kicad_sch
kicad-cli sch erc --severity-all --exit-code-violations ESP32/hardware/main/eczas_main.kicad_sch
kicad-cli pcb drc --severity-all --exit-code-violations ESP32/hardware/head/eczas_head.kicad_pcb
kicad-cli pcb drc --severity-all --exit-code-violations ESP32/hardware/main/eczas_main.kicad_pcb
python3 ESP32/hardware/verify_hardware.py
```
