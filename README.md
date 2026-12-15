# Options Pricing Library

A C++20 pricer I use to decide how to bet against a stock. When a stock has run up a lot I
usually short it, but a put makes the same bet with the loss capped at the premium. This
library tells me what volatility the market is charging for that put, what it should be
worth, and how its value moves (the Greeks), and it marks my positions to market each day.

## What's in it
- Black-Scholes with a continuous dividend yield, analytic Greeks.
- Crank-Nicolson finite differences in log-spot for American and European options, with
  Rannacher start-up and Brennan-Schwartz early exercise.
- Cox-Ross-Rubinstein binomial tree as an independent reference for American prices.
- Monte Carlo under a volatility term structure (piecewise-constant vol per pillar), with
  antithetic paths and a control variate.
- Reverse-mode AAD (adjoint algorithmic differentiation) with an operator-overloading tape:
  every sensitivity of a Monte Carlo price in one backward sweep per path, with the tape
  rewound after each path so memory stays one path long.
- Implied volatility: Newton with a Brent fallback, no-arbitrage bounds, and an explicit
  "no time value" result instead of a made-up vol.
- `pyopl` Python module (pybind11), `fetch_chain.py` (Yahoo option chains into SQLite),
  `mark.py` (marks positions, Greeks, model comparison, CSV/Excel), `nightly.sh` for cron.

```
fetch_chain.py (yfinance) --> chains.db (SQLite) --> mark.py --pybind11--> libopl (C++)
positions.csv ------------------------------------^        |
                                                            v
                                                 marks/YYYY-MM-DD.csv | .xlsx
```

## Build and test
```
cmake -S . -B build -DOPL_BUILD_PYTHON=ON && cmake --build build -j
ctest --test-dir build                       # 22 GoogleTest tests
PYTHONPATH=build python -m pytest tests/python  # 4 pytest tests
./build/bench results/bench.json             # every number below
./build/price_cli put american 100 105 0.5 0.3 0.05 0
```

## Results
Intel Xeon 2.3 GHz cloud VM, one thread, `-O2`, from `results/bench.json`.

**American put** (S=K=100, 1 year, vol 30%, r 5%) against a 20,000-step binomial reference:

| Grid | Finite-difference error | Time | Binomial (same steps) error | Time |
|---|---|---|---|---|
| 200x200 | 4.6e-3 | 0.5 ms | 6.9e-3 | 0.02 ms |
| 400x400 | 1.3e-3 | 2.0 ms | 3.5e-3 | 0.08 ms |
| 800x800 | 3.9e-4 | 7.7 ms | 1.7e-3 | 0.28 ms |

The tree is faster for a single price at this accuracy. The PDE earns its cost elsewhere: one
solve gives delta, gamma and theta at every spot on the grid, and its error falls 4x per grid
doubling (second order) where the tree's falls 2x.

**Rannacher start-up**: with large time steps (3-month put, 400 nodes, 50 steps) plain
Crank-Nicolson's Gamma rings near the strike: worst error 122% of the true peak Gamma. Two
implicit half-step pairs at the start bring it to 0.02%.

**Monte Carlo variance reduction** (1-year ATM put, 200,000 payoffs): antithetic 2.1x,
control variate 2.6x, both together 10.3x lower variance than plain.

**AAD vs bump-and-reprice**: a 1-year put under a 12-pillar monthly vol term structure,
252 daily steps, 100,000 paths, 15 inputs (spot, rate, dividend yield, 12 vols). AAD gets all
15 sensitivities in about 2.1x the time of one price; central bump-and-reprice needs 31 runs.
AAD is about 15x faster (14.7x to 16.4x over runs), and the two agree to 0.12%.

**Implied vol**: 1,332 of 1,332 quotes on a test grid solved, 6.7 iterations on average, worst
vol error 2e-10, under 1 microsecond each.

**Model switch impact** (`python/model_impact.py`, 390 puts and calls, spot 100, strikes 70
to 130, 1 month to 2 years, vols 20/30/40%, r 5%, marks under 5 cents left out of the summary):
marking American puts with European Black-Scholes instead of the finite-difference pricer
puts them too low by 3.6% on average out of the money, 4.5% near the money and 6.6% in the
money, and by up to 23% (a 2-year put struck at 130, where the American mark is exercise
value). Calls with no dividend agree to 0.09%, as they should. Output in
`results/model_impact.xlsx`.

Real bugs found along the way are in [docs/bugs.md](docs/bugs.md).

## Daily marks
```
cp positions.example.csv positions.csv   # symbol,type,strike,expiry,qty,entry_px
pip install yfinance openpyxl
scripts/nightly.sh                        # or cron: 30 21 * * 1-5
```
`mark.py --compare` also re-marks each option at a single at-the-money vol per expiry, which
shows how much a flat-vol model would misprice the out-of-the-money puts I actually buy.

## Limits
Dividends are a continuous yield, not discrete cash dividends. Rates are one flat number.
Yahoo quotes are delayed and sometimes stale, which is why quotes with no bid or no time value
are skipped instead of forced through the solver.
