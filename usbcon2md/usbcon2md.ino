/*
  mdtrackball4marblemadness.ino (セガマウス / 6Bパッド スイッチ切り替え統合版)
  Raspberry Pi Pico 2 (arduino-pico 6.3.0 / Adafruit TinyUSB Host (native))

  【Arduino IDE の設定】
    Board     : Raspberry Pi Pico 2
    USB Stack : Adafruit TinyUSB Host (native)  ← 必須
    CPU Speed : 150MHz

  【同じフォルダに必要なファイル】
    md_mouse.pio.h (TH=1時TL追従対応・31命令版) / md_frame.h / hid_mouse.h / md_slot.h

  【配線】
    1 D0 → GP2(4)    2 D1 → GP3(5)    3 D2 → GP4(6)    4 D3 → GP5(7)
    6 TL → GP6(9)    7 TH → GP7(10, 1kΩ)   9 TR → GP8(11, 直結)
    5 +5V → VBUS(40) 8 GND → GND(38)
    モード切替スイッチ: GP9(12) ── [スイッチ] ── GND(13)
*/

#include <Arduino.h>
#include <Adafruit_TinyUSB.h>
#include "hardware/gpio.h"
#include "hardware/pio.h"
#include "hid_mouse.h"
#include "md_frame.h"
#include "md_slot.h"
#include "md_mouse.pio.h"

#ifndef USE_TINYUSB_HOST
#error "Tools -> USB Stack を 'Adafruit TinyUSB Host (native)' に設定してください"
#endif

// =====================================================================
//  構造体定義（Arduino IDE 自動プロトタイプ対策のため最上部に配置）
// =====================================================================
enum DeviceMode : uint8_t {
  MODE_NONE  = 0,
  MODE_MOUSE = 1,
  MODE_PAD6  = 2
};

struct PadState {
  bool up = false, down = false, left = false, right = false;
  bool a = false, b = false, c = false;
  bool x = false, y = false, z = false;
  bool start = false, mode = false;
};

struct GamepadLayout {
  bool has_report_id = false;
  uint8_t report_id  = 0;
  bool has_hat       = false;
  uint16_t hat_bit   = 0;
  uint8_t hat_size   = 0;
  int32_t hat_min    = 0;
  bool has_x         = false;
  uint16_t x_bit     = 0;
  uint8_t x_size     = 0;
  int32_t x_min      = 0;
  int32_t x_max      = 255;
  bool has_y         = false;
  uint16_t y_bit     = 0;
  uint8_t y_size     = 0;
  int32_t y_min      = 0;
  int32_t y_max      = 255;
  uint16_t btn_bit[16];
};

struct UnifiedSlot {
  bool has_mouse = false;
  bool has_pad   = false;
  mouse_slot_t mouse;
  GamepadLayout pad;
};

// =====================================================================
//  ユーザー設定
// =====================================================================
#define PIN_D0       2   // GP2..GP5=D0..D3, GP6=TL, GP7=TH, GP8=TR
#define PIN_MODE_SW  9   // GP9 (物理12番ピン): 隣りの13番(GND)との間にスイッチ
#define SW_PAD6_LEVEL 1  // 1: スイッチOFF(開放)で6Bパッド / ON(GND)でマウス

// --- マウス用設定 ---
#define SPEED_NUM    1
#define SPEED_DEN    1
#define INVERT_X     0
#define INVERT_Y     0
#define SWAP_BUTTONS 0
#define REFRESH_US   500

// --- 6Bパッド(アケコン)用ボタン割り当て (HIDボタン番号 1〜16) ---
#define BTN_X      1   // □ (上段・左)
#define BTN_Y      4   // △ (上段・中)
#define BTN_Z      6   // R1 (上段・右)
#define BTN_A      2   // × (下段・左)
#define BTN_B      3   // ○ (下段・中)
#define BTN_C      8   // R2 (下段・右)
#define BTN_START  10  // START
#define BTN_MODE   9   // SELECT  ※L1=5, L2=7 に変えてもOK

#define DEBUG_UART 0
// =====================================================================

