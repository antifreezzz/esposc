"""esposc RP2040 lid controller (enc3_keys12).

Hardware (verified 2026-12-23, see docs/hardware/rp2040-lid-wiring.md):
  - UART0: GP0 TX -> ESP32-S3 GPIO7 (RX2), GP1 RX <- ESP32-S3 GPIO15 (TX2), 115200 8N1
  - 3x4 MX Matrix: ROW0..3 = GP2..5 (active LOW), COL0..2 = GP6..8 (PULL_UP)
  - 3x KY-040 Encoders (CLK, DT, SW):
      ENC1 (top):    (29, 28, 27)
      ENC2 (middle): (26, 22, 21)
      ENC3 (bottom): (20, 18, 19)  # DT=GP18, SW=GP19

UART0 line protocol (newline-terminated ASCII):
  RP2040 -> ESP32-S3:
    READY <ver>
    K <1..12> <1|0>      # key press / release
    B <1..3> <1|0>       # encoder SW press / release
    E <1..3> <+N|-N>     # encoder detent steps
    PONG <ver>
    STATE <k_hex> <b_hex>
  ESP32-S3 -> RP2040:
    PING                 -> PONG <ver>
    SYNC                 -> STATE <k_hex> <b_hex>
    REBOOT               -> OK REBOOT + reset
    OTA_BEGIN ...        -> handled by main.py bootloader
"""
import time
from machine import Pin

VERSION = "1.0.0"

ROW_PINS = (2, 3, 4, 5)
COL_PINS = (6, 7, 8)
ENC_PINS = (
    (29, 28, 27),  # ENC1 (top)
    (26, 22, 21),  # ENC2 (middle)
    (20, 18, 19),  # ENC3 (bottom)
)
# Flip to -1 for any encoder whose CW direction needs inversion
ENC_DIR = (1, 1, 1)

DEBOUNCE_TICKS = 5   # 5 * 2ms = 10ms debounce
SCAN_PERIOD_MS = 2
STEPS_PER_DETENT = 4

# Quadrature transition table: index = (prev_state << 2) | new_state
_Q_TABLE = (0, -1, 1, 0, 1, 0, 0, -1, -1, 0, 0, 1, 0, 1, -1, 0)


def _send(uart, msg):
    uart.write(msg + "\n")


def run(uart, handle_system_cmd, led):
    rows = [Pin(p, Pin.OUT, value=1) for p in ROW_PINS]
    cols = [Pin(p, Pin.IN, Pin.PULL_UP) for p in COL_PINS]

    enc_a = []
    enc_b = []
    enc_sw = []
    enc_state = [0, 0, 0]
    enc_acc = [0, 0, 0]

    def _make_irq(idx):
        pa = enc_a[idx]
        pb = enc_b[idx]

        def _cb(_pin):
            st = (pa.value() << 1) | pb.value()
            prev = enc_state[idx]
            if st != prev:
                enc_acc[idx] += _Q_TABLE[(prev << 2) | st]
                enc_state[idx] = st

        return _cb

    for i, (a_pin, b_pin, sw_pin) in enumerate(ENC_PINS):
        pa = Pin(a_pin, Pin.IN, Pin.PULL_UP)
        pb = Pin(b_pin, Pin.IN, Pin.PULL_UP)
        psw = Pin(sw_pin, Pin.IN, Pin.PULL_UP)
        enc_a.append(pa)
        enc_b.append(pb)
        enc_sw.append(psw)
        enc_state[i] = (pa.value() << 1) | pb.value()
        cb = _make_irq(i)
        trig = Pin.IRQ_RISING | Pin.IRQ_FALLING
        pa.irq(trigger=trig, handler=cb)
        pb.irq(trigger=trig, handler=cb)

    # Debounce state for 12 keys and 3 encoder SW buttons
    key_stable = [0] * 12
    key_cnt = [0] * 12
    sw_stable = [0] * 3
    sw_cnt = [0] * 3

    rx_buf = bytearray()
    _send(uart, "READY {}".format(VERSION))

    while True:
        # 1. Scan 3x4 matrix
        for r in range(4):
            rp = rows[r]
            rp.value(0)
            time.sleep_us(5)
            base = r * 3
            for c in range(3):
                idx = base + c
                raw = 1 if cols[c].value() == 0 else 0
                if raw != key_stable[idx]:
                    key_cnt[idx] += 1
                    if key_cnt[idx] >= DEBOUNCE_TICKS:
                        key_stable[idx] = raw
                        key_cnt[idx] = 0
                        _send(uart, "K {} {}".format(idx + 1, raw))
                else:
                    key_cnt[idx] = 0
            rp.value(1)

        # 2. Poll encoder SW buttons + consume accumulated quadrature detents
        for i in range(3):
            raw_sw = 1 if enc_sw[i].value() == 0 else 0
            if raw_sw != sw_stable[i]:
                sw_cnt[i] += 1
                if sw_cnt[i] >= DEBOUNCE_TICKS:
                    sw_stable[i] = raw_sw
                    sw_cnt[i] = 0
                    _send(uart, "B {} {}".format(i + 1, raw_sw))
            else:
                sw_cnt[i] = 0

            acc = enc_acc[i]
            if acc >= STEPS_PER_DETENT:
                steps = acc // STEPS_PER_DETENT
                enc_acc[i] -= steps * STEPS_PER_DETENT
                delta = steps * ENC_DIR[i]
                _send(uart, "E {} {:+d}".format(i + 1, delta))
            elif acc <= -STEPS_PER_DETENT:
                steps = -((-acc) // STEPS_PER_DETENT)
                enc_acc[i] -= steps * STEPS_PER_DETENT
                delta = steps * ENC_DIR[i]
                _send(uart, "E {} {:+d}".format(i + 1, delta))

        # 3. Poll incoming UART0 commands from ESP32-S3
        while uart.any():
            ch = uart.read(1)
            if not ch:
                break
            if ch == b"\n":
                line = rx_buf.decode("utf-8", "ignore").strip()
                rx_buf = bytearray()
                if line == "PING":
                    _send(uart, "PONG {}".format(VERSION))
                elif line == "SYNC":
                    km = 0
                    for idx in range(12):
                        if key_stable[idx]:
                            km |= 1 << idx
                    bm = 0
                    for idx in range(3):
                        if sw_stable[idx]:
                            bm |= 1 << idx
                    _send(uart, "STATE {:03x} {:x}".format(km, bm))
                else:
                    handle_system_cmd(uart, line)
            elif ch != b"\r":
                rx_buf.extend(ch)
                if len(rx_buf) > 512:
                    rx_buf = bytearray()

        time.sleep_ms(SCAN_PERIOD_MS)
