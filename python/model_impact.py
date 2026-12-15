"""Mark-to-market impact of a model switch: American puts and calls marked with
European Black-Scholes instead of the Crank-Nicolson American pricer.

    python model_impact.py [--rate 0.05] [--div 0.0] [--out model_impact.csv|.xlsx]

Grid: spot 100, strikes 70 to 130, expiries 1 month to 2 years, vols 20/30/40%.
For each option it reports both marks and how far the Black-Scholes mark is from
the American one, then prints the worst case and the average by moneyness bucket.
"""
import argparse
import csv
import sys

import pyopl

STRIKES = list(range(70, 135, 5))
EXPIRIES = [1 / 12, 0.25, 0.5, 1.0, 2.0]
VOLS = [0.2, 0.3, 0.4]


def run(rate, div):
    rows = []
    for kind in ("put", "call"):
        for t in EXPIRIES:
            for vol in VOLS:
                for k in STRIKES:
                    amer = pyopl.price(kind, "american", 100.0, k, t, vol, rate, div, 400)["price"]
                    euro = pyopl.price(kind, "european", 100.0, k, t, vol, rate, div)["price"]
                    rows.append({"type": kind, "strike": k, "expiry_years": round(t, 4), "vol": vol,
                                 "american_mark": amer, "black_scholes_mark": euro,
                                 "impact": euro - amer, "impact_pct": 100.0 * (euro - amer) / amer if amer > 1e-6 else 0.0})
    return rows


def write(rows, path):
    if path.endswith(".xlsx"):
        from openpyxl import Workbook
        wb = Workbook()
        ws = wb.active
        ws.title = "model impact"
        ws.append(list(rows[0]))
        for r in rows:
            ws.append(list(r.values()))
        wb.save(path)
    else:
        with open(path, "w", newline="") as f:
            w = csv.DictWriter(f, fieldnames=list(rows[0]))
            w.writeheader()
            w.writerows(rows)


def main():
    p = argparse.ArgumentParser()
    p.add_argument("--rate", type=float, default=0.05)
    p.add_argument("--div", type=float, default=0.0)
    p.add_argument("--out", default="model_impact.csv")
    p.add_argument("--min-price", type=float, default=0.05)
    a = p.parse_args()
    rows = run(a.rate, a.div)
    write(rows, a.out)
    # sub-nickel marks are dominated by grid error in relative terms; leave them out of the summary
    puts = [r for r in rows if r["type"] == "put" and r["american_mark"] >= a.min_price]
    worst = min(puts, key=lambda r: r["impact_pct"])
    print(f"{len(rows)} options marked both ways -> {a.out}")
    print(f"worst put: K={worst['strike']} T={worst['expiry_years']} vol={worst['vol']}: "
          f"BS {worst['black_scholes_mark']:.4f} vs American {worst['american_mark']:.4f} ({worst['impact_pct']:.2f}%)")
    for lo, hi, name in [(70, 95, "out of the money"), (95, 105, "near the money"), (110, 130, "in the money")]:
        b = [r["impact_pct"] for r in puts if lo <= r["strike"] <= hi]
        print(f"puts {name} (K {lo}-{hi}): mean {sum(b)/len(b):.2f}%, worst {min(b):.2f}%")
    calls = [r for r in rows if r["type"] == "call" and r["american_mark"] >= a.min_price]
    print(f"calls (should match: no early exercise without dividends): worst {min(r['impact_pct'] for r in calls):.4f}%")


if __name__ == "__main__":
    sys.exit(main())