static constexpr uint PIN_TL = PIN_D0 + 4;  // GP6
static constexpr uint PIN_TH = PIN_D0 + 5;  // GP7
static constexpr uint PIN_TR = PIN_D0 + 6;  // GP8
static constexpr uint32_t PAD_OUT_MASK = (0xFu << PIN_D0) | (1u << PIN_TL) | (1u << PIN_TR);

#define FRAME_IRQ 0
#define LOCK_IRQ  1

static volatile DeviceMode g_target_mode  = MODE_NONE;
static volatile DeviceMode g_running_mode = MODE_NONE;
static volatile bool g_core0_ready        = false;
static volatile bool g_usb_mouse_ok       = false;
static volatile bool g_usb_pad_ok         = false;

static Adafruit_USBH_Host USBHost;

// =====================================================================
//  セガマウス側 (PIO0)
// =====================================================================
static PIO g_pio = pio0;
static uint g_sm = 0;
static uint g_pio_offset = 0;
static bool g_pio_inited = false;

static int32_t g_acc_x = 0, g_acc_y = 0;
static uint8_t g_mouse_btn = 0;
static uint8_t g_mouse_latch = 0;
static uint32_t g_frames = 0;

static uint32_t current_mouse_word() {
  const int x = md_clamp127(g_acc_x / SPEED_DEN);
  const int y = md_clamp127(g_acc_y / SPEED_DEN);
  return md_make_word(x, y, g_mouse_btn | g_mouse_latch);
}

static void publish_mouse() {
  const uint32_t w = current_mouse_word();
  noInterrupts();
  g_pio->irq_force = 1u << LOCK_IRQ;
  if (pio_interrupt_get(g_pio, FRAME_IRQ)) {
    pio_interrupt_clear(g_pio, LOCK_IRQ);
    interrupts();
    return;
  }
  pio_sm_clear_fifos(g_pio, g_sm);
  pio_sm_put(g_pio, g_sm, w);
  pio_interrupt_clear(g_pio, LOCK_IRQ);
  interrupts();
}

static void handle_mouse_frame() {
  const uint32_t t0 = micros();
  while (pio_sm_is_rx_fifo_empty(g_pio, g_sm)) {
    if ((uint32_t)(micros() - t0) > 200) break;
  }
  if (!pio_sm_is_rx_fifo_empty(g_pio, g_sm)) {
    int x, y;
    const uint32_t sent = pio_sm_get(g_pio, g_sm);
    md_decode_word(sent, &x, &y);
    g_mouse_latch &= ~((sent >> 12) & 0xF);
    g_acc_x -= (int32_t)x * SPEED_DEN;
    g_acc_y -= (int32_t)y * SPEED_DEN;
    g_frames++;
  }
  pio_interrupt_clear(g_pio, FRAME_IRQ);
  publish_mouse();
}

static void service_mouse_pio() {
  static uint32_t last_us = 0;
  if (pio_interrupt_get(g_pio, FRAME_IRQ)) {
    handle_mouse_frame();
    last_us = micros();
    return;
  }
  const uint32_t now = micros();
  if ((uint32_t)(now - last_us) >= REFRESH_US) {
    publish_mouse();
    last_us = now;
  }
}

static void on_mouse_input(int dx, int dy, uint8_t hid_buttons) {
#if INVERT_X
  dx = -dx;
#endif
#if !INVERT_Y
  dy = -dy;
#endif
  g_acc_x += (int32_t)dx * SPEED_NUM;
  g_acc_y += (int32_t)dy * SPEED_NUM;

  uint8_t b = 0;
#if SWAP_BUTTONS
  if (hid_buttons & 0x01) b |= MD_BTN_R;
  if (hid_buttons & 0x02) b |= MD_BTN_L;
#else
  if (hid_buttons & 0x01) b |= MD_BTN_L;
  if (hid_buttons & 0x02) b |= MD_BTN_R;
#endif
  g_mouse_btn = b;
  g_mouse_latch |= b;
}

