"""Weather city for the keychain: look a name up, or check one typed by hand.

The firmware shows the city on a 128x64 OLED, so names are stored as printable
ASCII (at most 48 characters, no quotes or backslashes). The timezone is kept as
a fixed offset in minutes east of UTC; a phone sync can update it later.
"""
from datetime import datetime, timezone
import json
import unicodedata
import urllib.parse
import urllib.request

GEOCODING_URL = "https://geocoding-api.open-meteo.com/v1/search"
_SPECIAL = {"đ": "d", "Đ": "D", "ß": "ss", "æ": "ae", "Æ": "AE", "ø": "o", "Ø": "O",
            "ł": "l", "Ł": "L", "œ": "oe", "Œ": "OE", "þ": "th", "Þ": "Th"}


def ascii_name(name):
    """'Hồ Chí Minh' -> 'Ho Chi Minh'; drops anything the OLED cannot show."""
    text = "".join(_SPECIAL.get(c, c) for c in str(name))
    text = unicodedata.normalize("NFKD", text)
    text = "".join(c for c in text if 32 <= ord(c) <= 126 and c not in '"\\')
    return " ".join(text.split())[:48].strip()


def utc_offset_minutes(tz_name, when=None):
    """Current offset of an IANA timezone, e.g. 'Asia/Tokyo' -> 540."""
    from zoneinfo import ZoneInfo
    when = when or datetime.now(timezone.utc)
    return int(when.astimezone(ZoneInfo(tz_name)).utcoffset().total_seconds() // 60)


def validate(location):
    """Raise ValueError unless `location` is a usable {"city","lat","lon","utc_offset_minutes"}."""
    if not isinstance(location, dict):
        raise ValueError("location must be an object")
    city = location.get("city")
    if not isinstance(city, str) or not city or city != ascii_name(city):
        raise ValueError("location.city must be 1–48 plain ASCII characters, without quotes")
    for key, limit in (("lat", 90), ("lon", 180)):
        value = location.get(key)
        if isinstance(value, bool) or not isinstance(value, (int, float)) or not -limit <= value <= limit:
            raise ValueError("location.%s must be a number between -%d and %d" % (key, limit, limit))
    offset = location.get("utc_offset_minutes")
    if isinstance(offset, bool) or not isinstance(offset, int) or not -840 <= offset <= 840:
        raise ValueError("location.utc_offset_minutes must be a whole number between -840 and 840")
    return location


def location_id(location):
    """FNV-1a of the build-time default; the firmware resets a saved city when it changes."""
    text = "%s|%.4f|%.4f|%d" % (location["city"], location["lat"], location["lon"],
                                location["utc_offset_minutes"])
    value = 2166136261
    for byte in text.encode():
        value = ((value ^ byte) * 16777619) & 0xFFFFFFFF
    return value or 1


def search(name, count=5, opener=urllib.request.urlopen):
    """Open-Meteo geocoding (free, no key). Returns a list of candidate cities."""
    query = urllib.parse.urlencode({"name": name, "count": count, "language": "en",
                                    "format": "json"})
    with opener(GEOCODING_URL + "?" + query, timeout=15) as response:
        data = json.load(response)
    results = []
    for item in data.get("results") or []:
        city = ascii_name(item.get("name", ""))
        tz_name = item.get("timezone")
        if not city or not tz_name:
            continue
        where = ", ".join(ascii_name(part) for part in (item.get("admin1"), item.get("country"))
                          if part and ascii_name(part))
        results.append({"city": city, "where": where, "timezone": tz_name,
                        "lat": round(float(item["latitude"]), 4),
                        "lon": round(float(item["longitude"]), 4),
                        "utc_offset_minutes": utc_offset_minutes(tz_name)})
    return results


def zone_text(offset):
    """420 -> 'UTC+7', -210 -> 'UTC-3:30'."""
    sign = "+" if offset >= 0 else "-"
    hours, minutes = divmod(abs(offset), 60)
    return "UTC%s%d" % (sign, hours) + (":%02d" % minutes if minutes else "")


def describe(location):
    return "%s (%.4f, %.4f) %s" % (location["city"], location["lat"], location["lon"],
                                   zone_text(location["utc_offset_minutes"]))
