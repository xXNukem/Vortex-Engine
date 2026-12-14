#pragma once

#include "vortex/core/geometry/point.h"

#include <algorithm>
#include <array>
#include <cassert>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <utility>

namespace vortex::subdivision_detail {

// One unit is 2^-292. The least significant bit of the smallest input
// (exponent -240) fits exactly. Coordinates use <=533 bits, differences
// <=534, determinants <=1069, homogeneous numerators <=1605. The largest
// expression is a side test on three homogeneous points (two numerators
// and one denominator, six terms). 136 base-2^32 digits suffice.
class Integer {
    std::array<std::uint32_t, 136> words_{};
    std::size_t count_ = 0;
    bool negative_ = false;

    void trim() {
        while (count_ && !words_[count_ - 1]) --count_;
        if (!count_) negative_ = false;
    }

    int compareMagnitude(const Integer& rhs) const {
        if (count_ != rhs.count_) return count_ > rhs.count_ ? 1 : -1;
        for (auto i = count_; i-- > 0;) {
            if (words_[i] != rhs.words_[i]) return words_[i] > rhs.words_[i] ? 1 : -1;
        }
        return 0;
    }

    void subtractMagnitude(const Integer& rhs) {
        std::uint64_t borrow = 0;
        for (std::size_t i = 0; i < count_; ++i) {
            const std::uint64_t value = std::uint64_t(words_[i]) - rhs.words_[i] - borrow;
            words_[i] = static_cast<std::uint32_t>(value);
            borrow = value >> 63;
        }
        trim();
    }

    Integer shifted(unsigned bits) const {
        Integer out;
        const unsigned offset = bits / 32, shift = bits % 32;
        assert(count_ + offset + 1 <= words_.size());
        std::uint64_t carry = 0;
        for (std::size_t i = 0; i < count_; ++i) {
            const auto part = (std::uint64_t(words_[i]) << shift) | carry;
            out.words_[i + offset] = static_cast<std::uint32_t>(part);
            carry = part >> 32;
        }
        out.count_ = count_ + offset;
        if (carry) out.words_[out.count_++] = static_cast<std::uint32_t>(carry);
        return out;
    }

    unsigned bits() const {
        unsigned n = 32 * static_cast<unsigned>(count_ - 1);
        for (auto top = words_[count_ - 1]; top; top >>= 1) ++n;
        return n;
    }

public:
    Integer() = default;

    static Integer one() {
        Integer result;
        result.words_[0] = 1;
        result.count_ = 1;
        return result;
    }

    static Integer units(double x) {
        static_assert(std::numeric_limits<double>::is_iec559 && std::numeric_limits<double>::digits == 53);
        if (x == 0) return {};
        int exponent = 0;
        const double fraction = std::frexp(std::abs(x), &exponent);
        const auto mantissa = static_cast<std::uint64_t>(std::ldexp(fraction, 53));
        Integer raw;
        raw.words_[0] = static_cast<std::uint32_t>(mantissa);
        raw.words_[1] = static_cast<std::uint32_t>(mantissa >> 32);
        raw.count_ = 2;
        auto out = raw.shifted(static_cast<unsigned>(exponent + 239));
        out.negative_ = x < 0;
        return out;
    }

    int sign() const { return !count_ ? 0 : negative_ ? -1 : 1; }

    Integer operator-() const {
        auto result = *this;
        if (count_) result.negative_ = !negative_;
        return result;
    }

    friend Integer operator+(const Integer& a, const Integer& b) {
        if (a.compareMagnitude(b) < 0) return b + a;
        auto out = a;
        if (a.negative_ != b.negative_) {
            out.subtractMagnitude(b);
            return out;
        }
        std::uint64_t carry = 0;
        for (std::size_t i = 0; i < a.count_; ++i) {
            const auto value = std::uint64_t(a.words_[i]) + b.words_[i] + carry;
            out.words_[i] = static_cast<std::uint32_t>(value);
            carry = value >> 32;
        }
        if (carry) out.words_[out.count_++] = static_cast<std::uint32_t>(carry);
        return out;
    }

