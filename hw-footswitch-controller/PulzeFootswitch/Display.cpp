#include "Display.h"
#include "DisplayTheme.h"
#include <SPI.h>
#include <Adafruit_GFX.h>
#include <Adafruit_ST7789.h>
#include <Fonts/FreeSans9pt7b.h>
#include <Fonts/FreeSans12pt7b.h>
#include <Fonts/FreeSansBold12pt7b.h>
#include <Fonts/FreeSansBold24pt7b.h>

Display display;

namespace {

Adafruit_ST7789 lcd(&SPI, PIN_LCD_CS, PIN_LCD_DC, PIN_LCD_RST);

// ---- layout (pixels) -------------------------------------------------------
// A name row is 29 px of content plus a 2 px line below it, so the last
// row's line is the bottom edge of the frame.

const int16_t SCREEN = LCD_SIZE_PX;
const int16_t FRAME = 2;
const int16_t TEXT_MARGIN = 10;

const int16_t STATUS_ROW_H = 36;
const int16_t STATUS_CONTENT_Y = FRAME;
const int16_t STATUS_CONTENT_H = STATUS_ROW_H - FRAME;

const int16_t BIG_ROW_Y = STATUS_ROW_H;
const int16_t BIG_ROW_H = 80;

const int16_t NAME_ROWS_Y = BIG_ROW_Y + BIG_ROW_H;
const int16_t NAME_ROW_H = 31;
const int16_t NAME_ROW_CONTENT_H = NAME_ROW_H - FRAME;
const int16_t NAME_MAX_WIDTH = SCREEN - 2 * FRAME - 2 * TEXT_MARGIN;

static_assert(NAME_ROWS_Y + PRESETS_PER_BANK * NAME_ROW_H == LCD_SIZE_PX,
              "rows must fill the screen exactly");

const int16_t BATTERY_BODY_W = 66;
const int16_t BATTERY_BODY_H = 24;
const int16_t BATTERY_NUB_W = 4;
const int16_t BATTERY_NUB_H = 10;
const int16_t BATTERY_CORNER_RADIUS = 6;
const int16_t BATTERY_RIGHT_MARGIN = 8;
const int16_t BATTERY_X =
  SCREEN - FRAME - BATTERY_RIGHT_MARGIN - BATTERY_NUB_W - BATTERY_BODY_W;
const int16_t STATUS_MAX_WIDTH = BATTERY_X - TEXT_MARGIN - 6;

const int16_t MESSAGE_HEADER_H = 44;
const int16_t MESSAGE_BODY_FIRST_BASELINE = 80;
const int16_t MESSAGE_LINE_H = 26;

// Name and status text use the first font that fits, largest first.
const GFXfont* const TEXT_FONTS[] = { &FreeSans12pt7b, &FreeSans9pt7b };

// ---- what is on screen right now -------------------------------------------
// Compared with each new view so only changed rows are redrawn.

struct DrawnState {
  bool valid = false;
  AmpConnState ampState = AmpConnState::DISCONNECTED;
  int8_t batteryPercent = -1;
  bool tunerOn = false;
  bool haveActive = false;
  uint16_t activePage = 0;
  uint8_t activeSlot = 0;
  char names[PRESETS_PER_BANK][MAX_PRESET_NAME_LEN + 1] = {};
  int8_t selectedRow = -1;
  String messageKey; // title + body of the message screen on show; "" when none
};

DrawnState drawn;

// ---- text measuring --------------------------------------------------------

struct TextBounds {
  int16_t x; // offset of the left edge from the cursor
  int16_t y; // offset of the top edge from the baseline (negative = above)
  uint16_t w;
  uint16_t h;
};

TextBounds measure(const char* text) {
  TextBounds bounds;
  lcd.getTextBounds(text, 0, 0, &bounds.x, &bounds.y, &bounds.w, &bounds.h);
  return bounds;
}

void useFont(const GFXfont* font, uint8_t size) {
  lcd.setFont(font);
  lcd.setTextSize(size);
}

// The same baseline for every string in a font, so text does not jump
// up or down between rows when letters with tails come and go.
int16_t centeredBaseline(int16_t rowY, int16_t rowH) {
  TextBounds reference = measure("Ag");
  return rowY + (rowH - (int16_t)reference.h) / 2 - reference.y;
}

// Chooses a font so the text fits, and shortens it with ".." only when
// even the smallest font is too wide. Leaves the chosen font selected.
String fitText(const char* text, int16_t maxWidth) {
  String fitted(text);

  for (const GFXfont* font : TEXT_FONTS) {
    useFont(font, 1);
    if (measure(fitted.c_str()).w <= maxWidth) return fitted;
  }

  while (fitted.length() > 1 && measure((fitted + "..").c_str()).w > maxWidth) {
    fitted.remove(fitted.length() - 1);
  }
  return fitted + "..";
}

void drawRowText(const char* text, int16_t rowY, int16_t rowH, uint16_t color,
                 int16_t maxWidth) {
  String fitted = fitText(text, maxWidth);
  lcd.setTextColor(color);
  lcd.setCursor(TEXT_MARGIN, centeredBaseline(rowY, rowH));
  lcd.print(fitted);
}

// ---- performance screen parts ----------------------------------------------

void drawFrame() {
  lcd.fillScreen(theme::background);

  const uint16_t line = theme::accent;
  lcd.fillRect(0, 0, SCREEN, FRAME, line);
  lcd.fillRect(0, 0, FRAME, STATUS_ROW_H, line);
  lcd.fillRect(SCREEN - FRAME, 0, FRAME, STATUS_ROW_H, line);

  lcd.fillRect(0, NAME_ROWS_Y, FRAME, SCREEN - NAME_ROWS_Y, line);
  lcd.fillRect(SCREEN - FRAME, NAME_ROWS_Y, FRAME, SCREEN - NAME_ROWS_Y, line);
  for (uint8_t i = 0; i < PRESETS_PER_BANK; i++) {
    lcd.fillRect(0, NAME_ROWS_Y + i * NAME_ROW_H + NAME_ROW_CONTENT_H, SCREEN, FRAME, line);
  }
}

const char* ampStatusText(AmpConnState state) {
  switch (state) {
    case AmpConnState::CONNECTED:    return "AMP: OK";
    case AmpConnState::CONNECTING:   return "AMP: connecting";
    case AmpConnState::SCANNING:     return "AMP: scanning";
    case AmpConnState::DISCONNECTED: return "AMP: --";
  }
  return "AMP: --";
}

void drawBattery(int8_t percent) {
  const int16_t centerY = STATUS_CONTENT_Y + STATUS_CONTENT_H / 2;
  const int16_t bodyY = centerY - BATTERY_BODY_H / 2;
  const uint16_t outline = theme::batteryOutline;

  lcd.drawRoundRect(BATTERY_X, bodyY, BATTERY_BODY_W, BATTERY_BODY_H,
                    BATTERY_CORNER_RADIUS, outline);
  lcd.drawRoundRect(BATTERY_X + 1, bodyY + 1, BATTERY_BODY_W - 2, BATTERY_BODY_H - 2,
                    BATTERY_CORNER_RADIUS - 1, outline);
  lcd.fillRect(BATTERY_X + BATTERY_BODY_W, centerY - BATTERY_NUB_H / 2,
               BATTERY_NUB_W, BATTERY_NUB_H, outline);

  char label[8];
  if (percent < 0) {
    snprintf(label, sizeof(label), "--%%");
  } else {
    snprintf(label, sizeof(label), "%d%%", percent);
  }

  useFont(&FreeSans9pt7b, 1);
  TextBounds bounds = measure(label);
  lcd.setTextColor(theme::batteryText);
  lcd.setCursor(BATTERY_X + (BATTERY_BODY_W - (int16_t)bounds.w) / 2 - bounds.x,
                centeredBaseline(bodyY, BATTERY_BODY_H));
  lcd.print(label);
}

void drawStatusRow(const PerformanceView& view) {
  lcd.fillRect(FRAME, STATUS_CONTENT_Y, SCREEN - 2 * FRAME, STATUS_CONTENT_H,
               theme::background);
  drawRowText(ampStatusText(view.ampState), STATUS_CONTENT_Y, STATUS_CONTENT_H,
              theme::statusText, STATUS_MAX_WIDTH);
  drawBattery(view.batteryPercent);
}

void formatBigRowLabel(const PerformanceView& view, char* label, size_t size) {
  if (view.tunerOn) {
    snprintf(label, size, "TUNER");
  } else if (!view.haveActive) {
    snprintf(label, size, "--");
  } else {
    snprintf(label, size, "%u%c", (unsigned)view.activePage + 1, 'A' + view.activeSlot);
  }
}

void drawBigRow(const PerformanceView& view) {
  uint16_t fill = view.tunerOn ? theme::tunerBackground : theme::accent;
  lcd.fillRect(0, BIG_ROW_Y, SCREEN, BIG_ROW_H, fill);

  char label[8];
  formatBigRowLabel(view, label, sizeof(label));

  // Double size when it fits (e.g. "1A"); "TUNER" and long page numbers drop to normal.
  useFont(&FreeSansBold24pt7b, 2);
  TextBounds bounds = measure(label);
  if (bounds.w > SCREEN - 2 * TEXT_MARGIN) {
    useFont(&FreeSansBold24pt7b, 1);
    bounds = measure(label);
  }

  lcd.setTextColor(theme::bigRowText);
  lcd.setCursor((SCREEN - (int16_t)bounds.w) / 2 - bounds.x,
                BIG_ROW_Y + (BIG_ROW_H - (int16_t)bounds.h) / 2 - bounds.y);
  lcd.print(label);
}

void drawNameRow(uint8_t row, const PerformanceView& view) {
  const char* name = view.names[row];
  bool selected = (view.selectedRow == row);
  uint16_t fill = selected ? theme::selectedBackground : theme::background;
  uint16_t textColor = selected ? theme::selectedText : theme::presetText[row];

  int16_t rowY = NAME_ROWS_Y + row * NAME_ROW_H;
  lcd.fillRect(FRAME, rowY, SCREEN - 2 * FRAME, NAME_ROW_CONTENT_H, fill);

  if (name && name[0]) {
    drawRowText(name, rowY, NAME_ROW_CONTENT_H, textColor, NAME_MAX_WIDTH);
  }
}

// ---- change detection ------------------------------------------------------

const char* nameOrEmpty(const char* name) {
  return name ? name : "";
}

bool statusRowChanged(const PerformanceView& view) {
  return view.ampState != drawn.ampState || view.batteryPercent != drawn.batteryPercent;
}

bool bigRowChanged(const PerformanceView& view) {
  if (view.tunerOn != drawn.tunerOn || view.haveActive != drawn.haveActive) return true;
  return view.haveActive &&
         (view.activePage != drawn.activePage || view.activeSlot != drawn.activeSlot);
}

bool nameRowChanged(uint8_t row, const PerformanceView& view) {
  bool selectionChanged = (view.selectedRow == row) != (drawn.selectedRow == row);
  return selectionChanged || strncmp(nameOrEmpty(view.names[row]), drawn.names[row], MAX_PRESET_NAME_LEN) != 0;
}

void rememberDrawn(const PerformanceView& view) {
  drawn.valid = true;
  drawn.messageKey = "";
  drawn.ampState = view.ampState;
  drawn.batteryPercent = view.batteryPercent;
  drawn.tunerOn = view.tunerOn;
  drawn.haveActive = view.haveActive;
  drawn.activePage = view.activePage;
  drawn.activeSlot = view.activeSlot;
  drawn.selectedRow = view.selectedRow;
  for (uint8_t i = 0; i < PRESETS_PER_BANK; i++) {
    snprintf(drawn.names[i], sizeof(drawn.names[i]), "%s", nameOrEmpty(view.names[i]));
  }
}

// ---- message screens (boot, transfer, error) -------------------------------

void drawBodyLines(const char* body) {
  useFont(&FreeSans9pt7b, 1);
  lcd.setTextColor(theme::statusText);

  int16_t baseline = MESSAGE_BODY_FIRST_BASELINE;
  String remaining(body);
  while (remaining.length() > 0) {
    int newline = remaining.indexOf('\n');
    String line = (newline < 0) ? remaining : remaining.substring(0, newline);

    lcd.setCursor(TEXT_MARGIN, baseline);
    lcd.print(line);
    baseline += MESSAGE_LINE_H;

    if (newline < 0) break;
    remaining = remaining.substring(newline + 1);
  }
}

void drawMessageScreen(const char* title, const char* body) {
  String messageKey = String(title) + "\n" + body;
  if (messageKey == drawn.messageKey) return; // already on screen; callers repeat every loop

  drawn.valid = false; // the next performance screen starts from scratch
  drawn.messageKey = messageKey;

  lcd.fillScreen(theme::background);
  lcd.fillRect(0, 0, SCREEN, MESSAGE_HEADER_H, theme::accent);

  useFont(&FreeSansBold12pt7b, 1);
  lcd.setTextColor(theme::bigRowText);
  lcd.setCursor(TEXT_MARGIN, centeredBaseline(0, MESSAGE_HEADER_H));
  lcd.print(title);

  drawBodyLines(body);
}

} // namespace

