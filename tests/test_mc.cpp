#include <gtest/gtest.h>

#include <cmath>

#include "opl/bs.hpp"
#include "opl/mc.hpp"

using namespace opl;

namespace {
McConfig quarterly(long paths) {
    McConfig c;
    c.pillars = {0.25, 0.5, 0.75, 1.0};
    c.steps = 52;
    c.paths = paths;
    return c;
}
// Black-Scholes at the total variance of a piecewise-constant term structure.
double bs_term(const Option& o, const McInputs<double>& in, const std::vector<double>& pillars) {
    double var = 0, prev = 0;
    for (std::size_t i = 0; i < pillars.size(); ++i) {
        const double end = std::min(pillars[i], o.expiry);
        if (end > prev) var += in.vols[i] * in.vols[i] * (end - prev);
        prev = end;
    }
    return bs_price(o, Market{in.spot, std::sqrt(var / o.expiry), in.rate, in.div});
}
}  // namespace

TEST(MonteCarlo, WithinThreeStandardErrorsOfClosedForm) {
    McInputs<double> in{100, 0.04, 0.01, {0.30, 0.25, 0.22, 0.20}};
    for (auto type : {OptionType::Call, OptionType::Put})
        for (double k : {85.0, 100.0, 115.0}) {
            Option o{type, Exercise::European, k, 1.0};
            const McResult r = mc_price(o, in, quarterly(200000));
            EXPECT_NEAR(r.price, bs_term(o, in, {0.25, 0.5, 0.75, 1.0}), 3 * r.std_error) << k;
        }
}

TEST(MonteCarlo, ControlVariateCutsStandardError) {
    McInputs<double> in{100, 0.04, 0.0, {0.25, 0.25, 0.25, 0.25}};
    Option o{OptionType::Call, Exercise::European, 100, 1.0};
    McConfig plain = quarterly(100000), cv = plain;
    plain.antithetic = plain.control_variate = false;
    cv.antithetic = false;
    EXPECT_LT(mc_price(o, in, cv).std_error, 0.6 * mc_price(o, in, plain).std_error);
}

TEST(MonteCarlo, AadSensitivitiesMatchBumpAndReprice) {
    McInputs<double> in{100, 0.04, 0.01, {0.30, 0.25, 0.22, 0.20}};
    Option o{OptionType::Put, Exercise::European, 100, 1.0};
    const McConfig c = quarterly(40000);
    const McResult a = mc_greeks_aad(o, in, c), b = mc_greeks_bump(o, in, c);
    ASSERT_EQ(a.sens.size(), b.sens.size());
    // same paths, different control coefficient estimate: agree to Monte Carlo noise
    for (std::size_t i = 0; i < a.sens.size(); ++i)
        EXPECT_NEAR(a.sens[i], b.sens[i], 0.01 * std::fabs(b.sens[i]) + 0.05) << i;
}

TEST(MonteCarlo, AadBucketVegasSumToFlatVega) {
    McInputs<double> in{100, 0.03, 0.0, {0.2, 0.2, 0.2, 0.2}};
    Option o{OptionType::Call, Exercise::European, 110, 1.0};
    const McResult a = mc_greeks_aad(o, in, quarterly(200000));
    double total = 0;
    for (std::size_t i = 3; i < a.sens.size(); ++i) total += a.sens[i];
    const Greeks g = bs_greeks(o, Market{100, 0.2, 0.03, 0.0});
    EXPECT_NEAR(total, g.vega, 0.02 * g.vega);
    EXPECT_NEAR(a.sens[0], g.delta, 0.01);
}
