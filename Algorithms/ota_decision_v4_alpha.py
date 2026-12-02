
"""Resource-aware OTA selector: V4 adaptive weights and hardware constraints."""

import argparse
import csv
import json
import math
import statistics
import time
import urllib.request
from collections import defaultdict
from pathlib import Path

METHODS = ("FULL", "COMPRESSED", "BSDIFF", "XDELTA")

FIELDS = (
    "elapsed_s",
    "transfer_bytes",
    "stm32_flash_program_bytes",
    "stm32_peak_stack_bytes",
)


def number(row, key):
    try:
        value = float(row.get(key, ""))
        return value if math.isfinite(value) and value >= 0 else None
    except (ValueError, TypeError):
        return None


def probe(url, runs, timeout):
    payload = bytes(i % 256 for i in range(1024))
    durations, uart_times, retries = [], [], 0

    for i in range(runs):
        start = time.perf_counter()

        try:
            req = urllib.request.Request(
                url,
                payload,
                headers={"Content-Type": "application/octet-stream"},
                method="POST",
            )

            with urllib.request.urlopen(req, timeout=timeout) as response:
                result = json.load(response)

            duration = time.perf_counter() - start

            if result.get("status") != "ok" or result.get("bytes") != len(payload):
                raise ValueError("invalid probe response")

            durations.append(duration)
            uart_times.append(float(result["uart_rtt_us"]) / 1e6)
            retries += int(result.get("retries", 0))

            print(
                f"Probe {i + 1}/{runs}: {duration * 1000:.1f} ms, "
                f"UART {uart_times[-1] * 1000:.1f} ms"
            )

        except Exception as exc:
            print(f"Probe {i + 1}/{runs}: FAILED ({exc})")

    if not durations:
        return None

    return {
        "goodput": len(payload) / statistics.mean(durations),
        "uart_s": statistics.mean(uart_times),
        "success_rate": len(durations) / runs,
        "retries": retries,
        "runs": runs,
    }


