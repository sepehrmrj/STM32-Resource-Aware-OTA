
#!/usr/bin/env python3
"""OTA benchmark: manual preparation is NEVER included in elapsed_s.

Compatible with ESP32 /upload accepting X-OTA-Method, X-OTA-Output-Size,
X-OTA-Output-CRC, X-OTA-Base-CRC. Automatically generates and verifies
custom LZ4/BSD1/XDL1 artifacts.

Requires lz4 for compressed method and ota_artifact_generator.py
alongside this script.
"""
import argparse
import csv
import json
import time
import urllib.error
import urllib.request
import zlib
from datetime import datetime, timezone
from pathlib import Path

from ota_artifact_generator import (
    compressed, bsd1, xdl1, validate_bsd1, validate_xdl1
)

APP_SIZE = 896 * 1024
BOOT_TEST_MAX_IMAGE_SIZE = 16 * 1024
DELTA_MAX_SIZE = 128 * 1024

METHOD_IDS = {
    "FULL": 0,
    "COMPRESSED": 1,
    "BSDIFF": 2,
    "XDELTA": 3
}

FIELDS = [
    "timestamp", "method", "run", "output_bytes",
    "transfer_bytes", "ratio", "elapsed_s", "success",
    "http_status", "status", "firmware_bytes",
    "packets_sent", "retries", "uart_bytes_sent",
    "uart_bytes_received", "uart_time_us", "http_time_us",
    "stm32_update_ms", "stm32_install_ms",
    "stm32_flash_erase_ms", "stm32_flash_write_ms",
    "stm32_flash_program_bytes",
    "stm32_flash_sectors_requested",
    "stm32_static_ram_bytes", "stm32_peak_heap_bytes",
    "stm32_peak_stack_bytes", "error", "measurement_note",
]

DEVICE_FIELDS = set(FIELDS) - {
    "timestamp", "method", "run", "output_bytes",
    "transfer_bytes", "ratio", "elapsed_s", "success",
    "http_status", "error", "measurement_note"
}


def crc32(data):
    return zlib.crc32(data) & 0xffffffff


def write_csv(path, row):
    path.parent.mkdir(parents=True, exist_ok=True)

    if path.exists() and path.stat().st_size:
        with path.open(newline="", encoding="utf-8-sig") as f:
            header = next(csv.reader(f), [])

        if header != FIELDS:
            raise ValueError(
                f"CSV schema mismatch in {path}; "
                "choose a new --csv path. "
                "Existing results will not be overwritten."
            )

    fresh = not path.exists() or path.stat().st_size == 0

    with path.open("a", newline="", encoding="utf-8") as f:
        writer = csv.DictWriter(f, fieldnames=FIELDS)
        if fresh:
            writer.writeheader()
        writer.writerow(row)


