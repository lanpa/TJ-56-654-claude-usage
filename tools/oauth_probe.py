#!/usr/bin/env python3
"""One-off live probe of the Claude OAuth + usage endpoints (stdlib only).

  start  : make PKCE verifier/state, save them (mode 600), print the authorize URL
  finish : read "code#state" from the macOS clipboard, exchange it, fetch usage,
           refresh once, test the old refresh token, revoke, then test the dead one

Never prints or stores tokens, the auth code, or account identifiers.
"""
import argparse
import base64
import hashlib
import json
import os
import re
import subprocess
import sys
import time
import urllib.error
import urllib.parse
import urllib.request

CLIENT_ID = "9d1c250a-e61b-44d9-88ed-5944d1962f5e"
AUTHORIZE_URL = "https://claude.com/cai/oauth/authorize"
REDIRECT_URI = "https://platform.claude.com/oauth/code/callback"
TOKEN_URL = "https://platform.claude.com/v1/oauth/token"
USAGE_URL = "https://api.anthropic.com/api/oauth/usage"
BETA = "oauth-2025-04-20"
UA = "claude-usage-monitor/0.1 (esp8266)"

SCOPES = {
    "profile": "user:profile",
    "full": "user:profile user:inference user:sessions:claude_code user:mcp_servers",
}
SHOW_HEADERS = ("content-type", "content-length", "transfer-encoding", "content-encoding",
                "retry-after", "cache-control", "server")


def b64url(data: bytes) -> str:
    return base64.urlsafe_b64encode(data).rstrip(b"=").decode()


def http(method, url, body=None, headers=None):
    """Returns (status, headers_dict, body_bytes). Never raises on HTTP errors."""
    h = {"User-Agent": UA, "Accept": "application/json"}
    h.update(headers or {})
    data = None
    if body is not None:
        data = json.dumps(body).encode()
        h["Content-Type"] = "application/json"
    req = urllib.request.Request(url, data=data, headers=h, method=method)
    try:
        with urllib.request.urlopen(req, timeout=30) as r:
            return r.status, {k.lower(): v for k, v in r.headers.items()}, r.read()
    except urllib.error.HTTPError as e:
        return e.code, {k.lower(): v for k, v in e.headers.items()}, e.read()


def safe_error(body: bytes) -> str:
    """Short, token-free description of an error body."""
    try:
        j = json.loads(body)
        if isinstance(j, dict):
            err = j.get("error")
            if isinstance(err, dict):
                return f"{err.get('type')}: {str(err.get('message'))[:120]}"
            return f"{err}: {str(j.get('error_description', ''))[:120]}"
    except Exception:
        pass
    text = body[:160].decode("utf-8", "replace").replace("\n", " ")
    return f"(non-JSON, {len(body)} B) {text}"


def show_headers(h):
    return ", ".join(f"{k}={h[k]}" for k in SHOW_HEADERS if k in h) or "-"


def summarize_tokens(j, old_refresh=None):
    rt = j.get("refresh_token")
    lines = [
        f"    keys: {sorted(j.keys())}",
        f"    token_type={j.get('token_type')}  expires_in={j.get('expires_in')} s"
        f" (~{(j.get('expires_in') or 0) / 3600:.1f} h)  refresh_token_expires_in={j.get('refresh_token_expires_in')}",
        f"    scope granted: {j.get('scope')!r}",
        f"    access_token length={len(j.get('access_token') or '')}  "
        f"refresh_token present={'yes' if rt else 'NO'} length={len(rt or '')}",
    ]
    if old_refresh is not None:
        lines.append(f"    refresh token rotated: {'yes' if rt and rt != old_refresh else 'NO (same or missing)'}")
    if "account" in j or "organization" in j:
        lines.append("    (account/organization objects present: not shown)")
    return "\n".join(lines)


REDACT_KEY = re.compile(r"email|uuid|account|organization|org_id", re.I)
EMAIL = re.compile(r"[^@\s]+@[^@\s]+\.[a-z]{2,}", re.I)


def sanitize(o):
    if isinstance(o, dict):
        return {k: ("<redacted>" if REDACT_KEY.search(k) else sanitize(v)) for k, v in o.items()}
    if isinstance(o, list):
        return [sanitize(v) for v in o]
    if isinstance(o, str) and EMAIL.search(o):
        return "<redacted>"
    return o


def get_usage(access_token, label):
    st, h, body = http("GET", USAGE_URL, headers={
        "Authorization": f"Bearer {access_token}", "anthropic-beta": BETA,
        "Content-Type": "application/json"})
    print(f"[{label}] GET /api/oauth/usage -> {st}  ({len(body)} B)  {show_headers(h)}")
    if st != 200:
        print(f"    error: {safe_error(body)}")
        return None
    return json.loads(body)


