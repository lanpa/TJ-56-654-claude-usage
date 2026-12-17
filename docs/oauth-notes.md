# OAuth + usage API: confirmed details

Source: the JavaScript bundle embedded (as plain text) in the installed Claude Code
**2.1.322** binary (`~/.local/share/claude/versions/2.1.322`), read on 2026-12-17.
The spec quoted 2.1.351; every constant it lists matches 2.1.322.

## Constants

| Name in source | Value |
|---|---|
| `CLIENT_ID` | `9d1c250a-e61b-44d9-88ed-5944d1962f5e` |
| `CLAUDE_AI_AUTHORIZE_URL` | `https://claude.com/cai/oauth/authorize` |
| `MANUAL_REDIRECT_URL` | `https://platform.claude.com/oauth/code/callback` |
| `TOKEN_URL` | `https://platform.claude.com/v1/oauth/token` |
| revoke | `POST ${TOKEN_URL}/revoke` |
| `BASE_API_URL` | `https://api.anthropic.com` |
| beta header value | `oauth-2025-04-20` |

## Authorize URL (manual / paste-the-code flow)

Query parameters, in this order:

```
code=true
client_id=9d1c250a-e61b-44d9-88ed-5944d1962f5e
response_type=code
redirect_uri=https://platform.claude.com/oauth/code/callback
scope=<space-separated>
code_challenge=<base64url(SHA-256(verifier)), no padding>
code_challenge_method=S256
state=<random>
```

Optional extras Claude Code can add: `orgUUID`, `login_hint`, `login_method` (not needed).

Claude Code's default scope for a claude.ai login is
`org:create_api_key user:profile user:inference user:sessions:claude_code user:mcp_servers user:file_upload user:plugins`.
`claude setup-token` requests only `user:inference` (hence the 403 on usage).

## Token exchange

`POST TOKEN_URL`, `Content-Type: application/json`, 30 s timeout:

```json
{"grant_type": "authorization_code", "code": "...", "redirect_uri": "<MANUAL_REDIRECT_URL>",
 "client_id": "<CLIENT_ID>", "code_verifier": "...", "state": "..."}
```

- Optional `expires_in` (seconds) is accepted by the client code (setup-token uses it for 1-year tokens). Not used here.
- 401 = invalid/expired code. Non-200 = failure.

## Refresh

```json
{"grant_type": "refresh_token", "refresh_token": "...", "client_id": "<CLIENT_ID>", "scope": "<space-separated>"}
```

- **Differs from the spec:** Claude Code also sends `scope` (the scopes originally granted).
- Response fields used: `access_token`, `refresh_token`, `expires_in` (s), `scope`.
  If `refresh_token` is missing, Claude Code **keeps the old one** (rotation is not guaranteed).
- The response also carries `account.email_address` and `organization.uuid`. Filter these out; never store or log them.

## Revoke (useful for "Log out")

`POST ${TOKEN_URL}/revoke`, JSON `{"token": "<refresh_token>", "token_type_hint": "refresh_token", "client_id": "<CLIENT_ID>"}`

## Usage

`GET https://api.anthropic.com/api/oauth/usage` with
`Authorization: Bearer <access_token>`, `anthropic-beta: oauth-2025-04-20`, `Content-Type: application/json`.
Claude Code uses a 5 s timeout and its own `User-Agent: claude-cli/...`.

- Shape used: `five_hour.{utilization, resets_at}`, `seven_day.{utilization, resets_at}`. Either object may be `null`,
  and `utilization` itself may be `null`; Claude Code hides the row in both cases.
- `utilization` is a whole percent 0..100, above 100 when over the limit.
- **Display rule:** both the `/usage` panel and the text form use `Math.floor(utilization)`, so the device floors too.
- Claude Code treats **429 and 403** from this endpoint as rate limiting: it waits `retry-after`, or 5 min if absent, capped at 1 h.
- `rate_limits_available` is false when the `user:profile` scope is missing, which confirms that scope is required.

## Live results (2026-12-17, `tools/oauth_probe.py`, from the Mac)

| Check | Result |
|---|---|
| Authorize + exchange with `scope=user:profile` **only** | **Works.** Granted scope: `user:profile`. Use this (least privilege) |
| Custom `User-Agent: claude-usage-monitor/0.1 (esp8266)` | Accepted by Cloudflare on both hosts |
| Access token lifetime | `expires_in` = 28800 s (8 h). Token is 108 chars |
| Refresh token lifetime | `refresh_token_expires_in` ~ 2 520 025 s (**~29 days**), not unlimited. Refreshing 2 s later gave the same absolute expiry, so it is unclear whether rotation extends it. Watch this on the device |
| Refresh rotates the refresh token | **Yes**, every time. Also 108 chars |
| Re-using the rotated-out refresh token | `400 invalid_grant` "Refresh token not found or invalid". No grace period |
| Revoke (`/revoke`, refresh token) | `200`. It **also kills the access token**: usage then returns `401 authentication_error` "OAuth access token has been revoked." |
| Dead or revoked refresh token | `400 invalid_grant`, so the firmware goes to **Login needed** |
| Token response keys | `access_token, account, expires_in, organization, refresh_token, refresh_token_expires_in, scope, token_type, token_uuid` |
| Usage response | `200`, **2589 B**, `transfer-encoding: chunked`, no compression. Sample: `test/fixtures/usage_live_1.json` |

Usage body details:
- `five_hour.utilization` is a float already rounded by the server (`62.0`), next to `utilization_precise` (`61.9`).
  `floor(utilization)` = 62 is what `/usage` shows. Ignore `utilization_precise`.
- `resets_at` looks like `2026-12-17T07:50:00+00:00` (offset form, no fraction). Other fields use microseconds.
  The parser must accept `Z`, `+00:00` and optional fractional seconds.
- The body has ~30 other top-level keys (`limits`, `spend`, `seven_day_breakdown`, many null placeholders),
  so the ArduinoJson filter matters.

Firmware consequences:
- Rotation with no grace period means the new token pair must be saved **immediately** after a 200 refresh,
  before anything else. A response lost in transit after the server rotated also forces a re-login. Nothing
  on our side can prevent that.
- Chunked responses: use `HTTPClient::useHTTP10(true)` (no chunking) or de-chunk before parsing.
- Store `refresh_token_expires_in` as an absolute time and show "login expires in N days" on the web page.
- Log out = revoke, then delete the local tokens.
