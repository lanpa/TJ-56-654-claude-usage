# Claude Usage Monitor — ESP-01S + 0.96" OLED

Handoff spec for Claude Code. Build firmware for a repurposed "迷你天氣時鐘" (TJ-56-654) board so it shows the owner's Claude subscription usage: the **5-hour limit (with reset clock time)** and the **weekly limit**. Nothing else.

**Working rule:** confirm the plan with the user before writing code, and stop at each checkpoint (marked ✋) for approval.

---

## 1. Hardware (fixed, already verified)

| Item | Detail |
|---|---|
| MCU | ESP-01S (ESP8266, **1 MB flash**), in a 2×4 socket (U1) |
| Display | 0.96" monochrome OLED, 128×64, I²C. Assume SSD1306 at 0x3C, but **verify** with an I²C scan (it could be an SH1106) |
| I²C pins | **SDA = GPIO0**, **SCL = GPIO2** |
| Power | Board micro-USB → AMS1117 (U3) → 3V3. The board's USB is power-only (no USB-serial chip) |
| Header J1 | SDA · SCK · VDD (3V3) · GND |
| RX, TX, RST, EN | Not connected on the PCB |

**Boot constraints:** GPIO0 and GPIO2 must be high at boot; the OLED's I²C pull-ups handle this. Never drive them low during `setup()` before I²C is up.

**Dev wiring (CP2102 USB-UART):**
- The user solders wires to the U1 socket's RX and TX pads on the back of the board. TX is the pad opposite GND, RX the pad opposite 3V3.
- CP2102 TXD → ESP RX, CP2102 RXD → ESP TX, CP2102 GND → J1 GND.
- **Do not connect the CP2102's 3V3.** Power always comes from the board's USB.
- **Flash mode:** bridge J1 SDA (GPIO0) to J1 GND, power-cycle, then remove the bridge. There's no auto-reset circuit.
- Serial log runs at 115200 baud.

---

## 2. Behaviour

