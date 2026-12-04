/*
  ESP32-C3 + SN65HVD230 CAN test (Huawei R4850G2 controller, first attempt)
  CAN:    built-in TWAI controller (driver/twai.h), 125 kbit/s, SN65HVD230 transceiver
  UI:     0.91" 128x32 SSD1306 OLED (U8g2) and a rotary encoder with button
  Mode:   TWAI_MODE_NO_ACK, so the ESP32 can transmit without another node on the bus.
          Use TWAI_MODE_NORMAL with a real PSU.
*/
#include <Arduino.h>
#include <Wire.h>
#include <U8g2lib.h>
#include <Preferences.h>
#include "driver/twai.h"

#define CAN_TX 3
#define CAN_RX 4
#define PIN_SDA 5
#define PIN_SCL 6
#define ENC_A 7
#define ENC_B 10
#define ENC_SW 1

// Limits and steps (adjust for your battery)
const float V_MIN = 42.0, V_MAX = 58.5, V_STEP = 0.1;
const float I_MIN = 0.0,  I_MAX = 50.0, I_STEP = 0.5;

const uint32_t IDLE_MS  = 3000;   // no activity for this long => big idle screen
const uint32_t NC_MS    = 3000;   // no CAN messages for this long => NC
const uint32_t BLINK_MS = 500;

const uint32_t CAN_ID = 0x108180FE;   // 0xFE = broadcast
enum : uint8_t { CMD_V_ON = 0x00, CMD_V_OFF = 0x01, CMD_I_ON = 0x03, CMD_I_OFF = 0x04 };

U8G2_SSD1306_128X32_UNIVISION_F_HW_I2C u8g2(U8G2_R0, U8X8_PIN_NONE);
Preferences prefs;

float setV = 53.5, setI = 10.0;
bool editVoltage = true;
bool dirty = true;
uint32_t lastSend = 0, savedMsgUntil = 0;
uint32_t lastActivity = 0;
uint32_t lastRx = 0;
bool everRx = false;

void sendCmd(uint8_t cmd, uint32_t raw) {
  twai_message_t m = {};
  m.extd = 1;
  m.identifier = CAN_ID;
  m.data_length_code = 8;
  m.data[0] = 0x01;
  m.data[1] = cmd;
  m.data[4] = raw >> 24; m.data[5] = raw >> 16;
  m.data[6] = raw >> 8;  m.data[7] = raw;
  twai_transmit(&m, 0);   // do not block the loop if there is no ACK on the bus
}

void sendOnline() {
  sendCmd(CMD_V_ON, (uint32_t)(setV * 1024.0f + 0.5f));
  sendCmd(CMD_I_ON, (uint32_t)(setI * 20.0f + 0.5f));
}

void saveAll() {
  prefs.putFloat("v", setV);
  prefs.putFloat("i", setI);
  sendCmd(CMD_V_OFF, (uint32_t)(setV * 1024.0f + 0.5f));
  sendCmd(CMD_I_OFF, (uint32_t)(setI * 20.0f + 0.5f));
  savedMsgUntil = millis() + 1500;
  lastActivity = millis();
  dirty = true;
}

bool isNC() {
  return !everRx || (millis() - lastRx > NC_MS);
}

bool isEditing() {
  return millis() - lastActivity < IDLE_MS;
}

void draw() {
  char b[24];
  u8g2.clearBuffer();

  if (isEditing()) {
    u8g2.setFont(u8g2_font_ncenB10_tr);
    const int xt = u8g2.getStrWidth(">") + 4;   // fixed text position

    snprintf(b, sizeof b, "U: %.1f V", setV);
    u8g2.drawStr(xt, 14, b);
    snprintf(b, sizeof b, "I: %.1f A", setI);
    u8g2.drawStr(xt, 31, b);

    u8g2.drawStr(0, editVoltage ? 14 : 31, ">");   // the cursor, drawn separately

    if (millis() < savedMsgUntil) {
      u8g2.setFont(u8g2_font_6x10_tr);
      u8g2.drawStr(92, 31, "SAVED");
    }
  } else {
    // idle: big V on the left, then A, then a small NC, all on one line
    char sv[12], si[12];
    snprintf(sv, sizeof sv, "%.1f", setV);
    snprintf(si, sizeof si, "%.1f", setI);

    // area reserved for NC (6x10: 2 characters x 6 px) + 3 px margin
    const int limit = 128 - 12 - 3;
    const int unitW = 6, gapVA = 6, unitGap = 2;

    // pick the largest font at which V + A + units do not reach the NC area
    const uint8_t* fonts[] = { u8g2_font_logisoso20_tr,
                               u8g2_font_logisoso18_tr,
                               u8g2_font_logisoso16_tr };
    const uint8_t* big = fonts[2];
    for (auto f : fonts) {
      u8g2.setFont(f);
      int w = u8g2.getStrWidth(sv) + unitGap + unitW + gapVA
            + u8g2.getStrWidth(si) + unitGap + unitW;
      if (w <= limit) { big = f; break; }
    }

    int x = 0;
    u8g2.setFont(big);
    u8g2.drawStr(x, 27, sv);
    x += u8g2.getStrWidth(sv) + unitGap;
    u8g2.setFont(u8g2_font_6x10_tr);
    u8g2.drawStr(x, 27, "V");                // small unit
    x += unitW + gapVA;

    u8g2.setFont(big);
    u8g2.drawStr(x, 27, si);
    x += u8g2.getStrWidth(si) + unitGap;
    u8g2.setFont(u8g2_font_6x10_tr);
    u8g2.drawStr(x, 27, "A");

    if (isNC() && ((millis() / BLINK_MS) & 1)) {
      u8g2.setFont(u8g2_font_6x10_tr);
      u8g2.drawStr(128 - u8g2.getStrWidth("NC"), 31, "NC");   // bottom right, small
    }
  }
  u8g2.sendBuffer();
}

