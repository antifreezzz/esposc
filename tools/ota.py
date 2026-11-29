#!/usr/bin/env python3
"""Консольная утилита обновления прошивки esposc (панель и синт) по WiFi OTA."""

import argparse
import json
import os
import struct
import sys
import urllib.error
import urllib.parse
import urllib.request

DEFAULT_HOST = "192.168.4.1"
DEFAULT_PANEL_BIN = os.path.join("panel", "build", "esposc_panel.bin")
DEFAULT_SYNTH_BIN = os.path.join("build", "esposc.bin")

# Пределы образов по таблицам разделов: у синта берём меньший слот ota_0 (0xFE000),
# иначе образ, влезающий только в ota_1, сломает чередование ota_0/ota_1 при следующем OTA.
# У панели оба слота по 0x300000.
MAX_SYNTH_SIZE = 0xFE000
MAX_PANEL_SIZE = 0x300000
MAX_BIN_SIZE = {"esposc": MAX_SYNTH_SIZE, "esposc_panel": MAX_PANEL_SIZE}


def normalize_host(host):
    host = host.strip()
    for scheme in ("http://", "https://"):
        if host.startswith(scheme):
            host = host[len(scheme):]
            break
    return host.strip().rstrip("/")


def check_bin(path, expected_project):
    if not os.path.isfile(path):
        raise RuntimeError(f"Firmware file not found: {path}")
    with open(path, "rb") as f:
        data = f.read()
    if len(data) < 288:
        raise RuntimeError(f"Firmware file too short: {path} ({len(data)} bytes)")
    if data[0] != 0xE9:
        raise RuntimeError(f"Bad ESP-IDF image header (0x{data[0]:02x}) in {path}")
    app_magic = struct.unpack_from("<I", data, 32)[0]
    if app_magic != 0xABCD5432:
        raise RuntimeError(f"Missing esp_app_desc_t header in {path}")
    ver = data[48:80].split(b"\x00", 1)[0].decode("ascii", "replace")
    proj = data[80:112].split(b"\x00", 1)[0].decode("ascii", "replace")
    if proj != expected_project:
        raise RuntimeError(f"Wrong project in {path}: expected '{expected_project}', got '{proj}'")
    max_size = MAX_BIN_SIZE.get(expected_project)
    if max_size is not None and len(data) > max_size:
        raise RuntimeError(
            f"Firmware image too large for OTA slot: {path} ({len(data)} bytes, max {max_size} bytes)"
        )
    return data, ver


def http_json(url, method="GET", body=None, headers=None, timeout=15):
    req = urllib.request.Request(url, data=body, method=method, headers=headers or {})
    try:
        with urllib.request.urlopen(req, timeout=timeout) as resp:
            raw = resp.read().decode("utf-8", "replace")
            return resp.status, json.loads(raw) if raw else {}
    except urllib.error.HTTPError as e:
        raw = e.read().decode("utf-8", "replace")
        try:
            err = json.loads(raw)
        except Exception:
            err = {"ok": False, "error": raw or str(e)}
        return e.code, err


def flash_one(host, target, bin_path, expected_proj):
    data, ver = check_bin(bin_path, expected_proj)
    print(f"[{target}] Uploading {bin_path} (ver={ver}, {len(data)} bytes) to http://{host} ...")
    timeout = 120 if target == "synth" else 60
    code, res = http_json(
        f"http://{host}/ota/{target}",
        method="POST",
        body=data,
        headers={
            "Content-Type": "application/octet-stream",
            "Content-Length": str(len(data)),
        },
        timeout=timeout,
    )
    if code != 200 or not res.get("ok"):
        raise RuntimeError(f"OTA error for {target} (HTTP {code}): {res.get('error', res)}")
    print(f"[{target}] Done: {res}")


