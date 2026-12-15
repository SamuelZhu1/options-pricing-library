#!/usr/bin/env bash
# Daily after the close (cron: 30 21 * * 1-5): save chains, then mark positions.
set -euo pipefail
cd "$(dirname "$0")/.."
SYMBOLS="${SYMBOLS:-$(cut -d, -f1 positions.csv | tail -n +2 | sort -u | tr '\n' ' ')}"
export PYTHONPATH="build:python${PYTHONPATH:+:$PYTHONPATH}"
mkdir -p marks
python3 python/fetch_chain.py $SYMBOLS --db chains.db
python3 python/mark.py --positions positions.csv --db chains.db --compare --out "marks/$(date +%F).csv"
