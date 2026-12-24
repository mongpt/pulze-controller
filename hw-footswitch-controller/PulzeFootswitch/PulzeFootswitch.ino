// ---------------------------------------------------------------------
// PulzeFootswitch.ino - main entry point.
//
// ARCHITECTURE: the BLE peripheral (BleTransfer, for the web app) runs
// continuously from boot - the web app can connect and transfer a
// library at any time, no special mode needed on the footswitch side
// for that. The BLE central connection to the amp (BleAmp) is
// BUTTON-DRIVEN instead: tap the dedicated Connect footswitch to
// connect, hold it for HOLD_TO_DISCONNECT_MS to disconnect (a hold, so
// a stray tap cannot drop the amp mid-song). Bank Up/Down only ever
// change the bank - there are no multi-button gestures.
//
// A dedicated Tuner footswitch toggles the amp's tuner over MIDI CC
// 55, with the same rules as the web app's Tuner tile: tapping it
// while on turns the tuner off and re-sends the active preset, and
// tapping any preset while the tuner is on turns the tuner off first.
//
// Both layer on top of a single NimBLEDevice::init() call made once in
// setup() - this is standard, well-supported NimBLE usage (a server
// and a client coexisting under one BLE stack instance). What's
// deliberately NOT attempted is having BOTH a live peripheral
// connection (to the app) AND a live central connection (to the amp)
// AT THE SAME TIME - the Connect button refuses to proceed while
// the app is attached, requiring it be disconnected first (via the
// app's own "Disconnect Footswitch" button). This is a conservative
// choice: true simultaneous dual-role operation may well work fine on
// this chip, but it's unverified from here, and one-role-connected-
// at-a-time is simple to reason about and guaranteed not to have
// concurrency surprises.
//
// Two FreeRTOS tasks:
//   - uiTask (core 1): buttons, LEDs, display, bank/preset navigation,
//     everything user-facing.
//   - bleTask (core 0): idles on a queue, handles CONNECT_AMP /
//     DISCONNECT_AMP / PLAY_PRESET / TOGGLE_TUNER requests from uiTask. Runs on its
//     own core so a preset send (~400-500ms) or a scan-and-connect
//     (several seconds) never blocks button reading or the display.
// ---------------------------------------------------------------------

#include <Arduino.h>
#include <NimBLEDevice.h>
#include "config.h"
#include "PresetStore.h"
#include "Settings.h"
#include "Buttons.h"
#include "Display.h"
#include "Battery.h"
#include "BleAmp.h"
#include "BleTransfer.h"

enum class BleRequestType { CONNECT_AMP, DISCONNECT_AMP, PLAY_PRESET, TOGGLE_TUNER };
struct BleRequest {
  BleRequestType type;
  // PLAY_PRESET: the preset to send.
  // TOGGLE_TUNER: the preset to recall when turning the tuner OFF
  //               (NO_PRESET if nothing is active).
  uint16_t presetIndex;
};

static const uint16_t NO_PRESET = PRESET_NONE;
static const uint16_t NO_SLOT = 0xFFFF;

static QueueHandle_t bleRequestQueue;

// A "slot" is one footswitch on one page, saved as a single number.
// Requests to the BLE task use the library index of the preset on it.
static uint16_t slotCode(uint16_t bank, uint8_t offset) {
  return (uint16_t)(bank * PRESETS_PER_BANK + offset);
}

static uint16_t presetIndexForSlot(uint16_t slot) {
  return presetStore.presetIndexAt(slot / PRESETS_PER_BANK, slot % PRESETS_PER_BANK);
}

// The preset the footswitch is actually on. The lit LED is updated
// immediately, but the NVS copy waits LAST_USED_SETTLE_MS, so a connect
// that reads only NVS can send nothing or an older preset.
static uint16_t currentPresetIndex(uint16_t activeBank, uint8_t activeOffset, bool haveActive) {
  if (haveActive) {
    return presetStore.presetIndexAt(activeBank, activeOffset);
  }

  uint16_t saved = settings.getLastActiveSlot();
  if (saved == NO_SLOT) return NO_PRESET;
  return presetIndexForSlot(saved);
}

