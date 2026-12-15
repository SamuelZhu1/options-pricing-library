#include <gtest/gtest.h>

#include "opl/bs.hpp"
#include "opl/tree.hpp"

using namespace opl;

TEST(Tree, EuropeanConvergesToBlackScholes) {
    Option o{OptionType::Put, Exercise::European, 100, 1.0};
    Market m{100, 0.2, 0.05, 0.0};
    EXPECT_NEAR(crr_price_smoothed(o, m, 2000), bs_price(o, m), 2e-3);
}

TEST(Tree, AmericanPutAboveEuropeanAndIntrinsic) {
    Market m{100, 0.3, 0.06, 0.0};
    for (double k : {80.0, 100.0, 130.0}) {
        Option eu{OptionType::Put, Exercise::European, k, 1.0}, am = eu;
        am.exercise = Exercise::American;
        const double a = crr_price(am, m, 1000);
        EXPECT_GE(a, crr_price(eu, m, 1000) - 1e-12);
        EXPECT_GE(a, k - m.spot - 1e-12);
    }
}

TEST(Tree, AmericanCallWithoutDividendsEqualsEuropean) {
    Market m{100, 0.25, 0.05, 0.0};
    Option eu{OptionType::Call, Exercise::European, 95, 0.8}, am = eu;
    am.exercise = Exercise::American;
    EXPECT_NEAR(crr_price(am, m, 1000), crr_price(eu, m, 1000), 1e-10);
}
