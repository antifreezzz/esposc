#!/usr/bin/env python3
"""Upload lid/main.py and lid/app.py to RP2040 over USB MicroPython raw REPL."""
import base64
import binascii
import os
import sys
import time
import serial

HERE = os.path.dirname(os.path.abspath(__file__))
PORT = sys.argv[1] if len(sys.argv) > 1 else "/dev/ttyACM0"
FILES = ["main.py", "app.py"]


def read_until(ser, token, timeout=5.0):
    buf = bytearray()
    deadline = time.time() + timeout
    while time.time() < deadline:
        ch = ser.read(1)
        if ch:
            buf.extend(ch)
            if buf.endswith(token):
                return bytes(buf)
        else:
            time.sleep(0.002)
    raise TimeoutError(f"Timeout waiting for {token!r}, got: {bytes(buf)!r}")


def write_paced(ser, data, step=64, delay=0.005):
    for i in range(0, len(data), step):
        ser.write(data[i : i + step])
        ser.flush()
        time.sleep(delay)


def enter_raw_repl(ser):
    ser.write(b"\x03\x03\x02\r\x03\x03")
    time.sleep(0.25)
    ser.reset_input_buffer()
    ser.write(b"\x01")  # Ctrl+A: raw REPL
    read_until(ser, b"CTRL-B to exit\r\n>")


def exec_raw(ser, code, timeout=10.0):
    ser.reset_input_buffer()
    write_paced(ser, code.encode("utf-8") + b"\x04")
    read_until(ser, b"OK", timeout=timeout)
    out = read_until(ser, b"\x04", timeout=timeout)[:-1]
    err = read_until(ser, b"\x04>", timeout=timeout)[:-2]
    if err:
        raise RuntimeError(f"RP2040 error:\n{err.decode('utf-8', 'replace')}")
    return out.decode("utf-8", "replace")


def upload_file(ser, local_path, remote_name):
    data = open(local_path, "rb").read()
    expected_crc = binascii.crc32(data) & 0xFFFFFFFF

    exec_raw(ser, f"import binascii\n_f = open({remote_name!r}, 'wb')")
    chunk_size = 240
    for i in range(0, len(data), chunk_size):
        b64 = base64.b64encode(data[i : i + chunk_size]).decode("ascii")
        exec_raw(ser, f"_f.write(binascii.a2b_base64({b64!r}))")
    exec_raw(ser, "_f.close()\nimport os\ntry:\n os.sync()\nexcept AttributeError:\n pass")

    out = exec_raw(
        ser,
        f"_d = open({remote_name!r}, 'rb').read()\n"
        f"print(len(_d), hex(binascii.crc32(_d) & 0xFFFFFFFF))",
    ).strip()
    parts = out.split()
    remote_len = int(parts[0])
    remote_crc = int(parts[1], 16)
    if remote_len != len(data) or remote_crc != expected_crc:
        raise RuntimeError(
            f"Verify mismatch for {remote_name}: "
            f"local=({len(data)}, {expected_crc:#x}) remote=({remote_len}, {remote_crc:#x})"
        )
    print(f"OK {remote_name}: {remote_len} bytes, crc32={remote_crc:08x}")


def main():
    with serial.Serial(PORT, 115200, timeout=0.05) as ser:
        enter_raw_repl(ser)
        for name in FILES:
            upload_file(ser, os.path.join(HERE, name), name)

        out = exec_raw(
            ser,
            "import os, binascii; print('FILES:', os.listdir()); "
            "print('B64_CRC:', hex(binascii.crc32(binascii.a2b_base64(b'YWJj')) & 0xffffffff))",
        ).strip()
        print(out)

        # Exit raw REPL and soft-reboot so main.py starts immediately
        ser.write(b"\x02")
        time.sleep(0.1)
        ser.write(b"\x04")
        time.sleep(0.5)
        boot_out = ser.read(ser.in_waiting or 0).decode("utf-8", "replace")
        if "Traceback" in boot_out or "Error" in boot_out:
            print("BOOT OUTPUT (ERROR):\n", boot_out)
            sys.exit(1)
        print("Soft-rebooted cleanly! RP2040 is now running main.py + app.py.")


if __name__ == "__main__":
    main()
