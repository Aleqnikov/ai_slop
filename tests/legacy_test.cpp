#include "Exceptions/UniversalStringException.h"
#include "Polynomial.h"

#include <gtest/gtest.h>
#include <numeric>

namespace {

std::string as_text(NaturalNumber number) {
    return number.toString();
}

// Читаем поля напрямую. RationalNumber::toString повторно вызывает reduce.
std::string fields(const RationalNumber& value) {
    return value.getIntegerNumerator().toString() + "/" + as_text(value.getNaturalDenominator());
}

TEST(LegacyGcd, EuclidAndSymmetry) {
    const NaturalNumber a(1071), b(462);
    EXPECT_EQ(as_text(a.GCD(b)), "21");
    EXPECT_EQ(as_text(b.GCD(a)), "21");
    EXPECT_EQ(as_text(a), "1071");
    EXPECT_EQ(as_text(b), "462");
}

TEST(LegacyGcd, ZeroUnitEqualAndCoprime) {
    const NaturalNumber zero(0), one(1), two(2), nine(9);
    EXPECT_EQ(as_text(zero.GCD(nine)), "9");
    EXPECT_EQ(as_text(nine.GCD(zero)), "9");
    EXPECT_EQ(as_text(one.GCD(nine)), "1");
    EXPECT_EQ(as_text(nine.GCD(nine)), "9");
    EXPECT_EQ(as_text(two.GCD(nine)), "1");
    EXPECT_THROW(zero.GCD(zero), UniversalStringException);
}

TEST(LegacyGcd, BeyondMachineRange) {
    const NaturalNumber a("42000000000000000000000000000000000000");
    const NaturalNumber b("56000000000000000000000000000000000000");
    EXPECT_EQ(as_text(a.GCD(b)), "14000000000000000000000000000000000000");
}

TEST(LegacyGcd, AgreesWithIndependentMachineRangeOracle) {
    for (unsigned a = 0; a <= 15; ++a) {
        for (unsigned b = 0; b <= 15; ++b) {
            if (a == 0 && b == 0) continue;
            EXPECT_EQ(as_text(NaturalNumber(a).GCD(NaturalNumber(b))), std::to_string(std::gcd(a, b)))
                << "a=" << a << ", b=" << b;
        }
    }
}

TEST(LegacyQuotient, LongDivisionAndBoundaries) {
    EXPECT_EQ(as_text(NaturalNumber(1007).quotient(NaturalNumber(19))), "53");
    EXPECT_EQ(as_text(NaturalNumber(1006).quotient(NaturalNumber(19))), "52");
    EXPECT_EQ(as_text(NaturalNumber(0).quotient(NaturalNumber(17))), "0");
    EXPECT_EQ(as_text(NaturalNumber(2).quotient(NaturalNumber(3))), "0");
    EXPECT_EQ(as_text(NaturalNumber(3).quotient(NaturalNumber(3))), "1");
    EXPECT_EQ(as_text(NaturalNumber(3).quotient(NaturalNumber(1))), "3");
}

TEST(LegacyQuotient, HugeDividendAndZeroDivisor) {
    const NaturalNumber number("123456789012345678901234567890");
    EXPECT_EQ(as_text(number.quotient(NaturalNumber(10))), "12345678901234567890123456789");
    EXPECT_THROW(number.quotient(NaturalNumber(0)), UniversalStringException);
}

TEST(LegacyReduce, ReducesNegativeNumeratorAndIsIdempotent) {
    const RationalNumber fraction("-24/36");
    fraction.reduce();
    EXPECT_EQ(fields(fraction), "-2/3");
    fraction.reduce();
    EXPECT_EQ(fields(fraction), "-2/3");
}

TEST(LegacyReduce, ZeroUnitAndAlreadyReduced) {
    const RationalNumber zero("0/29"), unit("21/21"), reduced("7/11");
    zero.reduce();
    unit.reduce();
    reduced.reduce();
    EXPECT_EQ(fields(zero), "0/1");
    EXPECT_EQ(fields(unit), "1/1");
    EXPECT_EQ(fields(reduced), "7/11");
}

TEST(LegacyReduce, BeyondMachineRange) {
    const RationalNumber fraction("-420000000000000000000000000000/560000000000000000000000000000");
    fraction.reduce();
    EXPECT_EQ(fields(fraction), "-3/4");
}

TEST(LegacyReduce, DocumentsZeroDenominatorDefect) {
    const RationalNumber invalid("3/0");
    invalid.reduce();
    EXPECT_EQ(fields(invalid), "1/0");
    const RationalNumber indeterminate("0/0");
    EXPECT_THROW(indeterminate.reduce(), UniversalStringException);
}

TEST(LegacyDerivative, ConstantAndZero) {
    const Polynomial constant(std::vector<RationalNumber>{RationalNumber("-4/3")});
    const Polynomial zero(std::vector<RationalNumber>{RationalNumber("0/1")});
    auto a = constant.derivative();
    auto b = zero.derivative();
    ASSERT_EQ(a.getCoefficients().size(), 1u);
    ASSERT_EQ(b.getCoefficients().size(), 1u);
    EXPECT_EQ(fields(a.getCoefficients()[0]), "0/1");
    EXPECT_EQ(fields(b.getCoefficients()[0]), "0/1");
}

TEST(LegacyDerivative, DifferentiatesMixedCoefficientsInAscendingOrder) {
    Polynomial input(std::vector<RationalNumber>{
        RationalNumber("5/1"), RationalNumber("-2/3"), RationalNumber("0/1"),
        RationalNumber("7/5"), RationalNumber("1/2"),
    });
    auto derivative = input.derivative();
    const auto& coefficients = derivative.getCoefficients();
    ASSERT_EQ(coefficients.size(), 4u);
    EXPECT_EQ(fields(coefficients[0]), "-2/3");
    EXPECT_EQ(fields(coefficients[1]), "0/1");
    EXPECT_EQ(fields(coefficients[2]), "21/5");
    EXPECT_EQ(fields(coefficients[3]), "4/2");
    EXPECT_EQ(fields(input.getCoefficients()[3]), "7/5");
}

TEST(LegacyDerivative, HugeCoefficientAndLeadingZeros) {
    Polynomial input(std::vector<RationalNumber>{
        RationalNumber("0"), RationalNumber("0"), RationalNumber("123456789012345678901234567890/7"),
        RationalNumber("0"),
    });
    auto derivative = input.derivative();
    const auto& coefficients = derivative.getCoefficients();
    ASSERT_EQ(coefficients.size(), 3u);
    EXPECT_EQ(fields(coefficients[0]), "0/1");
    EXPECT_EQ(fields(coefficients[1]), "246913578024691357802469135780/7");
    EXPECT_EQ(fields(coefficients[2]), "0/1");
}

TEST(LegacyDerivative, DocumentsEmptyVectorDefect) {
    Polynomial invalid(std::vector<RationalNumber>{});
    EXPECT_GT(invalid.getDegree(), 0u);
    EXPECT_TRUE(invalid.getCoefficients().empty());
}

} // namespace