def main():
    p = argparse.ArgumentParser(
        description="Resource-aware OTA method selector V4"
    )

    p.add_argument(
        "--csv",
        type=Path,
        default=Path("Experimental_Data/ota_four_methods_results_new.csv"),
    )

    p.add_argument(
        "--use-history",
        action="store_true",
        help="Average the latest five successful runs per method",
    )

    p.add_argument("--old", default="OTA_Artifacts/firmware_red.bin")
    p.add_argument("--new", default="OTA_Artifacts/ota_prj.bin")

    # Network configuration
    p.add_argument("--probe-url", default="http://192.168.4.1/probe")
    p.add_argument("--probe-runs", type=int, default=10)
    p.add_argument("--probe-timeout", type=float, default=15)
    p.add_argument("--no-probe", action="store_true")

    p.add_argument("--sim-goodput", type=float, default=None)
    p.add_argument("--reference-goodput", type=float, default=None)

    # Hardware constraints
    p.add_argument("--max-stack", type=float, default=math.inf)
    p.add_argument("--max-flash-write", type=float, default=math.inf)
    p.add_argument("--max-storage", type=float, default=math.inf)
    p.add_argument("--max-transfer", type=float, default=math.inf)

    # Base optimization weights
    p.add_argument("--w-time", type=float, default=0.4)
    p.add_argument("--w-bytes", type=float, default=0.3)
    p.add_argument("--w-flash", type=float, default=0.2)
    p.add_argument("--w-stack", type=float, default=0.1)

    # V4 adaptive optimization arguments
    p.add_argument(
        "--fixed-weights",
        action="store_true",
        help="Disable adaptation for V3 comparison",
    )

    p.add_argument(
        "--urgency",
        type=float,
        default=0.0,
        help="Update urgency from 0 to 1",
    )

    p.add_argument("--alpha", type=float, default=4.0)
    args = p.parse_args()

    if not math.isfinite(args.alpha) or args.alpha < 0:
        p.error("--alpha must be finite and nonnegative")

    # Validate arguments
    if not 0 <= args.urgency <= 1:
        p.error("Urgency must be between 0 and 1")

    if args.probe_runs < 1 or args.probe_timeout <= 0:
        p.error("Probe runs and timeout must be positive")

    if args.reference_goodput is not None and (
        not math.isfinite(args.reference_goodput)
        or args.reference_goodput <= 0
    ):
        p.error("--reference-goodput must be positive and finite")

    if args.sim_goodput is not None and (
        not math.isfinite(args.sim_goodput)
        or args.sim_goodput <= 0
    ):
        p.error("--sim-goodput must be positive and finite")

    limits = (
        args.max_stack,
        args.max_flash_write,
        args.max_storage,
        args.max_transfer,
    )

    if any(math.isnan(limit) or limit < 0 for limit in limits):
        p.error("Hardware limits must be nonnegative and cannot be NaN")

    weights = dict(
        zip(
            FIELDS,
            (
                args.w_time,
                args.w_bytes,
                args.w_flash,
                args.w_stack,
            ),
        )
    )

    if (
        any(w < 0 or not math.isfinite(w) for w in weights.values())
        or sum(weights.values()) == 0
    ):
        p.error("Weights must be finite, nonnegative and not all zero")

    # ==========================================
    # READ BENCHMARK DATA
    # ==========================================

    with args.csv.open(newline="", encoding="utf-8-sig") as f:
        rows = list(csv.DictReader(f))

    groups = defaultdict(list)

    for row in rows:
        method = str(row.get("method", "")).strip().upper()

        if method in METHODS:
            groups[method].append(row)

    summaries = {}

    for method in METHODS:

        actual = [
            r
            for r in groups[method]
            if str(r.get("success", "")).lower() == "true"
            and "ESTIMATED" not in str(
                r.get("measurement_note", "")
            ).upper()
        ]

        # Use latest five successful runs
        if actual:
            actual = (
                actual[-5:]
                if args.use_history
                else [actual[-1]]
            )

        if not actual:
            print(f"Skipping {method}: no completed measured run")
            continue

        means = {}

        for field in FIELDS:
            vals = [number(r, field) for r in actual]
            vals = [v for v in vals if v is not None]

            if vals:
                means[field] = statistics.mean(vals)

        if len(means) == len(FIELDS):
            summaries[method] = (
                means,
                len(actual),
                len(groups[method]),
            )

        else:
            print(f"Skipping {method}: missing measured fields")

    if not summaries:
        raise SystemExit(
            "No methods with complete measured results in CSV"
        )

    # ==========================================
    # NETWORK CONDITION
    # ==========================================

    if args.sim_goodput is not None:

        link = {
            "goodput": args.sim_goodput,
            "success_rate": 1.0,
            "retries": 0,
        }

    elif args.no_probe:

        link = None

    else:

        link = probe(
            args.probe_url,
            args.probe_runs,
            args.probe_timeout,
        )

    if (
        not args.no_probe
        and args.sim_goodput is None
        and link is None
    ):
        raise SystemExit(
            "All probes failed; use --no-probe for historical results"
        )

    if link:

        source = (
            "Simulated throughput"
            if args.sim_goodput is not None
            else "Live probe"
        )

        print(f"\n{source}: {link['goodput']:.0f} B/s")

    # ==========================================
    # V4: ADAPTIVE WEIGHT CALCULATION
    # ==========================================

    # Provisional reference throughput
    reference = args.reference_goodput or 4700.0

    def pressure(demand, budget):

        if math.isinf(budget):
            return 0.0

        if budget == 0:
            return float(demand > 0)

        return min(1.0, demand / budget)

    if not args.fixed_weights:

        peak_stack = max(
            v[0]["stm32_peak_stack_bytes"]
            for v in summaries.values()
        )

        peak_flash = max(
            v[0]["stm32_flash_program_bytes"]
            for v in summaries.values()
        )

        network_pressure = (
            max(
                0.0,
                1.0 - link["goodput"] / reference,
            )
            if link
            else 0.0
        )

        # Increase time weight with urgency
        weights["elapsed_s"] *= (
            1 + args.alpha * args.urgency
        )

        # Increase transmission weight on slow networks
        weights["transfer_bytes"] *= (
            1 + args.alpha * network_pressure
        )

        # Increase Flash weight under limited write budget
        weights["stm32_flash_program_bytes"] *= (
            1 + args.alpha * pressure(
                peak_flash,
                args.max_flash_write,
            )
        )

        # Increase stack weight under memory pressure
        weights["stm32_peak_stack_bytes"] *= (
            1 + args.alpha * pressure(
                peak_stack,
                args.max_stack,
            )
        )

    # Normalize adaptive weights
    total_weight = sum(weights.values())

    weights = {
        key: value / total_weight
        for key, value in weights.items()
    }

    print(
        "\nWEIGHTS:",
        " ".join(
            f"{key}={value:.3f}"
            for key, value in weights.items()
        ),
    )

    # ==========================================
    # NETWORK-DEPENDENT TIME ESTIMATION
    # ==========================================

    adjusted = {}

    for method, (values, measured, total) in summaries.items():

        vals = dict(values)

        if link:

            current_transfer = (
                vals["transfer_bytes"] / link["goodput"]
            )

            if args.reference_goodput:

                old_transfer = (
                    vals["transfer_bytes"]
                    / args.reference_goodput
                )

                vals["elapsed_s"] = (
                    max(
                        0.0,
                        vals["elapsed_s"] - old_transfer,
                    )
                    + current_transfer
                )

            else:

                vals["elapsed_s"] = max(
                    vals["elapsed_s"],
                    current_transfer,
                )

        adjusted[method] = (
            vals,
            measured,
            total,
        )

    # ==========================================
    # HARDWARE FEASIBILITY FILTERING
    # ==========================================

    feasible = {}

    print("\nHARDWARE CONSTRAINT CHECK")

    for method, item in adjusted.items():

        vals = item[0]
        reasons = []

        if vals["stm32_peak_stack_bytes"] > args.max_stack:
            reasons.append("stack limit exceeded")

        if vals["transfer_bytes"] > args.max_transfer:
            reasons.append("transfer size limit exceeded")

        if (
            vals["stm32_flash_program_bytes"]
            > args.max_flash_write
        ):
            reasons.append("flash write budget exceeded")

        # Simplified artifact storage requirement
        if vals["transfer_bytes"] > args.max_storage:
            reasons.append("OTA storage capacity exceeded")

        if reasons:

            print(
                f"{method}: REJECTED "
                f"({', '.join(reasons)})"
            )

        else:

            print(f"{method}: ALLOWED")
            feasible[method] = item

    if not feasible:

        raise SystemExit(
            "No feasible OTA methods under these constraints"
        )

    # ==========================================
    # METRIC NORMALIZATION
    # ==========================================

    maxima = {
        field: max(
            item[0][field]
            for item in adjusted.values()
        )
        for field in FIELDS
    }

    # ==========================================
    # ADAPTIVE COST FUNCTION
    # ==========================================

    scores = {}

    for method, item in feasible.items():

        vals = item[0]

        score = sum(
            weight * (
                vals[field] / maxima[field]
                if maxima[field]
                else 0
            )
            for field, weight in weights.items()
        ) / sum(weights.values())

        scores[method] = score

    # ==========================================
    # DISPLAY RESULTS
    # ==========================================

    print("\nOTA DECISION RESULTS")

    print(
        "METHOD        SCORE   TIME_EST(s)   BYTES   "
        "FLASH(B)   STACK(B)   MEASURED/TOTAL"
    )

    for method in sorted(scores, key=scores.get):

        vals, measured, total = feasible[method]

        print(
            f"{method:12}  "
            f"{scores[method]:.3f}   "
            f"{vals['elapsed_s']:10.2f}   "
            f"{vals['transfer_bytes']:7.0f}   "
            f"{vals['stm32_flash_program_bytes']:8.0f}   "
            f"{vals['stm32_peak_stack_bytes']:8.0f}   "
            f"{measured}/{total}"
        )

    # ==========================================
    # SELECT OPTIMAL OTA METHOD
    # ==========================================

    winner = min(scores, key=scores.get)

    print(f"\nSELECTED METHOD: {winner}")

    print(
        f'Run: python Benchmarking/ota_benchmark_integrated.py '
        f'--old "{args.old}" '
        f'--new "{args.new}" '
        f'--method {winner} --runs 1 --send'
    )

    # Current model limitations
    if link and args.reference_goodput is None:

        print(
            "NOTE: TIME_EST uses a conservative "
            "transfer-time proxy, not a calibrated "
            "total OTA prediction."
        )

    print(
        "NOTE: Reliability is not scored; probe success "
        "is link-wide, not method-specific."
    )

    print(
        "NOTE: Storage filtering uses artifact transfer "
        "size only; reconstruction space is not included."
    )


if __name__ == "__main__":
    main()