// Recomputes bank/offset/haveActive from settings' remembered slot,
// checked against the CURRENT library. Used both at boot and after a
// transfer replaces the library (where the old in-memory bank/offset
// could otherwise point at a page or footswitch that is now empty, or
// that holds a different preset in the new layout).
static void loadActivePresetState(uint16_t& bank, uint8_t& activeOffset, bool& haveActive) {
  uint16_t lastSlot = settings.getLastActiveSlot();
  if (lastSlot != NO_SLOT && presetIndexForSlot(lastSlot) != NO_PRESET) {
    bank = lastSlot / PRESETS_PER_BANK;
    activeOffset = lastSlot % PRESETS_PER_BANK;
    haveActive = true;
  } else {
    bank = 0;
    activeOffset = 0;
    haveActive = false;
  }
}

// ---- BLE task (core 0) --------------------------------------------------

static void bleTaskFn(void* /*param*/) {
  bleAmp.begin();

  BleRequest req;
  for (;;) {
    if (bleAmp.consumeLinkLoss()) {
      Serial.println("[main] amp dropped, resuming app advertising");
      bleTransfer.resumeAdvertising();
    }

    if (xQueueReceive(bleRequestQueue, &req, pdMS_TO_TICKS(250)) != pdTRUE) continue;

    switch (req.type) {
      case BleRequestType::CONNECT_AMP: {
        bleTransfer.pauseAdvertising();
        bool ok = bleAmp.connect();
        if (!ok) {
          Serial.println("[main] amp connect failed, resuming app advertising");
          bleTransfer.resumeAdvertising();
        } else if (req.presetIndex != NO_PRESET) {
          // The amp keeps its own preset across this connection. Push
          // the footswitch's selected preset now, instead of waiting
          // for the next footswitch press.
          const Preset* p = presetStore.get(req.presetIndex);
          if (p) {
            Serial.printf("[main] sending selected preset %u after connect\n", req.presetIndex);
            bleAmp.sendPreset(p);
          }
        }
        break;
      }
      case BleRequestType::DISCONNECT_AMP: {
        bleAmp.disconnect();
        bleTransfer.resumeAdvertising();
        break;
      }
      case BleRequestType::PLAY_PRESET: {
        const Preset* p = presetStore.get(req.presetIndex);
        if (p) bleAmp.sendPreset(p); // also turns the tuner off if it was on
        break;
      }
      case BleRequestType::TOGGLE_TUNER: {
        if (bleAmp.isTunerOn()) {
          bleAmp.setTuner(false);
          // Same as the web app: leaving the tuner recalls whatever
          // preset was selected, so the amp lands back on that tone.
          if (req.presetIndex != NO_PRESET) {
            const Preset* p = presetStore.get(req.presetIndex);
            if (p) bleAmp.sendPreset(p);
          }
        } else {
          bleAmp.setTuner(true);
        }
        break;
      }
    }
  }
}

// ---- UI task (core 1) ----------------------------------------------------

// The big row shows the footswitch last played (it only changes when a
// footswitch is pressed), while the name rows show the page being viewed.
static PerformanceView buildPerformanceView(
  uint16_t viewedBank, uint16_t activeBank, uint8_t activeOffset, bool haveActive
) {
  PerformanceView view;
  view.ampState = bleAmp.state();
  view.batteryPercent = battery.percent();
  view.haveActive = haveActive;
  view.activePage = activeBank;
  view.activeSlot = activeOffset;
  view.tunerOn = bleAmp.isTunerOn();

  // Same rule as the preset LEDs, plus: only on the page that holds the
  // active preset, so browsing never highlights a preset that is not playing.
  bool activeIsVisible = haveActive && viewedBank == activeBank;
  if (activeIsVisible && !view.tunerOn) view.selectedRow = activeOffset;

  for (uint8_t i = 0; i < PRESETS_PER_BANK; i++) {
    const Preset* preset = presetStore.getByBankAndOffset(viewedBank, i);
    view.names[i] = preset ? preset->name : nullptr;
  }
  return view;
}

