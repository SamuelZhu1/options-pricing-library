// Implied volatility: the volatility at which the model price matches a market price.
// Newton's method on Black-Scholes (fast, uses vega) with a bracketed Brent fallback, and a
// no-arbitrage check first: a price outside the model's bounds has no implied volatility,
// which is common for stale or wide quotes far from the money.
#pragma once

#include <cmath>
#include <functional>
#include <optional>

#include "opl/bs.hpp"
#include "opl/fd.hpp"
#include "opl/types.hpp"

namespace opl {

enum class IvStatus { Ok, BelowIntrinsic, AboveMax, NoTimeValue, NoConvergence };

struct IvResult {
    double vol = std::nan("");
    IvStatus status = IvStatus::NoConvergence;
    int iterations = 0;
};

// Brent's method on f over [a, b] with f(a), f(b) of opposite sign.
inline std::optional<double> brent(const std::function<double(double)>& f, double a, double b, double tol,
                                   int max_iter, int* iters = nullptr) {
    double fa = f(a), fb = f(b);
    if (fa * fb > 0) return std::nullopt;
    if (std::fabs(fa) < std::fabs(fb)) std::swap(a, b), std::swap(fa, fb);
    double c = a, fc = fa, d = b - a, e = d;
    for (int it = 1; it <= max_iter; ++it) {
        if (iters) *iters = it;
        if (fb == 0) return b;
        if (fb * fc > 0) c = a, fc = fa, d = e = b - a;
        if (std::fabs(fc) < std::fabs(fb)) a = b, b = c, c = a, fa = fb, fb = fc, fc = fa;
        const double m = 0.5 * (c - b);
        const double tol1 = 2 * 1e-16 * std::fabs(b) + 0.5 * tol;
        if (std::fabs(m) <= tol1) return b;
        if (std::fabs(e) >= tol1 && std::fabs(fa) > std::fabs(fb)) {
            double p, q, r;
            const double s = fb / fa;
            if (a == c) {
                p = 2 * m * s;
                q = 1 - s;
            } else {
                q = fa / fc;
                r = fb / fc;
                p = s * (2 * m * q * (q - r) - (b - a) * (r - 1));
                q = (q - 1) * (r - 1) * (s - 1);
            }
            if (p > 0) q = -q; else p = -p;
            if (2 * p < std::min(3 * m * q - std::fabs(tol1 * q), std::fabs(e * q))) {
                e = d;
                d = p / q;
            } else {
                d = m;
                e = m;
            }
        } else {
            d = m;
            e = m;
        }
        a = b;
        fa = fb;
        b += std::fabs(d) > tol1 ? d : (m > 0 ? tol1 : -tol1);
        fb = f(b);
    }
    return std::nullopt;
}

constexpr double kVolLo = 1e-4, kVolHi = 5.0;

// European implied volatility.
inline IvResult implied_vol(double price, const Option& o, Market m, double tol = 1e-10) {
    IvResult res;
    const double dr = std::exp(-m.rate * o.expiry), dq = std::exp(-m.div * o.expiry);
    const double fwd_intr = o.type == OptionType::Call ? m.spot * dq - o.strike * dr : o.strike * dr - m.spot * dq;
    const double lower = std::max(fwd_intr, 0.0);
    const double upper = o.type == OptionType::Call ? m.spot * dq : o.strike * dr;
    if (price < lower) return res.status = IvStatus::BelowIntrinsic, res;
    if (price >= upper) return res.status = IvStatus::AboveMax, res;
    // A deep in-the-money price that is intrinsic value up to rounding carries no
    // information about volatility: every vol reprices it to the last digit.
    if (price - lower < 1e-9 * std::max(1.0, m.spot)) return res.status = IvStatus::NoTimeValue, res;

    auto f = [&](double v) {
        m.vol = v;
        return bs_price(o, m) - price;
    };
    // Newton from a start near the inflection point, falling back to Brent if a step
    // leaves the bracket or stalls.
    double v = std::sqrt(2 * std::fabs(std::log(m.spot / o.strike) + (m.rate - m.div) * o.expiry) / o.expiry);
    if (!(v > 0.05 && v < 2.0)) v = 0.3;
    for (int it = 1; it <= 20; ++it) {
        m.vol = v;
        const double diff = bs_price(o, m) - price;
        const double vega = bs_greeks(o, m).vega;
        res.iterations = it;
        if (std::fabs(diff) < tol) return res.vol = v, res.status = IvStatus::Ok, res;
        if (vega < 1e-8) break;
        const double next = v - diff / vega;
        if (!(next > kVolLo && next < kVolHi)) break;
        v = next;
    }
    int it = 0;
    if (auto r = brent(f, kVolLo, kVolHi, 1e-12, 200, &it)) {
        res.vol = *r;
        res.status = IvStatus::Ok;
        res.iterations += it;
    }
    return res;
}

// American implied volatility: Brent on the finite-difference price (each try is one PDE
// solve, so this is ~10-20 solves).
inline IvResult implied_vol_american(double price, const Option& o, Market m, const FdConfig& cfg = {200, 200, 2, 5.0},
                                     double tol = 1e-7) {
    IvResult res;
    const double intrinsic = payoff(o.type, m.spot, o.strike);
    const double upper = o.type == OptionType::Call ? m.spot : o.strike;
    if (price <= intrinsic + 1e-12) return res.status = IvStatus::BelowIntrinsic, res;
    if (price >= upper) return res.status = IvStatus::AboveMax, res;
    auto f = [&](double v) {
        m.vol = v;
        return fd_price(o, m, cfg).price - price;
    };
    int it = 0;
    if (auto r = brent(f, 0.01, 3.0, tol, 100, &it)) {
        res.vol = *r;
        res.status = IvStatus::Ok;
    }
    res.iterations = it;
    return res;
}

}  // namespace opl