def main():
    parser = argparse.ArgumentParser(
        description="OTA benchmark with accurate timer boundaries"
    )

    parser.add_argument(
        "--old", type=Path, required=True,
        help="Exact installed base firmware binary"
    )
    parser.add_argument(
        "--new", type=Path, required=True,
        help="Expected reconstructed firmware binary"
    )
    parser.add_argument(
        "--method", choices=[*METHOD_IDS, "ALL"], required=True
    )
    parser.add_argument(
        "--artifact", type=Path,
        help="Prebuilt artifact for single non-FULL method"
    )
    parser.add_argument(
        "--compressed", type=Path,
        help="Optional prebuilt COMPRESSED artifact"
    )
    parser.add_argument(
        "--bsdiff", type=Path,
        help="Optional prebuilt BSDIFF artifact"
    )
    parser.add_argument(
        "--xdelta", type=Path,
        help="Optional prebuilt XDELTA artifact"
    )
    parser.add_argument("--runs", type=int, default=1)
    parser.add_argument(
        "--send", action="store_true",
        help="Actually send firmware; default is dry run"
    )
    parser.add_argument(
        "--url", default="http://192.168.4.1/upload"
    )
    parser.add_argument("--timeout", type=float, default=120)
    parser.add_argument(
        "--csv", type=Path,
        default=Path("Experimental_Data/ota_four_methods_results_new.csv")
    )

    args = parser.parse_args()

    if args.runs < 1 or args.timeout <= 0:
        parser.error("--runs and --timeout must be positive")

    if args.method == "ALL" and args.artifact is not None:
        parser.error("--artifact is only for single-method mode")

    if args.method == "FULL" and args.artifact is not None:
        parser.error("FULL uses --new directly")

    for file in (
        args.old, args.new, args.artifact,
        args.compressed, args.bsdiff, args.xdelta
    ):
        if file is not None and not file.is_file():
            parser.error(f"File not found: {file}")

    old = args.old.read_bytes()
    new = args.new.read_bytes()

    if not old or not new:
        parser.error("Old and new firmware must be nonempty")

    if len(old) > APP_SIZE or len(new) > APP_SIZE:
        parser.error("Firmware exceeds application Flash capacity")

    if len(new) > BOOT_TEST_MAX_IMAGE_SIZE:
        parser.error(
            "Current STM32 Bootloader.c limits output images to 16 KiB"
        )

    methods = (
        list(METHOD_IDS)
        if args.method == "ALL"
        else [args.method]
    )

    supplied = {
        "COMPRESSED": args.compressed,
        "BSDIFF": args.bsdiff,
        "XDELTA": args.xdelta,
    }

    if args.artifact is not None:
        supplied[args.method] = args.artifact

    artifacts = {}

    for method in methods:
        path = supplied.get(method)

        if method == "FULL":
            data = new
        elif path is not None:
            data = path.read_bytes()
        elif method == "COMPRESSED":
            data = compressed(new)
        elif method == "BSDIFF":
            data = bsd1(old, new)
        else:
            data = xdl1(old, new)

        if method == "BSDIFF":
            if validate_bsd1(old, data) != new:
                parser.error(
                    "BSDIFF artifact does not reconstruct new firmware"
                )

        if method == "XDELTA":
            if validate_xdl1(old, data) != new:
                parser.error(
                    "XDELTA artifact does not reconstruct new firmware"
                )

        if method == "COMPRESSED":
            try:
                import lz4.block
                decoded = lz4.block.decompress(
                    data, uncompressed_size=len(new)
                )
            except Exception as exc:
                parser.error(
                    f"Invalid compressed LZ4 artifact: {exc}"
                )

            if decoded != new:
                parser.error(
                    "LZ4 artifact does not reconstruct new firmware"
                )

        if method in ("BSDIFF", "XDELTA"):
            if len(data) > DELTA_MAX_SIZE:
                parser.error(
                    f"{method} patch exceeds 128 KiB"
                )

        if len(data) > 1024 * 1024:
            parser.error(
                f"{method} artifact exceeds staging Flash"
            )

        artifacts[method] = data

    # STM32 bootloader CRCs the entire application Flash region.
    # Padding assumes every byte beyond old firmware is 0xFF.
    base_crc = crc32(
        old + b"\xFF" * (APP_SIZE - len(old))
    )

    if not all(artifacts.values()):
        parser.error("Firmware and artifacts must be nonempty")

    print(
        f"Old file CRC32: 0x{crc32(old):08X} | "
        f"New CRC32: 0x{crc32(new):08X}"
    )
    print(
        f"Expected STM32 full-region base CRC32: "
        f"0x{base_crc:08X}"
    )
    print(
        "The device must contain EXACTLY the firmware "
        "passed as --old before EVERY run."
    )

    for method in methods:
        print(f"  {method}: {len(artifacts[method])} bytes")

    print(
        "WARNING: Base CRC assumes the remainder "
        "of STM32 application Flash is 0xFF."
    )

    if not args.send:
        print(
            "DRY RUN: nothing transmitted; "
            "no benchmark CSV row created."
        )
        return

    for method in methods:
        artifact = artifacts[method]

        headers = {
            "Content-Type": "application/octet-stream",
            "X-OTA-Method": str(METHOD_IDS[method]),
            "X-OTA-Output-Size": str(len(new)),
            "X-OTA-Output-CRC": str(crc32(new)),
            "X-OTA-Base-CRC": str(base_crc),
        }

        print(f"\n======== {method} ========")

        for run in range(1, args.runs + 1):
            print(f"\n{method} run {run}/{args.runs}")
            print(
                "1. Restore the exact OLD firmware "
                "(required after each successful update)."
            )
            print(
                "2. Reset STM32 into OTA bootloader; "
                "ensure ESP32 is connected."
            )

            try:
                input(
                    "3. When ready, press Enter to START "
                    "the measured upload (Ctrl+C to stop)..."
                )
            except (KeyboardInterrupt, EOFError):
                print("\nBenchmark stopped before transfer.")
                return

            row = {field: "" for field in FIELDS}

            row.update({
                "timestamp": datetime.now(
                    timezone.utc
                ).isoformat(),
                "method": method,
                "run": run,
                "output_bytes": len(new),
                "transfer_bytes": len(artifact),
                "ratio": round(
                    len(artifact) / len(new), 6
                ),
                "success": False,
                "measurement_note": "MEASURED upload attempt",
            })

            request = urllib.request.Request(
                args.url,
                data=artifact,
                headers=headers,
                method="POST"
            )

            # Manual setup and Enter-key time are excluded.
            start = time.perf_counter()

            try:
                with urllib.request.urlopen(
                    request, timeout=args.timeout
                ) as response:
                    raw = response.read()
                    row["http_status"] = response.status

                try:
                    result = json.loads(
                        raw.decode("utf-8")
                    )
                except (ValueError, UnicodeDecodeError):
                    raise ValueError(
                        "ESP32 returned non-JSON response: "
                        f"{raw[:200]!r}"
                    )

                if not isinstance(result, dict):
                    raise ValueError(
                        "ESP32 JSON response is not an object"
                    )

                for key in DEVICE_FIELDS:
                    if key in result:
                        row[key] = result[key]

                row["success"] = (
                    row["http_status"] == 200
                    and result.get("status") == "success"
                )

                if not row["success"]:
                    row["error"] = (
                        "ESP32 reported: "
                        f"{result.get('status', 'unknown')}"
                    )

            except urllib.error.HTTPError as exc:
                row["http_status"] = exc.code
                row["error"] = exc.read(300).decode(
                    "utf-8", "replace"
                )

            except (
                urllib.error.URLError,
                TimeoutError,
                ValueError,
                OSError
            ) as exc:
                row["error"] = str(exc)

            finally:
                row["elapsed_s"] = round(
                    time.perf_counter() - start, 6
                )

            if not row["success"]:
                row["measurement_note"] = (
                    "MEASURED failed attempt "
                    "(not completed OTA)"
                )

            write_csv(args.csv, row)

            print(
                f"Success: {row['success']} | "
                f"elapsed: {row['elapsed_s']:.3f} s"
            )

            if row["error"]:
                print(f"Error: {row['error']}")

            print(f"Saved to {args.csv}")

            if not row["success"]:
                print(
                    "Stopped after failure. "
                    "Check STM32/ESP32 state before retrying."
                )
                return


if __name__ == "__main__":
    main()