// =====================================================================
//  6Bパッド側 (Core 1 高速応答)
// =====================================================================
static volatile uint32_t g_pad_tables[2][8];
static volatile uint32_t g_pad_active_idx = 0;
static volatile uint32_t g_pad_seq        = 0;

static inline uint32_t packPadGpio(bool d0, bool d1, bool d2, bool d3, bool tl, bool tr) {
  uint32_t v = 0;
  if (!d0) v |= (1u << 2);
  if (!d1) v |= (1u << 3);
  if (!d2) v |= (1u << 4);
  if (!d3) v |= (1u << 5);
  if (!tl) v |= (1u << 6);
  if (!tr) v |= (1u << 8);
  return v;
}

static void updatePadTable(const PadState& s) {
  const uint32_t p_idle  = packPadGpio(s.up, s.down, s.left, s.right, s.b,     s.c);
  const uint32_t p_low12 = packPadGpio(s.up, s.down, true,   true,    s.a,     s.start);
  const uint32_t p_low3  = packPadGpio(true, true,   true,   true,    s.a,     s.start);
  const uint32_t p_high3 = packPadGpio(s.z,  s.y,    s.x,    s.mode,  s.b,     s.c);
  const uint32_t p_low4  = packPadGpio(false,false,  false,  false,   s.a,     s.start);

  const uint32_t next_idx = 1u - g_pad_active_idx;
  volatile uint32_t* t = g_pad_tables[next_idx];
  t[0] = p_idle;
  t[1] = p_low12;
  t[2] = p_idle;
  t[3] = p_low12;
  t[4] = p_idle;
  t[5] = p_low3;
  t[6] = p_high3;
  t[7] = p_low4;

  __dmb();
  g_pad_active_idx = next_idx;
  g_pad_seq++;
}

// =====================================================================
//  モード切り替え制御 (マウス <-> 6Bパッド)
// =====================================================================
static void setAllPinsHiZ() {
  for (uint p = PIN_D0; p <= PIN_TR; p++) {
    gpio_init(p);
    gpio_set_dir(p, GPIO_IN);
    gpio_disable_pulls(p);
  }
}

static void stopCurrentMode() {
  g_target_mode = MODE_NONE;
  __dmb();
  while (g_running_mode != MODE_NONE) {
    tight_loop_contents();
  }
  if (g_pio_inited) {
    pio_sm_set_enabled(g_pio, g_sm, false);
    pio_remove_program(g_pio, &md_mouse_program, g_pio_offset);
    pio_sm_unclaim(g_pio, g_sm);
    g_pio_inited = false;
  }
  setAllPinsHiZ();
}

static void startMouseMode() {
  stopCurrentMode();

  g_acc_x = 0;
  g_acc_y = 0;
  g_mouse_btn = 0;
  g_mouse_latch = 0;
  g_frames = 0;

  g_sm = pio_claim_unused_sm(g_pio, true);
  g_pio_offset = pio_add_program(g_pio, &md_mouse_program);

  pio_sm_config c = md_mouse_program_get_default_config(g_pio_offset);
  sm_config_set_out_pins(&c, PIN_D0, 4);
  sm_config_set_set_pins(&c, PIN_D0, 4);
  sm_config_set_sideset_pins(&c, PIN_TL);
  sm_config_set_in_pins(&c, PIN_TH);
  sm_config_set_jmp_pin(&c, PIN_TH);
  sm_config_set_in_shift(&c, false, false, 32);
  sm_config_set_out_shift(&c, true, false, 32);
  sm_config_set_clkdiv(&c, 1.0f);

  for (uint p = PIN_D0; p <= PIN_TR; p++) pio_gpio_init(g_pio, p);
  gpio_disable_pulls(PIN_TH);
  gpio_disable_pulls(PIN_TR);

  pio_sm_init(g_pio, g_sm, g_pio_offset, &c);
  pio_sm_set_pins_with_mask(g_pio, g_sm, 1u << PIN_TL, 0x1Fu << PIN_D0);
  pio_sm_set_consecutive_pindirs(g_pio, g_sm, PIN_D0, 5, true);
  pio_sm_set_consecutive_pindirs(g_pio, g_sm, PIN_TH, 2, false);

  pio_sm_put(g_pio, g_sm, md_make_word(0, 0, 0));
  pio_sm_set_enabled(g_pio, g_sm, true);
  g_pio_inited = true;

  __dmb();
  g_target_mode = MODE_MOUSE;
}

