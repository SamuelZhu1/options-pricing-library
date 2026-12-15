// Quick quote from the shell:
//   price_cli put american SPOT STRIKE YEARS VOL RATE DIV
#include <cstdio>
#include <cstdlib>
#include <cstring>

#include "opl/opl.hpp"

using namespace opl;

int main(int argc, char** argv) {
    if (argc != 9) {
        std::fprintf(stderr, "usage: %s call|put european|american SPOT STRIKE YEARS VOL RATE DIV\n", argv[0]);
        return 2;
    }
    Option o{std::strcmp(argv[1], "call") == 0 ? OptionType::Call : OptionType::Put,
             std::strcmp(argv[2], "american") == 0 ? Exercise::American : Exercise::European, std::atof(argv[4]),
             std::atof(argv[5])};
    Market m{std::atof(argv[3]), std::atof(argv[6]), std::atof(argv[7]), std::atof(argv[8])};
    if (o.exercise == Exercise::American) {
        const FdResult r = fd_price(o, m, {400, 400, 2, 5.0});
        std::printf("price %.4f delta %.4f gamma %.5f theta/day %.4f\n", r.price, r.delta, r.gamma, r.theta / 365);
    } else {
        const Greeks g = bs_greeks_aad(o, m);
        std::printf("price %.4f delta %.4f gamma %.5f vega/1%% %.4f theta/day %.4f rho/1%% %.4f\n", bs_price(o, m),
                    g.delta, g.gamma, g.vega / 100, g.theta / 365, g.rho / 100);
    }
}
