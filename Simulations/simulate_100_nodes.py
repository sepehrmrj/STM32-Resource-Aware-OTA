
import argparse
import csv
import math
import random
import re
import statistics
import subprocess
import sys
from collections import Counter
from pathlib import Path

METHODS = ("FULL", "COMPRESSED", "BSDIFF", "XDELTA")
FIELDS = (
    "elapsed_s",
    "transfer_bytes",
    "stm32_flash_program_bytes",
    "stm32_peak_stack_bytes",
)

REFERENCE_BPS = 4700.0
ROOT = Path(__file__).resolve().parent.parent


def load_benchmarks(scenario):
    path = ROOT / "Experimental_Data" / "V4_Experiments" / f"scenario_{scenario}_results.csv"

    with path.open(newline="", encoding="utf-8-sig") as file:
        rows = list(csv.DictReader(file))

    results = {}

    for method in METHODS:
        successful = [
            row for row in rows
            if row["method"].strip().upper() == method
            and row["success"].strip().lower() == "true"
            and "ESTIMATED" not in row.get(
                "measurement_note", ""
            ).upper()
        ]

        if len(successful) < 5:
            raise ValueError(
                f"{path}: {method} needs at least 5 successful runs"
            )

        recent = successful[-5:]

        results[method] = {
            field: statistics.mean(
                float(row[field]) for row in recent
            )
            for field in FIELDS
        }

    return results


def generate_nodes(count, seed, heterogeneous=False):
    rng = random.Random(seed)
    nodes = []

    for index in range(count):
        scenario = "A" if index == 0 else rng.choice("ABCD")

        speed = (
            REFERENCE_BPS
            if index == 0
            else rng.uniform(1530, 4700)
        )

        urgency = (
            0.0
            if index == 0
            else rng.choice([0.0, 0.25, 0.5, 0.75, 1.0])
        )

        if heterogeneous and index != 0:
            stack_limit = rng.choice([500, 600, 650])
            flash_limit = rng.choice([
                20000, 25000, 35000, math.inf
            ])
            storage_limit = rng.choice([
                3000, 5000, 9000, math.inf
            ])
        else:
            stack_limit = math.inf
            flash_limit = math.inf
            storage_limit = math.inf

        deadline = (
            10.0 if urgency >= 0.75
            else 12.0 if urgency >= 0.5
            else 15.0
        )

        nodes.append({
            "node_id": f"N{index + 1:03d}",
            "node_type": (
                "physical_reference_model"
                if index == 0 else "virtual"
            ),
            "scenario": scenario,
            "speed_Bps": speed,
            "urgency": urgency,
            "stack_limit": stack_limit,
            "flash_limit": flash_limit,
            "storage_limit": storage_limit,
            "deadline_s": deadline,
        })

    return nodes


def select_method(version, node):
    script_name = (
        "ota_decision_v3_updated.py"
        if version == "V3"
        else "ota_decision_v4.py"
    )

    script = ROOT / "Algorithms" / script_name

    benchmark = (
        ROOT / "Experimental_Data" / "V4_Experiments"
        / f"scenario_{node['scenario']}_results.csv"
    )

    command = [
        sys.executable,
        str(script),
        "--csv", str(benchmark),
        "--use-history",
        "--no-probe",
        "--sim-goodput", str(node["speed_Bps"]),
        "--reference-goodput", str(REFERENCE_BPS),
        "--max-stack", str(node["stack_limit"]),
        "--max-flash-write", str(node["flash_limit"]),
        "--max-storage", str(node["storage_limit"]),
    ]

    if version == "V4":
        command += ["--urgency", str(node["urgency"])]

    process = subprocess.run(
        command,
        capture_output=True,
        text=True,
        timeout=20,
    )

    output = process.stdout + "\n" + process.stderr

    match = re.search(
        r"^SELECTED METHOD:\s*"
        r"(FULL|COMPRESSED|BSDIFF|XDELTA)\s*$",
        output,
        re.MULTILINE,
    )

    if process.returncode == 0 and match:
        return match.group(1)

    if "No feasible OTA methods" in output:
        return "NONE"

    raise RuntimeError(
        f"{version} failed for {node['node_id']}:\n{output}"
    )


