# Mini Key C3 0.5.0: Bluetooth, Wi-Fi and web protocol

> Controls since v0.4.4: GPIO7 short press is Previous, GPIO3 short press is Next. GPIO7 no
> longer sends a shutter report. Inside either game, GPIO7 hold >=2s exits; pairing/forget
> holds apply outside game pages only. Snake uses short 03/07 for steering only while playing.

The supported user flow is Safari on the same LAN for settings and manual sync, and iOS
Settings Bluetooth pairing for the HID camera button. Safari cannot access Web Bluetooth.
No iPhone application, server account or weather API key is needed. Since v0.5.0 the C3
also fetches time (NTP) and weather (Open-Meteo) over Wi-Fi by itself.

```mermaid
flowchart LR
  subgraph phone["iPhone"]
    safari["Safari<br/>same Wi-Fi LAN"]
    ios["iOS Settings<br/>Bluetooth"]
    cam["Camera app"]
  end
  client["Compatible BLE client<br/>(not Safari)"]
  meteo[("Open-Meteo<br/>HTTPS")]
  ntp[("NTP servers")]
  subgraph c3["ESP32-C3 SuperMini"]
    http["HTTP :80<br/>/ · /api/status · /api/time<br/>/api/weather · /api/settings"]
    hid["HID service 0x1812<br/>Consumer Control"]
    gatt["Custom GATT<br/>6d6b0001-…"]
    auto["Auto sync task<br/>every 15 min"]
    loop["Main loop<br/>validate · commit · OLED"]
    nvs[("NVS<br/>owner · city")]
  end
  safari -- "fetch weather" --> meteo
  safari -- "POST + X-Keychain-Pin" --> http
  ios -- "pair: 6-digit passkey" --> hid
  hid -- "E9 00 = Volume Up" --> cam
  client -- "TIME / WEATHER frames" --> gatt
  auto -- "HTTPS GET" --> meteo
  auto -- "SNTP" --> ntp
  http --> loop
  gatt -- "bounded queue" --> loop
  auto --> loop
  loop -.-> nvs
```

## Hardware and compatibility

ESP32-C3 SuperMini, flash 4 MB (BLE public address = Wi-Fi MAC + 2).
Arduino ESP32 2.0.17 / PlatformIO espressif32 6.12.0, NimBLE-Arduino **1.4.3** pinned.
OLED SSD1306 SDA4/SCL5 (I2C 400 kHz); TTP223 active-high6; original button3; active-low photo7.
GPIO10 remains input. The two OTA slots and provisioning mechanism are unchanged.
OTA start sends a HID release before blocking and suspends BLE writes/photo events.

## GATT services

The device advertises as **Mini Key C3** with appearance 0x03C0 (generic HID) and the
service UUIDs 0x1812 and `6d6b0001-…`. TX power is +9 dBm.

```mermaid
flowchart TB
  dev["Mini Key C3<br/>adv: 0x1812 + 6d6b0001<br/>appearance 0x03C0"]
  dev --> hid["HID 0x1812"]
  dev --> dis["Device Information 0x180A"]
  dev --> cus["Custom 6d6b0001-7b1e-4d31-9a7f-8e4ad0a4a101"]
  hid --> h1["0x2A4A HID Info<br/>11 01 00 02 · Read"]
  hid --> h2["0x2A4B Report Map<br/>Consumer, Report ID 1 · Read"]
  hid --> h3["0x2A4C Control Point<br/>Write NR · ENC"]
  hid --> h4["0x2A4E Protocol Mode<br/>01 · Read / Write NR"]
  hid --> h5["0x2A4D Input Report<br/>Read / Notify · ENC + AUTHEN"]
  h5 --> h6["0x2908 Report Reference<br/>01 01"]
  dis --> d1["0x2A29 Manufacturer"]
  dis --> d2["0x2A26 Firmware version"]
  dis --> d3["0x2A50 PnP ID<br/>303A:1001"]
  cus --> c1["6d6b0010 RX<br/>Write · ENC + AUTHEN"]
  cus --> c2["6d6b0011 STATUS<br/>Read / Notify · ENC + AUTHEN"]
```

## HID

Primary service 0x1812; HID info 0x2A4A = `11 01 00 02`.
Report map 0x2A4B defines Consumer Control, Report ID 1, one unsigned 16-bit array
usage 0..1023. Input Report 0x2A4D has Report Reference descriptor `01 01` (0x2908).
The GATT report payload excludes the report ID: `E9 00` is Volume Increment,
`00 00` is release. The firmware releases after 90 ms, cooldown 500 ms, with no
blocking delay. Disconnect clears stored report state and drops queued commands.
Only an authenticated subscribed owner link can receive notifications.
Device Information includes manufacturer, firmware version and PnP using the actual
Espressif USB vendor/product of this C3 (303A:1001); no fabricated battery level.

