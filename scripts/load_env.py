"""Pre-build step: turns .env into a secrets.h header inside .pio/."""
import os
import re

Import("env")  # noqa: F821 (PlatformIO/SCons object)

project_dir = env.subst("$PROJECT_DIR")
env_path = os.path.join(project_dir, ".env")
out_dir = os.path.join(env.subst("$BUILD_DIR"), "generated")
out_path = os.path.join(out_dir, "secrets.h")

ESCAPES = {"n": "\n", "t": "\t", "\\": "\\", '"': '"'}


def fail(message):
    print("\n[.env] " + message + "\n")
    env.Exit(1)


def unquote(value, key, number):
    """Returns the value of KEY=... on the given line, without quotes."""
    if value[:1] not in ('"', "'"):
        return value  # taken literally, "#" included: passwords may contain it

    pattern = r'"((?:\\.|[^"\\])*)"(.*)' if value[0] == '"' else r"'([^']*)'(.*)"
    match = re.fullmatch(pattern, value)
    tail = match.group(2).strip() if match else ""
    if not match or (tail and not tail.startswith("#")):
        # Never print the value: it may be a password
        fail(
            "Line %d (%s): unterminated quote or text after the closing quote."
            % (number, key)
        )

    value = match.group(1)
    if pattern.startswith('"'):
        value = re.sub(
            r"\\(.)", lambda m: ESCAPES.get(m.group(1), m.group(0)), value
        )
    return value


def parse(path):
    values = {}
    with open(path, encoding="utf-8-sig") as f:
        for number, line in enumerate(f, 1):
            line = line.strip()
            if not line or line.startswith("#") or "=" not in line:
                continue
            key, value = (part.strip() for part in line.split("=", 1))
            values[key] = unquote(value, key, number)
    return values


def hex_id(values, key, default):
    raw = values.get(key)
    if not raw:
        return default
    try:
        number = int(raw, 16)  # accepts both "05AC" and "0x05AC"
    except ValueError:
        number = -1
    if not 0 <= number <= 0xFFFF:
        fail("%s must be a hex number from 0x0000 to 0xFFFF." % key)
    return number


def c_string(value):
    # Octal escapes only, so quotes and special characters need no handling
    return '"' + "".join("\\%03o" % b for b in value.encode("utf-8")) + '"'


if not os.path.exists(env_path):
    fail("File not found. Copy .env.example to .env and set TYPE_STRING.")

values = parse(env_path)
text = values.get("TYPE_STRING", "")
name = values.get("DEVICE_NAME") or "ESP32-C3 Keyboard"

# Apple IDs by default: macOS then skips the Keyboard Setup Assistant
vid = hex_id(values, "VID", 0x05AC)
pid = hex_id(values, "PID", 0x820A)

if not text:
    fail("TYPE_STRING is missing or empty.")
bad = sorted({c for c in text if not (" " <= c <= "~" or c in "\n\t")})
if bad:
    # Never print the characters: the string may be a password
    fail(
        "TYPE_STRING contains non-ASCII characters (%d distinct). "
        "Only Latin letters, digits, punctuation, \\n and \\t are supported." % len(bad)
    )
if len(name.encode("utf-8")) > 29:
    fail("DEVICE_NAME is longer than 29 bytes.")

header = "#pragma once\n#define TYPE_STRING %s\n#define DEVICE_NAME %s\n" % (
    c_string(text),
    c_string(name),
)
header += "#define BLE_VID 0x%04X\n#define BLE_PID 0x%04X\n" % (vid, pid)

os.makedirs(out_dir, exist_ok=True)
old = None
if os.path.exists(out_path):
    with open(out_path) as f:
        old = f.read()
if old != header:
    with open(out_path, "w") as f:
        f.write(header)

env.Append(CPPPATH=[out_dir])
