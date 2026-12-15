// Reverse-mode automatic differentiation (AAD) with an operator-overloading tape.
//
// Every arithmetic operation on a Var appends one node to the tape holding up to two
// parent indices and the local partial derivatives. A reverse sweep from the output
// pushes adjoints back to the inputs, so one sweep gives the derivative of the output
// with respect to every input, whatever the number of inputs.
#pragma once

#include <cmath>
#include <cstddef>
#include <vector>

namespace opl::aad {

struct Node {
    std::size_t p0, p1;  // parent indices (equal to self when unused)
    double d0, d1;       // d(this)/d(parent)
};

class Tape {
public:
    std::size_t push_leaf() {
        const std::size_t i = nodes_.size();
        nodes_.push_back({i, i, 0.0, 0.0});
        return i;
    }
    std::size_t push1(std::size_t a, double da) {
        const std::size_t i = nodes_.size();
        nodes_.push_back({a, i, da, 0.0});
        return i;
    }
    std::size_t push2(std::size_t a, double da, std::size_t b, double db) {
        const std::size_t i = nodes_.size();
        nodes_.push_back({a, b, da, db});
        return i;
    }

    std::size_t size() const { return nodes_.size(); }
    std::size_t mark() const { return nodes_.size(); }

    // Drop every node recorded after `m` (used to reuse the tape path by path in Monte Carlo).
    void rewind(std::size_t m) {
        nodes_.resize(m);
        if (adj_.size() > m) adj_.resize(m);
    }
    void clear() {
        nodes_.clear();
        adj_.clear();
    }
    void reserve(std::size_t n) { nodes_.reserve(n); }

    // Full reverse sweep: seed d(out)/d(out) = 1 and push adjoints down to every node.
    void propagate(std::size_t out) {
        adj_.assign(nodes_.size(), 0.0);
        adj_[out] = 1.0;
        sweep(out, 0, false);
    }

    // Monte Carlo use: nodes below `stop` were recorded once (inputs and shared setup);
    // nodes from `stop` up are one path. Adds this path's contribution (times `seed`) to the
    // adjoints below `stop` and clears the path's own adjoints, so the tape can be rewound.
    void propagate_path(std::size_t out, std::size_t stop, double seed) {
        if (adj_.size() < nodes_.size()) adj_.resize(nodes_.size(), 0.0);
        adj_[out] += seed;
        sweep(out, stop, true);
    }
    // After all paths: push the adjoints accumulated on the shared setup nodes to the inputs.
    void propagate_prefix(std::size_t stop) {
        if (stop == 0) return;
        if (adj_.size() < stop) adj_.resize(stop, 0.0);
        sweep(stop - 1, 0, false);
    }

    double adjoint(std::size_t i) const { return i < adj_.size() ? adj_[i] : 0.0; }
    void reset_adjoints() { adj_.assign(nodes_.size(), 0.0); }

    static Tape& global() {
        thread_local Tape t;
        return t;
    }

private:
    void sweep(std::size_t top, std::size_t stop, bool clear) {
        for (std::size_t i = top + 1; i-- > stop;) {
            const double a = adj_[i];
            if (a == 0.0) continue;
            const Node& n = nodes_[i];
            if (n.p0 != i) adj_[n.p0] += a * n.d0;
            if (n.p1 != i) adj_[n.p1] += a * n.d1;
            if (clear) adj_[i] = 0.0;
        }
    }

    std::vector<Node> nodes_;
    std::vector<double> adj_;
};

class Var {
public:
    Var() : v_(0.0), i_(Tape::global().push_leaf()) {}
    Var(double v) : v_(v), i_(Tape::global().push_leaf()) {}  // NOLINT: implicit on purpose
    Var(double v, std::size_t i) : v_(v), i_(i) {}

    double value() const { return v_; }
    std::size_t index() const { return i_; }
    double adjoint() const { return Tape::global().adjoint(i_); }

    Var& operator+=(const Var& b) { return *this = *this + b; }
    Var& operator-=(const Var& b) { return *this = *this - b; }
    Var& operator*=(const Var& b) { return *this = *this * b; }
    Var& operator/=(const Var& b) { return *this = *this / b; }