```mermaid
sequenceDiagram
  autonumber
  actor U as User
  participant K as Keychain (C3)
  participant P as iPhone Camera
  U->>K: Touch GPIO6 on the Bluetooth page
  alt not authenticated + subscribed
    K-->>U: OLED "PAIR PHONE FIRST"
  else within 500 ms cooldown, or key still down
    K-->>K: ignore
  else ready
    K->>P: Notify 0x2A4D = E9 00 (Volume Up)
    Note over P: shutter fires
    K-->>U: status sent_volume_up
    Note over K: +90 ms, non-blocking
    K->>P: Notify 0x2A4D = 00 00 (release)
  end
  Note over K,P: Disconnect or OTA start: release, drop queued frames
```

HID cannot identify the active iPhone application or confirm a photo saved.
The firmware never claims SAVED; it only reports `sent_volume_up`.

## Security and ownership

Bonding + MITM + Secure Connections requested, display-only 6-digit passkey.
Owner identity is stored in the dedicated `keychain_ble` NVS namespace, one bond.
Outside a pairing window, unrecognized peers are disconnected.

A pairing window lasts **5 minutes** and shows a fresh code on the OLED:

- **Boot window.** Opens at power-on. It accepts a first owner only and never
  replaces an existing one.
- **Button window.** GPIO7 >=3s release, the USB bench command `pair`, or the pair
  action on the Bluetooth page. Since v0.4.8 any phone that bonds in this window becomes
  the new owner, replacing the old one. The USB command prints the code only to local serial.

GPIO7 >=10s release opens a reset confirmation; a short press within 10s confirms. It
erases the owner and all bonds, then opens a new button window.
Codes are not included in HTTP status, URLs, deployment reports or browser storage.

```mermaid
stateDiagram-v2
  [*] --> BootWindow: power on
  BootWindow: Boot window (5 min)<br/>first owner only
  ButtonWindow: Button window (5 min)<br/>code on OLED, may replace owner
  Locked: Owner only<br/>other phones disconnected
  ForgetPrompt: PRESS RIGHT - FORGET<br/>10 s to confirm
  BootWindow --> Locked: window ends
  BootWindow --> Locked: new phone bonds (no owner yet)
  Locked --> ButtonWindow: GPIO7 hold 3 s+ or USB pair
  ButtonWindow --> Locked: phone bonds (new owner) or window ends
  Locked --> ForgetPrompt: GPIO7 hold 10 s+
  ForgetPrompt --> ButtonWindow: short press within 10 s, owner and bonds erased
  ForgetPrompt --> Locked: no press in 10 s
```

BLE writes are authenticated in the host callback, copied into a bounded FreeRTOS
queue and applied in the main loop. Connection handle plus connection generation
reject stale writes. All data mutation, OLED drawing and HTTP work are serialized
on the main loop; NimBLE callback state uses atomics/short locks.

## HTTP, port 80

GET `/` serves the embedded page; GET `/api/status` exposes firmware/connection
health. With a valid code it also exposes the current clock/weather snapshot and the
weather city with its coordinates.
POST `/api/time`: URL-encoded `utc` (seconds), `offset` (minutes east of UTC).
POST `/api/weather`: URL-encoded `temperature` (°C ×10), `humidity` (0–100),
`condition` (WMO 0–99), `observed`, `expires` (UTC seconds), `city` (ASCII 1–48).
POST `/api/settings`: URL-encoded `city` (ASCII 1–48), `lat`, `lon`, `offset`. Sets the
city for the automatic refresh, stores it in NVS and fetches the weather at once.

Authenticated requests use `X-Keychain-Pin` while a pairing window is open.
Host must be the device's current IP or configured `.local` name. If an Origin
is supplied, it must match that host. No CORS allow-origin or cross-site POST is
provided. Five bad codes cause a 30s lockout. HTTP is a LAN convenience interface,
not TLS. Existing ArduinoOTA authentication remains separate.

TIME: Unix range 2024-01-01..2100-01-01, offset −840..840. WEATHER requires valid
clock; temperature −1000..1000, humidity 0..100, WMO 0..99, observed not more than
5 min in the future, expiry in [observed, observed+3600]. Validation precedes an
atomic commit. Public API replies 200 only after applying; invalid data 400,
missing/expired PIN 401, host/origin mismatch 403, code lockout 429.

