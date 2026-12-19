# USBstick2Genesis-Megadrive-RP2350-
# USB → Mega Drive Adapter (6-Button Pad / Trackball for *Marble Madness*)

A Raspberry Pi Pico 2 adapter for connecting USB controllers (such as arcade sticks) to a Mega Drive / Genesis.

* **Built without a switch**: Works directly as a **USB → Mega Drive (6-button pad) adapter**.
* **With a switch added**: Turning the switch ON enables a **dedicated mode for playing the Japanese version of *Marble Madness* with a USB trackball**.

---

## ⚠️ Notice & Disclaimer

* **The trackball (Sega Mouse) mode is built exclusively for: Japanese Mega Drive + Japanese Sega Mouse specification + Japanese Tengen version of *Marble Madness*.**
  * This is **not** a general-purpose "use any USB mouse as a Sega Mouse" adapter.
  * Compatibility with other mouse-supported games or overseas setups (such as the North American Genesis Mega Mouse or the EA Genesis version of *Marble Madness*) has not been tested, and due to specification differences, it **will likely not work**.
* **Do NOT connect the Pico 2 to a PC and the Mega Drive at the same time.**
  * Because the reverse-current protection diode is omitted and `VBUS` is wired directly, always disconnect the Mega Drive and OTG adapter before flashing firmware.
* Set your arcade stick / gamepad to a **USB HID-compatible mode (`PS3` / `Switch` / `PC (DInput)`, etc.)**. (`XInput` / Xbox mode is not supported.)
* Use at your own risk. The author assumes no responsibility for any damage or malfunction resulting from building or using this device.

---

## Required Parts

* **Raspberry Pi Pico 2** (RP2350)
* **1kΩ resistor × 1** (for `TH` / Pin 7)
* **Female DE-9 (D-sub 9-pin) connector**, or a Mega Drive controller cable / extension cable
* **USB Micro-B to USB-A female OTG adapter**
* **USB arcade stick / gamepad**, and (if using trackball mode) a **USB trackball** (e.g., Kensington)
* *(Optional)* **Alternate switch (toggle switch, etc.) × 1** (only needed if you also want to use the *Marble Madness* trackball mode)
* *(Optional)* `10μF` + `0.1μF` decoupling capacitors (not required if operation is stable without them; add between `VBUS` and `GND` only if instability occurs)

---

## Wiring

Wire the Mega Drive controller port (DE-9, Player 1 side) to the Pico 2 as follows.  
*(Always verify the **pin numbers** molded on the connector when wiring.)*

| MD Pin (DE-9) | Signal | Pico 2 GPIO | Pico 2 Physical Pin | Parts / Notes |
| :---: | :---: | :---: | :---: | :---: |
| 1 | D0 | GP2 | 4 | Direct |
| 2 | D1 | GP3 | 5 | Direct |
| 3 | D2 | GP4 | 6 | Direct |
| 4 | D3 | GP5 | 7 | Direct |
| 5 | +5V | VBUS | 40 | Direct |
| 6 | TL | GP6 | 9 | Direct |
| 7 | TH | GP7 | 10 | **1kΩ in series** (MD connector side) |
| 8 | GND | GND | 38 | Direct |
| 9 | TR | GP8 | 11 | Direct (to avoid response lag in 3-button games) |
| — | Mode Select | GP9 | 12 | Switch to GND |

* Connect USB devices (arcade stick / trackball) to the Pico 2's onboard Micro-B port via an OTG adapter.
* The switch uses the internal pull-up resistor, so no external resistor is needed.
* *Note:* If using a console or clone without built-in protection resistors on Pin 9, add a `100Ω–220Ω` resistor in series on `GP8`.

### Pre-Power Check
* On a female DE-9 connector, the pin numbering is mirrored between the mating face and the solder side. Always check continuity with a multimeter.
* Before powering on, always verify with a multimeter that **+5V (Pin 40) and GND (Pin 38) are not shorted**.

---

## File Structure

Place all of the following files in the same folder (`usbcon2md/`):

