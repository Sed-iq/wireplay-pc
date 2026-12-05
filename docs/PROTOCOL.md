# Wireplay Wire Protocol — v1

This is the **authoritative** contract between the PC server (`pc/`, C++) and the
Android controller (`mobile/`, Flutter). Neither side may change it on its own: if
something has to change, update this file and `protocol-test-vectors.json`
together, and keep both implementations passing the vectors.

- All multi-byte integers are **little-endian**.
- Signed integers are two's complement.
- "Phone" = the Android app (client). "PC" = the desktop app (server).

---

## 1. Ports and transports

| Purpose | Transport | Default port | Direction |
|---|---|---|---|
| Control / handshake / rumble | TCP | **47820** | phone connects to PC |
| Realtime (input, ping, video) | UDP | **47821** | both ways, one socket per side |
| LAN discovery (optional) | UDP broadcast | **47822** | phone broadcasts, PC replies |

The phone uses **one** UDP socket (ephemeral local port) for everything realtime.
The PC learns the phone's UDP endpoint from the source address of the first valid
UDP packet carrying the phone's session id, and sends PONG and VIDEO packets back to
that endpoint. The PC must check that the source IP equals the IP of that
session's TCP peer.

---

## 2. Pairing: the QR code

The PC shows a QR code encoding a URI:

```
wireplay://connect?v=1&h=192.168.1.20,10.0.0.4&p=47820&u=47821&k=482913&n=DESKTOP-ABC
```

| Key | Meaning |
|---|---|
| `v` | protocol version (`1`) |
| `h` | comma-separated IPv4 candidates (LAN interfaces; skip loopback, link-local 169.254/16, and obvious virtual adapters such as docker/vbox/vmnet/veth where detectable; private ranges first) |
| `p` | TCP control port |
| `u` | UDP realtime port |
| `k` | 6-digit pairing PIN (decimal string, may start with 0). Generated randomly when the PC app starts; the PC UI can regenerate it. |
| `n` | PC display name, percent-encoded |

The phone tries the `h` candidates in order (or in parallel, first to connect
wins) with a ~1.5 s connect timeout each.

**Manual pairing** without the camera: the PC UI also shows the IP, the port and
the PIN in plain text. The phone has a manual entry form (host, port defaults to
47820, PIN).

### 2.1 Discovery (optional, SHOULD implement)

The phone sends a UDP broadcast datagram to `255.255.255.255:47822` (and the
subnet broadcast if known) containing the 12 ASCII bytes `WPDISCOVER/1`. The PC
replies by unicast to the sender with a UTF-8 JSON object:

```json
{"type":"server","proto":1,"name":"DESKTOP-ABC","tcp":47820,"udp":47821}
```

The phone lists the servers it found; the user taps one and types the PIN shown
on the PC.

---

## 3. Control channel (TCP)

### 3.1 Framing

Each message is: `u32 length` (LE, the byte count of the body, 1..65536), then
`length` bytes of a **UTF-8 JSON object**. Every object has a string field
`"type"`. Receivers ignore unknown fields and unknown `type`s (forward
compatibility). If a frame has length 0 or more than 65536, close the connection.

Set `TCP_NODELAY` on both ends.

### 3.2 Handshake

1. Phone connects and sends **`hello`**:
   ```json
   {"type":"hello","proto":1,"pin":"482913","device":"Pixel 8","client_id":"5b0e8a4e-...","app":"1.0.0","layout":"sony"}
   ```
   - `client_id`: random UUID generated once per app install and persisted. The
     PC uses it to give a reconnecting phone back its old player slot.
   - `layout`: `"sony"` or `"xbox"`, the phone's current visual style. It is a
     hint only: the PC may pick the matching virtual pad type by default.
2. PC replies with **`welcome`**:
   ```json
   {"type":"welcome","proto":1,"session":3735928559,"udp_port":47821,"server":"DESKTOP-ABC",
    "player":1,"pad":"ds4","screen":{"w":1920,"h":1080},"features":["video","mouse","rumble","motion"]}
   ```
   - `session`: random non-zero u32 for this connection. Every UDP packet in both
     directions carries it.
   - `player`: 1..4.
   - `pad`: the virtual controller type created on the PC: `"ds4"` (DualShock 4)
     or `"x360"` (Xbox 360).
   - `screen`: the pixel size of the display that video sync and absolute mouse
     map to.
   - `features`: what the PC currently **allows** (the PC user can switch these
     off): `"video"`, `"mouse"`, `"rumble"`, `"motion"`.

   On failure the PC sends **`reject`** and closes:
   `{"type":"reject","reason":"bad_pin"}`, where `reason` is one of `bad_pin`,
   `full` (all 4 slots used), `proto` (unsupported version), or `busy`.
