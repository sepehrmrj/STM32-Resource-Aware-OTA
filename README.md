\# Resource-Aware Optimization of Over-the-Air Firmware Updates for STM32-Based IoT Devices



\*\*Concordia University\*\*

Department of Electrical and Computer Engineering

\*\*Supervisor:\*\* Dr. Dongyu Qiu

\*\*November 2026\*\*



\## 1. Project Overview



This research develops a resource-aware optimization framework for Over-the-Air (OTA) firmware updates in resource-constrained IoT devices.



The framework dynamically selects an appropriate firmware update method based on network throughput, hardware resource constraints, and update urgency.



\## 2. System Architecture



```text

PC / Python Optimization Framework

\&#x20;             |

\&#x20;        Wi-Fi / HTTP

\&#x20;             |

\&#x20;       ESP32 Gateway

\&#x20;             |

\&#x20;       UART (115200 baud)

\&#x20;             |

\&#x20;    STM32F429 Bootloader

\&#x20;             |

\&#x20;    Firmware Installation

```



\## 3. Implemented OTA Methods



\- \*\*FULL:\*\* Complete firmware image transmission.

\- \*\*COMPRESSED:\*\* LZ4-based firmware compression.

\- \*\*BSDIFF:\*\* Delta updating using a custom BSD1 format.

\- \*\*XDELTA:\*\* Delta updating using a custom XDL1 format.



\## 4. Optimization Framework



The decision algorithm was developed through four successive versions:



| Version | Contribution |

|---|---|

| V1 | Weighted multi-objective optimization |

| V2 | Network-aware update-time prediction |

| V3 | Hardware-aware feasibility constraints |

| V4 | Adaptive resource-aware weighting |



The optimization framework considers:



\- Total update time

\- Communication volume

\- Flash programming requirements

\- Peak stack consumption

\- Artifact storage constraints

\- Update urgency



\## 5. Repository Structure



| File or Directory | Description |

|---|---|

| `Bootloader/` | STM32F429 OTA bootloader |

| `esp32\\\_project/` | ESP32 communication gateway |

| `ota\\\_prj/` | STM32 application firmware |

| `V4\\\_Experiments/` | Experimental datasets and simulation results |

| `artifacts\\\_v3/` | Generated OTA artifacts |

| `ota\\\_decision\\\*.py` | Optimization algorithm implementations |

| `ota\\\_benchmark\\\_integrated.py` | Hardware benchmarking framework |

| `ota\\\_artifact\\\_generator.py` | Firmware artifact generation |

| `ota\\\_sensitivity.py` | Adaptive coefficient sensitivity analysis |

| `simulate\\\_100\\\_nodes.py` | Multi-node simulation |

| `simulate\\\_shared\\\_network\\\_v2.py` | Shared-network simulation |



\## 6. Experimental Results



| Performance Metric | V3 | V4 |

|---|---:|---:|

| Homogeneous network deadlines met | 62/100 | 71/100 |

| Heterogeneous network deadlines met | 41/65 | 46/65 |

| Infeasible nodes rejected | 35 | 35 |

| Modeled resource violations | 0 | 0 |



Adaptive optimization improved simulated deadline compliance while introducing additional communication costs.



\## 7. Development Environment



\- STM32F429 Discovery

\- ESP32

\- STM32CubeIDE

\- ESP-IDF

\- Embedded C

\- Python 3

\- Git



\## 8. Limitations and Future Work



\- Improved update-time prediction

\- Complete power-loss recovery

\- Firmware authentication and anti-rollback protection

\- Joint bandwidth allocation and update scheduling

\- More comprehensive RAM and Flash endurance characterization



\## 9. Research Purpose



This repository serves as the implementation and experimental archive of the research project conducted at Concordia University. It provides the source code, optimization algorithms, firmware artifacts, and experimental datasets supporting the research findings.



The 100-node experiments are simulations calibrated using physical hardware measurements.