def main():
    p = argparse.ArgumentParser(description="WiFi OTA flashing for esposc (panel and synth)")
    p.add_argument("--host", default=DEFAULT_HOST, help=f"Panel IP or host (default {DEFAULT_HOST})")
    sub = p.add_subparsers(dest="cmd", required=True)

    sub.add_parser("info", help="Show panel and WiFi state")

    sp = sub.add_parser("panel", help="Flash the panel only")
    sp.add_argument("bin", nargs="?", default=DEFAULT_PANEL_BIN, help=f"Firmware path ({DEFAULT_PANEL_BIN})")

    ss = sub.add_parser("synth", help="Flash the synth only through the panel UART")
    ss.add_argument("bin", nargs="?", default=DEFAULT_SYNTH_BIN, help=f"Firmware path ({DEFAULT_SYNTH_BIN})")

    sb = sub.add_parser("both", help="Flash the synth first, then the panel")
    sb.add_argument("--synth", default=DEFAULT_SYNTH_BIN, help=f"Synth firmware path ({DEFAULT_SYNTH_BIN})")
    sb.add_argument("--panel", default=DEFAULT_PANEL_BIN, help=f"Panel firmware path ({DEFAULT_PANEL_BIN})")

    sw = sub.add_parser("wifi", help="Set home WiFi or AP mode")
    sw.add_argument("ssid", help="WiFi network name (SSID)")
    sw.add_argument("password", help="WiFi password (empty string for an open network)")
    sw.add_argument("--ap-only", action="store_true", help="Always run the esposc-ota access point")
    sw.add_argument("--no-apply", action="store_true", help="Save to NVS without restarting WiFi immediately")

    sub.add_parser("rollback", help="Roll back to the previous firmware after an unverified OTA")

    sub.add_parser("reboot", help="Reboot the panel (stays in AGENT if its flag is set)")

    sub.add_parser("agent-exit", help="Leave the agent bridge and reboot the panel to normal UI")
    sub.add_parser("agent-persist", help="Return to the agent bridge after the next panel reboot or USB flash")

    args = p.parse_args()
    args.host = normalize_host(args.host)
    try:
        if args.cmd == "info":
            code, res = http_json(f"http://{args.host}/api/info", timeout=10)
            if code != 200:
                raise RuntimeError(f"HTTP {code}: {res}")
            print(json.dumps(res, indent=2, ensure_ascii=False))
        elif args.cmd == "panel":
            flash_one(args.host, "panel", args.bin, "esposc_panel")
        elif args.cmd == "synth":
            flash_one(args.host, "synth", args.bin, "esposc")
        elif args.cmd == "both":
            flash_one(args.host, "synth", args.synth, "esposc")
            flash_one(args.host, "panel", args.panel, "esposc_panel")
        elif args.cmd == "wifi":
            # keep_pass=0: пустой пароль стирает сохранённый, иначе открытая сеть унаследует старый.
            body = urllib.parse.urlencode(
                {
                    "ssid": args.ssid,
                    "pass": args.password,
                    "keep_pass": "0",
                    "mode": "1" if args.ap_only else "0",
                    "apply": "0" if args.no_apply else "1",
                }
            ).encode("ascii")
            code, res = http_json(
                f"http://{args.host}/api/wifi",
                method="POST",
                body=body,
                headers={"Content-Type": "application/x-www-form-urlencoded"},
                timeout=10,
            )
            if code != 200 or not res.get("ok"):
                raise RuntimeError(f"HTTP {code}: {res}")
            print(f"WiFi saved: {res}")
        elif args.cmd == "rollback":
            code, res = http_json(f"http://{args.host}/api/rollback", method="POST", body=b"", timeout=10)
            if code != 200 or not res.get("ok"):
                raise RuntimeError(f"HTTP {code}: {res}")
            print(json.dumps(res, indent=2, ensure_ascii=False))
        elif args.cmd == "reboot":
            code, res = http_json(f"http://{args.host}/api/reboot", method="POST", body=b"", timeout=10)
            if code != 200 or not res.get("ok"):
                raise RuntimeError(f"HTTP {code}: {res}")
            print("Panel is rebooting into normal mode.")
        elif args.cmd == "agent-exit":
            code, res = http_json(f"http://{args.host}/api/agent/exit", method="POST", body=b"", timeout=10)
            if code != 200 or not res.get("ok"):
                raise RuntimeError(f"HTTP {code}: {res}")
            print("Panel is leaving the agent bridge and rebooting to normal UI.")
        elif args.cmd == "agent-persist":
            code, res = http_json(f"http://{args.host}/api/agent/persist", method="POST", body=b"", timeout=10)
            if code != 200 or not res.get("ok"):
                raise RuntimeError(f"HTTP {code}: {res}")
            print("Panel will boot into the agent bridge after the next panel reboot or USB flash.")
    except Exception as e:
        print(f"Error: {e}", file=sys.stderr)
        return 1
    return 0


if __name__ == "__main__":
    sys.exit(main())
