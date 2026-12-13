#include "perturb/BigFixed.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdlib>

namespace fv {

using u128 = unsigned __int128;

int BigFixed::limbsForPixelSize(double pixelSize) {
    double bits = pixelSize > 0 ? -std::log2(pixelSize) : 0.0;
    bits = std::max(bits, 0.0) + 64.0;  // guard bits below one pixel
    return 1 + std::max(1, static_cast<int>(std::ceil(bits / 64.0)));
}

void BigFixed::setLimbs(int n) {
    n = std::max(n, 2);
    const int cur = limbs();
    if (n > cur) limbs_.insert(limbs_.begin(), static_cast<size_t>(n - cur), 0);
    else if (n < cur) limbs_.erase(limbs_.begin(), limbs_.begin() + (cur - n));
    normalizeZero();
}

bool BigFixed::isZero() const {
    return std::all_of(limbs_.begin(), limbs_.end(), [](uint64_t l) { return l == 0; });
}

void BigFixed::normalizeZero() {
    if (neg_ && isZero()) neg_ = false;
}

void BigFixed::setDouble(double v, int limbs) {
    const int n = std::max(limbs, 2);
    limbs_.assign(static_cast<size_t>(n), 0);
    neg_ = v < 0;
    v = std::fabs(v);
    if (v == 0.0 || !std::isfinite(v)) { neg_ = false; return; }
    int e = 0;
    const double f = std::frexp(v, &e);                   // v = f * 2^e, f in [0.5, 1)
    uint64_t m = static_cast<uint64_t>(std::ldexp(f, 53)); // 53-bit integer mantissa
    int s = e - 53 + 64 * (n - 1);                         // bit position of m's lsb
    if (s < 0) {
        if (-s >= 64) { normalizeZero(); return; }
        m >>= -s;
        s = 0;
    }
    const int idx = s / 64, off = s % 64;
    if (idx < n) limbs_[idx] |= m << off;
    if (off && idx + 1 < n) limbs_[idx + 1] |= m >> (64 - off);
    normalizeZero();
}

double BigFixed::toDouble() const {
    const int n = limbs();
    for (int i = n - 1; i >= 0; --i) {
        if (!limbs_[i]) continue;
        double d = std::ldexp(static_cast<double>(limbs_[i]), 64 * (i - (n - 1)));
        if (i > 0) d += std::ldexp(static_cast<double>(limbs_[i - 1]), 64 * (i - 1 - (n - 1)));
        return neg_ ? -d : d;
    }
    return 0.0;
}

std::string BigFixed::toString(int fractionDigits) const {
    const int n = limbs();
    std::string s = (neg_ ? "-" : "") + std::to_string(limbs_[n - 1]) + ".";
    std::vector<uint64_t> f(limbs_.begin(), limbs_.end() - 1);
    for (int d = 0; d < fractionDigits; ++d) {
        uint64_t carry = 0;
        for (auto& l : f) {
            const u128 t = static_cast<u128>(l) * 10 + carry;
            l = static_cast<uint64_t>(t);
            carry = static_cast<uint64_t>(t >> 64);
        }
        s += static_cast<char>('0' + carry);
    }
    return s;
}

BigFixed BigFixed::fromString(std::string_view s, int minLimbs) {
    while (!s.empty() && std::isspace(static_cast<unsigned char>(s.front()))) s.remove_prefix(1);
    while (!s.empty() && std::isspace(static_cast<unsigned char>(s.back()))) s.remove_suffix(1);
    if (s.find_first_of("eE") != std::string_view::npos)
        return BigFixed(std::strtod(std::string(s).c_str(), nullptr), minLimbs);

    bool neg = false;
    if (!s.empty() && (s.front() == '-' || s.front() == '+')) {
        neg = s.front() == '-';
        s.remove_prefix(1);
    }
    const auto dot = s.find('.');
    const std::string_view intPart = s.substr(0, dot);
    const std::string_view fracPart = dot == std::string_view::npos ? std::string_view{} : s.substr(dot + 1);

    const int n = std::max(minLimbs, 1 + static_cast<int>(std::ceil((fracPart.size() * 3.3219281 + 64) / 64)));
    BigFixed x;
    x.limbs_.assign(static_cast<size_t>(n), 0);
    // Accumulate the fraction from the last digit: x = (x + d) / 10.
    for (auto it = fracPart.rbegin(); it != fracPart.rend(); ++it) {
        if (*it < '0' || *it > '9') continue;
        x.limbs_[n - 1] = static_cast<uint64_t>(*it - '0');
        uint64_t rem = 0;
        for (int i = n - 1; i >= 0; --i) {
            const u128 cur = (static_cast<u128>(rem) << 64) | x.limbs_[i];
            x.limbs_[i] = static_cast<uint64_t>(cur / 10);
            rem = static_cast<uint64_t>(cur % 10);
        }
    }
    uint64_t ip = 0;
    for (char c : intPart)
        if (c >= '0' && c <= '9') ip = ip * 10 + static_cast<uint64_t>(c - '0');
    x.limbs_[n - 1] = ip;
    x.neg_ = neg;
    x.normalizeZero();
    return x;
}

int BigFixed::cmpMag(const BigFixed& a, const BigFixed& b) {
    for (int i = a.limbs() - 1; i >= 0; --i)
        if (a.limbs_[i] != b.limbs_[i]) return a.limbs_[i] < b.limbs_[i] ? -1 : 1;
    return 0;
}

void BigFixed::addMag(const BigFixed& a, const BigFixed& b, BigFixed& out) {
    const int n = a.limbs();
    out.limbs_.resize(static_cast<size_t>(n));
    uint64_t carry = 0;
    for (int i = 0; i < n; ++i) {
        const u128 t = static_cast<u128>(a.limbs_[i]) + b.limbs_[i] + carry;
        out.limbs_[i] = static_cast<uint64_t>(t);
        carry = static_cast<uint64_t>(t >> 64);
    }
}

void BigFixed::subMag(const BigFixed& a, const BigFixed& b, BigFixed& out) {
    const int n = a.limbs();
    out.limbs_.resize(static_cast<size_t>(n));
    uint64_t borrow = 0;
    for (int i = 0; i < n; ++i) {
        const uint64_t ai = a.limbs_[i], bi = b.limbs_[i];
        const uint64_t d = ai - bi - borrow;
        borrow = (ai < bi || (ai == bi && borrow)) ? 1 : 0;
        out.limbs_[i] = d;
    }
}

void BigFixed::addSigned(const BigFixed& a, const BigFixed& b, bool bNeg, BigFixed& out) {
    bool neg;
    if (a.neg_ == bNeg) {
        addMag(a, b, out);
        neg = bNeg;
    } else if (cmpMag(a, b) >= 0) {
        subMag(a, b, out);
        neg = a.neg_;
    } else {
        subMag(b, a, out);
        neg = bNeg;
    }
    out.neg_ = neg;
    out.normalizeZero();
}

void BigFixed::add(const BigFixed& a, const BigFixed& b, BigFixed& out) { addSigned(a, b, b.neg_, out); }
void BigFixed::sub(const BigFixed& a, const BigFixed& b, BigFixed& out) { addSigned(a, b, !b.neg_, out); }

void BigFixed::mul(const BigFixed& a, const BigFixed& b, BigFixed& out, std::vector<uint64_t>& scratch) {
    const int n = a.limbs();
    scratch.assign(static_cast<size_t>(2 * n), 0);
    for (int i = 0; i < n; ++i) {
        const uint64_t ai = a.limbs_[i];
        if (!ai) continue;
        uint64_t carry = 0;
        for (int j = 0; j < n; ++j) {
            const u128 t = static_cast<u128>(ai) * b.limbs_[j] + scratch[i + j] + carry;
            scratch[i + j] = static_cast<uint64_t>(t);
            carry = static_cast<uint64_t>(t >> 64);
        }
        scratch[i + n] = carry;
    }
    const bool neg = a.neg_ != b.neg_;
    out.limbs_.resize(static_cast<size_t>(n));
    for (int k = 0; k < n; ++k) out.limbs_[k] = scratch[k + n - 1];
    out.neg_ = neg;
    out.normalizeZero();
}

void BigFixed::mul2() {
    uint64_t carry = 0;
    for (auto& l : limbs_) {
        const uint64_t next = l >> 63;
        l = (l << 1) | carry;
        carry = next;
    }
}

BigFixed BigFixed::operator-() const {
    BigFixed r = *this;
    r.neg_ = !neg_;
    r.normalizeZero();
    return r;
}

BigFixed operator+(const BigFixed& a, const BigFixed& b) {
    const int n = std::max(a.limbs(), b.limbs());
    BigFixed x = a, y = b, out;
    x.setLimbs(n);
    y.setLimbs(n);
    BigFixed::add(x, y, out);
    return out;
}

BigFixed operator-(const BigFixed& a, const BigFixed& b) { return a + (-b); }

BigFixed operator*(const BigFixed& a, const BigFixed& b) {
    const int n = std::max(a.limbs(), b.limbs());
    BigFixed x = a, y = b, out;
    x.setLimbs(n);
    y.setLimbs(n);
    std::vector<uint64_t> scratch;
    BigFixed::mul(x, y, out, scratch);
    return out;
}

void BigFixed::addDouble(double v) {
    *this = *this + BigFixed(v, limbs());
}

} // namespace fv
