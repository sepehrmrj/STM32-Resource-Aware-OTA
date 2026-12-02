
import csv
import statistics
from pathlib import Path

from simulate_100_nodes import (
    load_benchmarks,
    generate_nodes,
    select_method,
)

ROOT = Path(__file__).resolve().parent.parent
OUT = ROOT / "Experimental_Data" / "V4_Experiments"
OUT.mkdir(exist_ok=True)

# Assumed shared gateway bandwidth
GATEWAY_BPS = 15000.0
REFERENCE_BPS = 4700.0

CONCURRENCIES = (1, 5, 10, 25, 100)


def experiment(concurrency, version, nodes, benchmarks):
    results = []
    clock = 0.0

    for start in range(0, len(nodes), concurrency):
        batch = nodes[start:start + concurrency]

        # Equal bandwidth sharing
        rate_share = GATEWAY_BPS / len(batch)

        durations = []
        batch_rows = []

        for node in batch:
            effective = min(node["speed_Bps"], rate_share)

            choice_node = dict(
                node,
                speed_Bps=effective
            )

            method = select_method(version, choice_node)

            if method == "NONE":
                batch_rows.append(dict(
                    version=version,
                    concurrency=concurrency,
                    node_id=node["node_id"],
                    scenario=node["scenario"],
                    selected=method,
                    effective_Bps=effective,
                    finish_s="",
                    deadline_s=node["deadline_s"],
                    deadline_met="",
                    transfer_bytes=0
                ))
                continue

            measured = benchmarks[node["scenario"]][method]

            size = measured["transfer_bytes"]

            duration = (
                max(
                    0,
                    measured["elapsed_s"]
                    - size / REFERENCE_BPS
                )
                + size / effective
            )

            durations.append(duration)

            batch_rows.append(dict(
                version=version,
                concurrency=concurrency,
                node_id=node["node_id"],
                scenario=node["scenario"],
                selected=method,
                effective_Bps=round(effective, 2),
                finish_s=round(clock + duration, 4),
                deadline_s=node["deadline_s"],
                deadline_met=int(
                    clock + duration <= node["deadline_s"]
                ),
                transfer_bytes=round(size, 2)
            ))

        results.extend(batch_rows)

        # Next batch starts after current batch finishes
        clock += max(durations, default=0.0)

    return results, clock


def main():
    nodes = generate_nodes(
        100,
        20261121,
        heterogeneous=False
    )

    benchmarks = {
        scenario: load_benchmarks(scenario)
        for scenario in "ABCD"
    }

    all_rows = []
    summaries = []

    for concurrency in CONCURRENCIES:
        for version in ("V3", "V4"):

            rows, makespan = experiment(
                concurrency,
                version,
                nodes,
                benchmarks
            )

            all_rows.extend(rows)

            completed = [
                r for r in rows
                if r["selected"] != "NONE"
            ]

            summaries.append(dict(
                version=version,
                concurrency=concurrency,
                nodes=len(rows),
                selected=len(completed),
                deadline_met=sum(
                    r["deadline_met"] == 1
                    for r in completed
                ),
                fleet_completion_s=round(makespan, 3),
                total_bytes=round(
                    sum(r["transfer_bytes"] for r in rows),
                    2
                ),
                mean_node_finish_s=(
                    round(
                        statistics.mean(
                            r["finish_s"] for r in completed
                        ),
                        3
                    )
                    if completed else ""
                )
            ))

            print(
                version,
                "concurrency",
                concurrency,
                "fleet seconds",
                round(makespan, 2)
            )

    for filename, rows in (
        ("shared_network_results.csv", all_rows),
        ("shared_network_summary.csv", summaries),
    ):

        with (OUT / filename).open(
            "w",
            newline="",
            encoding="utf-8"
        ) as f:

            writer = csv.DictWriter(
                f,
                fieldnames=list(rows[0])
            )

            writer.writeheader()
            writer.writerows(rows)

    print(
        "Saved shared_network_results.csv "
        "and shared_network_summary.csv "
        "in V4_Experiments"
    )


if __name__ == "__main__":
    main()
