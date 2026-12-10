"""Private build/upload configuration; never print credential values."""
import json
import re
from pathlib import Path

import keychain_location

ROOT = Path(__file__).resolve().parent.parent


def load_config():
    path = ROOT / "device_secrets.json"
    if not path.is_file():
        raise ValueError("Run: python tools/keychain.py configure")
    data = json.loads(path.read_text())
    wifi, ota = data["wifi"], data["ota"]
    for value in (wifi["ssid"], wifi["password"], ota["hostname"], ota["password"]):
        if not isinstance(value, str) or "\0" in value:
            raise ValueError("Configuration must contain strings without NUL characters")
    if not 1 <= len(wifi["ssid"].encode()) <= 32:
        raise ValueError("Wi-Fi SSID must be 1–32 bytes")
    if len(wifi["password"].encode()) > 63:
        raise ValueError("Wi-Fi password must be at most 63 bytes")
    if not re.fullmatch(r"[a-z0-9](?:[a-z0-9-]{0,61}[a-z0-9])?", ota["hostname"]):
        raise ValueError("Invalid OTA hostname")
    if len(ota["password"]) < 16:
        raise ValueError("OTA password must be at least 16 characters")
    if "location" not in data:
        raise ValueError('No weather city set. Run: python tools/keychain.py set-city "<city name>"')
    keychain_location.validate(data["location"])
    return data