    friend Integer operator-(const Integer& a, const Integer& b) { return a + -b; }

    friend Integer operator*(const Integer& a, const Integer& b) {
        if (!a.count_ || !b.count_) return {};
        Integer out;
        out.count_ = a.count_ + b.count_;
        assert(out.count_ <= out.words_.size());
        out.negative_ = a.negative_ != b.negative_;
        for (std::size_t i = 0; i < a.count_; ++i) {
            if (!a.words_[i]) continue;
            std::uint64_t carry = 0;
            for (std::size_t j = 0; j < b.count_; ++j) {
                const auto product = std::uint64_t(a.words_[i]) * b.words_[j] + out.words_[i + j] + carry;
                out.words_[i + j] = static_cast<std::uint32_t>(product);
                carry = product >> 32;
            }
            out.words_[i + b.count_] = static_cast<std::uint32_t>(carry);
        }
        out.trim();
        return out;
    }

    // Divide only the 53 significant bits. Compare the exact remainder
    // with half a unit in the last place before converting to double.
    bool coordinate(const Integer& denominator, double& value, bool& exact) const {
        assert(denominator.sign() > 0);
        if (!count_) {
            value = 0;
            return true;
        }
        if (compareMagnitude(denominator.shifted(52)) < 0 ||
            compareMagnitude(denominator.shifted(532)) > 0) return false;
        unsigned top = bits() - denominator.bits();
        if (compareMagnitude(denominator.shifted(top)) < 0) --top;
        const unsigned shift = top - 52;
        auto remainder = *this;
        std::uint64_t mantissa = 0;
        for (int i = 52; i >= 0; --i) {
            const auto divisor = denominator.shifted(shift + static_cast<unsigned>(i));
            if (remainder.compareMagnitude(divisor) >= 0) {
                remainder.subtractMagnitude(divisor);
                mantissa |= std::uint64_t{1} << i;
                if (!remainder.count_) break;
            }
        }
        if (remainder.count_) {
            exact = false;
            const int half = remainder.shifted(1).compareMagnitude(denominator.shifted(shift));
            if (half > 0 || (!half && (mantissa & 1))) ++mantissa;
        }
        value = std::ldexp(static_cast<double>(mantissa), static_cast<int>(shift) - 292);
        if (negative_) value = -value;
        return true;
    }
};

struct ExactPoint {
    Integer x, y, w;

    static ExactPoint from(Point p) {
        return {Integer::units(p.x), Integer::units(p.y), Integer::one()};
    }

    bool equals(const ExactPoint& other) const {
        return !(x * other.w - other.x * w).sign() && !(y * other.w - other.y * w).sign();
    }
};

// A + t(B-A). For a crossing use the normal to CD. For an explicit
// contact use the direction AB as the normal through the query C.
inline ExactPoint construct(Point a, Point b, Point c, const Point* d) {
    const auto start = ExactPoint::from(a), finish = ExactPoint::from(b), query = ExactPoint::from(c);
    const auto dx = finish.x - start.x, dy = finish.y - start.y;
    const auto nx = d ? Integer::units(d->y) - query.y : dx;
    const auto ny = d ? query.x - Integer::units(d->x) : dy;
    auto numerator = (query.x - start.x) * nx + (query.y - start.y) * ny;
    auto denominator = dx * nx + dy * ny;
    if (denominator.sign() < 0) {
        denominator = -denominator;
        numerator = -numerator;
    }
    if (!d && numerator.sign() <= 0) return start;
    if (!d && (numerator - denominator).sign() >= 0) return finish;
    return {start.x * denominator + numerator * dx, start.y * denominator + numerator * dy, denominator};
}

// Homogeneous determinant. All weights are strictly positive.
inline int side(const ExactPoint& a, const ExactPoint& b, const ExactPoint& c) {
    return ((a.x * b.y - a.y * b.x) * c.w + (b.x * c.y - b.y * c.x) * a.w +
            (c.x * a.y - c.y * a.x) * b.w).sign();
}
} // namespace vortex::subdivision_detail
