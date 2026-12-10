"""Host-side checks: configuration validation and wrong-board upload prevention."""
import contextlib
import io
import json
from pathlib import Path
import subprocess
import sys
import tempfile
import unittest
from unittest.mock import patch

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "tools"))
import keychain
import keychain_config
import keychain_location


class UploadToolsTest(unittest.TestCase):
    def setUp(self):
        self.temp = tempfile.TemporaryDirectory()
        self.root = Path(self.temp.name)
        self.config = {"wifi": {"ssid": "Test mạng", "password": 'test"\\password'},
                       "ota": {"hostname": "mini-keychain", "password": "x" * 48},
                       "usb": {"expected_mac": "aa:bb:cc:dd:ee:ff"},
                       "location": {"city": "Da Nang", "lat": 16.0678, "lon": 108.2208,
                                    "utc_offset_minutes": 420}}

    def tearDown(self):
        self.temp.cleanup()

    def load(self):
        (self.root / "device_secrets.json").write_text(json.dumps(self.config))
        with patch.object(keychain_config, "ROOT", self.root):
            return keychain_config.load_config()

    def test_unicode_and_escaped_wifi(self):
        self.assertEqual(self.load(), self.config)

    def test_invalid_hostname_and_short_ota_password(self):
        for field, value in (("hostname", "bad/host"), ("password", "short")):
            with self.subTest(field=field):
                original = self.config["ota"][field]
                self.config["ota"][field] = value
                with self.assertRaises(ValueError):
                    self.load()
                self.config["ota"][field] = original

    def test_ssid_byte_limit_and_nul(self):
        for value in ("é" * 17, "test\0name", ""):
            with self.subTest(value=value):
                self.config["wifi"]["ssid"] = value
                with self.assertRaises(ValueError):
                    self.load()

    def test_usb_rejects_wrong_or_missing_mac(self):
        for output in ("MAC: d0:cf:13:09:09:40\n", "No MAC found\n"):
            with self.subTest(output=output), \
                 patch.object(sys, "argv", ["keychain.py", "usb", "--port", "/dev/test"]), \
                 patch.object(keychain, "load_config", return_value=self.config), \
                 patch.object(keychain, "pio") as pio, \
                 patch.object(keychain, "packages_dir", return_value=self.root), \
                 patch.object(keychain.subprocess, "run", return_value=
                              subprocess.CompletedProcess([], 0, output, "")):
                with self.assertRaisesRegex(ValueError, "MAC does not match"):
                    keychain.main()
                # Only build was called. Upload is never called for another board.
                self.assertEqual(pio.call_args_list, [unittest.mock.call("run", "-e", keychain.ENV)])

    def test_wifi_failure_propagates_without_printing_password(self):
        class FakeEspota:
            def main(inner, args):
                self.assertIn(self.config["ota"]["password"], args)
                self.assertIn("192.0.2.1", args)
                self.assertNotIn("--debug", args)
                return 1
        output = io.StringIO()
        with patch.object(sys, "argv", ["keychain.py", "wifi", "--host", "test.local"]), \
             patch.object(keychain, "load_config", return_value=self.config), \
             patch.object(keychain, "pio"), \
             patch.object(keychain, "packages_dir", return_value=self.root), \
             patch.object(keychain.socket, "gethostbyname", return_value="192.0.2.1"), \
             patch.object(keychain, "load_tool", return_value=FakeEspota()), \
             patch.object(keychain, "check_firmware_fits"), \
             contextlib.redirect_stdout(output):
            self.assertEqual(keychain.main(), 1)
        self.assertNotIn(self.config["ota"]["password"], output.getvalue())
        self.assertNotIn("verified", output.getvalue())


    def test_firmware_larger_than_app_slot_is_refused(self):
        build = self.root / ".pio" / "build" / keychain.ENV
        build.mkdir(parents=True)
        (self.root / "platformio.ini").write_text(
            "[env:%s]\nboard_build.partitions = parts.csv\n" % keychain.ENV)
        (self.root / "parts.csv").write_text(
            "nvs, data, nvs, 0x9000, 0x5000,\napp0, app, ota_0, 0x10000, 0x1000,\n")
        with patch.object(keychain, "ROOT", self.root):
            (build / "firmware.bin").write_bytes(b"x" * 0x1000)
            keychain.check_firmware_fits()
            (build / "firmware.bin").write_bytes(b"x" * 0x1001)
            with self.assertRaisesRegex(ValueError, "app slot"):
                keychain.check_firmware_fits()


    def test_missing_or_bad_location_is_refused(self):
        location = self.config.pop("location")
        with self.assertRaisesRegex(ValueError, "set-city"):
            self.load()
        for key, value in (("city", "Hồ Chí Minh"), ("city", ""), ("lat", 91),
                           ("lon", "106"), ("utc_offset_minutes", 900)):
            with self.subTest(key=key, value=value):
                self.config["location"] = dict(location, **{key: value})
                with self.assertRaises(ValueError):
                    self.load()

    def test_city_names_become_oled_ascii(self):
        self.assertEqual(keychain_location.ascii_name("Hồ Chí Minh"), "Ho Chi Minh")
        self.assertEqual(keychain_location.ascii_name("Đà Nẵng"), "Da Nang")
        self.assertEqual(keychain_location.ascii_name('São "Paulo"\\'), "Sao Paulo")
        self.assertEqual(len(keychain_location.ascii_name("x" * 80)), 48)
        self.assertEqual(keychain_location.zone_text(-210), "UTC-3:30")

    def test_location_id_changes_with_the_city(self):
        first = keychain_location.location_id(self.config["location"])
        self.assertEqual(first, keychain_location.location_id(dict(self.config["location"])))
        self.assertNotEqual(first, keychain_location.location_id(
            dict(self.config["location"], city="Tokyo")))

    def test_search_parses_open_meteo_results(self):
        body = json.dumps({"results": [
            {"name": "Đà Nẵng", "admin1": "Da Nang", "country": "Vietnam",
             "latitude": 16.06778, "longitude": 108.22083, "timezone": "Asia/Ho_Chi_Minh"},
            {"name": "No timezone", "latitude": 1, "longitude": 2}]}).encode()
        opened = []
        def opener(url, timeout):
            opened.append(url)
            return io.BytesIO(body)
        found = keychain_location.search("đà nẵng", opener=opener)
        self.assertIn("name=%C4%91%C3%A0", opened[0])
        self.assertEqual(found, [{"city": "Da Nang", "where": "Da Nang, Vietnam",
                                  "timezone": "Asia/Ho_Chi_Minh", "lat": 16.0678,
                                  "lon": 108.2208, "utc_offset_minutes": 420}])

    def test_set_city_keeps_secrets_and_owner_only_file(self):
        path = self.root / "device_secrets.json"
        self.config.pop("location")
        path.write_text(json.dumps(self.config))
        found = [{"city": "Paris", "where": "Ile-de-France, France", "timezone": "Europe/Paris",
                  "lat": 48.8534, "lon": 2.3488, "utc_offset_minutes": 60},
                 {"city": "Paris", "where": "Texas, United States", "timezone": "America/Chicago",
                  "lat": 33.6609, "lon": -95.5555, "utc_offset_minutes": -360}]
        with patch.object(keychain, "ROOT", self.root), \
             patch.object(keychain_config, "ROOT", self.root), \
             patch.object(keychain_location, "search", return_value=found), \
             patch.object(sys, "argv", ["keychain.py", "set-city", "paris", "--pick", "2"]), \
             contextlib.redirect_stdout(io.StringIO()):
            self.assertEqual(keychain.main(), 0)
        saved = json.loads(path.read_text())
        self.assertEqual(saved["wifi"], self.config["wifi"])
        self.assertEqual(saved["location"], {"city": "Paris", "lat": 33.6609, "lon": -95.5555,
                                             "utc_offset_minutes": -360})
        self.assertEqual(path.stat().st_mode & 0o777, 0o600)

    def test_set_city_offline_needs_all_values(self):
        path = self.root / "device_secrets.json"
        path.write_text(json.dumps(self.config))
        with patch.object(keychain, "ROOT", self.root), \
             patch.object(keychain_config, "ROOT", self.root), \
             patch.object(sys, "argv", ["keychain.py", "set-city", "Home", "--lat", "10"]):
            with self.assertRaisesRegex(ValueError, "--utc-offset"):
                keychain.main()

if __name__ == "__main__":
    unittest.main()