### Display (128×64, monochrome)
Normal screen:
- **5-hour block:** a large utilisation % (the most prominent element), a progress bar, and the reset time as a **clock time in Taipei time**, e.g. `resets 15:40`.
- **Weekly block:** utilisation % and a progress bar. **No weekly reset time** (the user says it's fixed).

Other screens:
- `Connecting Wi-Fi…` (show SSID)
- `Syncing time…`
- `Login needed`: show `http://<ip>/` so the user knows where to go
- **Stale:** when the last success is older than 3× the poll interval, show only `STALE` and a short reason (e.g. `rate limited`, `no Wi-Fi`). Do **not** show the old usage values. (Changed by the owner on 2026-12-17; the original spec kept the last values with a `! 14:05` marker.)
- `No active 5h window`: shown when `five_hour` is null. Weekly is still shown.

Edge cases to handle: 0%, 100%, values above 100 (clamp the bar, show the real number), a reset time that crosses midnight, and a three-digit `100%` that must still fit.

### Setup / status web page (`http://<esp-ip>/`, plain HTTP on the LAN)
- **Status:** current values, last successful fetch time, last error, access-token expiry, free heap, firmware version.
- **Poll interval:** adjustable, default **5 min**, allowed range **2–60 min**, saved to flash and applied without a reboot.
- **Display brightness:** a slider for the SSD1306 contrast (0–255, default 207, the U8g2 start value). It changes the display while dragging and is saved to flash on release. At low values the panel can go blank, so power-up (or the reset pin) always starts at 100% (255) as a safe fallback. Restarts after an OTA update or a crash keep the saved value. (Added by the owner on 2026-12-19; power-up fallback 2026-12-20.)
- **Refresh now** button.
- **Log in:** the manual OAuth flow (see §3).
- **Log out:** delete the stored tokens on the device.
- **Never show or log tokens** (not even partially) on the page or over serial.

### Wi-Fi
Hard-coded at build time from `.env` (gitignored; commit `.env.example`), turned into a generated header by `tools/env_secrets.py`. `include/secrets.h` (gitignored, with a committed `secrets.example.h`) still works as a fallback. (`.env` added by the owner on 2026-12-17.)

---

## 3. Claude login and usage API (unofficial, may break)

These endpoints are undocumented. They were taken from the Claude Code **2.1.351** binary on 2026-12-17:

| Constant | Value |
|---|---|
| OAuth client ID (Claude Code) | `9d1c250a-e61b-44d9-88ed-5944d1962f5e` |
| Authorize URL (claude.ai accounts) | `https://claude.com/cai/oauth/authorize` |
| Manual redirect URI (shows code to user) | `https://platform.claude.com/oauth/code/callback` |
| Token endpoint | `https://platform.claude.com/v1/oauth/token` |
| Usage endpoint | `GET https://api.anthropic.com/api/oauth/usage` |
| Usage headers | `Authorization: Bearer <access_token>`, `anthropic-beta: oauth-2025-04-20` |

**Task 0 (before writing the OAuth code):** confirm the exact authorize query parameters and the token-request body. The easiest way is to run a fresh `claude` login with a throwaway config dir (`CLAUDE_CONFIG_DIR=$(mktemp -d) claude`, then `/login`) and read the URL it prints. Cancel without completing the login. The expected shape, based on community clients (to be verified), is below.

- Authorize query: `code=true`, `client_id`, `response_type=code`, `redirect_uri`, `scope`, `code_challenge` (S256), `code_challenge_method=S256`, `state`.
- The callback page shows a string like `<code>#<state>`. The user pastes that whole string into the ESP page. Split it on `#` and check the state.
- Token exchange: `POST` JSON `{grant_type: "authorization_code", code, state, client_id, redirect_uri, code_verifier}`.
- Refresh: `POST` JSON `{grant_type: "refresh_token", refresh_token, client_id}`.

**Scopes:**
- Usage needs `user:profile`. Tokens from `claude setup-token` only have `user:inference` and get a 403, so they **cannot** be used.
- Try requesting **only `user:profile`** first (least privilege: a leaked token couldn't run inference). If the server rejects that, fall back to Claude Code's set: `user:profile user:inference user:sessions:claude_code user:mcp_servers`. Record which one worked.

**Usage response:** the fields to use are `five_hour.utilization` (a percentage, 0–100), `five_hour.resets_at` (ISO 8601) and `seven_day.utilization`. Parse with an ArduinoJson **filter** so only these fields are kept. Ignore everything else (`seven_day_opus`, `extra_usage`, etc.).

**Token lifecycle:**
- The access token lasts about 8 hours. The refresh token is long-lived and **rotates** on every refresh.
- Refresh when `expires_at − 5 min < now`, or on a 401 from the usage endpoint (refresh once, then retry once).
- Save the new pair **atomically**: write `tokens.tmp`, then rename it over `tokens.json` on LittleFS.
- If the refresh returns 400 or 401 (the refresh token is dead), go to the `Login needed` state.
- The device has **its own login session**. It must never share a refresh token with the user's PC, or the two will invalidate each other.

**Rate limits:**
- On 429, honour `retry-after`. If it's missing or 0, back off (double the wait each time, capped at 30 min) and keep showing the last values with the stale marker.
- Never poll faster than the configured interval.

---

## 4. Constraints and memory budget

- About 40–45 KB of free heap is available after Wi-Fi starts. One BearSSL connection needs about 22–25 KB (16 KB receive buffer). **Only one TLS connection at a time.** Close it before serving web requests or opening another.
- Call `probeMaxFragmentLength` once per host. If it's supported, use 512 B/1 KB buffers.
- **TLS:** validate certificates with pinned root CAs (`BearSSL::X509List`). This needs NTP time first. Don't ship `setInsecure()`. If the CA set is a problem during development, put `setInsecure()` behind a clearly named debug flag.
- **Flash layout:** 1 MB with a small LittleFS (64 KB) for `config.json` and `tokens.json`. The target firmware size is under 470 KB, so OTA stays possible. Report the actual size. If OTA doesn't fit, drop it and say so (USB flashing via the CP2102 is acceptable).
- **Fonts:** pick a small set of U8g2 fonts. Fonts are the main flash cost.
- **Time:** NTP (`pool.ntp.org`), timezone `CST-8` (Taipei, no daylight saving time).
- Log free heap at each state transition over serial.

---

## 5. Suggested project structure (PlatformIO, Arduino framework)

```
platformio.ini            board = esp01_1m, 1M flash with 64K LittleFS
include/secrets.example.h
src/main.cpp              state machine, scheduling
src/ui.{h,c}              PURE drawing: draw_screen(u8g2_t*, const UiState*). U8g2 C API only, no Arduino deps
src/oauth.{h,cpp}         PKCE, code exchange, refresh, token storage
src/usage.{h,cpp}         fetch + filtered JSON parse
src/web.{h,cpp}           status/config/login pages (keep HTML small, in PROGMEM)
src/store.{h,cpp}         LittleFS config + atomic token writes
host/                     host-side renderer (see §6)
```

Keep `ui.c` independent of the hardware, so the same code compiles for the ESP and for the PC.

---

## 6. Verification loop

1. **Host render** ✋
   - Build `ui.c` with the U8g2 C sources on the PC, using a no-op communication callback.
   - For each test state, render into the frame buffer, dump it with `u8g2_WriteBufferPBM`, and convert to a PNG scaled ×4.
   - States to render: normal (0 / 42 / 99 / 100 / 117 %), reset after midnight, no 5h window, stale, login needed, connecting, syncing.
   - **Look at every PNG yourself**, then show them to the user for approval before writing any firmware.
2. **Logic tests (host):** PKCE generation (check against the RFC 7636 test vector), `code#state` splitting, the usage JSON filter against sample responses (including nulls and missing fields), ISO 8601 → Taipei `HH:MM`, and the token-expiry decision.
3. **Hardware bring-up** ✋: run an I²C scan sketch and a "hello" screen. The user sends **one phone photo** of the display. This confirms the controller, orientation and offset. If the image is shifted or full of noise, switch to the SH1106 constructor.
4. **On-device:** complete the login via the web page, then check that the values match Claude Code's `/usage` panel on the user's PC.
5. **Resilience:**
   - Reboot: tokens survive.
   - Router off then on: the device recovers.
   - Expired access token: an automatic refresh happens (to test, set a fake old `expires_at` in a debug build).
   - Dead refresh token: the screen shows `Login needed`.
   - 429: the device backs off.

## 7. Acceptance

- Runs unattended for 48 hours with no reboots and no heap decline, according to the serial heap log.
- Displayed values match `/usage` within one poll interval.
- Changing the poll interval on the web page takes effect without a reboot and survives power-cycling.
- Re-login works entirely from a phone browser.
- No token appears on the screen, the web page or in serial output.

## 8. Known issues

- **Other websites can control the device (not fixed).** The POST routes `/logout`, `/refresh`, `/interval` and `/brightness` don't check where a request comes from. A malicious page opened on the same LAN could, for example, submit a form to `/logout`, which deletes the tokens and revokes the login. The attacker has to know or guess the device's address. Possible fix: answer 403 when the `Origin` header is present and isn't one of the device's own addresses. Compare it with a fixed list, not with `Host`, because DNS rebinding gets past that.
- **Anyone holding the device can read its secrets (accepted).** The tokens in LittleFS and the Wi-Fi and OTA passwords in the firmware are plain text, and the ESP8266 has no flash encryption, so a serial flash dump shows them all. Someone with the OTA password can do the same over Wi-Fi by installing their own firmware.
  - **Impact:** the token only has `user:profile`, so it gives access to usage and basic account details, not to chatting as the user (by scope, not tested). It lasts about 29 days, maybe longer if refreshing extends it. If a thief refreshes it, the device shows `Login needed`.
  - **Before giving the device away:** log out, check that the page says the login was revoked on the server, then run `esptool erase_flash`. Logging out doesn't remove the passwords.
  - **If it's stolen:** revoke its access from the Claude account and change the Wi-Fi password.
  - **Always:** use a long, random OTA password, and don't share `firmware.bin`, which contains both passwords.
- **Don't enable mDNS (`claude-usage.local`) as is.** It was tried on 0.3.1 and removed before release, for two reasons:
  - **It blocks later OTA updates.** mDNS adds about 22 KB. The gzip image grows to 402,917 bytes, but only 401,408 bytes stay free beside the running sketch. The first update installs, and the next one of that size fails for lack of space and needs serial flashing (from the image sizes and the core's `Updater.cpp`, not tried on the device). Without mDNS the margin is 32 KB. Compressing with zopfli makes it fit, but with only 4 KB to spare.
  - **It may run out of memory during TLS.** While mDNS checks that its name is free (about 1 s after Wi-Fi connects), it stores every mDNS reply it receives. If a TLS call starts in that window, only about 6 KB of heap is left, and a failed allocation resets the device. Found by reading the library code, not reproduced on the device.