3. The phone starts sending UDP `INPUT` packets right away (see §4). The virtual
   controller exists on the PC from `welcome` on.

### 3.3 Messages: phone → PC

| type | fields | meaning |
|---|---|---|
| `ping` | `t` (number, phone ms clock) | heartbeat; PC answers `pong` with the same `t` |
| `pong` | `t` | answer to a PC `ping` |
| `video_start` | `max_w`, `max_h`, `fps`, `quality` (1..100) | subscribe to video sync. The PC scales the captured screen to fit inside `max_w`×`max_h` keeping aspect ratio (never upscales) |
| `video_stop` | — | unsubscribe |
| `set_pad` | `pad`: `"ds4"`\|`"x360"` | ask the PC to recreate this player's virtual pad as another type. The PC answers `pad` |
| `bye` | — | clean disconnect |

### 3.4 Messages: PC → phone

| type | fields | meaning |
|---|---|---|
| `ping` / `pong` | `t` | heartbeat (either side may ping) |
| `rumble` | `l` (0..255 large/low-frequency motor), `s` (0..255 small/high-frequency motor) | force feedback from the game. Sent on change. While either value is non-zero the PC **resends it every 500 ms**. The phone stops vibrating if no `rumble` refresh arrives for 1000 ms (protects against a lost "stop") |
| `lightbar` | `r`,`g`,`b` (0..255) | DS4 lightbar colour set by the game (the phone may tint its UI) |
| `pad` | `pad` | current virtual pad type (after `set_pad` or a PC-side change) |
| `player` | `player` | player slot changed |
| `features` | `features` (array) | PC-side permissions changed |
| `video_info` | `active` (bool), plus when active: `codec` (`"mjpeg"`), `w`, `h`, `fps` | answer to `video_start`/`video_stop`, or the stream changed (resolution change, PC user turned video off) |
| `bye` | `reason`: `"server_shutdown"`\|`"kicked"` | the PC is closing the connection |

### 3.5 Liveness

Both sides send `ping` every **1 s**. If nothing arrives on the TCP connection
for **5 s**, treat it as dead: the PC destroys the virtual pad (after a 10 s
grace period, so a quick reconnect with the same `client_id` keeps the same pad
and slot); the phone shows "Disconnected" and offers to reconnect.

---

## 4. Realtime channel (UDP)

### 4.1 Common header (12 bytes)

| off | size | field | notes |
|---|---|---|---|
| 0 | 2 | magic | bytes `0x57 0x50` (ASCII "WP") |
| 2 | 1 | version | `1` |
| 3 | 1 | type | see below |
| 4 | 4 | session | u32 from `welcome` |
| 8 | 4 | seq | u32, incremented per packet by the sender, separately for each type |

Drop any datagram with a wrong magic, version, session, or length.

| type | name | direction | total size |
|---|---|---|---|
| `0x01` | INPUT | phone → PC | 66 bytes |
| `0x02` | PING | phone → PC | 20 bytes |
| `0x03` | PONG | PC → phone | 20 bytes |
| `0x10` | VIDEO | PC → phone | 32 + payload_len |

### 4.2 INPUT (0x01): the full controller state

Every INPUT packet carries the **complete** state, so a lost packet costs
nothing. The PC drops INPUT packets whose `seq` is not newer than the last one
it applied, comparing with wrap-around: `(int32_t)(seq - last) > 0`.