static void initPadOutputPin(uint p) {
  gpio_init(p);
  gpio_set_dir(p, GPIO_OUT);
  gpio_put(p, 1);
  gpio_set_drive_strength(p, GPIO_DRIVE_STRENGTH_12MA);
  gpio_set_slew_rate(p, GPIO_SLEW_RATE_FAST);
}

static void startPad6Mode() {
  stopCurrentMode();

  for (uint p = PIN_D0; p <= PIN_D0 + 3; p++) initPadOutputPin(p);
  initPadOutputPin(PIN_TL);
  initPadOutputPin(PIN_TR);

  gpio_init(PIN_TH);
  gpio_set_dir(PIN_TH, GPIO_IN);
  gpio_disable_pulls(PIN_TH);

  PadState empty;
  updatePadTable(empty);

  __dmb();
  g_target_mode = MODE_PAD6;
}

static inline DeviceMode readSwitchMode() {
  return (gpio_get(PIN_MODE_SW) == SW_PAD6_LEVEL) ? MODE_PAD6 : MODE_MOUSE;
}

// =====================================================================
//  USB HID ゲームパッドパーサ
// =====================================================================
static uint32_t extractBitsU(const uint8_t* buf, uint16_t len, uint16_t bit_off, uint8_t bit_sz) {
  if (bit_sz == 0 || bit_sz > 32) return 0;
  if ((uint32_t)(bit_off + bit_sz) > (uint32_t)len * 8u) return 0;
  uint32_t val = 0;
  for (uint8_t i = 0; i < bit_sz; i++) {
    uint16_t b = bit_off + i;
    if (buf[b >> 3] & (1u << (b & 7))) val |= (1u << i);
  }
  return val;
}

static int32_t extractBits(const uint8_t* buf, uint16_t len, uint16_t bit_off, uint8_t bit_sz, bool is_signed) {
  uint32_t val = extractBitsU(buf, len, bit_off, bit_sz);
  if (is_signed && bit_sz > 0 && bit_sz < 32 && (val & (1u << (bit_sz - 1)))) {
    val |= (~0u << bit_sz);
  }
  return (int32_t)val;
}

