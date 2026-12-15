"""Mark my positions to market from the latest saved chain.

    python mark.py --positions positions.csv --db chains.db [--rate 0.04] [--compare] [--out marks.csv]

For each option position: mid price from bid/ask, implied volatility (American, by the
finite-difference pricer), Greeks at that volatility, and mark-to-market profit and loss
against the entry price. --compare re-marks every option at one flat volatility per expiry
(the at-the-money implied vol) and reports how much the mark moves: the mark-to-market
impact of switching from the market smile to flat-vol Black-Scholes.
"""
import argparse
import csv
import datetime as dt
import sqlite3
import sys

import pyopl

CONTRACT = 100  # shares per option contract


def years_to(expiry, asof):
    # options stop trading at the close on expiry day; count calendar time to 4 pm
    end = dt.datetime.fromisoformat(expiry + "T21:00:00+00:00")
    return max((end - asof).total_seconds() / (365.0 * 24 * 3600), 1e-4)


def load_chain(con, symbol):
    ts = con.execute("SELECT MAX(snapshot_ts) FROM chains WHERE symbol=?", (symbol,)).fetchone()[0]
    if ts is None:
        raise SystemExit(f"no saved chain for {symbol}")
    rows = con.execute(
        "SELECT expiry, strike, type, bid, ask, underlying_px, div_yield FROM chains WHERE symbol=? AND snapshot_ts=?",
        (symbol, ts)).fetchall()
    return dt.datetime.fromisoformat(ts), rows


def usable(bid, ask):
    return bid > 0 and ask >= bid


def quote_iv(row, asof, rate):
    expiry, strike, kind, bid, ask, spot, div = row
    if not usable(bid, ask):
        return "no_bid"
    return pyopl.implied_vol(0.5 * (bid + ask), kind, "american", spot, strike, years_to(expiry, asof), rate, div)


def atm_vols(rows, asof, rate):
    """At-the-money implied vol per expiry: the put and call at the strike nearest spot."""
    out = {}
    for expiry in sorted({r[0] for r in rows}):
        same = [r for r in rows if r[0] == expiry]
        spot = same[0][5]
        k = min({r[1] for r in same}, key=lambda s: abs(s - spot))
        vols = [v for r in same if r[1] == k for v in [quote_iv(r, asof, rate)] if isinstance(v, float)]
        if vols:
            out[expiry] = sum(vols) / len(vols)
    return out


def mark(positions, con, rate, compare):
    marks, health = [], {}
    by_symbol = {}
    for p in positions:
        by_symbol.setdefault(p["symbol"], []).append(p)
    for symbol, plist in by_symbol.items():
        asof, rows = load_chain(con, symbol)
        spot, div = rows[0][5], rows[0][6]
        ivs = [quote_iv(r, asof, rate) for r in rows]
        health[symbol] = (sum(isinstance(v, float) for v in ivs), len(rows))
        flat = atm_vols(rows, asof, rate) if compare else {}
        for p in plist:
            qty, entry = float(p["qty"]), float(p["entry_px"])
            if p["type"] == "stock":
                marks.append({"symbol": symbol, "position": "stock", "qty": qty, "mark": spot, "iv": "",
                              "delta": qty, "gamma": 0.0, "vega": 0.0, "theta": 0.0, "mtm_pnl": qty * (spot - entry),
                              "flat_vol_mark": "", "model_impact": ""})
                continue
            key = (p["expiry"], float(p["strike"]), p["type"])
            row = next((r for r in rows if (r[0], r[1], r[2]) == key), None)
            if row is None:
                print(f"{symbol} {key}: not in today's chain", file=sys.stderr)
                continue
            mid = 0.5 * (row[3] + row[4])
            t = years_to(p["expiry"], asof)
            iv = quote_iv(row, asof, rate)
            if not isinstance(iv, float):
                print(f"{symbol} {key}: no implied vol ({iv}), marked at mid without Greeks", file=sys.stderr)
                g = {"delta": 0.0, "gamma": 0.0, "vega": 0.0, "theta": 0.0}
            else:
                g = pyopl.price(p["type"], "american", spot, key[1], t, iv, rate, div)
            n = qty * CONTRACT
            m = {"symbol": symbol, "position": f"{p['type']} {key[1]:g} {p['expiry']}", "qty": qty, "mark": mid,
                 "iv": iv if isinstance(iv, float) else "", "delta": n * g["delta"], "gamma": n * g["gamma"],
                 "vega": n * g["vega"] / 100, "theta": n * g["theta"] / 365, "mtm_pnl": n * (mid - entry),
                 "flat_vol_mark": "", "model_impact": ""}
            if compare and p["expiry"] in flat:
                fv = pyopl.price(p["type"], "american", spot, key[1], t, flat[p["expiry"]], rate, div)["price"]
                m["flat_vol_mark"] = fv
                m["model_impact"] = n * (fv - mid)
            marks.append(m)
    return marks, health


def main(argv=None):
    ap = argparse.ArgumentParser()
    ap.add_argument("--positions", required=True)
    ap.add_argument("--db", default="chains.db")
    ap.add_argument("--rate", type=float, default=0.04, help="risk-free rate, continuously compounded")
    ap.add_argument("--compare", action="store_true")
    ap.add_argument("--out", help="write marks to .csv or .xlsx")
    args = ap.parse_args(argv)
    with open(args.positions, newline="") as f:
        positions = list(csv.DictReader(f))
    marks, health = mark(positions, sqlite3.connect(args.db), args.rate, args.compare)
    for sym, (ok, total) in health.items():
        print(f"{sym}: implied vol solved for {ok} of {total} quotes")
    cols = ["symbol", "position", "qty", "mark", "iv", "delta", "gamma", "vega", "theta", "mtm_pnl", "flat_vol_mark",
            "model_impact"]
    print(" | ".join(cols))
    for m in marks:
        print(" | ".join(f"{m[c]:.4f}" if isinstance(m[c], float) else str(m[c]) for c in cols))
    tot = {c: sum(m[c] for m in marks if isinstance(m[c], float)) for c in ("delta", "vega", "theta", "mtm_pnl")}
    print("book: " + ", ".join(f"{k} {v:.2f}" for k, v in tot.items()))
    if args.out:
        if args.out.endswith(".xlsx"):
            from openpyxl import Workbook

            wb = Workbook()
            ws = wb.active
            ws.append(cols)
            for m in marks:
                ws.append([m[c] for c in cols])
            wb.save(args.out)
        else:
            with open(args.out, "w", newline="") as f:
                w = csv.DictWriter(f, fieldnames=cols)
                w.writeheader()
                w.writerows(marks)
    return 0


if __name__ == "__main__":
    sys.exit(main())
