# Kitchen Scale with Recipe Guidance
This project was created with AI assistance. The 3D model and code were created independently and refined with AI.

A DIY kitchen scale that doesn't just weigh — it walks you through a recipe. The OLED shows the
target for each ingredient, how much you have already added, and whether it matches. Four printed
parts, one XIAO ESP32-C3, and firmware that runs for weeks on a small LiPo thanks to deep sleep.

Built with a Seeed Studio XIAO ESP32-C3, an HX711 load-cell amplifier, a 0.96" OLED and an EC11
rotary encoder with push button.

![Kitchen scale weighing a 300 g pack](images/scale-in-use.jpg)

**Print files:** [Makerworld – Kitchen Scale with ESP32-C3, OLED, Rotary Encoder](https://makerworld.com/en/models/3882957-kitchen-scale-with-esp32-c3-oled-rotary-encoder#profileId-4499668)

---

## Features

- **Weighing** with tare function (single button press)
- **Recipe mode** — 20 recipes × 16 ingredients stored in the sketch
  - quantity factor 0.25× to 10× in quarter steps (half a batch, double batch …)
  - per ingredient: target, amount already added, progress bar
  - tolerance 1 % (minimum 1 g), shows **OK** or **TOO MUCH**
  - returns to the scale automatically after the last ingredient
- **Settings** — display brightness 5–100 %, two-step calibration
- **Persistent calibration** — the factor is stored in flash and survives power loss
- **Power saving** — CPU at 80 MHz, display dimmed after 1 minute, deep sleep after 3 minutes,
  wake-up by button press only, HX711 powered down while sleeping
- **Self-diagnosis** — `HX711?` flashes when the load cell does not respond, `Kal.?` is shown
  while the scale is uncalibrated

## Parts

| Part | Note |
|---|---|
| Seeed Studio XIAO ESP32-C3 | LiPo is soldered directly to the BAT pads |
| HX711 module | load-cell amplifier |
| Load cell (strain gauge) | capacity is your choice, calibration is done on the device |
| OLED 0.96", 128×64, I2C | SSD1306 compatible |
| EC11 rotary encoder with push button | 4 steps per detent |
| 100 kΩ resistor | pull-up from D3 to 3V3 — ensures reliable wake-up |
| LiPo battery | connected to the BAT pads of the XIAO, check polarity |

## Wiring

| Function | XIAO pin | GPIO |
|---|---|---|
| HX711 DT (DOUT) | D1 | 3 |
| HX711 SCK | D2 | 4 |
| Encoder push button | D3 | 5 |
| Encoder A (CLK) | D7 | 20 |
| Encoder B (DT) | D10 | 10 |
| OLED SDA | D4 | 6 |
| OLED SCL | D5 | 7 |

The push button **must** be connected to one of GPIO0–GPIO5 — only these pins can wake the
ESP32-C3 from deep sleep. The 100 kΩ pull-up sits between D3 and 3V3.

## 3D models

| File | Dimensions (mm) | What it is |
|---|---|---|
| `models/DIY_Kitchenscale.3mf` | — | Bambu Studio project, all parts on three plates with print profile |
| `models/Waage_gehause.3mf` | 146.5 × 150.6 × 31.0 | housing |
| `models/Waage_deckel.3mf` | 155.9 × 160.0 × 27.5 | lid |
| `models/Waage_display.3mf` | 91.4 × 31.0 × 67.0 | display holder |
| `models/Waage_kappe.3mf` | 28.2 × 11.0 × 3.0 | cap |

The single-part files are plain JSCAD exports. `DIY_Kitchenscale.3mf` is the prepared print
project — use this one if you just want to print.

The printed parts are also published on Makerworld, including the print profile:
[Makerworld – Kitchen Scale with ESP32-C3, OLED, Rotary Encoder](https://makerworld.com/en/models/3882957-kitchen-scale-with-esp32-c3-oled-rotary-encoder#profileId-4499668)

## Print settings

Taken from the included project file:

| Setting | Value |
|---|---|
| Profile | 0.20 mm High Quality |
| Nozzle | 0.4 mm |
| Layer height | 0.2 mm (first layer 0.2 mm) |
| Walls | 2 |
| Top / bottom shells | 5 / 3 |
| Infill | 15 % |
| Material | PLA |
| Supports | enabled |
| Build plate | textured PEI |
| Brim | auto |

![Print plates: housing, lid and cap, housing with supports](images/print-plates.png)

## Inside

![Electronics bay on the underside](images/electronics-bay.jpg)

The bottom plate is fixed with two screws. The electronics bay holds the XIAO with the LiPo
battery taped in place; the wires run through the opening beside it.

![Display module and encoder in the front part](images/lid-open-display.jpg)

## Firmware

1. Arduino IDE, board **XIAO_ESP32C3**
2. Install libraries: **U8g2** (olikraus) and **HX711 Arduino Library** (Bogdan Necula)
3. Open `firmware/kuechenwaage_final.ino` and upload

### Adding recipes

Recipes live at the top of the sketch, one line each:

```c
const char RECIPES[] =
  "Brötchenteig|Dinkelmehl:500|Salz:10|Zucker:10|Hefe:10|Sauerteig:50|Wasser:350\n"
  // "# Template|Ingredient 1:100|Ingredient 2:50\n"
  ;
```

Format: `Recipe name|Ingredient:grams|Ingredient:grams\n`. Lines starting with `#` are ignored.
Maximum 20 recipes with 16 ingredients each. After editing, re-upload the sketch.

## Controls

| Gesture | Scale screen | List | Recipe |
|---|---|---|---|
| Rotate | switch page (Scale / Recipes / Settings) | select | change quantity |
| Short press | tare, or open | open | start / next ingredient |
| Long press | sleep mode | back | cancel |

## Calibration (one-time)

1. Settings → Calibration
2. Empty the scale completely, press the button (zero point is measured)
3. Put the test weight on, set the weight with the encoder, press the button
4. Done — factor and measurement noise are shown and stored

The default factor of 420 in the sketch is only a starting value for first commissioning.

## Notes

- 3D prints are **not food-safe**. Use a separate bowl or liner wherever food makes direct contact.
- The device works deliberately **offline** — no Wi-Fi, no app, no cloud.
- The load cell determines the accuracy. Inexpensive cells give usable results but need a stable
  surface and a rigid mechanical setup.

## Repository layout

```
firmware/   Arduino sketch
models/     3MF files (print project + single parts)
docs/       Makerworld listing text
```

## License

CC BY-NC-SA 4.0 — see [LICENSE](LICENSE).
