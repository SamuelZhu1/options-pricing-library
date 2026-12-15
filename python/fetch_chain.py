"""Save today's option chains to SQLite.

    python fetch_chain.py AAPL NVDA --db chains.db [--max-expiries 6]

Yahoo Finance data through yfinance: free and delayed, fine for end-of-day marks.
Each run appends one snapshot; a symbol that fails is retried 3 times, then skipped
(yesterday's snapshot stays the latest for it).
"""
import argparse
import datetime as dt
import sqlite3
import sys
import time

SCHEMA = """
CREATE TABLE IF NOT EXISTS chains (
    snapshot_ts TEXT, symbol TEXT, expiry TEXT, strike REAL, type TEXT,
    bid REAL, ask REAL, last REAL, volume REAL, open_interest REAL,
    underlying_px REAL, div_yield REAL
);
CREATE INDEX IF NOT EXISTS chains_lookup ON chains(symbol, snapshot_ts);
"""


def fetch(symbol, max_expiries):
    import yfinance as yf

    tk = yf.Ticker(symbol)
    spot = float(tk.fast_info["last_price"])
    div = float(tk.info.get("dividendYield") or 0.0)
    if div > 1:  # some yfinance versions report percent
        div /= 100
    rows = []
    for expiry in tk.options[:max_expiries]:
        chain = tk.option_chain(expiry)
        for kind, frame in (("call", chain.calls), ("put", chain.puts)):
            for r in frame.itertuples():
                rows.append((symbol, expiry, float(r.strike), kind, float(r.bid or 0), float(r.ask or 0),
                             float(r.lastPrice or 0), float(r.volume or 0) if r.volume == r.volume else 0.0,
                             float(r.openInterest or 0) if r.openInterest == r.openInterest else 0.0, spot, div))
    return rows


def main(argv=None):
    ap = argparse.ArgumentParser()
    ap.add_argument("symbols", nargs="+")
    ap.add_argument("--db", default="chains.db")
    ap.add_argument("--max-expiries", type=int, default=6)
    args = ap.parse_args(argv)
    con = sqlite3.connect(args.db)
    con.executescript(SCHEMA)
    ts = dt.datetime.now(dt.timezone.utc).isoformat(timespec="seconds")
    failed = []
    for sym in args.symbols:
        for attempt in range(3):
            try:
                rows = fetch(sym, args.max_expiries)
                con.executemany("INSERT INTO chains VALUES (?,?,?,?,?,?,?,?,?,?,?,?)", [(ts, *r) for r in rows])
                con.commit()
                print(f"{sym}: {len(rows)} quotes")
                break
            except Exception as exc:  # network errors, rate limits, empty chains
                print(f"{sym}: attempt {attempt + 1} failed: {exc}", file=sys.stderr)
                time.sleep(2 ** attempt)
        else:
            failed.append(sym)
    return 1 if failed else 0


if __name__ == "__main__":
    sys.exit(main())
