import argparse
import csv
import math
import re
import statistics
import subprocess
import sys
from pathlib import Path

METHODS = (
    "FULL",
    "COMPRESSED",
    "BSDIFF",
    "XDELTA"
)

FIELDS = (
    "elapsed_s",
    "transfer_bytes",
    "stm32_flash_program_bytes",
    "stm32_peak_stack_bytes"
)

REF = 4700.0

# Experimental operating conditions
CASES = {
    "normal": {},

    "slow_link": {
        "rate": 500
    },

    "medium_link": {
        "rate": 3000
    },

    "fast_link": {
        "rate": 10000
    },

    "urgent": {
        "urgency": 1,
        "deadline": 10
    },

    "flash_budget": {
        "flash": 25000
    },

    "stack_budget": {
        "stack": 500
    },

    "storage_budget": {
        "storage": 5000
    },

    "transfer_budget": {
        "transfer": 5000
    },

    "combined": {
        "rate": 3000,
        "urgency": 1,
        "deadline": 12,
        "flash": 25000,
        "stack": 600
    },

    "impossible": {
        "stack": 400
    }
}

SCRIPTS = {
    "V1": "ota_decision.py",
    "V2": "ota_decision_v2.py",
    "V3": "ota_decision_v3_updated.py",
    "V4": "ota_decision_v4.py"
}


# ==========================================
# LOAD EXPERIMENTAL DATA
# ==========================================

def load(path):

    with path.open(
        newline="",
        encoding="utf-8-sig"
    ) as f:
        rows = list(csv.DictReader(f))

    result = {}

    for method in METHODS:

        group = [
            r for r in rows
            if r["method"].strip().upper() == method
        ]

        good = [
            r for r in group
            if r["success"].strip().lower() == "true"
            and "ESTIMATED" not in
            r["measurement_note"].upper()
        ]

        if len(good) != 5:
            raise ValueError(
                f"{path}: {method} needs exactly "
                "five successful measurements"
            )

        values = {
            k: [float(r[k]) for r in good]
            for k in FIELDS
        }

        if any(
            not math.isfinite(v) or v < 0
            for vs in values.values()
            for v in vs
        ):
            raise ValueError(
                f"{path}: invalid metric for {method}"
            )

        result[method] = {
            k: statistics.mean(values[k])
            for k in FIELDS
        }

        result[method].update(
            max_stack=max(values[FIELDS[3]]),
            attempts=len(group),
            successes=len(good)
        )

    return result


# ==========================================
# COMMON PERFORMANCE EVALUATION
# ==========================================

def evaluate(v, condition):

    t, b, f, s = (
        v[k] for k in FIELDS
    )

    if "rate" in condition:
        t = (
            max(0, t - b / REF)
            + b / condition["rate"]
        )

    violations = [
        k for k, x in [
            ("stack", v["max_stack"]),
            ("flash", f),
            ("storage", b),
            ("transfer", b)
        ]
        if x > condition.get(k, math.inf)
    ]

    return dict(
        time_s=t,
        transfer_bytes=b,
        flash_bytes=f,
        mean_peak_stack_bytes=s,
        max_peak_stack_bytes=v["max_stack"],
        violations=";".join(violations),
        feasible=not violations,
        deadline_met=(
            t <= condition["deadline"]
            if "deadline" in condition
            else ""
        ),
        historical_success_rate=(
            v["successes"] / v["attempts"]
        )
    )


# ==========================================
# EXECUTE ORIGINAL SELECTOR
# ==========================================

def select(
    script,
    version,
    path,
    old,
    new,
    condition
):

    cmd = [
        sys.executable,
        str(script),
        "--csv", str(path),
        "--old", str(old),
        "--new", str(new),
        "--no-probe"
    ]

    if version in ("V3", "V4"):
        cmd += ["--use-history"]

    if version != "V1" and "rate" in condition:

        cmd += [
            "--sim-goodput",
            str(condition["rate"]),
            "--reference-goodput",
            str(REF)
        ]

    constraints = [
        ("stack", "--max-stack"),
        ("transfer", "--max-transfer"),
        ("flash", "--max-flash-write"),
        ("storage", "--max-storage")
    ]

    for key, flag in constraints:

        if key in condition and (
            key in ("stack", "transfer")
            or version in ("V3", "V4")
        ):
            cmd += [
                flag,
                str(condition[key])
            ]

    if version == "V4":
        cmd += [
            "--urgency",
            str(condition.get("urgency", 0))
        ]

    process = subprocess.run(
        cmd,
        capture_output=True,
        text=True,
        timeout=30
    )

    log = process.stdout + "\n" + process.stderr

    match = re.search(
        r"^SELECTED METHOD:\s*(\w+)\s*$",
        log,
        re.M
    )

    if (
        process.returncode == 0
        and match
        and match[1] in METHODS
    ):
        return match[1], log

    if "No feasible" in log and not match:
        return "NONE", log

    raise RuntimeError(
        f"{version} failed:\n{log}"
    )