static void uiTaskFn(void* /*param*/) {
  buttons.begin();
  battery.begin();

  if (!display.begin()) {
    Serial.println("[main] display init failed - continuing without it");
  }
  display.showBoot();
  delay(1000);

  uint16_t bank = 0;
  uint8_t activeOffset = 0;
  bool haveActive = false;
  loadActivePresetState(bank, activeOffset, haveActive);
  // Tracks which bank the active preset actually lives in, updated
  // instantly on every press - deliberately NOT derived from
  // settings.getLastActiveSlot() during the session, since that NVS
  // write is now debounced (see LAST_USED_SETTLE_MS) and would be
  // stale for up to LAST_USED_SETTLE_MS after a press. NVS is only the
  // source of truth at boot; during a running session, this in-memory value is.
  uint16_t activeBank = bank;

  const ButtonId fwButtons[4] = { ButtonId::FW1, ButtonId::FW2, ButtonId::FW3, ButtonId::FW4 };

  bool showingConnectRefusal = false;
  unsigned long connectRefusalUntil = 0;
  bool connectPressStartedConnected = false;

  // The 4 preset LEDs are refreshed from state every loop rather than
  // poked on each press, because tuner state lives on the BLE task and
  // changes asynchronously (e.g. sendPreset turning the tuner off).
  // While the tuner is on, all preset LEDs are off - same as the web
  // app un-highlighting the patch tiles while the Tuner tile is lit.
  int8_t litLed = -1; // -1 = none, otherwise 0-3 - what's currently driven

  // "Last used" NVS writes are debounced separately from actually
  // playing a preset - every press still plays instantly (see the
  // BleRequest send below, unaffected by this), but the value only
  // gets PERSISTED to flash after LAST_USED_SETTLE_MS has passed with
  // no further footswitch change, so rapid switching doesn't write to
  // NVS on every single press or leave "last used" pointing at
  // something only briefly passed through.
  uint16_t pendingLastSlot = NO_SLOT;
  unsigned long pendingLastSlotSince = 0;

  for (;;) {
    buttons.update();
    battery.update();

    // While actively receiving a transfer, show a dedicated message and
    // skip normal footswitch/bank handling entirely - the amp can't be
    // connected right now anyway (Connect already refuses while the
    // app is attached), so there's nothing useful for FW/bank presses
    // to do until this finishes.
    if (bleTransfer.isReceiving()) {
      display.showReceiving();
      delay(20);
      continue;
    }

    uint16_t totalBanks = presetStore.totalBanks();

    // Bank navigation - single taps, nothing else to disambiguate.
    if (totalBanks > 0 && buttons.wasPressed(ButtonId::BANK_UP)) {
      bank = (bank + 1) % totalBanks;
    }
    if (totalBanks > 0 && buttons.wasPressed(ButtonId::BANK_DOWN)) {
      bank = (bank == 0) ? (totalBanks - 1) : (bank - 1);
    }

    // Preset footswitches - play immediately, but only mark this as a
    // CANDIDATE for "last used" (see the settle check below), not an
    // immediate NVS write.
    for (uint8_t i = 0; i < 4; i++) {
      if (buttons.wasPressed(fwButtons[i])) {
        uint16_t presetIndex = presetStore.presetIndexAt(bank, i);
        if (presetIndex != NO_PRESET) { // an empty footswitch does nothing
          BleRequest req{ BleRequestType::PLAY_PRESET, presetIndex };
          xQueueSend(bleRequestQueue, &req, 0);

          activeOffset = i;
          activeBank = bank;
          haveActive = true;

          pendingLastSlot = slotCode(bank, i);
          pendingLastSlotSince = millis();
        }
      }
    }

    // Connect footswitch: a tap connects to the amp. Disconnecting needs
    // a hold of HOLD_TO_DISCONNECT_MS, so a stray tap cannot drop the amp.
    if (buttons.wasPressed(ButtonId::CONNECT)) {
      connectPressStartedConnected = bleAmp.isConnected();

      if (connectPressStartedConnected) {
        Serial.println("[main] Connect tapped while connected - hold to disconnect");
      } else if (bleTransfer.isAppConnected()) {
        Serial.println("[main] Connect ignored - app is currently connected");
        showingConnectRefusal = true;
        connectRefusalUntil = millis() + 2000;
      } else {
        BleRequest req{ BleRequestType::CONNECT_AMP, currentPresetIndex(activeBank, activeOffset, haveActive) };
        xQueueSend(bleRequestQueue, &req, 0);
      }
    }
    // Only a press that STARTED connected can disconnect. Otherwise a long
    // press that starts the connection would drop it again as soon as it is up.
    if (connectPressStartedConnected && buttons.consumeHold(ButtonId::CONNECT, HOLD_TO_DISCONNECT_MS)) {
      connectPressStartedConnected = false;
      if (bleAmp.isConnected()) {
        Serial.println("[main] Connect held - disconnecting from the amp");
        BleRequest req{ BleRequestType::DISCONNECT_AMP, 0 };
        xQueueSend(bleRequestQueue, &req, 0);
      }
    }

    // Tuner footswitch: toggles the amp tuner. Passes along the active
    // preset so turning the tuner OFF recalls it (web-app behaviour).
    // Does nothing while disconnected - there's no amp to send to.
    if (buttons.wasPressed(ButtonId::TUNER)) {
      if (bleAmp.isConnected()) {
        uint16_t recallIdx = currentPresetIndex(activeBank, activeOffset, haveActive);
        BleRequest req{ BleRequestType::TOGGLE_TUNER, recallIdx };
        xQueueSend(bleRequestQueue, &req, 0);
      } else {
        Serial.println("[main] Tuner ignored - not connected to the amp");
      }
    }

    // Commit "last used" to NVS once it's settled (no further
    // footswitch change for LAST_USED_SETTLE_MS).
    if (pendingLastSlot != NO_SLOT && (millis() - pendingLastSlotSince) >= LAST_USED_SETTLE_MS) {
      settings.setLastActiveSlot(pendingLastSlot);
      Serial.printf("[main] last-used preset settled and saved: page %u, footswitch %u\n",
                    pendingLastSlot / PRESETS_PER_BANK + 1, pendingLastSlot % PRESETS_PER_BANK + 1);
      pendingLastSlot = NO_SLOT;
    }

    // A transfer just finished - show a brief confirmation, then reset
    // the display back to the performance view.
    // Recomputed fresh (not just resumed from whatever bank/offset were
    // showing before the transfer) since the just-received library may
    // be a completely different size/order than what was there before -
    // the old in-memory bank/offset could otherwise point at something
    // that no longer means what it used to, or doesn't exist at all.
    if (bleTransfer.isTransferComplete()) {
      display.showTransferDone(presetStore.count());
      bleTransfer.clearTransferComplete();
      delay(2000);

      loadActivePresetState(bank, activeOffset, haveActive);
      activeBank = bank;
    }

    bool tunerOn = bleAmp.isTunerOn();

    // Preset LEDs - derived from state, see the note at litLed above.
    int8_t wantLed = (haveActive && !tunerOn) ? (int8_t)activeOffset : -1;
    if (wantLed != litLed) {
      buttons.allLedsOff();
      if (wantLed >= 0) buttons.setLed((uint8_t)wantLed, true);
      litLed = wantLed;
    }

    if (showingConnectRefusal && millis() < connectRefusalUntil) {
      display.showError("Disconnect the app\nfirst (use the\nfootswitch button\nin the web app)");
    } else {
      showingConnectRefusal = false;

      display.showPerformance(buildPerformanceView(bank, activeBank, activeOffset, haveActive));
    }

    delay(10);
  }
}