| off | size | type | field | notes |
|---|---|---|---|---|
| 12 | 4 | u32 | buttons | bitmask, table 4.3 |
| 16 | 2 | i16 | lx | left stick X, −32768..32767, **+ = right** |
| 18 | 2 | i16 | ly | left stick Y, **+ = down** |
| 20 | 2 | i16 | rx | right stick X |
| 22 | 2 | i16 | ry | right stick Y, + = down |
| 24 | 1 | u8 | l2 | left trigger analog 0..255 |
| 25 | 1 | u8 | r2 | right trigger analog 0..255 |
| 26 | 1 | u8 | flags | bit0 `MOTION_VALID`, bit1 `TOUCH0_ACTIVE`, bit2 `TOUCH1_ACTIVE`, bit3 `ABS_POINTER_ACTIVE`; bits 4–7 = 0 |
| 27 | 1 | u8 | mouse_buttons | bit0 left, bit1 right, bit2 middle |
| 28 | 2 | i16 | gyro_x | pitch rate, **1 LSB = 1/16 °/s** |
| 30 | 2 | i16 | gyro_y | yaw rate |
| 32 | 2 | i16 | gyro_z | roll rate |
| 34 | 2 | i16 | accel_x | **1 LSB = 1/4096 g** |
| 36 | 2 | i16 | accel_y | |
| 38 | 2 | i16 | accel_z | |
| 40 | 4 | i32 | mouse_dx_total | running **total** of relative mouse X since the session started (pixels). Wraps |
| 44 | 4 | i32 | mouse_dy_total | running total of relative mouse Y (+ = down) |
| 48 | 4 | i32 | wheel_total | running total of vertical scroll, in 1/120-notch units (+ = scroll up, i.e. away from the user, Windows `WHEEL_DELTA` convention) |
| 52 | 2 | u16 | abs_x | absolute pointer, 0..65535 across `welcome.screen` width |
| 54 | 2 | u16 | abs_y | 0..65535 across the height |
| 56 | 1 | u8 | touch0_id | DS4 touchpad finger 0 tracking id (0..127) |
| 57 | 1 | u8 | touch1_id | |
| 58 | 2 | u16 | touch0_x | DS4 touchpad coordinates, 0..1919 |
| 60 | 2 | u16 | touch0_y | 0..941 |
| 62 | 2 | u16 | touch1_x | |
| 64 | 2 | u16 | touch1_y | |

**Mouse deltas are totals, not deltas.** This makes them loss-tolerant: the PC
keeps the last applied totals per session and moves the mouse by
`(int32_t)(new_total - last_total)`. The first INPUT packet of a session only
sets the baseline and moves nothing. The same applies to `wheel_total`.

**Absolute pointer:** while `ABS_POINTER_ACTIVE` is set, the PC moves the cursor
to (`abs_x`,`abs_y`) mapped onto the streamed display. `mouse_buttons` are
applied in both relative and absolute modes, on change only.

**Stale input:** if the PC gets no INPUT for a session for **500 ms**, it resets
that virtual pad to neutral (all released, sticks centred, mouse buttons
released) so nothing stays stuck.

**Send rate:** the phone sends INPUT whenever the state changes, at most
**250 Hz** (no faster than one packet every 4 ms), and at least **every 33 ms**
(30 Hz keepalive) even when nothing changes.

#### Motion axis convention

Motion uses the **SDL gamepad sensor convention**, treating the phone's
**screen as the controller's top face** and the phone held in landscape like a
gamepad:

