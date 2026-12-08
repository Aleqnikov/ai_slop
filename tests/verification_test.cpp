#include "vfy/frontend.hpp"
#include "vfy/verification.hpp"

#include <gtest/gtest.h>

namespace {

using namespace vfy;
using enum TokenType;

AnalyzedProgram read(std::string_view source) {
    return analyze(parse(tokenize(source)));
}

TEST(Substitution, CopiesOnlyChangedPathsAndDoesNotMutateSource) {
    const auto analyzed = read("function f(x:int, y:int) -> int requires true; ensures x + y = x; {return 0;}");
    const auto original = analyzed.program.postcondition;
    const auto x = analyzed.program.parameters[0].name.symbol;
    const auto replaced = substitute(original, x, integer("3"));
    EXPECT_EQ(format(*original), "((x + y) = x)");
    EXPECT_EQ(format(*replaced), "((3 + y) = 3)");
    EXPECT_EQ(replaced->lhs->arguments[1], original->lhs->arguments[1]);
    EXPECT_EQ(substitute(original, 1000, integer("3")), original);
}

TEST(Substitution, RespectsShadowingAndSubstitutesBuiltinArguments) {
    const auto analyzed = read("function f(d:int) -> int requires true; "
                               "ensures abs(d)=1 && (forall(d:int). abs(d)>=0); {return 0;}");
    const auto original = analyzed.program.postcondition;
    const auto outer = analyzed.program.parameters[0].name.symbol;
    const auto binder = original->right->binder.symbol;
    const auto changed = substitute(original, outer, integer("1"));
    EXPECT_EQ(format(*changed->left), "(abs(1) = 1)");
    EXPECT_EQ(changed->right, original->right);
    const auto rendered = "(forall (d#" + std::to_string(binder) + ": int). (abs(d#"
                          + std::to_string(binder) + ") >= 0))";
    EXPECT_EQ(format(*changed->right), rendered);
    EXPECT_EQ(substitute(original, binder, integer("3")), original);
}

TEST(Substitution, RenamesBinderIfReplacementUsesSameSymbol) {
    const auto analyzed = read("function f(x:int) -> int requires true; "
                               "ensures forall (y:int). x < y; {return x;}");
    const auto original = analyzed.program.postcondition;
    const auto replacement = original->left->rhs;
    const auto x = analyzed.program.parameters[0].name.symbol;
    const auto changed = substitute(original, x, replacement);
    EXPECT_NE(original->binder.symbol, changed->binder.symbol);
    EXPECT_EQ(changed->left->lhs->name.symbol, original->binder.symbol);
    EXPECT_EQ(changed->left->rhs->name.symbol, changed->binder.symbol);
    EXPECT_EQ(free_symbols(changed), (std::set<SymbolId>{original->binder.symbol}));
}

TEST(Substitution, RejectsTypeMismatch) {
    const auto analyzed = read("function f(r:rat) -> rat requires den(r)>0; ensures result=r; {return r;}");
    EXPECT_THROW(substitute(analyzed.program.postcondition, analyzed.program.result.symbol, integer("0")),
                 std::logic_error);
}

TEST(Wp, AssignmentAndReverseSequence) {
    const auto analyzed = read("function f(a:int) -> int requires true; ensures true; {var x:int:=a; var y:int:=0;"
                               "x:=x+2; y:=x*3; assert y>15; return y;}");
    const auto& block = analyzed.program.statements;
    const auto goal = block[2].condition;
    EXPECT_EQ(format(*weakest_precondition(Block{block[0], block[1]}, goal)), "(((x + 2) * 3) > 15)");
    const auto after_first = compare(OP_GREATER, block[0].value->arguments[0], integer("10"));
    EXPECT_EQ(format(*weakest_precondition(block[0], after_first)), "((x + 2) > 10)");
}

TEST(Wp, BranchAndWhileRules) {
    const auto analyzed = read("function f(a:int) -> int requires true; ensures true; {var x:int:=a;"
                               "if(x>0) {x:=x-1;} else {x:=x+1;} while(x>0) invariant x>=0; {x:=x-1;} return x;}");
    const auto& block = analyzed.program.statements;
    const auto goal = block[1].invariant;
    EXPECT_EQ(format(*weakest_precondition(block[0], goal)),
              "(((x > 0) -> ((x - 1) >= 0)) && ((!(x > 0)) -> ((x + 1) >= 0)))");
    EXPECT_EQ(weakest_precondition(block[1], boolean(false)), goal);
}

TEST(Wp, AssertionAndAssumption) {
    const auto a = read("function f(a:int) -> int requires true; ensures true; {assert a>=0; assume a>0; return a;}");
    const auto goal = compare(OP_NOT_EQUAL, a.program.returned, integer("0"));
    EXPECT_EQ(format(*weakest_precondition(a.program.statements, goal)), "((a >= 0) && ((a > 0) -> (a != 0)))");
}

TEST(Wp, DefinednessForAllPartialOperationsAndShortCircuit) {
    const auto a = read("function f(p:poly[2], k:int, n:int, d:int, r:rat) -> rat requires den(r)>0; "
                        "ensures d=0 || (n div d > 0 -> n%d=0); "
                        "{return coeff(set_coeff(p,k,rat(n,d)),k) / r;}");
    const auto formula = format(*defined(a.program.returned));
    EXPECT_NE(formula.find("(d != 0)"), std::string::npos);
    EXPECT_NE(formula.find("(k >= 0)"), std::string::npos);
    EXPECT_NE(formula.find("(k <= 2)"), std::string::npos);
    EXPECT_NE(formula.find("(num(r) != 0)"), std::string::npos);
    EXPECT_EQ(format(*defined(a.program.postcondition)),
              "((!(d = 0)) -> ((d > 0) && (((n div d) > 0) -> (d > 0))))");
}

TEST(Conditions, MainSubstitutesReturnAndLocalDeclarations) {
    const auto a = read("function f(a:int) -> int requires a>=0; ensures result=a+3; "
                        "{var x:int:=a+1; var y:int:=x+2; return y;}");
    const auto conditions = generate_conditions(a);
    ASSERT_EQ(conditions.size(), 1u);
    EXPECT_EQ(conditions[0].kind, VCKind::Main);
    EXPECT_EQ(format(*conditions[0].formula), "((a >= 0) -> (((a + 1) + 2) = (a + 3)))");
}

TEST(Conditions, AddsSeparatePreconditionAndLoopGuardSafety) {
    const auto a = read("function f(a:int,b:int) -> int requires a div b >= 0; ensures true; {"
                        "var z:int:=a; while(a div z > 0) invariant z>=0; {z:=z-1;} return z;}");
    const auto conditions = generate_conditions(a);
    ASSERT_EQ(conditions.size(), 5u);
    EXPECT_EQ(conditions[0].kind, VCKind::Main);
    EXPECT_EQ(conditions[1].kind, VCKind::LoopPreservation);
    EXPECT_EQ(conditions[2].kind, VCKind::LoopExit);
    EXPECT_EQ(conditions[3].kind, VCKind::LoopConditionSafety);
    EXPECT_EQ(conditions[4].kind, VCKind::PreconditionSafety);
    EXPECT_EQ(format(*conditions[4].formula), "(b > 0)");
    for (std::size_t i = 0; i < conditions.size(); ++i) EXPECT_EQ(conditions[i].id, i + 1);
}

TEST(Conditions, NestedLoopsHaveDistinctLocationsAndNoDuplicates) {
    const auto a = read("function f(a:int) -> int requires a>=0; ensures true; {var x:int:=a; var y:int:=0;\n"
                        "while(x>0) invariant x>=0; {y:=x;\n"
                        "while(y>0) invariant y>=0; {y:=y-1;} x:=x-1;} return x;}");
    const auto conditions = generate_conditions(a);
    ASSERT_EQ(conditions.size(), 5u);
    EXPECT_EQ(conditions[1].location.line, 3u);
    EXPECT_EQ(conditions[2].location.line, 3u);
    EXPECT_EQ(conditions[3].location.line, 2u);
    EXPECT_EQ(conditions[4].location.line, 2u);
}

} // namespace