static bool parseGamepadDescriptor(const uint8_t* desc, uint16_t desc_len, GamepadLayout& out) {
  if (!desc || desc_len == 0) return false;
  struct GlobalState {
    uint16_t usage_page = 0;
    int32_t logical_min = 0, logical_max = 0;
    uint16_t report_size = 0, report_count = 0;
    uint8_t report_id = 0;
  };
  GlobalState g, stack[4];
  int sp = 0;

  struct ReportOffset { uint8_t id; uint16_t bit_pos; } offsets[8] = {};
  int num_offsets = 0;
  auto getBitPos = [&](uint8_t rid) -> uint16_t& {
    for (int i = 0; i < num_offsets; i++) if (offsets[i].id == rid) return offsets[i].bit_pos;
    if (num_offsets < 8) { offsets[num_offsets] = { rid, 0 }; return offsets[num_offsets++].bit_pos; }
    return offsets[0].bit_pos;
  };

  uint32_t local_usages[32];
  int local_usage_cnt = 0;
  bool has_range = false, has_any_rid = false;
  uint32_t u_min = 0, u_max = 0;

  GamepadLayout cand = {};
  for (int b = 0; b < 16; b++) cand.btn_bit[b] = 0xFFFFu;
  bool has_axis_or_hat = false, has_btn = false;

  uint16_t idx = 0;
  while (idx < desc_len) {
    uint8_t b0 = desc[idx++];
    if (b0 == 0xFE) {
      if (idx >= desc_len) break;
      uint8_t dlen = desc[idx++];
      idx += 1 + dlen;
      continue;
    }
    uint8_t sc = b0 & 0x03, dlen = (sc == 3) ? 4 : sc;
    uint8_t type = (b0 >> 2) & 0x03, tag = (b0 >> 4) & 0x0F;
    if (idx + dlen > desc_len) break;

    uint32_t uval = 0;
    for (uint8_t i = 0; i < dlen; i++) uval |= ((uint32_t)desc[idx + i]) << (8 * i);
    int32_t sval = (int32_t)uval;
    if (dlen == 1 && (uval & 0x80u)) sval |= ~0xFF;
    else if (dlen == 2 && (uval & 0x8000u)) sval |= ~0xFFFF;
    idx += dlen;

    if (type == 1) {
      switch (tag) {
        case 0x0: g.usage_page = (uint16_t)uval; break;
        case 0x1: g.logical_min = sval; break;
        case 0x2: g.logical_max = sval; break;
        case 0x7: g.report_size = (uint16_t)uval; break;
        case 0x8: g.report_id = (uint8_t)uval; has_any_rid = true; break;
        case 0x9: g.report_count = (uint16_t)uval; break;
        case 0xA: if (sp < 4) stack[sp++] = g; break;
        case 0xB: if (sp > 0) g = stack[--sp]; break;
        default: break;
      }
    } else if (type == 2) {
      uint32_t full = (dlen == 4) ? uval : (((uint32_t)g.usage_page << 16) | (uval & 0xFFFFu));
      if (tag == 0x0) { if (local_usage_cnt < 32) local_usages[local_usage_cnt++] = full; }
      else if (tag == 0x1) { has_range = true; u_min = full; }
      else if (tag == 0x2) { u_max = full; }
    } else if (type == 0) {
      if (tag == 0x8) {
        uint16_t& bit_pos = getBitPos(g.report_id);
        bool is_data = !(uval & 0x01u), is_var = (uval & 0x02u) != 0, is_rel = (uval & 0x04u) != 0;
        if (is_data && is_var && !is_rel && g.report_size > 0) {
          for (uint16_t i = 0; i < g.report_count; i++) {
            uint32_t u = has_range ? (u_min + i > u_max ? u_max : u_min + i)
                                   : (i < (uint16_t)local_usage_cnt ? local_usages[i]
                                                                    : (local_usage_cnt > 0 ? local_usages[local_usage_cnt - 1] : 0));
            uint16_t up = (uint16_t)(u >> 16), uid = (uint16_t)(u & 0xFFFFu);
            uint16_t cur_bit = bit_pos + i * g.report_size;
            if (up == 0x09 && uid >= 1 && uid <= 16) {
              if (cand.btn_bit[uid - 1] == 0xFFFFu) {
                cand.btn_bit[uid - 1] = cur_bit; cand.report_id = g.report_id; has_btn = true;
              }
            } else if (up == 0x01) {
              if (uid == 0x39 && !cand.has_hat) {
                cand.has_hat = true; cand.hat_bit = cur_bit; cand.hat_size = (uint8_t)g.report_size;
                cand.hat_min = g.logical_min; cand.report_id = g.report_id; has_axis_or_hat = true;
              } else if (uid == 0x30 && !cand.has_x) {
                cand.has_x = true; cand.x_bit = cur_bit; cand.x_size = (uint8_t)g.report_size;
                cand.x_min = g.logical_min; cand.x_max = g.logical_max; cand.report_id = g.report_id; has_axis_or_hat = true;
              } else if (uid == 0x31 && !cand.has_y) {
                cand.has_y = true; cand.y_bit = cur_bit; cand.y_size = (uint8_t)g.report_size;
                cand.y_min = g.logical_min; cand.y_max = g.logical_max; cand.report_id = g.report_id; has_axis_or_hat = true;
              }
            }
          }
        }
        bit_pos += g.report_size * g.report_count;
      }
      local_usage_cnt = 0; has_range = false;
    }
  }

  if (has_axis_or_hat && has_btn) { cand.has_report_id = has_any_rid; out = cand; return true; }
  return false;
}

