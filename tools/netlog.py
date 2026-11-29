#!/usr/bin/env python3
"""Поток логов esposc по WiFi: панель отдает TCP-порт 3333, префиксы P:/S:."""

import argparse
import socket
import sys
import time


def main():
    p = argparse.ArgumentParser(description="Stream esposc panel and synth logs over TCP")
    p.add_argument("--host", default="192.168.4.1", help="Panel IP (default 192.168.4.1)")
    p.add_argument("--port", type=int, default=3333, help="Log TCP port (default 3333)")
    p.add_argument("--out", default=None, help="Also write the raw stream to this file")
    p.add_argument("--reconnect", action="store_true", help="Reconnect after the panel closes the stream")
    args = p.parse_args()

    out = open(args.out, "wb") if args.out else None
    try:
        while True:
            try:
                sock = socket.create_connection((args.host, args.port), timeout=10)
            except OSError as e:
                print(f"connect {args.host}:{args.port}: {e}", file=sys.stderr)
                if not args.reconnect:
                    return 1
                time.sleep(1)
                continue

            sock.settimeout(None)
            print(f"connected to {args.host}:{args.port}", file=sys.stderr)
            try:
                while True:
                    data = sock.recv(4096)
                    if not data:
                        break
                    sys.stdout.buffer.write(data)
                    sys.stdout.buffer.flush()
                    if out:
                        out.write(data)
                        out.flush()
            except OSError as e:
                print(f"stream: {e}", file=sys.stderr)
            finally:
                sock.close()
            print("disconnected", file=sys.stderr)
            if not args.reconnect:
                return 0
            time.sleep(1)
    except KeyboardInterrupt:
        return 0
    finally:
        if out:
            out.close()


if __name__ == "__main__":
    sys.exit(main())
