// Cox-Ross-Rubinstein binomial tree. Slow but simple and independent of the PDE solver,
// so it is the reference the finite-difference American prices are tested against.
#pragma once

#include <cmath>
#include <vector>

#include "opl/types.hpp"

namespace opl {

inline double crr_price(const Option& o, const Market& m, int steps) {
    const double dt = o.expiry / steps;
    const double u = std::exp(m.vol * std::sqrt(dt));
    const double d = 1.0 / u;
    const double p = (std::exp((m.rate - m.div) * dt) - d) / (u - d);
    const double disc = std::exp(-m.rate * dt);
    const bool american = o.exercise == Exercise::American;

    // spot at step n, node i is spot * u^(n - 2i); precompute every power once
    std::vector<double> pw(2 * steps + 1);
    for (int k = 0; k <= 2 * steps; ++k) pw[k] = m.spot * std::pow(u, k - steps);
    std::vector<double> v(steps + 1);
    for (int i = 0; i <= steps; ++i) v[i] = payoff(o.type, pw[steps + steps - 2 * i], o.strike);
    for (int n = steps - 1; n >= 0; --n) {
        for (int i = 0; i <= n; ++i) {
            double cont = disc * (p * v[i] + (1 - p) * v[i + 1]);
            if (american) {
                const double ex = payoff(o.type, pw[steps + n - 2 * i], o.strike);
                if (ex > cont) cont = ex;
            }
            v[i] = cont;
        }
    }
    return v[0];
}

// Average of N and N+1 steps damps CRR's odd/even oscillation.
inline double crr_price_smoothed(const Option& o, const Market& m, int steps) {
    return 0.5 * (crr_price(o, m, steps) + crr_price(o, m, steps + 1));
}

}  // namespace opl
