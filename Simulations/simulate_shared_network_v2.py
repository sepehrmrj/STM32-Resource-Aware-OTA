
import csv
import statistics
from pathlib import Path

from simulate_100_nodes import (
    generate_nodes,
    load_benchmarks,
    select_method,
)

ROOT = Path(__file__).resolve().parent.parent
OUTPUT = ROOT / "Experimental_Data" / "V4_Experiments"
OUTPUT.mkdir(exist_ok=True)

REFERENCE_BPS = 4700.0
GATEWAY_BPS = 15000.0  # Assumed capacity, not measured

CONCURRENCIES = (1, 5, 10, 25, 100)


def save(name, rows):
    with (OUTPUT / name).open(
        "w", newline="", encoding="utf-8"
    ) as f:
        writer = csv.DictWriter(
            f, fieldnames=list(rows[0])
        )
        writer.writeheader()
        writer.writerows(rows)


def run(nodes, benchmarks, version, concurrency):
    rows = []
    batch_start = 0.0

    for start in range(0, len(nodes), concurrency):
        batch = nodes[start:start + concurrency]

        # Equal bandwidth allocation per batch
        shared_rate = GATEWAY_BPS / len(batch)
        batch_durations = []

        for node in batch:
            effective_rate = min(
                node["speed_Bps"], shared_rate
            )

            adjusted_node = dict(
                node, speed_Bps=effective_rate
            )

            selected = select_method(
                version, adjusted_node
            )

            if selected == "NONE":
                raise RuntimeError(
                    "Unexpected infeasible node: "
                    + node["node_id"]
                )

            values = benchmarks[node["scenario"]][selected]
            size = values["transfer_bytes"]

            device_time = (
                max(
                    0.0,
                    values["elapsed_s"]
                    - size / REFERENCE_BPS
                )
                + size / effective_rate
            )

            batch_durations.append(device_time)
            finish = batch_start + device_time

            rows.append({
                "version": version,
                "concurrency": concurrency,
                "node_id": node["node_id"],
                "scenario": node["scenario"],
                "method": selected,
                "effective_Bps": round(effective_rate, 3),
                "waiting_s": round(batch_start, 4),
                "device_update_s": round(device_time, 4),
                "finish_s": round(finish, 4),
                "device_deadline_s": node["deadline_s"],
                "device_deadline_met": int(
                    device_time <= node["deadline_s"]
                ),
                "arrival_deadline_met": int(
                    finish <= node["deadline_s"]
                ),
                "transfer_bytes": round(size, 2),
            })

        # Next batch starts after its slowest update
        batch_start += max(batch_durations)

    return rows, batch_start


def main():
    nodes = generate_nodes(
        100, 20261121, heterogeneous=False
    )

    benchmarks = {
        scenario: load_benchmarks(scenario)
        for scenario in "ABCD"
    }

    details = []
    summaries = []

    for concurrency in CONCURRENCIES:
        for version in ("V3", "V4"):
            rows, fleet_time = run(
                nodes, benchmarks, version, concurrency
            )

            details.extend(rows)

            summaries.append({
                "version": version,
                "concurrency": concurrency,
                "nodes": len(rows),
                "device_deadlines_met": sum(
                    r["device_deadline_met"] for r in rows
                ),
                "arrival_deadlines_met": sum(
                    r["arrival_deadline_met"] for r in rows
                ),
                "mean_device_update_s": round(
                    statistics.mean(
                        r["device_update_s"] for r in rows
                    ), 3
                ),
                "mean_waiting_s": round(
                    statistics.mean(
                        r["waiting_s"] for r in rows
                    ), 3
                ),
                "fleet_completion_s": round(
                    fleet_time, 3
                ),
                "total_transfer_bytes": round(
                    sum(r["transfer_bytes"] for r in rows),
                    2
                ),
            })

            print(
                f"{version} concurrency {concurrency}: "
                f"fleet {fleet_time:.2f}s; "
                f"device deadlines "
                f'{summaries[-1]["device_deadlines_met"]}/100'
            )

    save("shared_network_v2_results.csv", details)
    save("shared_network_v2_summary.csv", summaries)

    print(
        "Saved shared_network_v2_results.csv "
        "and shared_network_v2_summary.csv"
    )

    print(
        "Model: equal bandwidth per batch; "
        "unused bandwidth is not redistributed."
    )


if __name__ == "__main__":
    main()
