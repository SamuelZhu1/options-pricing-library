#include <gtest/gtest.h>

#include <cmath>

#include "opl/bs.hpp"
#include "opl/fd.hpp"
#include "opl/tree.hpp"

using namespace opl;

TEST(FiniteDifference, EuropeanMatchesBlackScholes) {
    for (auto type : {OptionType::Call, OptionType::Put})
        for (double k : {80.0, 100.0, 120.0}) {
            Option o{type, Exercise::European, k, 1.0};
            Market m{100, 0.25, 0.04, 0.01};
            const FdResult r = fd_price(o, m, {800, 800, 2, 5.0});
            const Greeks g = bs_greeks(o, m);
            EXPECT_NEAR(r.price, bs_price(o, m), 2e-3) << k;
            EXPECT_NEAR(r.delta, g.delta, 1e-3) << k;
            EXPECT_NEAR(r.gamma, g.gamma, 1e-4) << k;
        }
}

TEST(FiniteDifference, AmericanPutMatchesTree) {
    Market m{100, 0.3, 0.05, 0.0};
    for (double k : {90.0, 100.0, 110.0}) {
        Option o{OptionType::Put, Exercise::American, k, 1.0};
        const double ref = crr_price_smoothed(o, m, 10000);
        EXPECT_NEAR(fd_price(o, m, {800, 800, 2, 5.0}).price, ref, 2e-3) << k;
    }
}

TEST(FiniteDifference, AmericanCallWithDividendUsesHighSideExercise) {
    Market m{100, 0.25, 0.02, 0.06};  // dividend yield above the rate: early exercise pays
    Option o{OptionType::Call, Exercise::American, 90, 1.0};
    const double ref = crr_price_smoothed(o, m, 10000);
    const double fd = fd_price(o, m, {800, 800, 2, 5.0}).price;
    EXPECT_NEAR(fd, ref, 3e-3);
    EXPECT_GT(fd, bs_price({OptionType::Call, Exercise::European, 90, 1.0}, m) + 0.05);
}

TEST(FiniteDifference, AmericanValueNeverBelowIntrinsic) {
    Option o{OptionType::Put, Exercise::American, 100, 0.5};
    Market m{100, 0.4, 0.08, 0.0};
    const FdResult r = fd_price(o, m, {400, 400, 2, 5.0});
    for (std::size_t j = 0; j < r.spots.size(); ++j) EXPECT_GE(r.values[j], payoff(o.type, r.spots[j], 100) - 1e-12);
}

// Error falls about 4x per grid doubling (second order) once Rannacher start-up is on.
TEST(FiniteDifference, SecondOrderConvergence) {
    Option o{OptionType::Put, Exercise::European, 100, 0.5};
    Market m{100, 0.2, 0.05, 0.0};
    const double exact = bs_price(o, m);
    const double e1 = std::fabs(fd_price(o, m, {200, 200, 2, 5.0}).price - exact);
    const double e2 = std::fabs(fd_price(o, m, {400, 400, 2, 5.0}).price - exact);
    const double order = std::log2(e1 / e2);
    EXPECT_GT(order, 1.7);
    EXPECT_LT(order, 2.3);
}

// Without Rannacher, Crank-Nicolson's Gamma rings near the strike when time steps are
// large next to the space step (here 50 steps over 3 months on a 400-node grid).
TEST(FiniteDifference, RannacherRemovesGammaRinging) {
    Option o{OptionType::Put, Exercise::European, 100, 0.25};
    Market m{100, 0.2, 0.05, 0.0};
    auto worst_gamma_error = [&](int rannacher) {
        const FdResult r = fd_price(o, m, {400, 50, rannacher, 5.0});
        double worst = 0;
        const double dx = std::log(r.spots[1] / r.spots[0]);
        for (std::size_t j = 1; j + 1 < r.spots.size(); ++j) {
            const double vx = (r.values[j + 1] - r.values[j - 1]) / (2 * dx);
            const double vxx = (r.values[j + 1] - 2 * r.values[j] + r.values[j - 1]) / (dx * dx);
            const double gamma = (vxx - vx) / (r.spots[j] * r.spots[j]);
            Market at = m;
            at.spot = r.spots[j];
            worst = std::max(worst, std::fabs(gamma - bs_greeks(o, at).gamma));
        }
        return worst;
    };
    EXPECT_GT(worst_gamma_error(0), 100 * worst_gamma_error(2));
}