// =====================================================================
//  USB スロット & TinyUSB コールバック
// =====================================================================
static UnifiedSlot g_uslots[MD_MAX_DEV][CFG_TUH_HID];
#define uslot(d, i) (((d) >= MD_MAX_DEV || (i) >= CFG_TUH_HID) ? nullptr : &g_uslots[(d)][(i)])

static inline bool isHidBtnPressed(uint32_t mask, uint8_t n) {
  return (n >= 1 && n <= 16) ? ((mask & (1u << (n - 1))) != 0) : false;
}

static void refreshUsbConnectedFlags() {
  bool m = false, p = false;
  for (uint8_t d = 0; d < MD_MAX_DEV; d++) {
    for (uint8_t i = 0; i < CFG_TUH_HID; i++) {
      if (g_uslots[d][i].has_mouse) m = true;
      if (g_uslots[d][i].has_pad)   p = true;
    }
  }
  g_usb_mouse_ok = m;
  g_usb_pad_ok   = p;
}

void tuh_hid_mount_cb(uint8_t dev_addr, uint8_t idx, uint8_t const* desc, uint16_t len) {
  UnifiedSlot* u = uslot(dev_addr, idx);
  if (!u) return;
  memset(u, 0, sizeof(*u));

  const uint8_t proto = tuh_hid_interface_protocol(dev_addr, idx);

  if (proto == HID_ITF_PROTOCOL_MOUSE) {
    if (tuh_hid_get_protocol(dev_addr, idx) == HID_PROTOCOL_BOOT) {
      u->has_mouse = true;
      u->mouse.active = true;
      u->mouse.boot = true;
    } else if (hid_mouse_parse(desc, len, &u->mouse.layout)) {
      u->has_mouse = true;
      u->mouse.active = true;
    }
  } else if (proto == HID_ITF_PROTOCOL_NONE) {
    if (parseGamepadDescriptor(desc, len, u->pad)) {
      u->has_pad = true;
    } else if (hid_mouse_parse(desc, len, &u->mouse.layout)) {
      u->has_mouse = true;
      u->mouse.active = true;
    } else {
      // ディスクリプタ取得失敗時の GP2040(X1/Y1/X2) フォールバック
      u->has_pad = true;
      u->pad.has_report_id = false;
      for (int i = 0; i < 16; i++) u->pad.btn_bit[i] = i;
      u->pad.has_hat = true; u->pad.hat_bit = 16; u->pad.hat_size = 4; u->pad.hat_min = 0;
    }
  }

  refreshUsbConnectedFlags();
  if (u->has_mouse || u->has_pad) {
    tuh_hid_receive_report(dev_addr, idx);
  }
#if DEBUG_UART
  Serial1.printf("HID mount dev=%u idx=%u mouse=%d pad=%d\r\n", dev_addr, idx, u->has_mouse, u->has_pad);
#endif
}

void tuh_hid_umount_cb(uint8_t dev_addr, uint8_t idx) {
  UnifiedSlot* u = uslot(dev_addr, idx);
  if (!u) return;
  memset(u, 0, sizeof(*u));
  refreshUsbConnectedFlags();

  if (!g_usb_mouse_ok) {
    g_mouse_btn = 0;
    g_mouse_latch = 0;
  }
  if (!g_usb_pad_ok && g_target_mode == MODE_PAD6) {
    PadState empty;
    updatePadTable(empty);
  }
}

