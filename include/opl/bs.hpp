// Black-Scholes-Merton closed form for European options with a continuous dividend yield.
// Templated so the same code runs on double (pricing) and aad::Var (Greeks by AAD).
#pragma once

#include <cmath>

#include "opl/aad.hpp"
#include "opl/types.hpp"

namespace opl {

template <class T>
T bs_price(OptionType type, double strike, double expiry, const T& spot, const T& vol, const T& rate,
           const T& div) {
    const double t = expiry;
    const T sqt = vol * std::sqrt(t);
    const T df = exp(-rate * t);
    const T fwd = spot * exp((rate - div) * t);
    const T d1 = (log(fwd / strike) + 0.5 * sqt * sqt) / sqt;
    const T d2 = d1 - sqt;
    if (type == OptionType::Call) return df * (fwd * norm_cdf(d1) - strike * norm_cdf(d2));
    return df * (strike * norm_cdf(-d2) - fwd * norm_cdf(-d1));
}

inline double bs_price(const Option& o, const Market& m) {
    return bs_price<double>(o.type, o.strike, o.expiry, m.spot, m.vol, m.rate, m.div);
}

// Analytic Greeks. Theta is per year (dV/dt with calendar time moving forward).
inline Greeks bs_greeks(const Option& o, const Market& m) {
    const double t = o.expiry, s = m.spot, k = o.strike, v = m.vol, r = m.rate, q = m.div;
    const double sqt = v * std::sqrt(t);
    const double d1 = (std::log(s / k) + (r - q + 0.5 * v * v) * t) / sqt;
    const double d2 = d1 - sqt;
    const double dq = std::exp(-q * t), dr = std::exp(-r * t);
    const double pdf = norm_pdf(d1);
    Greeks g;
    g.gamma = dq * pdf / (s * sqt);
    g.vega = s * dq * pdf * std::sqrt(t);
    if (o.type == OptionType::Call) {
        g.delta = dq * norm_cdf(d1);
        g.theta = -s * dq * pdf * v / (2 * std::sqrt(t)) - r * k * dr * norm_cdf(d2) + q * s * dq * norm_cdf(d1);
        g.rho = k * t * dr * norm_cdf(d2);
    } else {
        g.delta = -dq * norm_cdf(-d1);
        g.theta = -s * dq * pdf * v / (2 * std::sqrt(t)) + r * k * dr * norm_cdf(-d2) - q * s * dq * norm_cdf(-d1);
        g.rho = -k * t * dr * norm_cdf(-d2);
    }
    return g;
}

// Greeks by one AAD reverse sweep through bs_price<Var>. Gamma comes from the analytic
// formula: first-order AAD gives first derivatives only.
inline Greeks bs_greeks_aad(const Option& o, const Market& m) {
    using aad::Tape;
    using aad::Var;
    Tape& tape = Tape::global();
    tape.clear();
    Var s(m.spot), v(m.vol), r(m.rate), q(m.div);
    Var px = bs_price<Var>(o.type, o.strike, o.expiry, s, v, r, q);
    tape.propagate(px.index());
    Greeks g;
    g.delta = s.adjoint();
    g.vega = v.adjoint();
    g.rho = r.adjoint();
    g.gamma = bs_greeks(o, m).gamma;
    // theta: AAD w.r.t. expiry would need expiry as a Var; use the analytic value
    g.theta = bs_greeks(o, m).theta;
    tape.clear();
    return g;
}

}  // namespace opl
