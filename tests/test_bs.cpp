#include <gtest/gtest.h>

#include "opl/bs.hpp"

using namespace opl;

// Hull, Options Futures and Other Derivatives, Example 15.6: S=42, K=40, r=10%, vol=20%, T=0.5.
TEST(BlackScholes, MatchesTextbookExample) {
    Market m{42, 0.2, 0.1, 0.0};
    EXPECT_NEAR(bs_price({OptionType::Call, Exercise::European, 40, 0.5}, m), 4.76, 0.005);
    EXPECT_NEAR(bs_price({OptionType::Put, Exercise::European, 40, 0.5}, m), 0.81, 0.005);
}

TEST(BlackScholes, PutCallParity) {
    for (double k : {60.0, 90.0, 100.0, 115.0, 180.0})
        for (double t : {0.02, 0.5, 3.0}) {
            Market m{100, 0.35, 0.04, 0.015};
            const double c = bs_price({OptionType::Call, Exercise::European, k, t}, m);
            const double p = bs_price({OptionType::Put, Exercise::European, k, t}, m);
            EXPECT_NEAR(c - p, m.spot * std::exp(-m.div * t) - k * std::exp(-m.rate * t), 1e-11) << k << " " << t;
        }
}

TEST(BlackScholes, GreeksMatchFiniteDifferences) {
    Option o{OptionType::Put, Exercise::European, 105, 0.75};
    Market m{100, 0.25, 0.03, 0.01};
    const Greeks g = bs_greeks(o, m);
    auto px = [&](Market x) { return bs_price(o, x); };
    const double h = 1e-4;
    Market up = m, dn = m;
    up.spot += h, dn.spot -= h;
    EXPECT_NEAR(g.delta, (px(up) - px(dn)) / (2 * h), 1e-7);
    EXPECT_NEAR(g.gamma, (px(up) - 2 * px(m) + px(dn)) / (h * h), 1e-4);
    up = dn = m;
    up.vol += h, dn.vol -= h;
    EXPECT_NEAR(g.vega, (px(up) - px(dn)) / (2 * h), 1e-6);
    up = dn = m;
    up.rate += h, dn.rate -= h;
    EXPECT_NEAR(g.rho, (px(up) - px(dn)) / (2 * h), 1e-6);
    Option later = o, earlier = o;
    later.expiry += h, earlier.expiry -= h;
    EXPECT_NEAR(g.theta, -(bs_price(later, m) - bs_price(earlier, m)) / (2 * h), 1e-6);
}