def evaluate(node, version, selected, benchmarks):
    feasible = []

    for method, values in benchmarks.items():
        if (
            values["stm32_peak_stack_bytes"]
            <= node["stack_limit"]
            and values["stm32_flash_program_bytes"]
            <= node["flash_limit"]
            and values["transfer_bytes"]
            <= node["storage_limit"]
        ):
            feasible.append(method)

    result = dict(node)
    result["version"] = version
    result["selected"] = selected
    result["feasible_methods"] = ";".join(feasible)

    if selected == "NONE":
        result.update({
            "outcome": (
                "correct_rejection"
                if not feasible
                else "missed_feasible_method"
            ),
            "predicted_time_s": "",
            "transfer_bytes": "",
            "flash_bytes": "",
            "stack_bytes": "",
            "deadline_met": "",
        })
        return result

    values = benchmarks[selected]
    transferred = values["transfer_bytes"]

    predicted_time = (
        max(
            0.0,
            values["elapsed_s"]
            - transferred / REFERENCE_BPS,
        )
        + transferred / node["speed_Bps"]
    )

    result.update({
        "outcome": (
            "feasible_selection"
            if selected in feasible
            else "constraint_violation"
        ),
        "predicted_time_s": round(predicted_time, 6),
        "transfer_bytes": round(transferred, 2),
        "flash_bytes": round(
            values["stm32_flash_program_bytes"], 2
        ),
        "stack_bytes": round(
            values["stm32_peak_stack_bytes"], 2
        ),
        "deadline_met": int(
            predicted_time <= node["deadline_s"]
        ),
    })

    return result


def save_csv(path, rows):
    fields = list(dict.fromkeys(
        key for row in rows for key in row
    ))

    with path.open("w", newline="", encoding="utf-8") as file:
        writer = csv.DictWriter(
            file,
            fieldnames=fields,
        )
        writer.writeheader()
        writer.writerows(rows)


def summarize(rows):
    summary = []

    for version in ("V3", "V4"):
        selected_rows = [
            row for row in rows
            if row["version"] == version
        ]

        updated = [
            row for row in selected_rows
            if row["selected"] != "NONE"
        ]

        deadline_successes = sum(
            row["deadline_met"] == 1
            for row in updated
        )

        summary.append({
            "version": version,
            "nodes": len(selected_rows),
            "selected_nodes": len(updated),
            "correct_rejections": sum(
                row["outcome"] == "correct_rejection"
                for row in selected_rows
            ),
            "constraint_violations": sum(
                row["outcome"] == "constraint_violation"
                for row in selected_rows
            ),
            "deadlines_met": deadline_successes,
            "deadlines_evaluated": len(updated),
            "average_predicted_time_s": (
                round(statistics.mean(
                    row["predicted_time_s"]
                    for row in updated
                ), 3)
                if updated else ""
            ),
            "total_transfer_bytes": round(sum(
                row["transfer_bytes"]
                for row in updated
            ), 2),
            "method_counts": dict(Counter(
                row["selected"]
                for row in selected_rows
            )),
        })

    return summary


def main():
    parser = argparse.ArgumentParser()

    parser.add_argument("--nodes", type=int, default=100)
    parser.add_argument("--seed", type=int, default=20261121)
    parser.add_argument(
        "--heterogeneous",
        action="store_true",
    )

    args = parser.parse_args()

    if args.nodes < 1:
        parser.error("--nodes must be positive")

    nodes = generate_nodes(
        args.nodes,
        args.seed,
        args.heterogeneous,
    )

    benchmarks = {
        scenario: load_benchmarks(scenario)
        for scenario in "ABCD"
    }

    results = []

    for node in nodes:
        for version in ("V3", "V4"):
            selected = select_method(version, node)

            result = evaluate(
                node,
                version,
                selected,
                benchmarks[node["scenario"]],
            )

            results.append(result)

    output_folder = ROOT / "Experimental_Data" / "V4_Experiments"
    output_folder.mkdir(exist_ok=True)

    label = (
        "heterogeneous"
        if args.heterogeneous
        else "homogeneous"
    )

    results_path = (
        output_folder / f"100_nodes_{label}_results.csv"
    )

    summary_path = (
        output_folder / f"100_nodes_{label}_summary.csv"
    )

    save_csv(results_path, results)
    save_csv(summary_path, summarize(results))

    print(f"\nCompleted {len(nodes)} simulated nodes.")
    print(f"Decisions evaluated: {len(results)}")
    print(f"Results: {results_path}")
    print(f"Summary: {summary_path}")


if __name__ == "__main__":
    main()
