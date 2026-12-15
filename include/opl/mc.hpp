// Monte Carlo pricer for European options under a volatility term structure
// (piecewise-constant volatility between pillar dates), with antithetic paths, a control
// variate, and Greeks by bump-and-reprice or by AAD through the paths.
//
// Each path takes daily-sized log-Euler steps, which are exact for piecewise-constant
// volatility, so the price can be checked against Black-Scholes at the total variance.
#pragma once

#include <chrono>
#include <cmath>
#include <cstdint>
#include <random>
#include <stdexcept>
#include <vector>

#include "opl/aad.hpp"
#include "opl/types.hpp"

namespace opl {

template <class T>
struct McInputs {
    T spot, rate, div;
    std::vector<T> vols;            // one volatility per pillar bucket
};

struct McConfig {
    std::vector<double> pillars;    // bucket end times in years, increasing, last >= expiry
    int steps = 252;                // time steps to expiry
    long paths = 100000;            // number of payoff evaluations (antithetic pairs count as 2)
    std::uint64_t seed = 42;
    bool antithetic = true;
    bool control_variate = true;    // discounted terminal spot, whose mean is known exactly
    double fixed_beta = std::nan(""); // set to reuse a control coefficient instead of estimating it
};

struct McResult {
    double price = 0, std_error = 0;
    double beta = 0;                // control-variate coefficient used
    std::vector<double> sens;       // d price / d (spot, rate, div, vol_1..vol_M)
};

namespace detail {

inline std::vector<int> bucket_of_step(const McConfig& c, double expiry) {
    std::vector<int> b(c.steps);
    const double dt = expiry / c.steps;
    for (int k = 0; k < c.steps; ++k) {
        const double t = (k + 0.5) * dt;
        int i = 0;
        while (i + 1 < static_cast<int>(c.pillars.size()) && t > c.pillars[i]) ++i;
        b[k] = i;
    }
    return b;
}

// Per-bucket drift and diffusion of ln S over one step, built once per run (and once per
// tape for AAD), so each path step is one multiply and two adds.
template <class T>
struct StepTerms {
    std::vector<T> drift, diff;
    T log_s0, df, fwd_df;  // ln S0, exp(-rT), S0 exp(-qT) (mean of the control)
};

template <class T>
StepTerms<T> step_terms(const McInputs<T>& in, double expiry, int steps) {
    const double dt = expiry / steps;
    StepTerms<T> st;
    for (const T& v : in.vols) {
        st.drift.push_back((in.rate - in.div - 0.5 * v * v) * dt);
        st.diff.push_back(v * std::sqrt(dt));
    }
    st.log_s0 = log(in.spot);
    st.df = exp(-in.rate * expiry);
    st.fwd_df = in.spot * exp(-in.div * expiry);
    return st;
}

template <class T>
T terminal_log_spot(const StepTerms<T>& st, const std::vector<int>& bucket, const double* z, double sign) {
    T x = st.log_s0;
    for (std::size_t k = 0; k < bucket.size(); ++k) x = x + (st.drift[bucket[k]] + st.diff[bucket[k]] * (sign * z[k]));
    return x;
}

inline void check(const McConfig& c, double expiry, std::size_t nvols) {
    if (c.pillars.empty() || c.pillars.size() != nvols) throw std::invalid_argument("one vol per pillar");
    if (c.pillars.back() < expiry - 1e-12) throw std::invalid_argument("last pillar before expiry");
}

}  // namespace detail

// Price only (double). Returns price and standard error.
inline McResult mc_price(const Option& o, const McInputs<double>& in, const McConfig& c) {
    detail::check(c, o.expiry, in.vols.size());
    const auto bucket = detail::bucket_of_step(c, o.expiry);
    const auto st = detail::step_terms(in, o.expiry, c.steps);
    std::mt19937_64 rng(c.seed);
    std::normal_distribution<double> nd;
    std::vector<double> z(c.steps);
    const int per = c.antithetic ? 2 : 1;
    const long n = c.paths / per;

    // samples: payoff Y and control X (discounted terminal spot), per draw
    std::vector<double> ys(n), xs(n);
    for (long p = 0; p < n; ++p) {
        for (double& zi : z) zi = nd(rng);
        double y = 0, x = 0;
        for (int a = 0; a < per; ++a) {
            const double sgn = a == 0 ? 1.0 : -1.0;
            const double s_t = std::exp(detail::terminal_log_spot(st, bucket, z.data(), sgn));
            y += st.df * payoff(o.type, s_t, o.strike);
            x += st.df * s_t;
        }
        ys[p] = y / per;
        xs[p] = x / per;
    }
    double my = 0, mx = 0;
    for (long p = 0; p < n; ++p) my += ys[p], mx += xs[p];
    my /= n;
    mx /= n;
    double beta = 0;
    if (c.control_variate && !std::isnan(c.fixed_beta)) {
        beta = c.fixed_beta;
    } else if (c.control_variate) {
        double cov = 0, var = 0;
        for (long p = 0; p < n; ++p) cov += (ys[p] - my) * (xs[p] - mx), var += (xs[p] - mx) * (xs[p] - mx);
        beta = var > 0 ? cov / var : 0;
    }
    double sum = 0, sq = 0;
    for (long p = 0; p < n; ++p) {
        const double v = ys[p] - beta * (xs[p] - st.fwd_df);
        sum += v;
        sq += v * v;
    }
    McResult r;
    r.price = sum / n;
    r.std_error = std::sqrt(std::max(0.0, sq / n - r.price * r.price) / (n - 1));
    r.beta = beta;
    return r;
}

// Price plus every sensitivity in one pass: each path is recorded on the AAD tape, swept
// back, and the tape rewound to the shared setup, so memory stays one path long.
// The control-variate coefficient is fixed from a short pilot run (a constant beta keeps
// the pathwise derivative of the control term mean-zero).
inline McResult mc_greeks_aad(const Option& o, const McInputs<double>& in, const McConfig& c) {
    using aad::Tape;
    using aad::Var;
    detail::check(c, o.expiry, in.vols.size());
    double beta = 0;
    if (c.control_variate) {
        McConfig pilot = c;
        pilot.paths = std::max<long>(2000, c.paths / 10);
        pilot.seed = c.seed + 7919;
        beta = mc_price(o, in, pilot).beta;
    }
    const auto bucket = detail::bucket_of_step(c, o.expiry);
    Tape& tape = Tape::global();
    tape.clear();
    McInputs<Var> vin{Var(in.spot), Var(in.rate), Var(in.div), {}};
    for (double v : in.vols) vin.vols.emplace_back(v);
    const auto st = detail::step_terms(vin, o.expiry, c.steps);
    const std::size_t mark = tape.mark();
    tape.reserve(mark + 4 * c.steps + 64);
    tape.reset_adjoints();

    std::mt19937_64 rng(c.seed);
    std::normal_distribution<double> nd;
    std::vector<double> z(c.steps);
    const int per = c.antithetic ? 2 : 1;
    const long n = c.paths / per;
    const double w = 1.0 / (static_cast<double>(n) * per);
    double sum = 0, sq = 0;
    for (long p = 0; p < n; ++p) {
        for (double& zi : z) zi = nd(rng);
        double draw = 0;
        for (int a = 0; a < per; ++a) {
            const double sgn = a == 0 ? 1.0 : -1.0;
            Var s_t = exp(detail::terminal_log_spot(st, bucket, z.data(), sgn));
            Var intrinsic = o.type == OptionType::Put ? pos(o.strike - s_t) : pos(s_t - o.strike);
            Var y = st.df * intrinsic - beta * (st.df * s_t - st.fwd_df);
            draw += y.value();
            tape.propagate_path(y.index(), mark, w);
            tape.rewind(mark);
        }
        draw /= per;
        sum += draw;
        sq += draw * draw;
    }
    tape.propagate_prefix(mark);
    McResult r;
    r.price = sum / n;
    r.std_error = std::sqrt(std::max(0.0, sq / n - r.price * r.price) / (n - 1));
    r.beta = beta;
    r.sens = {vin.spot.adjoint(), vin.rate.adjoint(), vin.div.adjoint()};
    for (const Var& v : vin.vols) r.sens.push_back(v.adjoint());
    tape.clear();
    return r;
}

// Same sensitivities by central bump-and-reprice with common random numbers:
// 2 full Monte Carlo runs per input.
inline McResult mc_greeks_bump(const Option& o, const McInputs<double>& in, McConfig c) {
    McResult base = mc_price(o, in, c);
    c.fixed_beta = base.beta;  // same control coefficient in every bumped run
    auto central = [&](auto&& apply, double h) {
        McInputs<double> up = in, dn = in;
        apply(up, h);
        apply(dn, -h);
        return (mc_price(o, up, c).price - mc_price(o, dn, c).price) / (2 * h);
    };
    base.sens.clear();
    base.sens.push_back(central([](McInputs<double>& x, double h) { x.spot += h; }, in.spot * 1e-3));
    base.sens.push_back(central([](McInputs<double>& x, double h) { x.rate += h; }, 1e-4));
    base.sens.push_back(central([](McInputs<double>& x, double h) { x.div += h; }, 1e-4));
    for (std::size_t i = 0; i < in.vols.size(); ++i)
        base.sens.push_back(central([i](McInputs<double>& x, double h) { x.vols[i] += h; }, 1e-4));
    return base;
}

}  // namespace opl
