# e-CzasPL receiver on ESP32

Host-tested decoder for the Polish long-wave time service (PCSK-225, 225 kHz, Solec Kujawski). The source, firmware, host tool, and schematic are in [`ESP32/`](ESP32/README.md).

The design notes are [`doc/esp32-analiza-i-plan.md`](doc/esp32-analiza-i-plan.md). The sheets, without KiCad, are [`ESP32/hardware/png/`](ESP32/hardware/png/).

The frame and modulation documents this design was checked against stay in `doc/`:

- `doc/PCSK-225 - Distribution of official time on long waves.pdf`
- `doc/e-CzasPL-Opis-ramki-czasu-e-Czas-Radio.pdf`
- `doc/Simple Time Receiver for PCSK-225.pdf`
- `doc/e-CzasPL-Opis-projektu-przykladowego-modulu-odbiorczego-e-Czas-Radio.pdf`
