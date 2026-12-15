import datetime as dt
import sqlite3
import sys
from pathlib import Path

import pytest

sys.path.insert(0, str(Path(__file__).resolve().parents[2] / "python"))
import pyopl  # noqa: E402
import fetch_chain  # noqa: E402
import mark  # noqa: E402

ASOF = dt.datetime(2026, 12, 11, 21, 0, tzinfo=dt.timezone.utc)
EXPIRY = "2027-03-19"
SPOT, RATE, DIV = 100.0, 0.04, 0.005


def smile(k):
    # puts below spot carry more vol, like a real equity skew
    return 0.25 + 0.002 * max(0.0, 100 - k) - 0.0005 * max(0.0, k - 100)


@pytest.fixture
def db(tmp_path):
    con = sqlite3.connect(tmp_path / "chains.db")
    con.executescript(fetch_chain.SCHEMA)
    t = mark.years_to(EXPIRY, ASOF)
    rows = []
    for k in range(80, 125, 5):
        for kind in ("call", "put"):
            px = pyopl.price(kind, "american", SPOT, k, t, smile(k), RATE, DIV)["price"]
            bid, ask = (px - 0.02, px + 0.02) if px > 0.05 else (0.0, 0.05)
            rows.append((ASOF.isoformat(), "TEST", EXPIRY, float(k), kind, bid, ask, px, 10, 100, SPOT, DIV))
    con.executemany("INSERT INTO chains VALUES (?,?,?,?,?,?,?,?,?,?,?,?)", rows)
    con.commit()
    return con


def test_american_price_matches_binomial():
    fd = pyopl.price("put", "american", 100, 105, 0.5, 0.3, 0.05)["price"]
    assert fd == pytest.approx(pyopl.crr("put", "american", 100, 105, 0.5, 0.3, 0.05, 0.0, 5000), abs=3e-3)


def test_implied_vol_recovers_the_smile(db):
    positions = [{"symbol": "TEST", "type": "put", "strike": "90", "expiry": EXPIRY, "qty": "2", "entry_px": "1.00"}]
    marks, health = mark.mark(positions, db, RATE, compare=False)
    assert marks[0]["iv"] == pytest.approx(smile(90), abs=2e-3)
    ok, total = health["TEST"]
    assert total == 18 and ok == total - sum(1 for k in range(80, 125, 5) for kind in ("call", "put")
                                              if pyopl.price(kind, "american", SPOT, k, mark.years_to(EXPIRY, ASOF),
                                                             smile(k), RATE, DIV)["price"] <= 0.05)


def test_stock_and_option_pnl(db):
    positions = [
        {"symbol": "TEST", "type": "stock", "strike": "", "expiry": "", "qty": "-20", "entry_px": "104"},
        {"symbol": "TEST", "type": "put", "strike": "100", "expiry": EXPIRY, "qty": "1", "entry_px": "3.00"},
    ]
    marks, _ = mark.mark(positions, db, RATE, compare=False)
    assert marks[0]["mtm_pnl"] == pytest.approx(-20 * (SPOT - 104))
    assert marks[0]["delta"] == -20
    put = marks[1]
    assert put["mtm_pnl"] == pytest.approx(100 * (put["mark"] - 3.00))
    assert -100 < put["delta"] < 0  # one long put contract: between -100 and 0 shares


def test_flat_vol_undervalues_downside_puts(db):
    # the 85 put trades at a higher vol than at-the-money, so a flat-vol model marks it lower
    positions = [{"symbol": "TEST", "type": "put", "strike": "85", "expiry": EXPIRY, "qty": "1", "entry_px": "0.5"}]
    marks, _ = mark.mark(positions, db, RATE, compare=True)
    assert marks[0]["model_impact"] < 0