void tuh_hid_report_received_cb(uint8_t dev_addr, uint8_t idx, uint8_t const* report, uint16_t len) {
  UnifiedSlot* u = uslot(dev_addr, idx);
  if (u && len > 0) {
    if (g_target_mode == MODE_MOUSE && u->has_mouse) {
      int dx = 0, dy = 0;
      uint8_t btn = 0;
      const bool ok = u->mouse.boot ? hid_boot_mouse_decode(report, len, &dx, &dy, &btn)
                                    : hid_mouse_decode(&u->mouse.layout, report, len, &dx, &dy, &btn);
      if (ok) on_mouse_input(dx, dy, btn);
    } else if (g_target_mode == MODE_PAD6 && u->has_pad) {
      const GamepadLayout& p = u->pad;
      const uint8_t* payload = report;
      uint16_t plen = len;
      bool match = true;
      if (p.has_report_id) {
        if (report[0] != p.report_id) match = false;
        else { payload = report + 1; plen = len - 1; }
      }
      if (match && plen > 0) {
        PadState s;
        if (p.has_hat) {
          int32_t hat = extractBits(payload, plen, p.hat_bit, p.hat_size, p.hat_min < 0) - p.hat_min;
          if (hat >= 0 && hat <= 7) {
            if (hat == 7 || hat == 0 || hat == 1) s.up    = true;
            if (hat == 1 || hat == 2 || hat == 3) s.right = true;
            if (hat == 3 || hat == 4 || hat == 5) s.down  = true;
            if (hat == 5 || hat == 6 || hat == 7) s.left  = true;
          }
        }
        if (p.has_x && p.x_max > p.x_min) {
          int32_t xv = extractBits(payload, plen, p.x_bit, p.x_size, p.x_min < 0);
          int32_t mid = (p.x_min + p.x_max) / 2, thr = (p.x_max - p.x_min) / 4;
          if (xv < mid - thr) s.left  = true;
          if (xv > mid + thr) s.right = true;
        }
        if (p.has_y && p.y_max > p.y_min) {
          int32_t yv = extractBits(payload, plen, p.y_bit, p.y_size, p.y_min < 0);
          int32_t mid = (p.y_min + p.y_max) / 2, thr = (p.y_max - p.y_min) / 4;
          if (yv < mid - thr) s.up   = true;
          if (yv > mid + thr) s.down = true;
        }
        uint32_t bmask = 0;
        for (int i = 0; i < 16; i++) {
          if (p.btn_bit[i] != 0xFFFFu && extractBitsU(payload, plen, p.btn_bit[i], 1)) bmask |= (1u << i);
        }
        s.a     = isHidBtnPressed(bmask, BTN_A);
        s.b     = isHidBtnPressed(bmask, BTN_B);
        s.c     = isHidBtnPressed(bmask, BTN_C);
        s.x     = isHidBtnPressed(bmask, BTN_X);
        s.y     = isHidBtnPressed(bmask, BTN_Y);
        s.z     = isHidBtnPressed(bmask, BTN_Z);
        s.start = isHidBtnPressed(bmask, BTN_START);
        s.mode  = isHidBtnPressed(bmask, BTN_MODE);
        updatePadTable(s);
      }
    }
  }
  tuh_hid_receive_report(dev_addr, idx);
}

// =====================================================================
//  setup / loop (Core 0) & setup1 / loop1 (Core 1)
// =====================================================================
void setup() {
  pinMode(LED_BUILTIN, OUTPUT);
  digitalWrite(LED_BUILTIN, LOW);

  // モード切替スイッチ(GP9)の初期化と初期モード決定（起動直後から即座に待機）
  gpio_init(PIN_MODE_SW);
  gpio_set_dir(PIN_MODE_SW, GPIO_IN);
  gpio_pull_up(PIN_MODE_SW);
  delayMicroseconds(50);

  if (readSwitchMode() == MODE_PAD6) startPad6Mode();
  else startMouseMode();

  __dmb();
  g_core0_ready = true;

#if DEBUG_UART
  Serial1.setTX(0);
  Serial1.setRX(1);
  Serial1.begin(115200);
  Serial1.printf("start mode=%u\r\n", (uint)g_target_mode);
#endif
  USBHost.begin(0);
}

static void updateLedStatus() {
  if (g_target_mode == MODE_MOUSE) {
    if (g_frames) digitalWrite(LED_BUILTIN, HIGH);              // 点灯: MDとマウス通信中
    else if (g_usb_mouse_ok) digitalWrite(LED_BUILTIN, (millis() / 150) & 1); // 速い点滅: マウス接続済み(MD読込待ち)
    else digitalWrite(LED_BUILTIN, (millis() / 500) & 1);       // 遅い点滅: マウスモード待機中
  } else {
    if (g_usb_pad_ok) {
      digitalWrite(LED_BUILTIN, HIGH);                          // 点灯: 6Bパッド稼働中
    } else {
      // ダブル点滅: 6BパッドモードでUSB接続待ち
      uint32_t m = millis() % 1000;
      bool on = (m < 100) || (m >= 200 && m < 300);
      digitalWrite(LED_BUILTIN, on ? HIGH : LOW);
    }
  }
}

