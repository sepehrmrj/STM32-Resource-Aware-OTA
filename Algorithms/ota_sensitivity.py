
#!/usr/bin/env python3

"""Offline sensitivity analysis of V4 alpha."""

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

ALPHAS = (0, 1, 2, 4, 6, 8, 10)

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


def evaluate(v, c):

    t, b, f, s = (v[k] for k in FIELDS)

    if "rate" in c:

        t = max(0, t - b / REF) + b / c["rate"]

    violations = [
        k for k, x in [
            ("stack", v["max_stack"]),
            ("flash", f),
            ("storage", b),
            ("transfer", b)
        ]
        if x > c.get(k, math.inf)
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
            t <= c["deadline"]
            if "deadline" in c
            else ""
        ),
        historical_success_rate=(
            v["successes"] / v["attempts"]
        )
    )


def main():

    p = argparse.ArgumentParser(
        description=__doc__
    )

    p.add_argument(
        "--root",
        type=Path,
        default=Path(__file__).resolve().parent.parent
    )

    args = p.parse_args()

    root = args.root.resolve()

    folder = root / "Experimental_Data" / "V4_Experiments"

    script = root / "Algorithms" / "ota_decision_v4_alpha.py"

    if not script.is_file():

        raise FileNotFoundError(script)

    rows = []

    for scenario in "ABCD":

        path = (
            folder /
            f"scenario_{scenario}_results.csv"
        )

        data = load(path)

        for name, c in CASES.items():

            metrics = {
                m: evaluate(v, c)
                for m, v in data.items()
            }

            feasible = [
                m for m in METHODS
                if metrics[m]["feasible"]
            ]

            for alpha in ALPHAS:

                cmd = [
                    sys.executable,
                    str(script),
                    "--csv", str(path),
                    "--no-probe",
                    "--use-history",
                    "--alpha", str(alpha),
                    "--urgency",
                    str(c.get("urgency", 0))
                ]

                if "rate" in c:

                    cmd += [
                        "--sim-goodput",
                        str(c["rate"]),
                        "--reference-goodput",
                        str(REF)
                    ]

                for key, flag in [
                    ("stack", "--max-stack"),
                    ("flash", "--max-flash-write"),
                    ("storage", "--max-storage"),
                    ("transfer", "--max-transfer")
                ]:

                    if key in c:

                        cmd += [flag, str(c[key])]

                proc = subprocess.run(
                    cmd,
                    capture_output=True,
                    text=True,
                    timeout=30
                )

                log = proc.stdout + "\n" + proc.stderr

                match = re.search(
                    r"^SELECTED METHOD:\s*(\w+)\s*$",
                    log,
                    re.M
                )

                if (
                    proc.returncode == 0
                    and match
                    and match[1] in METHODS
                ):

                    winner = match[1]

                elif (
                    "No feasible OTA methods" in log
                    and not match
                ):

                    winner = "NONE"

                else:

                    raise RuntimeError(log)

                row = dict(
                    scenario=scenario,
                    condition=name,
                    alpha=alpha,
                    selected=winner,
                    deadline_s=c.get("deadline", ""),
                    rate_Bps=c.get("rate", ""),
                    time_basis=(
                        "modeled"
                        if "rate" in c
                        else "historical_mean"
                    ),
                    feasible_methods=";".join(feasible)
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
                scenario,
                name,
                " ".join(
                    f"{r['alpha']}:{r['selected']}"
                    for r in rows[-len(ALPHAS):]
                )
            )

    # Save all experimental results

    out = folder / "sensitivity_results.csv"

    fields = list(
        dict.fromkeys(
            k for r in rows for k in r
        )
    )

    with out.open(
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

    # Display summary

    print("\nSENSITIVITY ANALYSIS SUMMARY")

    print(
        "Alpha | Feasible | Violations | "
        "Correct rejections | Deadlines met"
    )

    for alpha in ALPHAS:

        rs = [
            r for r in rows
            if r["alpha"] == alpha
        ]

        def count(outcome):

            return sum(
                r["outcome"] == outcome
                for r in rs
            )

        deadlines = [
            r for r in rs
            if r["deadline_s"] != ""
        ]

        met = sum(
            r.get("deadline_met") is True
            and r.get("feasible") is True
            for r in deadlines
        )

        print(
            alpha,
            count("feasible_selection"),
            count("constraint_violation"),
            count("correct_rejection"),
            f"{met}/{len(deadlines)}",
            sep=" | "
        )

    print(
        f"\nSaved {len(rows)} decisions to {out}"
    )


if __name__ == "__main__":

    main()
