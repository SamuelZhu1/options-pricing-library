// Produces every number quoted in the README: python scripts read results/bench.json.
// Usage: ./bench [out.json]
#include <chrono>
#include <cmath>
#include <cstdio>
#include <fstream>
#include <sstream>
#include <string>
#include <vector>

#include "opl/opl.hpp"

using namespace opl;
using Clock = std::chrono::steady_clock;

template <class F>
double time_ms(F&& f, int reps = 1) {
    const auto t0 = Clock::now();
    for (int i = 0; i < reps; ++i) f();
    return std::chrono::duration<double, std::milli>(Clock::now() - t0).count() / reps;
}

int main(int argc, char** argv) {
    const std::string out = argc > 1 ? argv[1] : "results/bench.json";
    std::ostringstream js;
    js.precision(10);
    js << "{\n";

    // 1. American put: finite differences vs a 20,000-step binomial reference
    {
        Option o{OptionType::Put, Exercise::American, 100, 1.0};
        Market m{100, 0.3, 0.05, 0.0};
        double ref = 0;
        const double tref = time_ms([&] { ref = crr_price_smoothed(o, m, 20000); });
        std::printf("American put reference (CRR 20,000 steps, avg with 20,001): %.8f  (%.0f ms)\n", ref, tref);
        js << "  \"american_put\": {\"reference\": " << ref << ", \"reference_ms\": " << tref << ", \"grids\": [";
        bool first = true;
        for (int n : {50, 100, 200, 400, 800, 1600}) {
            FdResult r;
            const int reps = n <= 400 ? 20 : 3;
            const double ms = time_ms([&] { r = fd_price(o, m, {n, n, 2, 5.0}); }, reps);
            double tree = 0;
            const double tree_ms = time_ms([&] { tree = crr_price(o, m, n); }, reps);
            std::printf("  FD %4dx%-4d price %.8f err %.2e  %.3f ms | CRR %4d steps err %.2e  %.3f ms\n", n, n, r.price,
                        std::fabs(r.price - ref), ms, n, std::fabs(tree - ref), tree_ms);
            js << (first ? "" : ",") << "\n    {\"n\": " << n << ", \"fd_price\": " << r.price
               << ", \"fd_err\": " << std::fabs(r.price - ref) << ", \"fd_ms\": " << ms
               << ", \"crr_err\": " << std::fabs(tree - ref) << ", \"crr_ms\": " << tree_ms << "}";
            first = false;
        }
        js << "\n  ]},\n";
    }

    // 2. Convergence order (European put vs closed form), with and without Rannacher
    {
        Option o{OptionType::Put, Exercise::European, 100, 0.5};
        Market m{100, 0.2, 0.05, 0.0};
        const double exact = bs_price(o, m);
        js << "  \"convergence\": [";
        bool first = true;
        for (int ran : {2, 0}) {
            double prev = 0;
            for (int n : {100, 200, 400, 800}) {
                const double err = std::fabs(fd_price(o, m, {n, n, ran, 5.0}).price - exact);
                const double order = prev > 0 ? std::log2(prev / err) : 0.0;
                std::printf("  rannacher=%d n=%4d err %.3e order %.2f\n", ran, n, err, order);
                js << (first ? "" : ",") << "\n    {\"rannacher\": " << ran << ", \"n\": " << n << ", \"err\": " << err
                   << ", \"order\": " << order << "}";
                first = false;
                prev = err;
            }
        }
        js << "\n  ],\n";
    }

    // 3. Gamma ringing near the strike: 3-month put, 400 space nodes, 50 time steps
    {
        Option o{OptionType::Put, Exercise::European, 100, 0.25};
        Market m{100, 0.2, 0.05, 0.0};
        js << "  \"gamma_ringing\": {";
        for (int ran : {0, 2}) {
            const FdResult r = fd_price(o, m, {400, 50, ran, 5.0});
            const double dx = std::log(r.spots[1] / r.spots[0]);
            double worst = 0, peak = 0;
            for (std::size_t j = 1; j + 1 < r.spots.size(); ++j) {
                const double vx = (r.values[j + 1] - r.values[j - 1]) / (2 * dx);
                const double vxx = (r.values[j + 1] - 2 * r.values[j] + r.values[j - 1]) / (dx * dx);
                Market at = m;
                at.spot = r.spots[j];
                const double g = bs_greeks(o, at).gamma;
                worst = std::max(worst, std::fabs((vxx - vx) / (r.spots[j] * r.spots[j]) - g));
                peak = std::max(peak, g);
            }
            std::printf("  gamma, rannacher=%d: worst abs error %.4e (true peak gamma %.4f, %.1f%%)\n", ran, worst, peak,
                        100 * worst / peak);
            js << (ran ? ", " : "") << "\"rannacher_" << ran << "\": {\"worst_err\": " << worst
               << ", \"peak_gamma\": " << peak << "}";
        }
        js << "},\n";
    }

    // 4. Monte Carlo variance reduction at equal payoff evaluations
    {
        Option o{OptionType::Put, Exercise::European, 100, 1.0};
        McInputs<double> in{100, 0.04, 0.01, std::vector<double>(4, 0.25)};
        McConfig c;
        c.pillars = {0.25, 0.5, 0.75, 1.0};
        c.steps = 52;
        c.paths = 200000;
        js << "  \"variance_reduction\": {";
        double base_se = 0;
        const char* names[] = {"plain", "antithetic", "control", "both"};
        for (int k = 0; k < 4; ++k) {
            c.antithetic = (k == 1 || k == 3);
            c.control_variate = (k == 2 || k == 3);
            const McResult r = mc_price(o, in, c);
            if (k == 0) base_se = r.std_error;
            const double factor = (base_se / r.std_error) * (base_se / r.std_error);
            std::printf("  MC %-10s price %.5f se %.5f variance cut %.2fx\n", names[k], r.price, r.std_error, factor);
            js << (k ? ", " : "") << "\"" << names[k] << "\": {\"price\": " << r.price << ", \"se\": " << r.std_error
               << ", \"variance_factor\": " << factor << "}";
        }
        js << ", \"exact\": " << bs_price(o, Market{100, 0.25, 0.04, 0.01}) << "},\n";
    }

    // 5. AAD vs bump-and-reprice: all sensitivities of a 1-year put with 12 monthly
    //    volatility pillars (15 inputs), 252 daily steps, 100,000 paths
    {
        Option o{OptionType::Put, Exercise::European, 100, 1.0};
        McInputs<double> in{100, 0.04, 0.01, {}};
        McConfig c;
        for (int i = 1; i <= 12; ++i) {
            c.pillars.push_back(i / 12.0);
            in.vols.push_back(0.32 - 0.01 * i);  // downward term structure
        }
        c.steps = 252;
        c.paths = 100000;
        McResult plain, aad, bump;
        const double t_plain = time_ms([&] { plain = mc_price(o, in, c); });
        const double t_aad = time_ms([&] { aad = mc_greeks_aad(o, in, c); });
        const double t_bump = time_ms([&] { bump = mc_greeks_bump(o, in, c); });
        double worst_rel = 0;
        for (std::size_t i = 0; i < aad.sens.size(); ++i)
            worst_rel = std::max(worst_rel, std::fabs(aad.sens[i] - bump.sens[i]) / std::max(1e-9, std::fabs(bump.sens[i])));
        std::printf("  one price %.0f ms | AAD price + %zu sensitivities %.0f ms (%.1fx one price) | bump %.0f ms (%zu runs)\n",
                    t_plain, aad.sens.size(), t_aad, t_aad / t_plain, t_bump, 2 * aad.sens.size() + 1);
        std::printf("  AAD speedup over bump-and-reprice: %.1fx, worst relative gap %.2e\n", t_bump / t_aad, worst_rel);
        js << "  \"aad_vs_bump\": {\"inputs\": " << aad.sens.size() << ", \"paths\": " << c.paths
           << ", \"steps\": " << c.steps << ", \"plain_ms\": " << t_plain << ", \"aad_ms\": " << t_aad
           << ", \"bump_ms\": " << t_bump << ", \"speedup\": " << t_bump / t_aad
           << ", \"aad_over_plain\": " << t_aad / t_plain << ", \"worst_rel_gap\": " << worst_rel << ", \"aad\": [";
        for (std::size_t i = 0; i < aad.sens.size(); ++i) js << (i ? ", " : "") << aad.sens[i];
        js << "], \"bump\": [";
        for (std::size_t i = 0; i < bump.sens.size(); ++i) js << (i ? ", " : "") << bump.sens[i];
        js << "]},\n";
    }

    // 6. Implied volatility solver over a grid of strikes, expiries and vols
    {
        int ok = 0, total = 0, iters = 0;
        double worst = 0;
        const double ms = time_ms([&] {
            for (auto type : {OptionType::Call, OptionType::Put})
                for (int k = 50; k <= 200; k += 5)
                    for (double t : {0.02, 0.1, 0.25, 0.5, 1.0, 2.0})
                        for (double v : {0.05, 0.1, 0.2, 0.4, 0.8, 1.5}) {
                            Option o{type, Exercise::European, double(k), t};
                            Market m{100, v, 0.04, 0.01};
                            const double px = bs_price(o, m);
                            const double dr = std::exp(-0.04 * t), dq = std::exp(-0.01 * t);
                            const double lower =
                                std::max(0.0, type == OptionType::Call ? 100 * dq - k * dr : k * dr - 100 * dq);
                            if (px - lower < 0.005) continue;  // quotes move in cents
                            ++total;
                            const IvResult r = implied_vol(px, o, m);
                            if (r.status == IvStatus::Ok) {
                                ++ok;
                                iters += r.iterations;
                                worst = std::max(worst, std::fabs(r.vol - v));
                            }
                        }
        });
        std::printf("  IV: %d of %d solved, mean %.1f iterations, worst vol error %.1e, %.3f us each\n", ok, total,
                    double(iters) / ok, worst, 1000 * ms / total);
        js << "  \"implied_vol\": {\"solved\": " << ok << ", \"total\": " << total << ", \"mean_iters\": "
           << double(iters) / ok << ", \"worst_err\": " << worst << ", \"us_each\": " << 1000 * ms / total << "}\n";
    }
    js << "}\n";
    std::ofstream(out) << js.str();
    std::printf("wrote %s\n", out.c_str());
}