* `usbcon2md.ino` — Main sketch (integrated 6-button pad / Sega Mouse switch-selectable version)
* `md_mouse.pio` — PIO program source for Sega Mouse (31 instructions, includes `TL` tracking while `TH=1`)
* `md_mouse.pio.h` — Header generated from the above via `pioasm`
* `md_frame.h` — 1-frame Sega Mouse data encoding / decoding
* `hid_mouse.h` — USB HID mouse report parser
* `md_slot.h` — Type definitions for USB mouse state

---

## Flashing Instructions (Arduino IDE)

1. **Install the board package**
   * Open Boards Manager and install **`Raspberry Pi Pico/RP2040`** (Earle Philhower's `arduino-pico`).
   * **Recommended version: `6.3.0`** (version `6.4.0` produces a linker error when `TinyUSB Host` is selected).
2. **Install the library**
   * Open Library Manager and install **`Adafruit TinyUSB Library`**.
3. **Configure the `Tools` menu**
   * **Board**: `Raspberry Pi Pico 2`
   * **USB Stack**: `Adafruit TinyUSB Host (native)` *(required)*
   * **CPU Speed**: `150MHz`
4. **Upload**
   * With the MD cable and OTG adapter disconnected, hold down the **BOOTSEL** button while plugging the Pico 2 into your PC via USB, and upload `usbcon2md.ino`.

---

## Usage

### Mode Switching (`GP9` – `GND`)
* **No switch / OFF (`GP9` open)**: **6-Button Pad mode** (for USB arcade sticks / gamepads)
* **Switch ON (`GP9` connected to `GND`)**: **Trackball (Sega Mouse) mode** (for Japanese *Marble Madness*)

> *Note:* If the game does not re-detect the device after flipping the switch, press the **RESET** button on the Mega Drive.

### Onboard Pico 2 LED Indicators
* **6-Button Pad mode**
  * **Double blink (two short blinks + pause)**: Waiting for USB device
  * **Solid ON**: Arcade stick / gamepad recognized (active)
* **Trackball (Sega Mouse) mode**
  * **Slow blink (0.5 s interval)**: Waiting for USB trackball
  * **Fast blink (0.15 s interval)**: Trackball recognized (waiting for MD to read)
  * **Solid ON**: Actively communicating with the Mega Drive in mouse mode

---

## Button Mapping & Sensitivity Tuning

Edit the constants near the top of `usbcon2md.ino` and re-upload.

### Default 6-Button Pad (Arcade Stick) Mapping
Matched to actual measurements from GP2040 (PS3 / HID mode).

| Mega Drive | HID Button # | Arcade Stick Example |
| :---: | :---: | :--- |
| X / Y / Z | 1 / 4 / 6 | □ / △ / R1 (top row) |
| A / B / C | 2 / 3 / 8 | × / ○ / R2 (bottom row) |
| START | 10 | START |
| MODE | 9 | SELECT |

```cpp
#define BTN_X      1
#define BTN_Y      4
#define BTN_Z      6
#define BTN_A      2
#define BTN_B      3
#define BTN_C      8
#define BTN_START  10
#define BTN_MODE   9
```

### Trackball (Mouse) Tuning
```cpp
#define SPEED_NUM    1   // Sensitivity = SPEED_NUM / SPEED_DEN (e.g., 1 / 2 for half speed)
#define SPEED_DEN    1
#define INVERT_X     0   // Toggle 0 ↔ 1 if left/right is reversed
#define INVERT_Y     0   // Toggle 0 ↔ 1 if up/down is reversed
#define SWAP_BUTTONS 0   // Set to 1 to swap left and right clicks
```

---

## Technical Notes

* At startup, the actual Tengen version of *Marble Madness* pulls `TR=0` while in the idle state (`TH=1`) to check whether `TL=0` is returned. To support this, `md_mouse.pio` tracks `TR` on `TL` even while `TH=1`.
* Some 3-button-only games read the port very quickly after pulling `TH=0`. To prevent signal lag, the external `1kΩ` resistor on `GP8 (TR)` is omitted and wired directly (relying on the console's internal `330Ω` protection resistor).

# USB → メガドライブ変換アダプター（6Bパッド / マーブルマッドネス用トラックボール）

Raspberry Pi Pico 2 を使った、USB コントローラ（アケコン等）→ メガドライブ変換アダプターです。

* **スイッチなしで組み立てた場合**：そのまま **USB → メガドライブ（6Bパッド）変換アダプター** として使えます。
* **スイッチを追加した場合**：スイッチを ON にすると、**日本版『マーブルマッドネス』を USB トラックボールで遊ぶための専用モード** が使えます。

---

## ⚠️ 注意・免責事項

* **トラックボール（セガマウス）モードは、「日本版メガドライブ ＋ 日本版セガマウス仕様 ＋ 日本のテンゲン版『マーブルマッドネス』」専用です。**
  * 汎用の「USBマウスをセガマウス代わりに使えるアダプター」ではありません。
  * 他のセガマウス対応ソフトや海外環境（北米 Genesis の Mega Mouse、海外 EA 版『マーブルマッドネス』など）での動作は検証しておらず、仕様の違いにより**おそらく動きません**。
* **PC とメガドライブに同時接続しないでください。**
  * 逆流防止ダイオードを省略して `VBUS` に直結しているため、ファームウェア書き込み時は必ずメガドライブと OTG アダプタを外してください。
* アケコン／ゲームパッドは **USB HID 対応モード（`PS3` / `Switch` / `PC (DInput)` 等）** を使用してください（`XInput` / Xbox モードは非対応）。
* 本機の製作・使用による破損や不具合について責任は負いません。自己責任でご利用ください。

---

## 必要なもの

* **Raspberry Pi Pico 2**（RP2350）
* **1kΩ 抵抗 × 1本**（`TH` / 7番ピン用）
* **DE-9（D-sub 9ピン）メス コネクタ** または メガドライブ用コントローラケーブル／延長ケーブル
* **USB micro-B → USB-A メス OTG 変換アダプタ**
* **USB アケコン／ゲームパッド**、および（トラックボールモードを使う場合）**USB トラックボール**（Kensington 等）
* *(任意)* **オルタネートスイッチ（トグルスイッチ等）× 1個**（マーブルマッドネス用トラックボールモードも使う場合のみ）
* *(任意)* パスコン用 `10μF` + `0.1μF` コンデンサ（なしでも安定動作していれば不要。動作が不安定な場合のみ `VBUS`–`GND` 間に追加）

---

## 配線

メガドライブのコントローラポート（DE-9 / 1P側）と Pico 2 を以下のように配線します。  
（※ 線色は流用ケーブルの一例です。必ずコネクタに刻印された **ピン番号** を確認して配線してください。）

| MD ピン (DE-9) | 信号 | Pico 2 GPIO | Pico 2 物理ピン | 部品・備考 |
| :---: | :---: | :---: | :---: | :---: |
| 1 | D0 | GP2 | 4 | 直結 |
| 2 | D1 | GP3 | 5 | 直結 |
| 3 | D2 | GP4 | 6 | 直結 |
| 4 | D3 | GP5 | 7 | 直結 |
| 5 | +5V | VBUS | 40 | 直結 |
| 6 | TL | GP6 | 9 | 直結 |
| 7 | TH | GP7 | 10 | **1kΩ 直列**（MDコネクタ側） |
| 8 | GND | GND | 38 | 直結 |
| 9 | TR | GP8 | 11 | 直結（3Bゲームでの応答遅れ防止のため） |
| — | モード切替 | GP9 | 12 | GNDとの間にスイッチ |

* USB 機器（アケコン／トラックボール）は Pico 2 本体の micro-B 端子に OTG アダプタ経由で接続します。
* スイッチは **内部プルアップ** を使用するため、外付け抵抗は不要です。
* ※ 互換機など本体側の 9番ピンに保護抵抗がない環境で使う場合は、`GP8` に `100Ω〜220Ω` 程度を入れてください。

### 通電前のチェック
* DE-9 コネクタは差し込み面とハンダ付け面でピン番号の左右が反転します。必ずテスターで導通確認してください。
* 通電前に、**5V（40番）と GND（38番）がショートしていないこと** を必ず確認してください。

---

## ファイル構成

同じフォルダ（`usbcon2md/`）に以下のファイルをすべて置きます。

* `usbcon2md.ino` — メインスケッチ（6Bパッド / セガマウス スイッチ切替統合版）
* `md_mouse.pio` — セガマウス用 PIO プログラムのソース（`TH=1` 時の `TL` 追従対応・31命令）
* `md_mouse.pio.h` — 上記を `pioasm` で変換したヘッダ
* `md_frame.h` — セガマウス 1フレーム分のデータ生成／復号
* `hid_mouse.h` — USB HID マウスレポートの解析
* `md_slot.h` — USB マウス状態用の型定義

---

## 書き込み手順（Arduino IDE）

1. **ボードパッケージのインストール**
   * ボードマネージャで **`Raspberry Pi Pico/RP2040`**（Earle Philhower 版 `arduino-pico`）をインストールします。
   * **推奨バージョン: `6.3.0`**（`6.4.0` では `TinyUSB Host` 選択時にリンクエラーが発生します）
2. **ライブラリのインストール**
   * ライブラリマネージャで **`Adafruit TinyUSB Library`** をインストールします。
3. **「ツール」メニューの設定**
   * **ボード**: `Raspberry Pi Pico 2`
   * **USB Stack**: `Adafruit TinyUSB Host (native)`（**必須**）
   * **CPU Speed**: `150MHz`
4. **書き込み**
   * MD ケーブル・OTG アダプタを外した状態で、Pico 2 の **BOOTSEL ボタンを押しながら** PC に USB 接続し、`usbcon2md.ino` を書き込みます。

---

## 使い方

### モードの切り替え（`GP9` – `GND`）
* **スイッチなし ／ OFF（`GP9` 開放）**：**6Bパッドモード**（USB アケコン／ゲームパッド用）
* **スイッチ ON（`GP9` を `GND` に接続）**：**トラックボール（セガマウス）モード**（日本版『マーブルマッドネス』用）

> ※ モードを切り替えたあと、ゲーム側が機器を認識し直さない場合はメガドライブの **RESET** ボタンを押してください。

### Pico 2 基板上 LED の意味
* **6Bパッドモード**
  * **ダブル点滅（2回短く点滅＋休み）**：USB 機器の接続待ち
  * **点灯**：アケコン／ゲームパッド認識済み（稼働中）
* **トラックボール（セガマウス）モード**
  * **ゆっくり点滅（0.5秒間隔）**：USB トラックボール待ち
  * **速い点滅（0.15秒間隔）**：トラックボール認識済み（MD からの読み込み待ち）
  * **点灯**：メガドライブとマウス通信中

---

## ボタン割り当て・感度調整

`usbcon2md.ino` 先頭付近の定数を変更して再書き込みしてください。

### 6Bパッド（アケコン）の初期割り当て
GP2040（PS3 / HID モード）での実測値に合わせてあります。

| メガドライブ | HID ボタン番号 | アケコン例 |
| :---: | :---: | :--- |
| X / Y / Z | 1 / 4 / 6 | □ / △ / R1（上段） |
| A / B / C | 2 / 3 / 8 | × / ○ / R2（下段） |
| START | 10 | START |
| MODE | 9 | SELECT |

```cpp
#define BTN_X      1
#define BTN_Y      4
#define BTN_Z      6
#define BTN_A      2
#define BTN_B      3
#define BTN_C      8
#define BTN_START  10
#define BTN_MODE   9
```

### トラックボール（マウス）の調整
```cpp
#define SPEED_NUM    1   // 感度 = SPEED_NUM / SPEED_DEN（例: 半分にするなら 1 / 2）
#define SPEED_DEN    1
#define INVERT_X     0   // 左右が逆なら 0 ↔ 1
#define INVERT_Y     0   // 上下が逆なら 0 ↔ 1
#define SWAP_BUTTONS 0   // 1 にすると左右クリックを入れ替え
```

---

## 技術メモ

* 実機のテンゲン版『マーブルマッドネス』は、起動時に待機状態（`TH=1`）のまま `TR=0` を出して `TL=0` が返ってくるかを確認する挙動があるため、`md_mouse.pio` では `TH=1` 中も `TL` を `TR` に追従させています。
* 一部の 3B パッド専用ゲームでは、`TH=0` 後の読み取りが非常に早いため、`GP8 (TR)` の `1kΩ` 外付け抵抗を省略して直結にしています（本体側の `330Ω` 保護抵抗を前提としています）。

---

## ライセンス

MIT License で公開しています。詳細は [LICENSE](LICENSE) をご覧ください。
