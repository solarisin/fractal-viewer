#pragma once

#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace fv {

// Signed fixed-point number with one 64-bit integer limb and a variable number
// of 64-bit fraction limbs. Used for view centers and reference orbits, where
// values stay small (|x| < 2^63) but need hundreds or thousands of bits.
//
// Limbs are little-endian: limb[0] is the least significant fraction limb and
// limb[n-1] is the integer part. Value = sign * sum(limb[i] * 2^(64*(i-(n-1)))).
class BigFixed {
public:
    BigFixed() : limbs_(2, 0) {}
    explicit BigFixed(double v, int limbs = 2) { setDouble(v, limbs); }

    static BigFixed fromString(std::string_view s, int minLimbs = 2);
    static int limbsForPixelSize(double pixelSize);  // enough bits to resolve pixelSize

    int limbs() const { return static_cast<int>(limbs_.size()); }
    void setLimbs(int n);  // extends with zeros or truncates low limbs
    bool negative() const { return neg_; }
    bool isZero() const;

    double toDouble() const;
    std::string toString(int fractionDigits) const;

    // Results take the larger precision of the operands.
    friend BigFixed operator+(const BigFixed& a, const BigFixed& b);
    friend BigFixed operator-(const BigFixed& a, const BigFixed& b);
    friend BigFixed operator*(const BigFixed& a, const BigFixed& b);
    BigFixed operator-() const;
    BigFixed& operator+=(const BigFixed& b) { return *this = *this + b; }

    // Fast paths for the reference orbit: same precision, results truncated.
    static void mul(const BigFixed& a, const BigFixed& b, BigFixed& out, std::vector<uint64_t>& scratch);
    static void add(const BigFixed& a, const BigFixed& b, BigFixed& out);
    static void sub(const BigFixed& a, const BigFixed& b, BigFixed& out);
    void mul2();  // *= 2

    // Adds a double (exactly, within this number's precision).
    void addDouble(double v);

private:
    void setDouble(double v, int limbs);
    static int cmpMag(const BigFixed& a, const BigFixed& b);  // same limb count
    static void addMag(const BigFixed& a, const BigFixed& b, BigFixed& out);
    static void subMag(const BigFixed& a, const BigFixed& b, BigFixed& out);  // |a| >= |b|
    static void addSigned(const BigFixed& a, const BigFixed& b, bool bNeg, BigFixed& out);
    void normalizeZero();

    std::vector<uint64_t> limbs_;
    bool neg_ = false;
};

} // namespace fv
