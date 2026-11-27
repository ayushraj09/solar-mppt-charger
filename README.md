# Solar MPPT Battery Charger (Arduino Uno, synchronous buck)

A microcontroller-based solar charger for a 12 V lead-acid battery. An Arduino Uno runs **Perturb & Observe** maximum power point tracking (MPPT) and controls a **synchronous buck converter** that steps the panel voltage down to the battery.

Minor Project, Department of Electrical Engineering, Indian Institute of Technology Bhilai.
**Team:** Ayush Raj, Dhruv Chouksey, C Yaswanth · **Supervisor:** Dr. Shailendra Kumar

<p align="center">
  <img src="docs/images/hardware_prototype.jpg" width="48%" alt="Hardware prototype">
  <img src="docs/images/circuit_diagram.png" width="48%" alt="Circuit diagram">
</p>

## Why MPPT

A solar panel gives its maximum power at only one voltage, and that voltage moves with sunlight and temperature. If the panel is connected straight to a 12 V battery, the battery holds the panel at about 12.6 V, well below its best voltage (about 15–17 V for a 12 V panel), and much of the power is lost. The buck converter separates the two voltages: the panel stays at its maximum power point while the battery gets the power at its own voltage.

## How it works

```
Solar panel ─► Sensing (A0 voltage, A2 current) ─► Synchronous buck converter ─► Blocking diode D3 ─► 12 V battery
                        │                                     ▲                                         │
                        └────────────► Arduino Uno: P&O MPPT + charging control ◄──── battery voltage (A1)
                                                PWM 31.25 kHz to IR2104
```

- **Perturb & Observe (P&O):** every 0.2 s the duty cycle changes by 0.4 % (2 of 512 steps). If panel power rose, the next step goes the same way; if it fell, the direction reverses. The operating point climbs the power curve and then stays close to the peak.
- **Synchronous buck:** the usual freewheeling diode is replaced by a second MOSFET (Q2) switched opposite to the main one (Q1). This lowers losses and keeps the IR2104's bootstrap capacitor charged at high duty cycle.
- **Charging stages:** a state machine running every 0.2 s.

| State | What it does | Leaves when |
|---|---|---|
| WAIT | Converter off | Battery 10–15 V and panel ≥ 2 V above battery for 3 s → BULK (or FLOAT if battery ≥ 13.4 V) |
| BULK | P&O maximum power | Battery reaches 14.4 V → ABSORB |
| ABSORB | Holds 14.4 V | Battery current < 0.2 A for 60 s (demo value), or 2 h → FLOAT |
| FLOAT | Holds 13.6 V | Battery < 12.7 V for 10 s → BULK |
| FAULT | Converter off | Battery back below 14 V for 5 s → WAIT |

Protections: panel and battery current limits, 15 V over-voltage stop, automatic pause in weak light, current-sensor check at start-up.

<p align="center"><img src="docs/images/po_mppt_curve.png" width="70%" alt="P&O steps on a panel power curve"></p>

## Hardware

| Part | Used for |
|---|---|
| Arduino Uno | Control, sensing, PWM |
| IR2104 half-bridge gate driver | Drives the high-side (Q1) and low-side (Q2) MOSFETs; 10 µF bootstrap capacitor, UF4007 bootstrap diode |
| 2 × IRF540N MOSFET | Q1 high side, Q2 low side (synchronous buck) |
| 2 × 150 µH CDRH104R inductors in series (300 µH) | Buck inductor (rated 0.85 A, so software limits current to 0.8 A) |
| 1N5822 Schottky diodes (D1–D3) | Protection diodes; D3 blocks the battery from discharging back into the converter |
| ACS712-05B | Panel current sensor (A2) |
| 100 kΩ / 22 kΩ dividers | Panel voltage (A0) and battery voltage (A1) |
| 330 µF 50 V, 470 µF 25 V capacitors | Input and output filtering |
| 12 V, ~20 W solar panel; 12 V sealed lead-acid battery | Source and load |

Pin use: `A0` panel voltage · `A1` battery voltage · `A2` ACS712 output · `D9` PWM to IR2104 IN · `D8` IR2104 SD (HIGH = driver on).

