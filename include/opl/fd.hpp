// Finite-difference solver for the Black-Scholes PDE in log-spot x = ln S:
//   dV/dtau = a V_xx + b V_x - r V,  a = vol^2 / 2,  b = r - q - vol^2 / 2,  tau = time to expiry.
// Crank-Nicolson in time with Rannacher start-up (the first steps are taken as pairs of
// implicit Euler half steps): plain Crank-Nicolson rings at the payoff kink, which shows up
// as wiggles in Gamma near the strike. American exercise is enforced with the
// Brennan-Schwartz method: a tridiagonal solve ordered so the early-exercise check can be
// applied during back substitution, exact for a single exercise boundary (puts and calls).
#pragma once

#include <algorithm>
#include <cmath>
#include <stdexcept>
#include <vector>

#include "opl/types.hpp"

namespace opl {

struct FdConfig {
    int space_steps = 400;   // intervals in x (made even so spot sits on a node)
    int time_steps = 400;
    int rannacher_steps = 2; // 0 gives plain Crank-Nicolson
    double width_sd = 5.0;   // grid half-width in standard deviations of ln S at expiry
};

struct FdResult {
    double price = 0, delta = 0, gamma = 0, theta = 0;
    std::vector<double> spots, values;  // the final grid, for plots and Gamma checks
};

namespace detail {

// Solve sub*V[j-1] + diag*V[j] + sup*V[j+1] = rhs[j] for j = 1..M, V[0] and V[M+1] given.
// With `floor` set (American), V[j] = max(V[j], floor[j]) is applied during back substitution,
// starting from the side where exercise happens (low spot for puts, high spot for calls).
inline void solve_bs(double sub, double diag, double sup, std::vector<double>& v, const std::vector<double>& rhs,
                     const std::vector<double>* floor, bool exercise_low) {
    const int n = static_cast<int>(v.size());
    const int m = n - 2;  // interior unknowns 1..m
    std::vector<double> dp(n), rp(n);
    if (exercise_low) {
        // eliminate from the top down, substitute from the bottom up
        dp[m] = diag;
        rp[m] = rhs[m] - sup * v[m + 1];
        for (int j = m - 1; j >= 1; --j) {
            const double f = sup / dp[j + 1];
            dp[j] = diag - f * sub;
            rp[j] = rhs[j] - f * rp[j + 1];
        }
        for (int j = 1; j <= m; ++j) {
            double x = (rp[j] - sub * v[j - 1]) / dp[j];
            if (floor && x < (*floor)[j]) x = (*floor)[j];
            v[j] = x;
        }
    } else {
        dp[1] = diag;
        rp[1] = rhs[1] - sub * v[0];
        for (int j = 2; j <= m; ++j) {
            const double f = sub / dp[j - 1];
            dp[j] = diag - f * sup;
            rp[j] = rhs[j] - f * rp[j - 1];
        }
        for (int j = m; j >= 1; --j) {
            double x = (rp[j] - sup * v[j + 1]) / dp[j];
            if (floor && x < (*floor)[j]) x = (*floor)[j];
            v[j] = x;
        }
    }
}

}  // namespace detail

inline FdResult fd_price(const Option& o, const Market& mk, const FdConfig& cfg = {}) {
    const int n = cfg.space_steps + (cfg.space_steps % 2);
    const double T = o.expiry, r = mk.rate, q = mk.div, vol = mk.vol;
    const double x0 = std::log(mk.spot);
    const double half = std::max(cfg.width_sd * vol * std::sqrt(T), 0.5);
    const double dx = 2.0 * half / n;
    const double a = 0.5 * vol * vol, b = r - q - 0.5 * vol * vol;
    const double lo = a / (dx * dx) - b / (2 * dx);
    const double mid = -2 * a / (dx * dx) - r;
    const double up = a / (dx * dx) + b / (2 * dx);
    const bool american = o.exercise == Exercise::American;
    const bool put = o.type == OptionType::Put;

    std::vector<double> s(n + 1), pay(n + 1), v(n + 1), rhs(n + 1), prev;
    for (int j = 0; j <= n; ++j) {
        s[j] = std::exp(x0 - half + j * dx);
        pay[j] = payoff(o.type, s[j], o.strike);
    }
    v = pay;

    auto boundary = [&](double tau, double& v_lo, double& v_hi) {
        const double dr = std::exp(-r * tau), dq = std::exp(-q * tau);
        if (put) {
            v_lo = american ? o.strike - s[0] : o.strike * dr - s[0] * dq;
            v_hi = 0.0;
        } else {
            v_lo = 0.0;
            v_hi = american ? s[n] - o.strike : s[n] * dq - o.strike * dr;
        }
    };

    // one theta-scheme step of size h from tau to tau + h
    auto step = [&](double tau, double h, double theta) {
        const double e = (1 - theta) * h;
        for (int j = 1; j < n; ++j) rhs[j] = v[j] + e * (lo * v[j - 1] + mid * v[j] + up * v[j + 1]);
        double v_lo, v_hi;
        boundary(tau + h, v_lo, v_hi);
        v[0] = v_lo;
        v[n] = v_hi;
        detail::solve_bs(-theta * h * lo, 1 - theta * h * mid, -theta * h * up, v, rhs, american ? &pay : nullptr,
                         put);
    };

    const double dt = T / cfg.time_steps;
    double tau = 0.0;
    for (int k = 0; k < cfg.time_steps; ++k) {
        if (k == cfg.time_steps - 1) prev = v;
        if (k < cfg.rannacher_steps) {
            step(tau, 0.5 * dt, 1.0);
            step(tau + 0.5 * dt, 0.5 * dt, 1.0);
        } else {
            step(tau, dt, 0.5);
        }
        tau += dt;
    }

    const int c = n / 2;  // spot sits exactly on node c
    FdResult res;
    res.price = v[c];
    const double vx = (v[c + 1] - v[c - 1]) / (2 * dx);
    const double vxx = (v[c + 1] - 2 * v[c] + v[c - 1]) / (dx * dx);
    res.delta = vx / mk.spot;
    res.gamma = (vxx - vx) / (mk.spot * mk.spot);
    res.theta = -(v[c] - prev[c]) / dt;
    res.spots = std::move(s);
    res.values = std::move(v);
    return res;
}

}  // namespace opl