```mermaid
sequenceDiagram
  autonumber
  participant S as Safari (LAN)
  participant M as Open-Meteo
  participant K as Keychain :80
  S->>K: GET / (embedded page)
  S->>K: GET /api/status
  K-->>S: firmware + link health
  Note over K: User holds GPIO7 3 s, code shown on the OLED
  S->>K: POST /api/time utc, offset + X-Keychain-Pin
  K-->>S: 200 applied
  S->>M: fetch current weather (HTTPS)
  M-->>S: temperature, humidity, WMO
  S->>K: POST /api/weather, expires = observed + 1800
  alt Host or Origin mismatch
    K-->>S: 403
  else 5 bad codes
    K-->>S: 429 (30 s lockout)
  else missing or expired code
    K-->>S: 401
  else invalid values
    K-->>S: 400
  else ok
    K-->>S: 200 after atomic commit
  end
```

Browser fetches current Open-Meteo data over HTTPS; uses observed+1800 as TTL.
On network failure it may resend same-city cache preserving original timestamps.
UTC uses the phone system clock, anchored to `esp_timer_get_time`, and continues
without a network. Reboot invalidates time/cache; the BLE NVS namespace contains the
owner only, not a pretend restored wall clock.

## Automatic refresh over Wi-Fi (v0.5.0)

A background task gets the time by SNTP (`pool.ntp.org`, `time.google.com`,
`time.cloudflare.com`, re-sync every 6 h) and the weather from Open-Meteo over HTTPS
every 15 minutes, with certificate checks. After a failure it retries after 2, 4 and 8
minutes, then every 15. Results are committed on the main loop with the same validation
as the web API, so game and BLE timing are not affected.

The city and timezone live in the `keychain_auto` NVS namespace. The default comes from
`device_secrets.json` (`python tools/keychain.py set-city`, see the README). When firmware
built with a different default is uploaded, the saved city is replaced by the new default;
re-uploading with the same default keeps the city chosen on the web page.

## Optional custom GATT

Service `6d6b0001-7b1e-4d31-9a7f-8e4ad0a4a101` beside HID. RX replaces the first
UUID group with `6d6b0010` (Write/ENC/AUTHEN); STATUS uses `6d6b0011` (Read/Notify,
ENC/AUTHEN). This is for compatible clients, not Safari on iPhone.

Each frame is <=20 bytes: a 7-byte header, then <=13 payload bytes.

| Byte | Field | Notes |
|---|---|---|
| 0 | `version` | always `1` |
| 1 | `opcode` | `1` TIME, `2` WEATHER, `6` HELLO, `0x80` STATUS |
| 2–3 | `request` | u16 little-endian, same in every fragment |
| 4 | `index` | fragment number, from 0 |
| 5 | `count` | fragments in the message, 1–20 |
| 6 | `payload_length` | 0–13; every fragment except the last carries 13 |
| 7–19 | `payload` | message bytes |

A message is <=256 bytes in <=20 fragments, with strict ordering, the same
request/type/count in every fragment, and a 3s assembly timeout. Opcode TIME=1: UTC u64
LE + offset i16 LE (10 bytes). WEATHER=2: temperature i16, humidity u8, WMO u8, observed
u32, expires u32, ASCII city without NUL (13..60 bytes). HELLO=6: empty. STATUS opcode
0x80 uses the matching request and payload `[opcode, result]`, 0=OK, 1=invalid data.
Only the most recent request hash/result is cached for serialized retries; no unbounded
replay database.

```mermaid
flowchart TB
  w["RX write<br/>≤20 B"] --> a{"owner? encrypted?<br/>authenticated?"}
  a -- no --> x1["drop"]
  a -- yes --> q["FreeRTOS queue<br/>16 frames"]
  q -- full --> x2["disconnect"]
  q --> m{"same connection<br/>+ generation?"}
  m -- no --> x3["drop (stale)"]
  m -- yes --> d{"in order, same<br/>request/type/count,<br/>under 3 s, ≤256 B?"}
  d -- no --> x4["reset decoder<br/>STATUS [op, 1]"]
  d -- "last fragment" --> r{"same request as<br/>last one?"}
  r -- yes --> c["replay cached result"]
  r -- no --> v{"valid TIME / WEATHER?"}
  v -- yes --> ok["atomic commit<br/>STATUS [op, 0]"]
  v -- no --> bad["STATUS [op, 1]"]
```
