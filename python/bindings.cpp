// pyopl: Python access to the C++ pricers for the chain and position scripts.
#include <pybind11/pybind11.h>
#include <pybind11/stl.h>

#include "opl/opl.hpp"

namespace py = pybind11;
using namespace opl;

namespace {
Option make(const std::string& type, const std::string& style, double strike, double expiry) {
    if (type != "call" && type != "put") throw std::invalid_argument("type must be call or put");
    return {type == "call" ? OptionType::Call : OptionType::Put,
            style == "american" ? Exercise::American : Exercise::European, strike, expiry};
}
py::dict to_dict(double price, const Greeks& g) {
    py::dict d;
    d["price"] = price;
    d["delta"] = g.delta;
    d["gamma"] = g.gamma;
    d["vega"] = g.vega;
    d["theta"] = g.theta;
    d["rho"] = g.rho;
    return d;
}
}  // namespace

PYBIND11_MODULE(pyopl, m) {
    m.doc() = "Options pricing library: Black-Scholes, Crank-Nicolson, binomial tree, implied vol, AAD Greeks";

    m.def("price", [](const std::string& type, const std::string& style, double spot, double strike, double expiry,
                      double vol, double rate, double div, int grid) {
        const Option o = make(type, style, strike, expiry);
        const Market mk{spot, vol, rate, div};
        if (o.exercise == Exercise::American) {
            const FdResult r = fd_price(o, mk, {grid, grid, 2, 5.0});
            Greeks g;
            g.delta = r.delta;
            g.gamma = r.gamma;
            g.theta = r.theta;
            // vega and rho of the American price by central bumps (2 PDE solves each)
            Market up = mk, dn = mk;
            up.vol += 1e-3, dn.vol -= 1e-3;
            g.vega = (fd_price(o, up, {grid, grid, 2, 5.0}).price - fd_price(o, dn, {grid, grid, 2, 5.0}).price) / 2e-3;
            up = dn = mk;
            up.rate += 1e-4, dn.rate -= 1e-4;
            g.rho = (fd_price(o, up, {grid, grid, 2, 5.0}).price - fd_price(o, dn, {grid, grid, 2, 5.0}).price) / 2e-4;
            return to_dict(r.price, g);
        }
        return to_dict(bs_price(o, mk), bs_greeks_aad(o, mk));
    }, py::arg("type"), py::arg("style"), py::arg("spot"), py::arg("strike"), py::arg("expiry"), py::arg("vol"),
       py::arg("rate"), py::arg("div") = 0.0, py::arg("grid") = 300);

    m.def("implied_vol", [](double price, const std::string& type, const std::string& style, double spot,
                            double strike, double expiry, double rate, double div) -> py::object {
        const Option o = make(type, style, strike, expiry);
        const Market mk{spot, 0.2, rate, div};
        const IvResult r = o.exercise == Exercise::American ? implied_vol_american(price, o, mk) : implied_vol(price, o, mk);
        if (r.status == IvStatus::Ok) return py::float_(r.vol);
        static const char* names[] = {"ok", "below_intrinsic", "above_max", "no_time_value", "no_convergence"};
        return py::str(names[static_cast<int>(r.status)]);
    }, py::arg("price"), py::arg("type"), py::arg("style"), py::arg("spot"), py::arg("strike"), py::arg("expiry"),
       py::arg("rate"), py::arg("div") = 0.0);

    m.def("crr", [](const std::string& type, const std::string& style, double spot, double strike, double expiry,
                    double vol, double rate, double div, int steps) {
        return crr_price_smoothed(make(type, style, strike, expiry), {spot, vol, rate, div}, steps);
    });
}
