#pragma once

namespace opl {

enum class OptionType { Call, Put };
enum class Exercise { European, American };

// One option contract. Expiry is in years.
struct Option {
    OptionType type = OptionType::Put;
    Exercise exercise = Exercise::European;
    double strike = 100.0;
    double expiry = 1.0;
};

// Market inputs: spot, flat volatility, continuously compounded rate and dividend yield.
template <class T = double>
struct MarketT {
    T spot = 100.0;
    T vol = 0.2;
    T rate = 0.05;
    T div = 0.0;
};
using Market = MarketT<double>;

struct Greeks {
    double delta = 0, gamma = 0, vega = 0, theta = 0, rho = 0;
};

inline double payoff(OptionType t, double s, double k) {
    const double v = (t == OptionType::Call) ? s - k : k - s;
    return v > 0.0 ? v : 0.0;
}

}  // namespace opl