- **+X** points to the player's right (along the long edge of the landscape screen).
- **+Y** points out of the screen (the controller's "up", away from its face).
- **+Z** points toward the player (out of the bottom long edge of the landscape screen).
- gyro_x = rotation rate about X (pitch), gyro_y = about Y (yaw), gyro_z = about Z
  (roll), positive by the right-hand rule (counter-clockwise when looking from the
  axis's positive end toward the origin).
- The accelerometer includes gravity: a phone lying flat, screen up, reads
  about `accel_y = +4096` (+1 g).

The phone remaps Android sensor axes to this frame, taking into account which way
the device is rotated (landscape-left or landscape-right).

**Gyro aiming is done on the phone.** If the user picks "gyro → right stick" or
"gyro → mouse", the phone folds the gyro into `rx/ry` or into
`mouse_dx_total/mouse_dy_total` before sending. `MOTION_VALID` + the raw motion
fields are still sent whenever motion is on, so the PC can feed a DS4's motion
sensors.

### 4.3 Button bits

| bit | name | Sony label | Xbox label |
|---|---|---|---|
| 0 | SOUTH | Cross ✕ | A |
| 1 | EAST | Circle ○ | B |
| 2 | WEST | Square □ | X |
| 3 | NORTH | Triangle △ | Y |
| 4 | L1 | L1 | LB |
| 5 | R1 | R1 | RB |
| 6 | L2_DIGITAL | L2 | LT (digital) |
| 7 | R2_DIGITAL | R2 | RT (digital) |
| 8 | SELECT | Share / Create | Back / View |
| 9 | START | Options | Start / Menu |
| 10 | L3 | L3 | LS click |
| 11 | R3 | R3 | RS click |
| 12 | HOME | PS button | Guide |
| 13 | TOUCHPAD | touchpad click | (unused, PC may map to Back) |
| 14 | DPAD_UP | | |
| 15 | DPAD_DOWN | | |
| 16 | DPAD_LEFT | | |
| 17 | DPAD_RIGHT | | |
| 18–31 | reserved | must be 0 | |

The phone sets `L2_DIGITAL` / `R2_DIGITAL` whenever the matching analog trigger is
above 30 (or when a digital trigger button is pressed, in which case the analog
value is 255).

Remapping happens in **two places**: the phone's layout editor decides which bit
each on-screen control sets, and the PC has an optional per-player remap table
(physical bit → virtual bit) applied before the virtual device is updated.

### 4.4 PING (0x02) / PONG (0x03)

| off | size | field |
|---|---|---|
| 12 | 8 | u64 `t` phone timestamp in microseconds (phone's monotonic clock) |

The PC answers each PING right away with a PONG carrying the same `t` (and its own
`seq`). The phone sends a PING every 500 ms and shows the round-trip time as
"latency" (smoothed). This is the realtime latency measurement. TCP `ping` is
only for liveness.

### 4.5 VIDEO (0x10): video sync fragments

The PC captures the display, scales it, encodes each frame as a standalone
**JPEG** (`codec = 1`, MJPEG), and splits the JPEG into fragments.

| off | size | type | field |
|---|---|---|---|
| 12 | 4 | u32 | frame_id (increments per frame) |
| 16 | 4 | u32 | frame_size (total encoded bytes of the frame) |
| 20 | 2 | u16 | frag_index (0-based) |
| 22 | 2 | u16 | frag_count |
| 24 | 1 | u8 | codec: `1` = JPEG. `2` = H.264 Annex-B (reserved, not in v1) |
| 25 | 1 | u8 | flags: bit0 keyframe (always 1 for JPEG) |
| 26 | 2 | u16 | width (pixels of the encoded frame) |
| 28 | 2 | u16 | height |
| 30 | 2 | u16 | payload_len |
| 32 | n | bytes | payload |

- **MAX_FRAG_PAYLOAD = 1200.** Every fragment except the last carries exactly
  1200 bytes, so a fragment's byte offset is `frag_index * 1200`. The last one
  carries `frame_size - (frag_count-1)*1200`.
- The receiver puts frames back together by `frame_id`. A frame is ready when all
  `frag_count` fragments have arrived. Once a frame is shown, drop every frame
  with a lower id (wrap-aware). Throw away incomplete frames that are older than
  the newest complete frame, or older than 200 ms.
- The PC paces sends, spreading a frame's fragments over the frame interval or
  sending in small bursts, so the phone's receive buffer doesn't overflow. If
  encoding can't keep up, it drops frames rather than queueing them.
- Recommended presets (the phone picks): **Low** 640×360 @30 q60, **Balanced**
  960×540 @30 q65 (default), **High** 1280×720 @60 q70.

---

## 5. Behaviour summary

| Concern | Who owns it |
|---|---|
| Layout style (Sony/Xbox), on-screen positions, control → bit mapping | phone |
| Gyro mode (off / motion only / → right stick / → mouse), gyro sensitivity | phone |
| Mouse mode (off / trackpad-relative / touchscreen-absolute), mouse sensitivity | phone |
| Haptics for local button presses, rumble strength | phone |
| Video on/off + quality preset | phone requests, PC permits |
| Virtual pad type (ds4/x360) | PC (phone can request with `set_pad`) |
| Master permissions: allow video / mouse / rumble / motion | PC |
| Per-player remap table, which monitor to capture | PC |

## 6. Test vectors

`docs/protocol-test-vectors.json` holds exact hex encodings of sample packets.
**Both implementations must include unit tests that encode these structures and
match the bytes exactly, and decode the bytes back to the same fields.**
