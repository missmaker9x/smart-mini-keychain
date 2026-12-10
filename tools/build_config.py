"""Generate a private header in .pio, shared by USB and Wi-Fi builds."""
import hashlib
import json
import sys
from pathlib import Path

Import("env")
sys.path.insert(0, str(Path(env.subst("$PROJECT_DIR")) / "tools"))
from keychain_config import load_config
from keychain_location import location_id

data = load_config()
target = Path(env.subst("$BUILD_DIR")) / "private"
target.mkdir(parents=True, exist_ok=True)
values = {
    "kWifiSsid": data["wifi"]["ssid"],
    "kWifiPassword": data["wifi"]["password"],
    "kOtaHostname": data["ota"]["hostname"],
    "kOtaPasswordHash": hashlib.md5(data["ota"]["password"].encode()).hexdigest(),
}
location = data["location"]
values["kCity"] = location["city"]
content = "#pragma once\n#include <stdint.h>\nnamespace provisioning {\n"
for key, value in values.items():
    # UTF-8 bytes as octal escapes avoid C++ escaping/encoding ambiguities.
    literal = '"' + "".join("\\%03o" % byte for byte in value.encode()) + '"'
    content += "constexpr char %s[] = %s;\n" % (key, literal)
# Default weather city, chosen with `keychain.py set-city` (see README).
content += "constexpr float kLatitude = %.4ff;\n" % location["lat"]
content += "constexpr float kLongitude = %.4ff;\n" % location["lon"]
content += "constexpr int16_t kUtcOffsetMinutes = %d;\n" % location["utc_offset_minutes"]
content += "constexpr uint32_t kLocationId = %uu;\n" % location_id(location)
content += "}\n"
header = target / "keychain_private.h"
if not header.exists() or header.read_text() != content:
    header.write_text(content)
header.chmod(0o600)
env.Append(CPPPATH=[str(target)])
