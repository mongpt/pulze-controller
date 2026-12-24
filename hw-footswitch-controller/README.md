# Pulze Footswitch Controller - Firmware

ESP32-S3-N16R8 firmware: 8 footswitches (4 presets, Page Up/Down,
Connect, Tuner), a 240x240 ST7789 colour LCD, 4 status LEDs, and a
battery level read from an ADC pin.
Connects directly to the Pulze Mini over BLE (no phone/PC bridge
needed) to recall exact saved patches and toggle the amp tuner, and
separately receives a curated preset library from the companion web
app over its own BLE connection.

**Confirmed working on a real ESP32-S3-N16R8 board against a real
Pulze Mini amp** - connecting, recalling presets, receiving a transfer
from the web app, reconnecting after a drop, and the LED feedback
have all been tested and verified on actual hardware, not just
reviewed as code. The ST7789 screen, the battery reading, and
hold-to-disconnect are newer: they compile, but are not yet tested on
hardware.

## Required libraries (Arduino Library Manager)

- **NimBLE-Arduino** (h2zero) - written against the 2.x API surface.
  `BleTransfer.cpp` also compiles when the boards package enables
  extended advertising; the on-air packet stays a legacy connectable
  advert either way.
- **Adafruit ST7735 and ST7789 Library**
- **Adafruit GFX Library** (installs with the library above)

Board: **ESP32S3 Dev Module** (esp32 boards package by Espressif,
**3.3.x** - the firmware is verified on that line; the 4.0.0 package
enables NimBLE options that NimBLE-Arduino does not support yet)

## Required settings (Arduino IDE, Tools menu)

- **Partition Scheme: Custom** - place the included `partitions.csv`
  in the same folder as `PulzeFootswitch.ino`. This defines a data
  partition explicitly named `"spiffs"` (not a typo - that's the exact
  label `LittleFS.begin(true)` looks for by default; the label doesn't
  need to match the filesystem type, just what the code asks for).
  Confirmed on real hardware: several of the board package's built-in
  16MB-flash presets name their data partition something else (e.g.
  `"ffat"`), which causes `LittleFS mount failed` at boot - this
  custom table avoids that entirely.
- **PSRAM: OPI PSRAM** - this is the N16R8 variant specifically (octal
  SPI PSRAM); the wrong PSRAM mode causes memory allocations to
  silently misbehave.
- **Upload Speed**: `921600` (drop to `115200` only if you get upload
  errors)
- **USB CDC On Boot**: `Disabled` for flashing/debugging over the UART
  port; flip to `Enabled` later if you want native-USB serial
  monitor/upload convenience instead.

## Wiring

See `config.h` for the full pin map and reasoning (avoids strapping
pins, the N16R8's octal-PSRAM-reserved pins, native USB D-/D+, and the
onboard RGB LED most S3 DevKitC boards wire to GPIO48). Verify against
your specific board's actual silkscreen before wiring, since GPIO
breakout availability varies between DevKitC revisions.

Footswitches: normally-open, one leg to the GPIO, other leg to GND.
Firmware uses `INPUT_PULLUP`, so no external resistor needed. The
Connect and Tuner switches default to `PIN_CONNECT` / `PIN_TUNER` in
`config.h` - change those two defines to match wherever you wired them.

LEDs: GPIO -> ~220-330 ohm resistor -> LED anode -> LED cathode -> GND.

LCD: 1.54" 240x240 ST7789 module on SPI. Wire SCL/SCK, SDA/MOSI, CS,
DC and RES/RST to the `PIN_LCD_*` pins in `config.h`, VCC to 3.3V, GND
to GND, and tie **BL (backlight) to 3.3V**. MISO is not used. If the
picture is garbled or blank, try `SPI_MODE2` or `SPI_MODE3` for
`LCD_SPI_MODE` in `config.h` (some modules without a CS pin need it).
If red and blue look swapped, swap them in `DisplayTheme.h`.

Battery: two equal resistors as a divider, 18650 + -> R1 -> `PIN_BATTERY_ADC`
-> R2 -> GND. A cell at 4.2V then gives 2.1V at the pin, inside the ADC
range. Use 100k or higher for R1 and R2 so the divider drains little, and
add a 100nF capacitor from the ADC pin to GND for a steady reading. If your
resistors are not equal, set `BATTERY_DIVIDER_RATIO` in `config.h` to
(R1 + R2) / R2. The percentage is an estimate from the cell voltage.

## Storage

- **LittleFS** (`/presets.bin`): the preset library and its page
  layout. Each distinct preset is stored once, even when it is on
  several pages. Only written once per transfer, not per button press -
  flash wear isn't a concern at that write frequency. A file saved by
  older firmware (no page layout) loads as pages of four presets.
- **Preferences (NVS)**: the amp's remembered BLE address *and its
  address type* (public vs random - confirmed on real hardware that
  the Pulze Mini uses a random address; the firmware learns and
  persists this automatically the first time it scans, and defaults to
  guessing "random" first on a brand-new device), plus the last-active
  footswitch (page and footswitch number). After a transfer, this is
  used again only if that footswitch still holds a preset. The write is
  deliberately debounced (see
  `LAST_USED_SETTLE_MS`) - only committed to flash after 5 seconds
  with no further footswitch change, so rapid switching doesn't wear
  flash or leave "last used" pointing at something only briefly passed
  through. Playing a preset is never delayed by this - every press
  sends to the amp instantly regardless.