# ==========================================
# MAIN COMPARISON
# ==========================================

def main():

    parser = argparse.ArgumentParser(
        description="OTA V1-V4 comparison"
    )

    parser.add_argument(
        "--root",
        type=Path,
        default=Path(__file__).resolve().parent.parent
    )

    args = parser.parse_args()

    root = args.root.resolve()

    folder = root / "Experimental_Data" / "V4_Experiments"

    scripts = {
        version: root / "Algorithms" / name
        for version, name in SCRIPTS.items()
    }

    for path in scripts.values():

        if not path.is_file():
            raise FileNotFoundError(path)

    rows = []
    logs = []

    for scenario in "ABCD":

        path = (
            folder /
            f"scenario_{scenario}_results.csv"
        )

        data = load(path)

        old = folder / "base.bin"

        new = folder / (
            "firmware_v3.bin"
            if scenario == "A"
            else f"scenario_{scenario}.bin"
        )

        for name, condition in CASES.items():

            metrics = {
                method: evaluate(
                    values,
                    condition
                )
                for method, values in data.items()
            }

            feasible = [
                method for method in METHODS
                if metrics[method]["feasible"]
            ]

            for version in (
                "MIN_BYTES",
                *SCRIPTS
            ):

                if version == "MIN_BYTES":

                    winner = min(
                        METHODS,
                        key=lambda m:
                        data[m]["transfer_bytes"]
                    )

                else:

                    winner, log = select(
                        scripts[version],
                        version,
                        path,
                        old,
                        new,
                        condition
                    )

                    logs.append(
                        f"\n=== {scenario} / "
                        f"{name} / {version} ===\n"
                        f"{log}"
                    )

                row = dict(
                    scenario=scenario,
                    condition=name,
                    version=version,
                    selected=winner,

                    rate_Bps=condition.get(
                        "rate", ""
                    ),

                    urgency=condition.get(
                        "urgency", 0
                    ),

                    deadline_s=condition.get(
                        "deadline", ""
                    ),

                    stack_limit=condition.get(
                        "stack", ""
                    ),

                    flash_limit=condition.get(
                        "flash", ""
                    ),

                    storage_limit=condition.get(
                        "storage", ""
                    ),

                    transfer_limit=condition.get(
                        "transfer", ""
                    ),

                    feasible_methods=";".join(
                        feasible
                    ),

                    time_basis=(
                        "modeled"
                        if "rate" in condition
                        else "historical_mean"
                    )
                )

                if winner == "NONE":

                    row.update(
                        outcome=(
                            "correct_rejection"
                            if not feasible
                            else "missed_feasible_method"
                        )
                    )

                else:

                    row.update(metrics[winner])

                    row["outcome"] = (
                        "feasible_selection"
                        if row["feasible"]
                        else "constraint_violation"
                    )

                rows.append(row)

            print(
                f"{scenario} {name:16} "
                + " ".join(
                    f"{r['version']}={r['selected']}"
                    for r in rows[-5:]
                )
            )

    # ======================================
    # EXPORT RESULTS
    # ======================================

    fields = list(
        dict.fromkeys(
            k for row in rows
            for k in row
        )
    )

    output = folder / "version_comparison.csv"

    with output.open(
        "w",
        newline="",
        encoding="utf-8"
    ) as f:

        writer = csv.DictWriter(
            f,
            fieldnames=fields
        )

        writer.writeheader()
        writer.writerows(rows)

    log_path = (
        folder / "version_comparison_logs.txt"
    )

    log_path.write_text(
        "".join(logs),
        encoding="utf-8"
    )

    print(
        f"\nSaved {len(rows)} decisions to {output}"
    )


if __name__ == "__main__":
    main()