Full wiring, stage-by-stage build and testing steps: [docs/Solar_MPPT_Charger_Build_Guide.pdf](docs/Solar_MPPT_Charger_Build_Guide.pdf).

## Repository layout

```
firmware/
  mppt_charger/       Main charger: P&O MPPT + bulk/absorption/float (Serial Monitor output)
  mppt_logger/        Same charger logic, prints CSV data every 0.5 s for logging
  sweep_test/         Steps the duty cycle to record the panel curve (I-V / P-V)
  development/
    bench_test/       Manual duty control from the Serial Monitor, used while building (needs LCD library)
    lcd_scanner/      Finds the I2C LCD address (needs LCD library)
tools/
  log_serial.py       Saves Arduino serial data to a CSV file, with time marks
  plot_results.py     Makes the result graphs and the results-table numbers
docs/
  Solar_MPPT_Charger_Build_Guide.pdf
  Poster_Graphs_Test_Guide.pdf
poster/               A0 project poster (PowerPoint and PDF)
```

## Getting started

1. Open `firmware/mppt_charger/mppt_charger.ino` in the Arduino IDE and upload it to an Uno.
2. **Calibrate first.** At the top of the sketch, set:
   - `VREF`: the Uno's 5V pin measured with a multimeter
   - `VP_CAL`, `VB_CAL`, `I_CAL`: multimeter reading ÷ sketch reading, for panel voltage, battery voltage and current
3. Start with the low current limits in the sketch (`IP_MAX 0.60`, `IB_MAX 0.50`). Raise them (to 1.00 / 0.80) only after the current reading is calibrated.
4. Serial Monitor at 115200 baud: one status line per second. Type `s` to stop the charger, `r` to restart it.

## Recording data and plotting

Upload `sweep_test` or `mppt_logger`, close the Serial Monitor, then on the laptop:

```bash
pip install -r tools/requirements.txt
python tools/log_serial.py <port> sweep.csv     # type d + Enter to run the duty sweep
python tools/log_serial.py <port> mppt.csv      # type h / f / u when shading, covering, uncovering the panel
python tools/plot_results.py                    # reads sweep.csv and mppt.csv next to the script
```

`<port>` is shown in Arduino IDE → Tools → Port (for example `COM5`, `/dev/ttyACM0` or `/dev/cu.usbmodem…`). Step-by-step instructions: [docs/Poster_Graphs_Test_Guide.pdf](docs/Poster_Graphs_Test_Guide.pdf).

## Observed during testing

| Quantity | Value |
|---|---|
| Panel open-circuit voltage | ≈ 18.5 V |
| Panel voltage while tracking | 15.5–17 V |
| Panel current / power | ≈ 0.3 A / 4.6 W |
| Battery voltage while charging | 12.6 → 13.2 V |
| Switching frequency | 31.25 kHz |
| P&O step / interval | 0.4 % / 0.2 s |

## Problems we hit and how we fixed them

- **Output stuck near 9.4 V:** the IR2104's bootstrap capacitor could not recharge at high duty cycle with a diode as the low-side path. Adding the low-side MOSFET Q2 (synchronous buck) fixed it.
- **Driver enable logic:** the IR2104 SD pin turns the driver off when LOW. A pull-down resistor keeps it off at reset, and the code drives it HIGH to enable.
- **Inductor rating:** the available inductors are rated 0.85 A, so the software limits current to 0.8 A.

## References

1. N. Femia, G. Petrone, G. Spagnuolo, M. Vitelli, "Optimization of perturb and observe maximum power point tracking method," *IEEE Trans. Power Electronics*, vol. 20, no. 4, pp. 963–973, 2005.
2. T. Esram, P. L. Chapman, "Comparison of photovoltaic array maximum power point tracking techniques," *IEEE Trans. Energy Conversion*, vol. 22, no. 2, pp. 439–449, 2007.
3. International Rectifier, IR2104 half-bridge driver datasheet.
4. Allegro MicroSystems, ACS712 current sensor datasheet.

## Safety

This is a student prototype. The circuit has no fuse. Lead-acid batteries can deliver very high currents if shorted. Check polarity before connecting the battery or panel.

## License

MIT. See [LICENSE](LICENSE).