---

## How to use it

### The two BLE roles

This device talks to two different things over BLE, never at the same
time:

- **To the amp** - as a BLE *central* (the same role every other tool
  in this project has played), to actually recall presets.
- **To the web app** - as a BLE *peripheral*, to receive a curated
  preset library. This one runs continuously from the moment the
  device powers on - no special mode needed to make it available.

Because both roles share the same radio, the amp connection is
started by its own footswitch and deliberately refuses to start while
the app is still attached - you disconnect the app explicitly first. This is a
conservative design choice (true simultaneous dual-role operation may
work fine on this chip, but wasn't the design goal here), not a
platform limitation.

### First-time setup: building your preset library

1. Power on the footswitch. The LCD shows the normal performance
   screen; the device is already advertising as **"Pulze Footswitch"**
   in the background, ready for the app.
2. On the web app (phone or PC), tap **Connect to Footswitch** (in the
   Favorites panel) and pick "Pulze Footswitch" from the browser's
   device dialog.
3. Build your pages on the web app: tap **Add page** for each page,
   then put up to four presets on it. Cell FW1 of a page is footswitch
   1, FW2 is footswitch 2, and so on. A page fills from FW1, so a page
   with two presets leaves footswitches 3 and 4 empty (they do
   nothing). The same preset can be on more than one page.
4. Tap **Transfer to Footswitch**. The LCD switches to showing
   "Receiving data from app" for the duration of the transfer, then
   briefly shows how many presets were saved, then returns to the
   normal performance screen.
5. Tap **Disconnect Footswitch** in the app once you're done - this
   frees up the device to connect to the amp next.

You can redo this any time to replace the whole library - each
transfer completely replaces what was there before, it doesn't merge.

### Everyday use: connecting to the amp and playing presets

Every footswitch is a single tap, except disconnecting from the amp,
which needs a 3-second hold. There are no two-button gestures.

1. **Tap the Connect footswitch.** The LCD shows `AMP: connecting`,
   then either connects or falls back to a brief scan if it's the
   first time (or the amp moved/changed address). Once connected, the
   display shows `AMP: OK` and the footswitch sends its selected preset
   to the amp. The amp then matches the lit footswitch instead of
   staying on the preset it had before the connection.
   - If you tap Connect while the web app is still connected, the
     footswitch refuses and shows a brief reminder to disconnect the
     app first.
2. **Footswitches 1-4** recall the preset in that slot on the
   currently-viewed page - instantly, and the corresponding LED lights
   up (the previous one turns off). A footswitch with no preset on
   that page does nothing.
3. **Page Up / Page Down** move between pages without changing
   anything on the amp - just browsing.
4. **Hold Connect for 3 seconds** to disconnect from the amp when
   you're done (e.g., to go build/update the library from the app
   again). A short tap while connected does nothing, so a stray tap
   cannot drop the amp. The time is `HOLD_TO_DISCONNECT_MS` in
   `config.h`. Switching the amp off also drops the link. Within about 2 seconds
   the status line returns to `AMP: --`.

### Tuner

The Tuner footswitch mirrors the web app's Tuner tile (MIDI CC 55 on
channel 0, value 100 = on, 0 = off):

- **Tap Tuner** while connected - the amp tuner turns on. The big row
  turns purple and shows `TUNER`, and all 4 preset LEDs go dark.
- **Tap Tuner again** - tuner off, and the last active preset is
  re-sent so the amp lands back on that tone. The LED and the big row
  (for example `1A`) return.
- **Tap any preset footswitch while the tuner is on** - tuner off
  first, then that preset loads.
- Tuner does nothing while disconnected from the amp. Disconnecting
  (or an amp drop) clears the tuner state, since the amp does not
  remember it across connections.

### Reading the LCD

- **Top row**: amp connection status (`AMP: OK` / `AMP: connecting` /
  `AMP: scanning` / `AMP: --`) and the battery percentage.
- **Big row**: the page and footswitch last played, for example `1A` =
  page 1, footswitch A (A to D are footswitches 1 to 4). It shows `--`
  until a preset is played, and `TUNER` while the tuner is on. It only
  changes when you press a preset footswitch, not when you change page.
- **Four rows below**: the preset names on the page you are viewing,
  top to bottom = footswitches A to D. An empty footswitch has a blank
  row. A name that is too wide uses a smaller font, then ends in `..`.
  The selected preset has a dark bar with white text. The bar is hidden
  while the tuner is on, or while you view a page other than the one
  in the big row.
  Change page and these rows change at once, while the big row still
  shows the last played footswitch (which may be on another page).

### What the LEDs mean

Each of the 4 preset LEDs lights up only when that footswitch's preset
on the *currently active* page is the one last sent to the amp. They
don't indicate anything about whichever page you happen to be
browsing/viewing if it's different from the active one - the big row
on the LCD tells you which page and footswitch were last played. All 4
LEDs are off while the tuner is on.