// ---- public API ------------------------------------------------------------

bool Display::begin() {
  // MISO (-1) and CS (-1) are not claimed here: the display is write-only,
  // and the library drives the CS pin itself.
  SPI.begin(PIN_LCD_SCK, -1, PIN_LCD_MOSI, -1);

  lcd.init(LCD_SIZE_PX, LCD_SIZE_PX, LCD_SPI_MODE);
  lcd.setRotation(LCD_ROTATION);
  lcd.setTextWrap(false); // clip long text instead of wrapping it onto the next line
  lcd.fillScreen(theme::background);
  return true; // the library cannot report whether a display is actually attached
}

void Display::showBoot() {
  drawMessageScreen("PULZE FW", "starting up...");
}

void Display::showPerformance(const PerformanceView& view) {
  bool redrawAll = !drawn.valid;
  if (redrawAll) drawFrame();

  if (redrawAll || statusRowChanged(view)) drawStatusRow(view);
  if (redrawAll || bigRowChanged(view)) drawBigRow(view);
  for (uint8_t row = 0; row < PRESETS_PER_BANK; row++) {
    if (redrawAll || nameRowChanged(row, view)) drawNameRow(row, view);
  }

  rememberDrawn(view);
}

void Display::showReceiving() {
  drawMessageScreen("TRANSFER", "Receiving data\nfrom app...");
}

void Display::showTransferDone(uint16_t count) {
  char body[32];
  snprintf(body, sizeof(body), "%u preset(s) saved", (unsigned)count);
  drawMessageScreen("TRANSFER DONE", body);
}

void Display::showError(const char* message) {
  drawMessageScreen("ERROR", message);
}
