# CYD-WouldYouRather

A Would You Rather game for the **ESP32-2432S028R "Cheap Yellow Display"**
(2.8″ resistive touch). Landscape 320 × 240, dark UI, no WiFi, no SD card —
everything is built into the sketch, so it runs anywhere the CYD does.

Two decks of **1,000 questions** each:

- **Kids deck** — written for grade 5 and below: thought-provoking and
  educational (science, nature, reading, kindness, money, jobs, art,
  music, food, seasons).
- **Adult deck** — deeper questions about money, work, time, memory,
  relationships and getting older, with some adult humor mixed in.

## No repeats — twice over

Each deck is a shuffled pass through all 1,000 of its questions, walked
in order. Your place and the shuffle are saved per deck in NVS, so they
survive power cycles and deck switches. A question can only come up
again after you tap **SHUFFLE** yourself, or after you've played all
1,000.

The decks are also built so that **no answer option is ever reused**:
each deck's 2,000 option strings appear exactly once in the whole deck.
You will never see the same choice twice with a different partner.

## Controls

- Tap the **top or bottom choice** to pick it (it turns green)
- **NEXT ›** — next question · **BACK** — previous · **SHUFFLE** —
  reshuffle the deck and start over
- The counter at the top right shows your place: `N / 1000`

## The adult deck (18+)

The adult deck is hidden behind the counter: **tap the `N / 1000`
counter 20 times** (steady taps, no long pauses) and the game switches
decks with an "ADULT MODE" splash and a dark-red header. Tap the
counter 20 times again to switch back to the kids deck. Each deck
remembers its own place, and the game reopens in whichever deck you
left it in.

## Touch calibration

Calibration runs on first boot — tap the 4 corner markers. To redo it
at any time, **press the BOOT button (GPIO0) during play**: calibration
starts, and when it finishes you're back on the same question. (The
BOOT button is also checked just after power-on, once the screen is
lit — don't hold it before power-on, as GPIO0 is a strapping pin and
holding it at the reset instant puts the ESP32 into download mode.)

Touch uses a bit-bang XPT2046 driver (software SPI on GPIO 25/32/39/
33/36) with median-of-5 reads and a 4-corner affine fit; calibration
is stored in NVS.

## CYD-Launcher

This game is a companion app for
**[CYD-Launcher](../CYD-Launcher)** — an SD-card app launcher for the
same board. Flash the Launcher once, and apps like this one live on
the SD card as `.bin` files you can launch from a menu and manage
from a browser.

For that to work, an app has to hand control back: on restart, the
device should boot the Launcher again, not the app. This sketch does
it with the **return snippet** at the very top of `setup()`:

```cpp
const esp_partition_t *run  = esp_ota_get_running_partition();        // the slot THIS app is running from
const esp_partition_t *prev = esp_ota_get_next_update_partition(run); // the other slot -- where the Launcher lives
if (prev) {
  uint8_t magic = 0;
  esp_partition_read(prev, 0, &magic, 1);   // read the first byte of the image in the other slot
  if (magic == 0xE9)                        // 0xE9 = a real ESP32 app image is there (the Launcher)
    esp_ota_set_boot_partition(prev);       // boot the Launcher on the next reset / power cycle
}
```

The snippet only chooses what the *next* boot starts; the current
boot runs the game normally. The `0xE9` check makes it a no-op when
the other slot is empty, so the sketch is equally happy flashed by
USB on its own — if you don't use the Launcher, you can ignore all
of this (or delete the snippet; the game doesn't depend on it).

To use the game under the Launcher:

1. Build it with the settings below and choose **Sketch → Export
   Compiled Binary** (≤ ~1.9 MB — this game is ~0.5 MB).
2. Upload the `.bin` through the Launcher's web page as an app
   named e.g. `WouldYouRather` (it writes the `meta.txt` for you;
   one is included here for reference).
3. Launch it from the Launcher menu; restart the CYD to return.

One rule from the Launcher applies to every app, this one included:
**never run an app's own OTA updater while it runs under the
Launcher** — it would overwrite the Launcher's slot. This game has
no updater, so there's nothing to avoid here.

## Hardware & build requirements

- ESP32-2432S028R (2.8″, resistive touch, dual USB)
- Arduino IDE with:
  - Board: **ESP32 Dev Module**
  - Partition Scheme: **Minimal SPIFFS (1.9MB APP with OTA)** —
    required, so the two OTA slots the Launcher mechanism relies on
    exist
  - ESP32 core **2.0.17**
  - TFT_eSPI configured with the included
    `setups/User_Setup_CYD_28R_DualUSB.h` (copy it over
    `libraries/TFT_eSPI/User_Setup.h`)

## First run

1. Open `CYD-WouldYouRather/CYD-WouldYouRather.ino`, set the board
   and partition scheme above, and Upload.
2. On first boot, touch calibration runs — tap the 4 corner markers.
3. Pick an answer. That's the whole tutorial.

## Files

- `CYD-WouldYouRather/CYD-WouldYouRather.ino` — the game
- `CYD-WouldYouRather/questions.h` — the kids deck (1,000 questions)
- `CYD-WouldYouRather/adult_questions.h` — the adult deck (1,000)
- `setups/User_Setup_CYD_28R_DualUSB.h` — TFT_eSPI setup for this board
- `meta.txt` — name/version, in the format CYD-Launcher uses on the
  SD card

## Changelog

- **1.2** — Hidden adult deck (1,000 questions, tap the counter 20×
  to switch; each deck keeps its own place). Both decks regenerated
  with zero option reuse. Pick prompt removed.
- **1.1** — BOOT-button recalibration: press during play (or just
  after power-on) to redo touch calibration.
- **1.0** — First build: kids deck of 1,000 questions, no-repeat
  shuffled deck saved in NVS, CYD-Launcher return snippet.

## Disclaimer — AI-assisted project

This project was designed and written with the help of an AI
assistant (Muse by Meta), working from the author's specifications
and on-device test reports. The author directed the features, tested
builds on real hardware, and made the final calls; the code itself
is AI-generated.

That has practical consequences if you use it:

- The sketch is checked with a syntax/link stub harness, not a full
  verification suite. Review the code before trusting it, and expect
  that a first compile or flash may need small fixes.
- Behaviour described here reflects the author's hardware (one
  ESP32-2432S028R) and Arduino core 2.0.17. Your panel or core
  version may behave differently.
- No warranty of any kind: flash at your own risk.

## License

MIT — see [LICENSE](LICENSE).
