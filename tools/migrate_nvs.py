"""Собрать USB-образ синта с переносом старого раздела NVS 24 КиБ в 128 КиБ."""

import argparse
import os
from pathlib import Path
import subprocess
import sys
import tempfile

from ota import MAX_SYNTH_SIZE, check_bin

ROOT = Path(__file__).resolve().parents[1]
SAMPLES = 0x210000
OLD_NVS = (0x9000, 0x6000)
NEW_NVS = (0x1F0000, 0x20000)


def check_table(data, nvs, slot1, slot_size, otadata):
    from gen_esp32part import PartitionTable

    table = PartitionTable.from_binary(data[0x8000:0x8C00])
    table.verify()
    expected = {
        "nvs": nvs,
        "ota_0": (0x10000, MAX_SYNTH_SIZE if nvs == NEW_NVS else 0xFE000),
        "ota_1": (slot1, slot_size),
        "otadata": (otadata, 0x2000),
        "samples": (SAMPLES, 0x5F0000),
    }
    for name, region in expected.items():
        part = table.find_by_name(name)
        if not part or (part.offset, part.size) != region or part.encrypted:
            raise ValueError(f"Unexpected partition: {name}")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("backup", type=Path, help="Дамп от 0 до 0x210000 со старой платы")
    parser.add_argument("output", type=Path, help="Новый файл для записи по COM с адреса 0")
    args = parser.parse_args()
    if "IDF_PATH" not in os.environ:
        parser.error("Сначала подключите окружение ESP-IDF")
    sys.path.insert(0, str(Path(os.environ["IDF_PATH"]) / "components/partition_table"))
    old = args.backup.read_bytes()
    if len(old) != SAMPLES or old[0x10050:0x10057] != b"esposc\0":
        parser.error("Ожидается резервная копия синта до раздела samples")
    check_table(old, OLD_NVS, 0x110000, 0x100000, 0x10E000)
    with tempfile.TemporaryDirectory() as tmp:
        path = Path(tmp) / "merged.bin"
        subprocess.run(["idf.py", "merge-bin", "-o", str(path)], cwd=ROOT, check=True)
        merged = path.read_bytes()
    app, version = check_bin(ROOT / "build/esposc.bin", "esposc")
    check_table(merged, NEW_NVS, 0x100000, MAX_SYNTH_SIZE, 0xD000)
    if merged[0x10000:] != app or merged[0xD000:0xF000] != b"\xff" * 8192:
        parser.error("Неожиданный образ приложения или otadata")
    nvs = old[OLD_NVS[0]:sum(OLD_NVS)]
    image = merged.ljust(NEW_NVS[0], b"\xff") + nvs.ljust(NEW_NVS[1], b"\xff")
    if len(image) != SAMPLES:
        parser.error("Неверная граница раздела samples")
    with args.output.open("xb") as out:
        out.write(image)
    print(f"{args.output} ({len(image)} bytes, {version}, NVS 128 KiB)")


if __name__ == "__main__":
    main()
