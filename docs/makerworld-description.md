# Makerworld upload: Kitchen Scale with Recipe Guidance

As of: 22 Dec 2026 · Sources: `kuechenwaage_final.ino`, four 3MF files in the folder

---

## Title

Kitchen Scale with Recipe Guidance – XIAO ESP32-C3, OLED & Rotary Encoder

## Short description (for the field at the top)

A DIY kitchen scale with a recipe mode: the OLED shows, ingredient by ingredient, how much is
still missing – with progress bar, tolerance indicator and button-activated deep sleep. Four
printed parts.

---

## Long description

### What is it?

A complete kitchen scale you build yourself – not a kit, but a finished project consisting of an
enclosure, firmware and a parts list. The enclosure is made of four printed parts; inside are a
Seeed Studio XIAO ESP32-C3, an HX711 load-cell amplifier with a strain-gauge load cell, a 0.96"
OLED and a rotary encoder with push button.

What sets it apart from an ordinary scale is the **recipe mode**: the scale knows the ingredient
amounts and walks you through them. Put the bowl on, pick the recipe and the quantity – the
display shows the target for each ingredient, how much has already been added, and whether it
matches.

### Features

- **Weighing** with tare function (single button press)
- **Recipe mode** with 20 recipes × 16 ingredients stored directly in the sketch
  - quantity factor from 0.25× to 10× in quarter steps (half a batch, double batch …)
  - per ingredient: target, amount already added, progress bar
  - tolerance 1 % (minimum 1 g), showing **OK** or **TOO MUCH**
  - returns to the scale automatically after the last ingredient
- **Settings**: display brightness 5–100 %, two-step calibration
- **Calibration** is kept in flash memory, default test weight 500 g, adjustable up to 20 kg
- **Power saving**: CPU at 80 MHz, display dimmed after 1 minute, deep sleep after 3 minutes –
  wake-up by button press only, the HX711 is powered down while sleeping
- **Self-diagnosis** on screen: `HX711?` flashes if the load cell does not respond, `Kal.?` is
  shown as long as no calibration has been done

### Parts list

| Part | Note |
|---|---|
| Seeed Studio XIAO ESP32-C3 | LiPo is soldered directly to the BAT pads |
| HX711 module | load-cell amplifier |
| Load cell (strain gauge) | capacity is your choice, calibration is done on the device |
| OLED 0.96", 128×64, I2C | SSD1306 compatible |
| EC11 rotary encoder with push button | 4 steps per detent |
| 100 kΩ resistor | pull-up from D3 to 3V3 – ensures reliable wake-up |
| LiPo battery | connected to the BAT pads of the XIAO, check polarity |

### Wiring

| Function | XIAO pin | GPIO |
|---|---|---|
| HX711 DT (DOUT) | D1 | 3 |
| HX711 SCK | D2 | 4 |
| Encoder push button | D3 | 5 |
| Encoder A (CLK) | D7 | 20 |
| Encoder B (DT) | D10 | 10 |
| OLED SDA | D4 | 6 |
| OLED SCL | D5 | 7 |

The push button **must** be connected to one of GPIO0–GPIO5 – only these pins can wake the
ESP32-C3 from deep sleep. The 100 kΩ pull-up sits between D3 and 3V3.

### Printing

| File | Dimensions (mm) |
|---|---|
| `Waage_gehause.3mf` | 146.5 × 150.6 × 31.0 |
| `Waage_deckel.3mf` | 155.9 × 160.0 × 27.5 |
| `Waage_display.3mf` | 91.4 × 31.0 × 67.0 |
| `Waage_kappe.3mf` | 28.2 × 11.0 × 3.0 |

Starting point: 0.2 mm layer height, 3 walls, 15–20 % infill. Set supports according to your
slicer preview.

### Flashing the firmware

1. Arduino IDE, board **XIAO_ESP32C3**
2. Install libraries: **U8g2** (olikraus) and **HX711 Arduino Library** (Bogdan Necula)
3. Open `kuechenwaage_final.ino` and upload

Your own recipes live at the top of the sketch as lines in the format
`"Recipe name|Ingredient:grams|Ingredient:grams\n"`. Lines starting with `#` are ignored. After
editing, simply re-upload the sketch.

### Controls

| Gesture | Scale screen | List | Recipe |
|---|---|---|---|
| Rotate | switch page (Scale / Recipes / Settings) | select | change quantity |
| Short press | tare, or open | open | start / next ingredient |
| Long press | sleep mode | back | cancel |

### Calibration (one-time)

1. Settings → Calibration
2. Empty the scale completely, press the button (zero point is measured)
3. Put the test weight on, set the weight with the encoder, press the button
4. Done – factor and measurement noise are shown and stored

The default factor 420 in the sketch is only a starting value for first commissioning.

### Notes

- 3D prints are **not food-safe**. Use a separate bowl or liner wherever food makes direct
  contact.
- The device is deliberately **offline** – no Wi-Fi, no app, no cloud.
- The load cell determines the accuracy. Inexpensive cells give usable results but need a stable
  surface and a rigid mechanical setup.

### Tags

kitchen scale, scale, esp32, xiao, hx711, load cell, oled, diy, kitchen, recipe

---

# ⚠️ Not for upload – check before publishing

I could **not** derive the following from the files and therefore left it out on purpose:

1. **Load cell capacity** (1 kg? 5 kg?) does not appear anywhere in the firmware. For people
   building this, it is the single most important number.
2. **Fastening** – whether the enclosure is screwed, glued or snap-fitted is not documented.
   If screws are used, the size would help a lot.
3. **Print time and filament usage** – the 3MF files are plain JSCAD exports without a slicer
   profile. A dedicated print profile is worth adding on Makerworld; I cannot invent the times.
4. **Photos** are still missing: finished scale in use, internals with the electronics, the four
   separate parts.
5. **More recipes** – the sketch only contains "Brötchenteig". Two or three more would make the
   recipe mode tangible.
6. **License** – CC BY-NC-SA 4.0 is my suggestion, please confirm or change it.