def cmd_start(a):
    verifier = b64url(os.urandom(32))
    state = b64url(os.urandom(32))
    challenge = b64url(hashlib.sha256(verifier.encode()).digest())
    params = {
        "code": "true", "client_id": CLIENT_ID, "response_type": "code",
        "redirect_uri": REDIRECT_URI, "scope": SCOPES[a.scope],
        "code_challenge": challenge, "code_challenge_method": "S256", "state": state,
    }
    fd = os.open(a.state_file, os.O_WRONLY | os.O_CREAT | os.O_TRUNC, 0o600)
    with os.fdopen(fd, "w") as f:
        json.dump({"verifier": verifier, "state": state, "scope": SCOPES[a.scope],
                   "created": time.time()}, f)
    print(AUTHORIZE_URL + "?" + urllib.parse.urlencode(params))


def cmd_finish(a):
    with open(a.state_file) as f:
        saved = json.load(f)
    clip = subprocess.run(["pbpaste"], capture_output=True, text=True).stdout.strip()
    if "#" not in clip:
        sys.exit(f"Clipboard does not look like 'code#state' ({len(clip)} chars, no '#'). Nothing sent.")
    code, _, state = clip.partition("#")
    if state != saved["state"]:
        sys.exit("State in clipboard does not match this login attempt. Nothing sent.")
    subprocess.run(["pbcopy"], input="", text=True)  # clear the single-use code
    print(f"Clipboard OK: code length={len(code)}, state matches. Clipboard cleared.\n")

    # 1. code exchange
    st, h, body = http("POST", TOKEN_URL, {
        "grant_type": "authorization_code", "code": code, "state": state,
        "client_id": CLIENT_ID, "redirect_uri": REDIRECT_URI, "code_verifier": saved["verifier"]})
    print(f"[1] token exchange (scope requested {saved['scope']!r}) -> {st}  {show_headers(h)}")
    os.remove(a.state_file)
    if st != 200:
        sys.exit(f"    error: {safe_error(body)}")
    tok = json.loads(body)
    print(summarize_tokens(tok))
    access, refresh = tok["access_token"], tok.get("refresh_token")
    granted = tok.get("scope") or saved["scope"]
    try:
        # 2. usage with the first access token
        usage = get_usage(access, "2")
        if usage is not None:
            clean = sanitize(usage)
            print(json.dumps(clean, indent=2))
            if a.save_usage:
                with open(a.save_usage, "w") as f:
                    json.dump(clean, f, indent=2)
                    f.write("\n")
                print(f"    saved sanitized body to {a.save_usage}")
        if not refresh:
            print("No refresh token issued; skipping refresh tests.")
            return

        # 3. refresh (Claude Code sends scope too)
        st, h, body = http("POST", TOKEN_URL, {
            "grant_type": "refresh_token", "refresh_token": refresh,
            "client_id": CLIENT_ID, "scope": granted})
        print(f"[3] refresh -> {st}  {show_headers(h)}")
        if st != 200:
            print(f"    error: {safe_error(body)}")
            return
        tok2 = json.loads(body)
        print(summarize_tokens(tok2, old_refresh=refresh))
        old_refresh = refresh
        access = tok2["access_token"]
        refresh = tok2.get("refresh_token") or refresh

        # 4. usage with the refreshed access token
        get_usage(access, "4")

        # 5. reuse the pre-rotation refresh token (what happens if two devices share one)
        if refresh != old_refresh:
            st, h, body = http("POST", TOKEN_URL, {
                "grant_type": "refresh_token", "refresh_token": old_refresh,
                "client_id": CLIENT_ID, "scope": granted})
            print(f"[5] refresh with the OLD (rotated-out) refresh token -> {st}: {safe_error(body) if st != 200 else 'accepted!'}")
            if st == 200:
                newer = json.loads(body)
                access = newer["access_token"]
                refresh = newer.get("refresh_token") or refresh
    finally:
        if refresh:
            # 6. revoke, so this test login does not linger
            st, h, body = http("POST", TOKEN_URL + "/revoke", {
                "token": refresh, "token_type_hint": "refresh_token", "client_id": CLIENT_ID})
            print(f"[6] revoke refresh token -> {st}  request-id present={'request-id' in h}")
            # 7. what a dead refresh token looks like (firmware: -> "Login needed")
            st, h, body = http("POST", TOKEN_URL, {
                "grant_type": "refresh_token", "refresh_token": refresh,
                "client_id": CLIENT_ID, "scope": granted})
            print(f"[7] refresh with the revoked token -> {st}: {safe_error(body) if st != 200 else 'still works!'}")
            # 8. does revoking the refresh token also kill the access token?
            get_usage(access, "8 after revoke")


def main():
    p = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    p.add_argument("cmd", choices=["start", "finish"])
    p.add_argument("--state-file", required=True)
    p.add_argument("--scope", choices=sorted(SCOPES), default="profile")
    p.add_argument("--save-usage", help="write the sanitized usage JSON here")
    a = p.parse_args()
    cmd_start(a) if a.cmd == "start" else cmd_finish(a)


if __name__ == "__main__":
    main()
