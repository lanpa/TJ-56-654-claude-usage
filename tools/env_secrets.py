# PlatformIO pre-build script: turns .env (gitignored) into a generated header
# $BUILD_DIR/generated/secrets_env.h. The values never become compiler flags,
# so they do not show up in build logs or compile_commands.json.
#
# .env format: KEY=value or KEY="value" (quotes are stripped; # starts a
# comment only outside quotes). Keys used: WIFI_SSID, WIFI_PASSWORD, OTA_PASSWORD.
# ENV_SECRETS_FILE=<path> overrides the .env location (used for testing).
import os
import re

Import("env")  # noqa: F821  (provided by PlatformIO/SCons)

KEYS = ("WIFI_SSID", "WIFI_PASSWORD", "OTA_PASSWORD")


def parse_env(path):
    vals = {}
    with open(path, encoding="utf-8") as f:
        for raw in f:
            line = raw.strip()
            if not line or line.startswith("#"):
                continue
            if line.startswith("export "):
                line = line[7:].lstrip()
            key, sep, val = line.partition("=")
            if not sep:
                continue
            key, val = key.strip(), val.strip()
            if len(val) >= 2 and val[0] == val[-1] and val[0] in "\"'":
                val = val[1:-1]
            else:
                val = re.split(r"\s+#", val, maxsplit=1)[0].rstrip()
            vals[key] = val
    return vals


def c_string(s):
    out = []
    for b in s.encode("utf-8"):
        ch = chr(b)
        if ch in '"\\?':  # '?' too: avoids trigraphs
            out.append("\\" + ch)
        elif 0x20 <= b < 0x7F:
            out.append(ch)
        else:
            out.append("\\%03o" % b)  # octal: never swallows following digits
    return '"' + "".join(out) + '"'


project_dir = env.subst("$PROJECT_DIR")  # noqa: F821
env_path = os.environ.get("ENV_SECRETS_FILE") or os.path.join(project_dir, ".env")
gen_dir = os.path.join(env.subst("$BUILD_DIR"), "generated")  # noqa: F821
header = os.path.join(gen_dir, "secrets_env.h")
os.makedirs(gen_dir, exist_ok=True)

lines = ["// Generated from .env by tools/env_secrets.py. Do not edit; do not commit.", "#pragma once"]
if os.path.exists(env_path):
    vals = parse_env(env_path)
    missing = [k for k in KEYS if not vals.get(k)]
    if missing:
        print("env_secrets: .env has no value for " + ", ".join(missing))
    for k in KEYS:
        if vals.get(k):
            lines.append("#define %s %s" % (k, c_string(vals[k])))
    print("env_secrets: using %s (%d of %d keys set)" % (env_path, len(KEYS) - len(missing), len(KEYS)))
else:
    print("env_secrets: no .env found; falling back to include/secrets.h")
content = "\n".join(lines) + "\n"

old = None
if os.path.exists(header):
    with open(header, encoding="utf-8") as f:
        old = f.read()
if old != content:  # rewrite only on change, so unchanged .env causes no rebuild
    with open(header, "w", encoding="utf-8") as f:
        f.write(content)

env.Append(CPPPATH=[gen_dir])  # noqa: F821
