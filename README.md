# Warehouse Order Picking Optimization (Batching & Routing) in C11

**PPS Course Project 36** — A modular ISO C11 optimizer that loads a 24-product warehouse catalog and 1,000 customer orders from CSV, groups orders into weight/volume-constrained batches using First-Fit Decreasing (FFD), and routes pickers across a 2D warehouse grid using **Nearest-Neighbor** and **Clarke-Wright Savings** heuristics.

## Verified 1,000-Order C11 Benchmark Results

| Strategy | Pick Runs | Total Stops | Total Distance | Est. Picking Time | Distance Saved |
| :--- | ---: | ---: | ---: | ---: | ---: |
| Single-Order Picking (Baseline) | 1,000 | 3,033 | 49,876.0 m | 1,450.97 min | 0.0% |
| Batched + Nearest-Neighbor | 339 | 2,584 | 21,680.0 m | 947.11 min | 56.5% |
| **Batched + Clarke-Wright Savings** | **339** | **2,584** | **20,988.0 m** | **937.50 min** | **57.9%** |

*Picker Constraints: 25.0 kg max weight, 60.0 L max volume (4 oversized orders skipped). Total C11 execution time: **2.53 ms**.*

## Repository Structure

```text
warehouse-picking-c/
├── src/
│   └── warehouse_optimizer.c      # ISO C11 batching & routing engine
├── data/
│   ├── products.csv               # 24 SKUs mapped to 6x8 warehouse grid
│   └── orders_1000.csv            # 1,000 customer orders (3,033 line items)
├── web/
│   ├── index.html                 # Static HTML/CSS/JS visualizer & simulator
│   └── results_1000.json          # JSON output exported by C11 binary
├── docs/
│   └── Warehouse_Order_Picking_Optimization_C.pdf
├── index.html                     # Root copy for 1-click GitHub Pages hosting
├── Makefile
├── .gitignore
├── LICENSE
└── README.md
```

## Quick Start (Build & Run C11 Engine)

```bash
make run
```

Or compile manually:

```bash
gcc -Wall -Wextra -O2 -std=c11 src/warehouse_optimizer.c -o warehouse_optimizer
./warehouse_optimizer data/products.csv data/orders_1000.csv web/results_1000.json
```

## Deploying the Frontend on GitHub Pages

1. Push all files in this repository to GitHub (`main` branch).
2. Open **Settings -> Pages** in your repository.
3. Under **Build and deployment**, select **Deploy from a branch** -> `main` -> `/ (root)` and click **Save**.
4. Your live site will publish at `https://<your-username>.github.io/<repo-name>/`.
