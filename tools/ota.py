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


def check_bin(path, expected_project):
    if not os.path.isfile(path):
        raise RuntimeError(f"Файл не найден: {path}")
    with open(path, "rb") as f:
        data = f.read()
    if len(data) < 288:
        raise RuntimeError(f"Слишком короткий файл прошивки: {path} ({len(data)} Б)")
    if data[0] != 0xE9:
        raise RuntimeError(f"Неверный заголовок ESP-IDF (0x{data[0]:02x}) в {path}")
    app_magic = struct.unpack_from("<I", data, 32)[0]
    if app_magic != 0xABCD5432:
        raise RuntimeError(f"Нет заголовка esp_app_desc_t в {path}")
    ver = data[48:80].split(b"\x00", 1)[0].decode("ascii", "replace")
    proj = data[80:112].split(b"\x00", 1)[0].decode("ascii", "replace")
    if proj != expected_project:
        raise RuntimeError(f"Неверный проект в {path}: ожидалось '{expected_project}', получено '{proj}'")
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
    print(f"[{target}] Загрузка {bin_path} (ver={ver}, {len(data)} Б) на http://{host} ...")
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
        raise RuntimeError(f"Ошибка OTA {target} (HTTP {code}): {res.get('error', res)}")
    print(f"[{target}] Готово: {res}")


def main():
    p = argparse.ArgumentParser(description="WiFi OTA прошивка esposc (панель и синт)")
    p.add_argument("--host", default=DEFAULT_HOST, help=f"IP или хост панели (по умолчанию {DEFAULT_HOST})")
    sub = p.add_subparsers(dest="cmd", required=True)

    sub.add_parser("info", help="Показать состояние панели и WiFi")

    sp = sub.add_parser("panel", help="Прошить только панель")
    sp.add_argument("bin", nargs="?", default=DEFAULT_PANEL_BIN, help=f"Путь к прошивке ({DEFAULT_PANEL_BIN})")

    ss = sub.add_parser("synth", help="Прошить только синт через UART панели")
    ss.add_argument("bin", nargs="?", default=DEFAULT_SYNTH_BIN, help=f"Путь к прошивке ({DEFAULT_SYNTH_BIN})")

    sb = sub.add_parser("both", help="Прошить сначала синт, затем панель")
    sb.add_argument("--synth", default=DEFAULT_SYNTH_BIN, help=f"Прошивка синта ({DEFAULT_SYNTH_BIN})")
    sb.add_argument("--panel", default=DEFAULT_PANEL_BIN, help=f"Прошивка панели ({DEFAULT_PANEL_BIN})")

    sw = sub.add_parser("wifi", help="Задать домашний WiFi или режим AP")
    sw.add_argument("ssid", help="Имя сети WiFi (SSID)")
    sw.add_argument("password", help="Пароль WiFi (пустая строка для открытой сети)")
    sw.add_argument("--ap-only", action="store_true", help="Всегда поднимать точку доступа esposc-ota")
    sw.add_argument("--no-apply", action="store_true", help="Сохранить в NVS без немедленного перезапуска WiFi")

    sub.add_parser("reboot", help="Выйти из режима OTA и перезагрузить панель")

    args = p.parse_args()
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
            body = urllib.parse.urlencode(
                {
                    "ssid": args.ssid,
                    "pass": args.password,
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
            print(f"WiFi сохранён: {res}")
        elif args.cmd == "reboot":
            code, res = http_json(f"http://{args.host}/api/reboot", method="POST", body=b"", timeout=10)
            if code != 200 or not res.get("ok"):
                raise RuntimeError(f"HTTP {code}: {res}")
            print("Панель перезагружается в рабочий режим.")
    except Exception as e:
        print(f"Ошибка: {e}", file=sys.stderr)
        return 1
    return 0


if __name__ == "__main__":
    sys.exit(main())