// ---- Arduino entry points -------------------------------------------------

void setup() {
  Serial.begin(115200);
  delay(200);
  Serial.println("\n[main] Pulze Footswitch starting");

  // Sent once at boot: the WS2812 latches this colour, so it adds no
  // work or timing cost to the UI or BLE tasks.
  uint8_t rgbPct = (ONBOARD_RGB_PCT > 100) ? 100 : ONBOARD_RGB_PCT;
  uint8_t rgbLevel = (uint8_t)((255u * rgbPct + 50u) / 100u);
  rgbLedWrite(PIN_ONBOARD_RGB, rgbLevel, rgbLevel, rgbLevel);

  settings.begin();
  presetStore.begin();

  // One shared BLE stack init - both the peripheral (BleTransfer) and
  // the central (BleAmp) layer on top of this single call.
  NimBLEDevice::init("Pulze Footswitch");
  bleTransfer.begin(); // starts advertising immediately, stays on
  bleAmp.begin();      // MTU preference only - does not connect yet

  bleRequestQueue = xQueueCreate(4, sizeof(BleRequest));

  xTaskCreatePinnedToCore(bleTaskFn, "bleTask", 8192, nullptr, 1, nullptr, 0);
  xTaskCreatePinnedToCore(uiTaskFn, "uiTask", 8192, nullptr, 1, nullptr, 1);

  // Arduino's own loop() stays empty - everything runs in the two
  // tasks above.
}

void loop() {
  vTaskDelete(nullptr); // this task (Arduino's default loop task) isn't needed
}
