"""esposc RP2040 lid bootloader + safe UART-OTA handler.

Runs app.run(uart, handle_cmd). If app.py is missing or raises an error,
stays alive in a safe UART-OTA loop so ESP32-S3 can always push a fixed app.py
over UART0 (GP0 TX / GP1 RX) without physical USB access.
"""
import binascii
import os
import time
from machine import Pin, UART, reset

BOOT_VER = "boot-1.0"
APP_FILE = "app.py"
TMP_FILE = "app.py.new"
OTA_TIMEOUT_MS = 10000


def _write_line(uart, text):
    uart.write(text + "\n")


def _remove_if_exists(path):
    try:
        os.remove(path)
    except OSError:
        pass


def _readline_timeout(uart, timeout_ms):
    buf = bytearray()
    deadline = time.ticks_add(time.ticks_ms(), timeout_ms)
    while time.ticks_diff(deadline, time.ticks_ms()) > 0:
        if uart.any():
            ch = uart.read(1)
            if not ch:
                continue
            if ch == b"\n":
                return buf.decode("utf-8", "ignore").strip()
            if ch != b"\r":
                buf.extend(ch)
                if len(buf) > 512:
                    return ""
        else:
            time.sleep_ms(1)
    return None


def _do_ota(uart, parts):
    if len(parts) != 3:
        _write_line(uart, "OTA_ERR BAD_HEADER")
        return
    try:
        expected_size = int(parts[1])
        expected_crc = int(parts[2], 16) & 0xFFFFFFFF
    except ValueError:
        _write_line(uart, "OTA_ERR BAD_ARGS")
        return

    if expected_size <= 0 or expected_size > 131072:
        _write_line(uart, "OTA_ERR BAD_SIZE")
        return

    _remove_if_exists(TMP_FILE)
    written = 0
    crc = 0
    try:
        f = open(TMP_FILE, "wb")
    except OSError:
        _write_line(uart, "OTA_ERR OPEN_FAIL")
        return

    _write_line(uart, "OTA_READY")
    try:
        while True:
            line = _readline_timeout(uart, OTA_TIMEOUT_MS)
            if line is None:
                _write_line(uart, "OTA_ERR TIMEOUT")
                f.close()
                _remove_if_exists(TMP_FILE)
                return
            if not line:
                continue
            if line == "OTA_ABORT":
                f.close()
                _remove_if_exists(TMP_FILE)
                _write_line(uart, "OTA_ABORTED")
                return
            if line == "OTA_END":
                f.close()
                if written != expected_size:
                    _remove_if_exists(TMP_FILE)
                    _write_line(uart, "OTA_ERR SIZE_MISMATCH")
                    return
                if (crc & 0xFFFFFFFF) != expected_crc:
                    _remove_if_exists(TMP_FILE)
                    _write_line(uart, "OTA_ERR CRC_MISMATCH")
                    return
                _remove_if_exists(APP_FILE)
                os.rename(TMP_FILE, APP_FILE)
                _write_line(uart, "OTA_DONE")
                time.sleep_ms(80)
                reset()
                return
            if line.startswith("OTA_DATA "):
                b64 = line[9:].strip()
                try:
                    raw = binascii.a2b_base64(b64)
                except Exception:
                    f.close()
                    _remove_if_exists(TMP_FILE)
                    _write_line(uart, "OTA_ERR BAD_B64")
                    return
                f.write(raw)
                written += len(raw)
                crc = binascii.crc32(raw, crc)
                _write_line(uart, "OTA_OK {}".format(written))
            else:
                _write_line(uart, "OTA_ERR UNEXPECTED")
    except Exception:
        try:
            f.close()
        except Exception:
            pass
        _remove_if_exists(TMP_FILE)
        _write_line(uart, "OTA_ERR EXCEPTION")


def handle_system_cmd(uart, line):
    """Handle bootloader-level UART commands. Returns True if consumed."""
    if not line:
        return True
    parts = line.split()
    cmd = parts[0]
    if cmd == "OTA_BEGIN":
        _do_ota(uart, parts)
        return True
    if cmd == "REBOOT":
        _write_line(uart, "OK REBOOT")
        time.sleep_ms(50)
        reset()
        return True
    return False


def _safe_loop(uart, led, err_msg):
    _write_line(uart, "SAFE_MODE {}".format(err_msg))
    buf = bytearray()
    last_blink = time.ticks_ms()
    while True:
        now = time.ticks_ms()
        if time.ticks_diff(now, last_blink) >= 250:
            led.toggle()
            last_blink = now
        while uart.any():
            ch = uart.read(1)
            if not ch:
                break
            if ch == b"\n":
                line = buf.decode("utf-8", "ignore").strip()
                buf = bytearray()
                if line == "PING":
                    _write_line(uart, "PONG SAFE {}".format(BOOT_VER))
                else:
                    handle_system_cmd(uart, line)
            elif ch != b"\r":
                buf.extend(ch)
                if len(buf) > 512:
                    buf = bytearray()
        time.sleep_ms(5)


def main():
    led = Pin(25, Pin.OUT, value=0)
    uart = UART(0, baudrate=115200, tx=Pin(0), rx=Pin(1), rxbuf=1024)
    # Two quick boot blinks so power-on is visible on the board
    for _ in range(2):
        led.value(1)
        time.sleep_ms(60)
        led.value(0)
        time.sleep_ms(60)

    try:
        import app
        app.run(uart, handle_system_cmd, led)
    except KeyboardInterrupt:
        raise
    except Exception as e:
        _safe_loop(uart, led, repr(e))


main()
