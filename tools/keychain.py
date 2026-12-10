#!/usr/bin/env python3
"""Build and upload Smart Mini Keychain from macOS/Linux, without exposing passwords."""
import argparse
import getpass
import hashlib
import importlib.util
import json
import os
from pathlib import Path
import re
import secrets
import socket
import subprocess
import sys
import time
import urllib.error
import urllib.request

from keychain_config import ROOT, load_config
import keychain_location

ENV = "esp32c3_supermini"


def pio(*args, capture=False):
    return subprocess.run([sys.executable, "-m", "platformio", *args], cwd=ROOT,
                          check=True, text=True, capture_output=capture)


def packages_dir():
    # Honor PlatformIO core/package directory overrides, including on a Mac.
    from platformio.project.config import ProjectConfig
    return Path(ProjectConfig.get_instance(str(ROOT / "platformio.ini"))
                .get("platformio", "packages_dir"))


def check_firmware_fits():
    """Refuse to upload an image larger than its OTA slot (it would not boot)."""
    from platformio.project.config import ProjectConfig
    name = ProjectConfig.get_instance(str(ROOT / "platformio.ini")).get(
        "env:" + ENV, "board_build.partitions")
    table = ROOT / name
    if not table.is_file():
        table = packages_dir() / "framework-arduinoespressif32" / "tools" / "partitions" / name
    slot = None
    for line in table.read_text().splitlines():
        cols = [c.strip() for c in line.split("#")[0].split(",")]
        if len(cols) >= 5 and cols[1] == "app" and cols[2] in ("ota_0", "factory"):
            slot = int(cols[4], 0)
            break
    if slot is None:
        raise ValueError("No app partition found in " + name)
    size = (ROOT / ".pio" / "build" / ENV / "firmware.bin").stat().st_size
    if size > slot:
        raise ValueError("firmware.bin is %d bytes but the app slot in %s is %d bytes"
                         % (size, name, slot))
    print("Firmware %d of %d bytes (%d%% of the app slot in %s)"
          % (size, slot, size * 100 // slot, name), flush=True)


def load_tool(path):
    spec = importlib.util.spec_from_file_location("keychain_espota", path)
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    return module


def http_upload(ip, data):
    """POST firmware to /api/update; the code comes from the OLED, never argv."""
    firmware = (ROOT / ".pio" / "build" / ENV / "firmware.bin").read_bytes()
    code = os.environ.get("KEYCHAIN_PIN") or getpass.getpass("6-digit code on the OLED: ")
    code = code.strip()
    if not re.fullmatch(r"\d{6}", code):
        raise ValueError("The code must be 6 digits")
    pw_md5 = hashlib.md5(data["ota"]["password"].encode()).hexdigest()
    key = hashlib.sha256((pw_md5 + ":" + code).encode()).hexdigest()
    boundary = "----keychain" + secrets.token_hex(12)
    body = (("--%s\r\nContent-Disposition: form-data; name=\"firmware\"; "
             "filename=\"firmware.bin\"\r\nContent-Type: application/octet-stream\r\n\r\n")
            % boundary).encode() + firmware + ("\r\n--%s--\r\n" % boundary).encode()
    request = urllib.request.Request(
        "http://%s/api/update" % ip, data=body, method="POST",
        headers={"Content-Type": "multipart/form-data; boundary=" + boundary,
                 "X-Keychain-Pin": code, "X-Update-Key": key,
                 "X-Firmware-MD5": hashlib.md5(firmware).hexdigest()})
    print("HTTP upload of %d bytes to %s; keep device powered." % (len(firmware), ip), flush=True)
    try:
        with urllib.request.urlopen(request, timeout=180) as response:
            print("Device:", response.read().decode(errors="replace"))
    except urllib.error.HTTPError as error:
        print("Device refused (%d): %s" % (error.code, error.read().decode(errors="replace")),
              file=sys.stderr)
        return 1
    for _ in range(30):
        time.sleep(2)
        try:
            with urllib.request.urlopen("http://%s/api/status" % ip, timeout=3) as response:
                status = json.loads(response.read())
            print("Running firmware version:", status.get("version"))
            return 0
        except (OSError, ValueError):
            continue
    print("Uploaded, but the device did not answer after reboot yet.", file=sys.stderr)
    return 1


def choose_location(args, ask=input):
    """City from --lat/--lon (offline), or by name through Open-Meteo geocoding."""
    if args.lat is not None or args.lon is not None:
        if args.lat is None or args.lon is None or args.utc_offset is None or not args.city:
            raise ValueError("Offline entry needs a city name plus --lat, --lon and --utc-offset")
        return keychain_location.validate({
            "city": keychain_location.ascii_name(args.city), "lat": round(args.lat, 4),
            "lon": round(args.lon, 4), "utc_offset_minutes": args.utc_offset})
    name = args.city or ask("Weather city (e.g. Da Nang, Tokyo, Paris): ").strip()
    if not name:
        raise ValueError("A city name is required")
    try:
        found = keychain_location.search(name)
    except (OSError, ValueError) as error:
        raise ValueError("City lookup failed (%s). Check the internet connection, or enter "
                         "it by hand with --lat, --lon and --utc-offset." % error) from None
    if not found:
        raise ValueError("No city called %r. Try another spelling or a bigger nearby city." % name)
    for number, item in enumerate(found, 1):
        print("  %d. %s%s · %.4f, %.4f · %s %s" % (
            number, item["city"], ", " + item["where"] if item["where"] else "", item["lat"],
            item["lon"], item["timezone"], keychain_location.zone_text(item["utc_offset_minutes"])))
    pick = args.pick
    if pick is None:
        pick = 1 if len(found) == 1 else int(ask("Choose [1-%d, default 1]: " % len(found)).strip() or 1)
    if not 1 <= pick <= len(found):
        raise ValueError("Choose a number between 1 and %d" % len(found))
    item = found[pick - 1]
    if args.utc_offset is not None:
        item["utc_offset_minutes"] = args.utc_offset
    return keychain_location.validate({key: item[key] for key in
                                       ("city", "lat", "lon", "utc_offset_minutes")})


def write_private(path, data, create=False):
    """Write device_secrets.json readable by the owner only."""
    temp = path.with_name(path.name + ".tmp")
    flags = os.O_WRONLY | os.O_CREAT | os.O_TRUNC
    fd = os.open(path if create else temp, flags | (os.O_EXCL if create else 0), 0o600)
    with os.fdopen(fd, "w") as stream:
        json.dump(data, stream, ensure_ascii=False, indent=2)
        stream.write("\n")
    if not create:
        os.replace(temp, path)


def set_city(args):
    path = ROOT / "device_secrets.json"
    if not path.is_file():
        raise ValueError("Run: python tools/keychain.py configure")
    data = json.loads(path.read_text())
    data["location"] = choose_location(args)
    write_private(path, data)
    load_config()
    print("Weather city: " + keychain_location.describe(data["location"]))
    print("Upload the firmware again (usb / wifi / http) to use it.")


def configure(args):
    path = ROOT / "device_secrets.json"
    if path.exists():
        load_config()
        print("Private configuration already exists; edit device_secrets.json to change it.")
        print('To change the weather city: python tools/keychain.py set-city "<city name>"')
        return
    if args.wifi_from:
        source = json.loads(Path(args.wifi_from).expanduser().read_text())
        wifi = {name: source["wifi"][name] for name in ("ssid", "password")}
    else:
        wifi = {"ssid": input("Wi-Fi 2.4 GHz SSID: "),
                "password": getpass.getpass("Wi-Fi password: ")}
    data = {"wifi": wifi, "ota": {"hostname": "mini-keychain",
                                   "password": secrets.token_hex(24)}}
    data["location"] = choose_location(args)
    write_private(path, data, create=True)
    try:
        load_config()
    except (ValueError, KeyError):
        path.unlink()
        raise
    print("Saved private Wi-Fi settings and a unique OTA password (not displayed).")
    print("Weather city: " + keychain_location.describe(data["location"]))


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    commands = parser.add_subparsers(dest="command", required=True)
    config = commands.add_parser("configure", help="Create local private configuration once")
    config.add_argument("--wifi-from", help="Copy only Wi-Fi from an existing local secrets JSON")
    city = commands.add_parser("set-city", help="Choose the weather city built into the firmware")
    for parser_ in (config, city):
        parser_.add_argument("--pick", type=int, help="Take result N without asking")
        parser_.add_argument("--lat", type=float, help="Offline entry: latitude")
        parser_.add_argument("--lon", type=float, help="Offline entry: longitude")
        parser_.add_argument("--utc-offset", type=int, metavar="MINUTES",
                             help="Timezone in minutes east of UTC (e.g. 420 = UTC+7)")
    config.add_argument("--city", help="Weather city name (asked if left out)")
    city.add_argument("city", nargs="?", help="City name, e.g. \"Da Nang\" (asked if left out)")
    commands.add_parser("build")
    commands.add_parser("ports")
    usb = commands.add_parser("usb", help="Verify keychain MAC and upload over USB")
    usb.add_argument("--port", required=True, help="Explicit keychain serial port")
    wifi = commands.add_parser("wifi", help="Build and upload firmware using authenticated ArduinoOTA")
    wifi.add_argument("--host", help="IP or hostname; default is the configured .local hostname")
    wifi.add_argument("--bind", default="0.0.0.0", help="Local interface IP for callback TCP server")
    wifi.add_argument("--local-port", type=int, default=3233, help="Local TCP callback port")
    http = commands.add_parser(
        "http", help="Backup upload over HTTP (needs the 6-digit OLED code; not ArduinoOTA)")
    http.add_argument("--host", help="IP or hostname; default is the configured .local hostname")
    args = parser.parse_args()
    if args.command == "configure":
        configure(args)
        return 0
    if args.command == "set-city":
        set_city(args)
        return 0
    if args.command == "ports":
        pio("device", "list")
        return 0
    data = load_config()
    pio("run", "-e", ENV)
    if args.command == "build":
        return 0
    if args.command == "usb":
        tool = packages_dir() / "tool-esptoolpy" / "esptool.py"
        result = subprocess.run([sys.executable, str(tool), "--chip", "esp32c3",
                                 "--port", args.port, "read_mac"], cwd=ROOT,
                                check=True, capture_output=True, text=True)
        macs = re.findall(r"MAC:\s*([0-9a-f:]{17})", result.stdout, re.I)
        # Optional safety check: set "usb": {"expected_mac": "..."} in
        # device_secrets.json so a different board is never flashed by mistake.
        expected = (data.get("usb") or {}).get("expected_mac", "").lower()
        if not macs or (expected and any(mac.lower() != expected for mac in macs)):
            raise ValueError("USB board MAC does not match keychain " + (expected or "(none read)"))
        print("ESP32-C3 MAC " + macs[0].lower() + (" (verified)" if expected else ""), flush=True)
        check_firmware_fits()
        pio("run", "-e", ENV, "-t", "upload", "--upload-port", args.port)
        print("USB upload complete. Monitor serial at 115200 for Wi-Fi IP and OTA readiness.")
        return 0
    check_firmware_fits()
    host = args.host or data["ota"]["hostname"] + ".local"
    ip = socket.gethostbyname(host)
    if args.command == "http":
        return http_upload(ip, data)
    tool = packages_dir() / "framework-arduinoespressif32" / "tools" / "espota.py"
    # Run inside this process so the OTA password never appears in process arguments.
    espota = load_tool(tool)
    firmware = ROOT / ".pio" / "build" / ENV / "firmware.bin"
    print("Uploading to %s (%s); keep device powered." % (host, ip), flush=True)
    result = espota.main(["--ip", ip, "--host_ip", args.bind,
                          "--host_port", str(args.local_port), "--auth", data["ota"]["password"],
                          "--file", str(firmware)])
    if result == 0:
        print("Firmware transfer verified by device; reboot requested. Check /api/status for the new version.")
    return result


if __name__ == "__main__":
    try:
        sys.exit(main())
    except subprocess.CalledProcessError as error:
        # Tool output here is from USB identification only; contains no credentials.
        if error.stdout:
            print(error.stdout, file=sys.stderr)
        if error.stderr:
            print(error.stderr, file=sys.stderr)
        sys.exit(error.returncode)
    except (OSError, ValueError, KeyError, ImportError) as error:
        # JSON decoder errors can contain input fragments; keep config errors generic.
        if isinstance(error, (KeyError, json.JSONDecodeError)):
            print("Invalid device_secrets.json; check its structure against the example.", file=sys.stderr)
        else:
            print(str(error), file=sys.stderr)
        sys.exit(1)