    friend Var operator+(const Var& a, const Var& b) {
        return {a.v_ + b.v_, Tape::global().push2(a.i_, 1.0, b.i_, 1.0)};
    }
    friend Var operator-(const Var& a, const Var& b) {
        return {a.v_ - b.v_, Tape::global().push2(a.i_, 1.0, b.i_, -1.0)};
    }
    friend Var operator*(const Var& a, const Var& b) {
        return {a.v_ * b.v_, Tape::global().push2(a.i_, b.v_, b.i_, a.v_)};
    }
    friend Var operator/(const Var& a, const Var& b) {
        const double inv = 1.0 / b.v_;
        return {a.v_ * inv, Tape::global().push2(a.i_, inv, b.i_, -a.v_ * inv * inv)};
    }
    friend Var operator+(const Var& a, double b) { return {a.v_ + b, Tape::global().push1(a.i_, 1.0)}; }
    friend Var operator+(double a, const Var& b) { return b + a; }
    friend Var operator-(const Var& a, double b) { return {a.v_ - b, Tape::global().push1(a.i_, 1.0)}; }
    friend Var operator-(double a, const Var& b) { return {a - b.v_, Tape::global().push1(b.i_, -1.0)}; }
    friend Var operator*(const Var& a, double b) { return {a.v_ * b, Tape::global().push1(a.i_, b)}; }
    friend Var operator*(double a, const Var& b) { return b * a; }
    friend Var operator/(const Var& a, double b) { return {a.v_ / b, Tape::global().push1(a.i_, 1.0 / b)}; }
    friend Var operator/(double a, const Var& b) {
        const double inv = 1.0 / b.v_;
        return {a * inv, Tape::global().push1(b.i_, -a * inv * inv)};
    }
    friend Var operator-(const Var& a) { return {-a.v_, Tape::global().push1(a.i_, -1.0)}; }

    friend bool operator<(const Var& a, const Var& b) { return a.v_ < b.v_; }
    friend bool operator>(const Var& a, const Var& b) { return a.v_ > b.v_; }
    friend bool operator<(const Var& a, double b) { return a.v_ < b; }
    friend bool operator>(const Var& a, double b) { return a.v_ > b; }

private:
    double v_;
    std::size_t i_;
};

inline Var exp(const Var& a) {
    const double e = std::exp(a.value());
    return {e, Tape::global().push1(a.index(), e)};
}
inline Var log(const Var& a) { return {std::log(a.value()), Tape::global().push1(a.index(), 1.0 / a.value())}; }
inline Var sqrt(const Var& a) {
    const double s = std::sqrt(a.value());
    return {s, Tape::global().push1(a.index(), 0.5 / s)};
}
// Standard normal CDF and its derivative (the normal density).
inline Var norm_cdf(const Var& a) {
    const double x = a.value();
    const double pdf = 0.3989422804014327 * std::exp(-0.5 * x * x);
    return {0.5 * std::erfc(-x * 0.7071067811865476), Tape::global().push1(a.index(), pdf)};
}
// max(a, 0): derivative 1 where the option pays, 0 elsewhere (pathwise payoff derivative).
inline Var pos(const Var& a) {
    return a.value() > 0.0 ? Var{a.value(), Tape::global().push1(a.index(), 1.0)}
                           : Var{0.0, Tape::global().push1(a.index(), 0.0)};
}

}  // namespace opl::aad

namespace opl {
// Overloads so templated pricers compile for both double and aad::Var.
inline double value_of(double x) { return x; }
inline double value_of(const aad::Var& x) { return x.value(); }
inline double norm_cdf(double x) { return 0.5 * std::erfc(-x * 0.7071067811865476); }
inline double norm_pdf(double x) { return 0.3989422804014327 * std::exp(-0.5 * x * x); }
inline double pos(double x) { return x > 0.0 ? x : 0.0; }
using std::exp;
using std::log;
using std::sqrt;
using aad::exp;
using aad::log;
using aad::sqrt;
using aad::norm_cdf;
using aad::pos;
}  // namespace opl