void loop() {
  USBHost.task();

  if (g_target_mode == MODE_MOUSE && g_pio_inited) {
    service_mouse_pio();
  }

  // スイッチ変化のデバウンス監視 (50ms安定で切り替え)
  static DeviceMode debounced_sw = g_target_mode;
  static DeviceMode last_raw_sw  = g_target_mode;
  static uint32_t sw_change_ms   = 0;
  const DeviceMode raw_sw = readSwitchMode();
  if (raw_sw != last_raw_sw) {
    last_raw_sw = raw_sw;
    sw_change_ms = millis();
  } else if (raw_sw != debounced_sw && (uint32_t)(millis() - sw_change_ms) >= 50) {
    debounced_sw = raw_sw;
    if (debounced_sw == MODE_PAD6) startPad6Mode();
    else startMouseMode();
  }

  updateLedStatus();
}

void setup1() {
  while (!g_core0_ready) tight_loop_contents();
  noInterrupts();
}

void loop1() {
  if (g_target_mode != MODE_PAD6) {
    g_running_mode = MODE_NONE;
    __dmb();
    while (g_target_mode != MODE_PAD6) {
      tight_loop_contents();
    }
  }

  uint32_t local_table[8];
  uint32_t local_seq = g_pad_seq;
  uint32_t idx = g_pad_active_idx;
  __dmb();
  for (int i = 0; i < 8; i++) local_table[i] = g_pad_tables[idx][i];

  uint32_t t1 = local_table[1];
  gpio_put_masked(PAD_OUT_MASK, local_table[0]);

  g_running_mode = MODE_PAD6;
  __dmb();

  while (g_target_mode == MODE_PAD6) {
    // 1. TH=1 アイドル専用 超高速待機ループ
    while (g_target_mode == MODE_PAD6) {
      if (!(gpio_get_all() & (1u << PIN_TH))) {
        gpio_put_masked(PAD_OUT_MASK, t1);
        break;
      }
      if (g_pad_seq != local_seq) {
        local_seq = g_pad_seq;
        const uint32_t aidx = g_pad_active_idx;
        __dmb();
        for (int i = 0; i < 8; i++) local_table[i] = g_pad_tables[aidx][i];
        t1 = local_table[1];
        gpio_put_masked(PAD_OUT_MASK, local_table[0]);
      }
    }
    if (g_target_mode != MODE_PAD6) break;

    // 2. アクティブ(1〜4サイクル)ループ
    uint8_t phase = 1;
    bool prev_th = false;
    uint32_t last_edge_us = time_us_32();

    while (g_target_mode == MODE_PAD6) {
      const bool th = (gpio_get_all() >> PIN_TH) & 1u;
      if (th != prev_th) {
        prev_th = th;
        last_edge_us = time_us_32();
        if (!th) {
          if ((phase & 1u) == 0u) {
            phase = (phase + 1u) & 7u;
            gpio_put_masked(PAD_OUT_MASK, local_table[phase]);
          }
        } else {
          phase = (phase + 1u) & 7u;
          gpio_put_masked(PAD_OUT_MASK, local_table[phase]);
          if (phase == 0) break;
        }
      } else if ((uint32_t)(time_us_32() - last_edge_us) >= 1500u) {
        if (th) {
          gpio_put_masked(PAD_OUT_MASK, local_table[0]);
          break;
        } else {
          if (g_pad_seq != local_seq) {
            local_seq = g_pad_seq;
            const uint32_t aidx = g_pad_active_idx;
            __dmb();
            for (int i = 0; i < 8; i++) local_table[i] = g_pad_tables[aidx][i];
            t1 = local_table[1];
            gpio_put_masked(PAD_OUT_MASK, t1);
          }
          phase = 1;
        }
      }
    }
  }

  g_running_mode = MODE_NONE;
  __dmb();
}