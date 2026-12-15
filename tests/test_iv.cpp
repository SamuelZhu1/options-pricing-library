#include <gtest/gtest.h>

#include <cmath>

#include "opl/fd.hpp"
#include "opl/iv.hpp"

using namespace opl;

TEST(ImpliedVol, RoundTripsAcrossStrikesAndExpiries) {
    for (auto type : {OptionType::Call, OptionType::Put})
        for (double k : {50.0, 80.0, 100.0, 125.0, 200.0})
            for (double t : {0.02, 0.25, 2.0})
                for (double v : {0.08, 0.3, 1.2}) {
                    Option o{type, Exercise::European, k, t};
                    Market m{100, v, 0.04, 0.01};
                    const double px = bs_price(o, m);
                    const double dr = std::exp(-0.04 * t), dq = std::exp(-0.01 * t);
                    const double lower = std::max(0.0, type == OptionType::Call ? 100 * dq - k * dr : k * dr - 100 * dq);
                    if (px - lower < 0.005) continue;  // under half a cent of time value: not a real quote
                    const IvResult r = implied_vol(px, o, m);
                    ASSERT_EQ(r.status, IvStatus::Ok) << k << " " << t << " " << v;
                    EXPECT_NEAR(bs_price(o, Market{100, r.vol, 0.04, 0.01}), px, 1e-9);
                }
}

TEST(ImpliedVol, RejectsPricesOutsideNoArbitrageBounds) {
    Option o{OptionType::Put, Exercise::European, 120, 0.5};
    Market m{100, 0.2, 0.05, 0.0};
    const double lower = 120 * std::exp(-0.05 * 0.5) - 100;
    EXPECT_EQ(implied_vol(lower - 0.01, o, m).status, IvStatus::BelowIntrinsic);
    EXPECT_EQ(implied_vol(120.0, o, m).status, IvStatus::AboveMax);
    EXPECT_EQ(implied_vol(lower + 1e-12, o, m).status, IvStatus::NoTimeValue);
}

TEST(ImpliedVol, AmericanRoundTrip) {
    Option o{OptionType::Put, Exercise::American, 105, 0.5};
    Market m{100, 0.35, 0.05, 0.0};
    const FdConfig cfg{200, 200, 2, 5.0};
    const double px = fd_price(o, m, cfg).price;
    const IvResult r = implied_vol_american(px, o, m, cfg);
    ASSERT_EQ(r.status, IvStatus::Ok);
    EXPECT_NEAR(r.vol, 0.35, 1e-5);
}
