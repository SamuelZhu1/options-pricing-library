#include <gtest/gtest.h>

#include "opl/aad.hpp"
#include "opl/bs.hpp"

using namespace opl;
using aad::Tape;
using aad::Var;

TEST(Aad, SimpleExpression) {
    Tape::global().clear();
    Var x(1.5), y(-0.7);
    Var f = x * y + exp(x) / sqrt(x * x + 1.0) - log(x) * y;
    Tape::global().propagate(f.index());
    const double xv = 1.5, yv = -0.7;
    const double r = std::sqrt(xv * xv + 1);
    const double dfx = yv + std::exp(xv) / r - std::exp(xv) * xv / (r * r * r) - yv / xv;
    const double dfy = xv - std::log(xv);
    EXPECT_NEAR(x.adjoint(), dfx, 1e-13);
    EXPECT_NEAR(y.adjoint(), dfy, 1e-13);
    Tape::global().clear();
}

TEST(Aad, BlackScholesGreeksMatchAnalytic) {
    for (auto type : {OptionType::Call, OptionType::Put})
        for (double k : {70.0, 100.0, 140.0})
            for (double t : {0.05, 1.0, 4.0}) {
                Option o{type, Exercise::European, k, t};
                Market m{100, 0.3, 0.045, 0.02};
                const Greeks a = bs_greeks(o, m), b = bs_greeks_aad(o, m);
                EXPECT_NEAR(a.delta, b.delta, 1e-12);
                EXPECT_NEAR(a.vega, b.vega, 1e-10);
                EXPECT_NEAR(a.rho, b.rho, 1e-10);
            }
}

TEST(Aad, PathRewindAccumulates) {
    // d/dx of sum over "paths" p of (x * p)^2 = 2 x sum p^2, recorded one path at a time
    Tape& t = Tape::global();
    t.clear();
    Var x(0.8);
    Var x2 = x * 1.0;  // shared setup node
    const std::size_t mark = t.mark();
    t.reset_adjoints();
    double expect = 0;
    for (int p = 1; p <= 5; ++p) {
        Var y = (x2 * double(p)) * (x2 * double(p));
        t.propagate_path(y.index(), mark, 1.0);
        t.rewind(mark);
        expect += 2 * 0.8 * p * p;
    }
    t.propagate_prefix(mark);
    EXPECT_NEAR(x.adjoint(), expect, 1e-12);
    EXPECT_EQ(t.size(), mark);
    t.clear();
}