// Encoder (state table, no libraries)
int8_t readEncoder() {
  static uint8_t prev = 0;
  static int8_t acc = 0;
  static const int8_t tbl[16] = {0,-1,1,0, 1,0,0,-1, -1,0,0,1, 0,1,-1,0};
  uint8_t cur = (digitalRead(ENC_A) << 1) | digitalRead(ENC_B);
  acc += tbl[(prev << 2) | cur];
  prev = cur;
  if (acc >= 4)  { acc = 0; return 1; }   // one detent (4 transitions)
  if (acc <= -4) { acc = 0; return -1; }
  return 0;
}

void handleButton() {
  static bool down = false, longDone = false, wasIdle = false;
  static uint32_t t0 = 0;
  bool p = (digitalRead(ENC_SW) == LOW);
  uint32_t now = millis();
  if (p && !down) {
    down = true; longDone = false; t0 = now;
    wasIdle = !isEditing();      // the first press from idle only wakes the screen
    lastActivity = now; dirty = true;
  }
  else if (p && down && !longDone && now - t0 > 1000) { longDone = true; saveAll(); }
  else if (!p && down) {
    down = false;
    lastActivity = now;
    if (!longDone && !wasIdle && now - t0 > 30) { editVoltage = !editVoltage; dirty = true; }
  }
}

void setup() {
  pinMode(ENC_A, INPUT_PULLUP);
  pinMode(ENC_B, INPUT_PULLUP);
  pinMode(ENC_SW, INPUT_PULLUP);

  prefs.begin("psu", false);
  setV = constrain(prefs.getFloat("v", setV), V_MIN, V_MAX);
  setI = constrain(prefs.getFloat("i", setI), I_MIN, I_MAX);

  Serial.begin(115200); // start Serial for detailed debugging
  delay(1000);

  Wire.begin(PIN_SDA, PIN_SCL);
  u8g2.begin();

  // --- HARDWARE TEST CHANGE ---
  // Use TWAI_MODE_NO_ACK so no other device is needed on the bus.
  // With a real PSU on the bus, use TWAI_MODE_NORMAL.
  twai_general_config_t g = TWAI_GENERAL_CONFIG_DEFAULT((gpio_num_t)CAN_TX, (gpio_num_t)CAN_RX, TWAI_MODE_NO_ACK);
  g.tx_queue_len = 16;
  g.rx_queue_len = 16;
  twai_timing_config_t t = TWAI_TIMING_CONFIG_125KBITS();
  twai_filter_config_t f = TWAI_FILTER_CONFIG_ACCEPT_ALL();
  
  if (twai_driver_install(&g, &t, &f) == ESP_OK) {
    Serial.println("TWAI driver installed successfully.");
  }
  if (twai_start() == ESP_OK) {
    Serial.println("TWAI driver started.");
  }

  lastActivity = millis() - IDLE_MS;
  sendOnline();
  draw();
}


void loop() {
  // encoder activity
  int8_t d = readEncoder();
  if (d) {
    if (editVoltage) setV = constrain(setV + d * V_STEP, V_MIN, V_MAX);
    else             setI = constrain(setI + d * I_STEP, I_MIN, I_MAX);
    lastActivity = millis();
    dirty = true;
    sendOnline();
    lastSend = millis();
  }
  handleButton();

  // any message received from the bus => no longer NC
  twai_message_t rx;
  while (twai_receive(&rx, 0) == ESP_OK) {
    lastRx = millis();
    everRx = true;
  }

  // periodic resend (the PSU falls back to its offline values if it stops receiving commands)
  if (millis() - lastSend > 1000) { sendOnline(); lastSend = millis(); }

  // bus-off recovery
  twai_status_info_t s;
  if (twai_get_status_info(&s) == ESP_OK) {
    if (s.state == TWAI_STATE_BUS_OFF) twai_initiate_recovery();
    else if (s.state == TWAI_STATE_STOPPED) twai_start();
  }

  // redraw: on changes, on blink (idle and NC only) and on the edit -> idle transition
  static uint32_t lastDraw = 0;
  static bool prevEditing = false;
  static uint32_t prevPhase = 0;
  bool editing = isEditing();
  uint32_t phase = millis() / BLINK_MS;

  if (editing != prevEditing) { dirty = true; prevEditing = editing; }
  if (!editing && isNC() && phase != prevPhase) { dirty = true; prevPhase = phase; }
  if (savedMsgUntil && millis() > savedMsgUntil) { savedMsgUntil = 0; dirty = true; }

  if (dirty && millis() - lastDraw > 50) {
    draw(); dirty = false; lastDraw = millis();
  }
}
