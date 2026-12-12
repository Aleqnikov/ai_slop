#include "vfy/frontend.hpp"
#include "vfy/verifier.hpp"

#include <gtest/gtest.h>

#include <chrono>
#include <filesystem>
#include <fstream>
#include <random>
#include <sstream>

namespace {

using namespace vfy;
using namespace std::string_literals;

// У каждого теста свой каталог, в том числе при параллельных запусках.
struct TestDirectory {
    std::filesystem::path path;

    TestDirectory() {
        const auto candidate = std::to_string(std::chrono::steady_clock::now().time_since_epoch().count());
        for (unsigned i = 0; ; ++i) {
            path = std::filesystem::temp_directory_path() / ("vfy-test-" + candidate + "-" + std::to_string(i));
            if (std::filesystem::create_directory(path)) break;
        }
    }

    ~TestDirectory() {
        std::error_code ignored;
        std::filesystem::remove_all(path, ignored);
    }
};

AnalyzedProgram read(std::string_view source) {
    return analyze(parse(tokenize(source)));
}

std::vector<SolverResult> solve(std::string_view source) {
    const auto analyzed = read(source);
    return check_conditions(generate_conditions(analyzed), analyzed.symbols);
}

void expect_proved(std::string_view source) {
    const auto statuses = solve(source);
    ASSERT_FALSE(statuses.empty());
    for (const auto& status : statuses) {
        EXPECT_EQ(status.status, SolverStatus::Unsat) << "VC #" << status.vc_id << " " << status.reason;
    }
}

TEST(Z3Adapter, ChecksEachNegatedConditionIndependently) {
    const auto results = check_conditions({
        {1, VCKind::Main, boolean(true), {}, ""},
        {2, VCKind::Main, boolean(false), {}, ""},
        {3, VCKind::Main, boolean(true), {}, ""},
    }, {});
    ASSERT_EQ(results.size(), 3u);
    EXPECT_EQ(results[0].status, SolverStatus::Unsat);
    EXPECT_FALSE(results[0].counterexample);
    EXPECT_EQ(results[1].status, SolverStatus::Sat);
    ASSERT_TRUE(results[1].counterexample);
    EXPECT_TRUE(results[1].counterexample->values.empty());
    EXPECT_EQ(results[2].status, SolverStatus::Unsat);
}

TEST(Z3Adapter, ReportsMalformedAstAsTechnicalError) {
    const auto missing = VerificationCondition{1, VCKind::Main, nullptr, {3, 5}, ""};
    try {
        check_conditions({missing}, {});
        FAIL() << "Ожидалась ошибка трансляции";
    } catch (const Diagnostic& error) {
        EXPECT_EQ(error.stage, "Z3 Adapter");
        EXPECT_EQ(error.location, (SourceLocation{3, 5}));
    }
}

TEST(Z3Adapter, UsesExactSignedIntegersAndEuclideanDivision) {
    expect_proved("function f() -> int requires true; ensures result=-3;"
                  "{ assert -7 % 3 = 2 && 7 div 3 = 2 && 0001 = 1;"
                  "assert 99999999999999999999999999999 + 1 = 100000000000000000000000000000;"
                  "return -7 div 3; }");
}

TEST(Z3Adapter, HandlesRationalArithmeticAndSignWithoutReducingPairs) {
    expect_proved("function f() -> rat requires true;"
                  "ensures num(result)=2 && den(result)=4 && result=rat(1,2); {"
                  "assert (rat(1,3) + rat(1,6)) > rat(1,3);"
                  "assert rat(1,3) - rat(1,6) = rat(1,6);"
                  "assert 3*rat(2,5) = rat(2,5)*3;"
                  "assert rat(3,5) / rat(-2,1) = rat(-3,10);"
                  "assert den(rat(1,-2))=2 && num(rat(1,-2))=-1;"
                  "assert -rat(1,2) <= rat(-1,2);"
                  "return rat(2,4);}");
}

TEST(Z3Adapter, UpdatesExactlyOneSymbolicCoefficient) {
    expect_proved("function f(p:poly[2], k:int) -> poly[2] requires k>=0 && k<size(p);"
                  "ensures size(result)=3 && coeff(result,k)=rat(-1,3) &&"
                  "(forall(j:int). (j>=0 && j<3 && j!=k) -> coeff(result,j)=coeff(p,j));"
                  "{return set_coeff(p,k,rat(-1,3));}");
}

TEST(Z3Adapter, DegreeZeroPolynomial) {
    expect_proved("function f(p:poly[0]) -> poly[0] requires true;"
                  "ensures size(result)=1 && coeff(result,0)=rat(0,1); {return zero_poly(0);}");
}

TEST(Z3Adapter, ExactIntegerCounterexampleExcludesBoundAndUnusedSymbols) {
    const auto results = solve("function f(k:int, unused:int) -> int requires k=-123456789012345678901;"
                               "ensures forall(k:int). result>k; {return k;}");
    ASSERT_EQ(results[0].status, SolverStatus::Sat);
    ASSERT_TRUE(results[0].counterexample);
    const auto& values = results[0].counterexample->values;
    ASSERT_EQ(values.size(), 1u);
    EXPECT_EQ(values[0].name, "k");
    EXPECT_EQ(std::get<std::string>(values[0].value), "-123456789012345678901");
}

TEST(Z3Adapter, ExtractsRationalAndPolynomialCounterexamples) {
    const auto rational = solve("function f(r:rat) -> rat requires den(r)=3 && num(r)=-2;"
                                "ensures result=rat(0,1); {return r;}");
    ASSERT_EQ(rational[0].status, SolverStatus::Sat);
    ASSERT_TRUE(rational[0].counterexample);
    ASSERT_EQ(rational[0].counterexample->values.size(), 1u);
    const auto& value = std::get<RationalValue>(rational[0].counterexample->values[0].value);
    EXPECT_EQ(value.numerator, "-2");
    EXPECT_EQ(value.denominator, "3");

    const auto poly = solve("function f(p:poly[0]) -> poly[0] "
                            "requires num(coeff(p,0))=2 && den(coeff(p,0))=5;"
                            "ensures coeff(result,0)=rat(0,1); {return p;}");
    ASSERT_EQ(poly[0].status, SolverStatus::Sat);
    ASSERT_TRUE(poly[0].counterexample);
    ASSERT_EQ(poly[0].counterexample->values.size(), 1u);
    const auto& coefficients = std::get<std::vector<RationalValue>>(poly[0].counterexample->values[0].value);
    ASSERT_EQ(coefficients.size(), 1u);
    EXPECT_EQ(coefficients[0].numerator, "2");
    EXPECT_EQ(coefficients[0].denominator, "5");
}

TEST(Z3Adapter, OmitsUninterpretedInputs) {
    const auto result = solve("function f(k:int) -> int requires k=k; ensures false; {return 1;}");
    ASSERT_EQ(result[0].status, SolverStatus::Sat);
    ASSERT_TRUE(result[0].counterexample);
    EXPECT_TRUE(result[0].counterexample->values.empty());
    EXPECT_EQ(result[0].counterexample->unavailable, (std::vector<std::string>{"k"}));
}

TEST(Z3Adapter, CompletesPartiallySpecifiedPolynomialModel) {
    const auto statuses = solve("function f(p:poly[1]) -> int requires num(coeff(p,1))=5;"
                                "ensures false; {return 0;}");
    ASSERT_EQ(statuses[0].status, SolverStatus::Sat);
    ASSERT_TRUE(statuses[0].counterexample);
    const auto& values = statuses[0].counterexample->values;
    ASSERT_EQ(values.size(), 1u);
    EXPECT_TRUE(values[0].completed);
    const auto& coefficients = std::get<std::vector<RationalValue>>(values[0].value);
    ASSERT_EQ(coefficients.size(), 2u);
    EXPECT_EQ(coefficients[1].numerator, "5");
}

TEST(Z3Adapter, ResolvesSymbolicQuotientBoundsForNegativeInputs) {
    expect_proved("function f(a:int,b:int) -> int requires b>0;"
                  "ensures b*result<=a && a<b*(result+1); {return a div b;}");
}

TEST(Z3Adapter, DoesNotCancelRoundedQuotients) {
    // Только одно из двух делений точное. Проверяем оба порядка.
    for (const auto* inputs : {"a=2 && b=3", "a=3 && b=2"}) {
        const auto results = solve("function f(a:int,b:int) -> int requires "s + inputs +
                                   "; ensures forall(k:int). k=2 -> (a div k)*b = a*(b div k);"
                                   " {return 0;}");
        ASSERT_EQ(results.size(), 1u);
        EXPECT_EQ(results[0].status, SolverStatus::Sat) << inputs;
        EXPECT_TRUE(results[0].counterexample);
    }
}

TEST(Z3Adapter, AllowsUnitDivisorOfAnExactQuotient) {
    const auto results = solve("function f(a:int,b:int) -> int requires a=6 && b=2;"
                               "ensures forall(d:int). d>0 -> result%d!=0 || b%(b*d)!=0;"
                               "{return a div b;}");
    ASSERT_EQ(results[0].status, SolverStatus::Sat);
    EXPECT_TRUE(results[0].counterexample);
}

TEST(Z3Adapter, ChecksCounterexampleWithExactModuloSemantics) {
    const auto statuses = solve("function f(a:int) -> int requires a=6;"
                                "ensures forall(d:int). d>0 -> result%d=0; {return a;}");
    ASSERT_EQ(statuses[0].status, SolverStatus::Sat);
    ASSERT_TRUE(statuses[0].counterexample);
    ASSERT_EQ(statuses[0].counterexample->values.size(), 1u);
    EXPECT_EQ(std::get<std::string>(statuses[0].counterexample->values[0].value), "6");
}

struct FlagFormula {
    std::string source;
    unsigned table;
};

// Маска хранит независимый эталон из восьми строк таблицы истинности.
FlagFormula random_formula(std::mt19937& random, int depth) {
    constexpr unsigned universe = 0xff;
    if (depth == 0) {
        switch (random() % 5) {
        case 0: return {"false", 0};
        case 1: return {"true", universe};
        case 2: return {"a=0", 0xaa};
        case 3: return {"0=b", 0xcc};
        default: return {"c!=0", 0x0f};
        }
    }
    const auto first = random_formula(random, depth - 1);
    const auto second = random_formula(random, depth - 1);
    switch (random() % 4) {
    case 0: return {"!(" + first.source + ")", universe ^ first.table};
    case 1: return {"(" + first.source + ")&&(" + second.source + ")", first.table & second.table};
    case 2: return {"(" + first.source + ")||(" + second.source + ")", first.table | second.table};
    default: return {"(" + first.source + ")->(" + second.source + ")", (universe ^ first.table) | second.table};
    }
}

TEST(Propositional, ComparesPicoSatWithZ3AndGeneratedTruthTables) {
    std::mt19937 random(4385);
    for (int i = 0; i < 64; ++i) {
        const auto example = random_formula(random, 1 + i % 4);
        const auto analyzed = read("function f(a:int,b:int,c:int) -> int requires true; ensures "
                                   + example.source + "; {return 0;}");
        const auto conditions = generate_conditions(analyzed);
        const auto results = check_conditions(conditions, analyzed.symbols, {3000, true});
        ASSERT_EQ(results.size(), 1u);
        ASSERT_TRUE(results[0].propositional_status) << example.source;
        const auto expected = example.table == 0xff ? SolverStatus::Unsat : SolverStatus::Sat;
        EXPECT_EQ(results[0].status, expected) << example.source;
        EXPECT_EQ(*results[0].propositional_status, expected) << example.source;
    }
}

TEST(Propositional, IgnoresArithmeticAndQuantificationOutsideTheFlagFragment) {
    for (const auto* formula : {"a>0", "a=1", "a=b", "forall(d:int). d=0 || d!=0"}) {
        const auto a = read("function f(a:int,b:int) -> int requires true; ensures "s + formula + "; {return a;}");
        EXPECT_FALSE(check_propositional(a.program.postcondition)) << formula;
    }
}

TEST(Verification, FailsForUnsafeReturnAndUnusedInitializer) {
    const auto divided = solve("function f(b:int) -> int requires b=0; ensures true; {return 1 div b;}");
    EXPECT_EQ(divided[0].status, SolverStatus::Sat);
    const auto fraction = solve("function f() -> int requires true; ensures true; {var r:rat:=rat(1,0); return 42;}");
    EXPECT_EQ(fraction[0].status, SolverStatus::Sat);
    const auto rational_div = solve("function f() -> rat requires true; ensures true; {return rat(1,2)/rat(0,3);}");
    EXPECT_EQ(rational_div[0].status, SolverStatus::Sat);
}

TEST(Verification, RequiresAndEnsuresDefinedness) {
    const auto pre = solve("function f(a:int) -> int requires 1 div a=1; ensures true; {return a;}");
    ASSERT_EQ(pre.size(), 2u);
    EXPECT_EQ(pre[1].status, SolverStatus::Sat);
    const auto post = solve("function f() -> int requires true; ensures 0 % result=0; {return 0;}");
    EXPECT_EQ(post[0].status, SolverStatus::Sat);
    expect_proved("function f() -> int requires true || 1 div 0 > 0;"
                  "ensures false -> 1 div result = 0; {return 0;}");
}

TEST(Verification, RejectsInvalidRationalInputDomainAndSymbolicIndexes) {
    const auto rational = solve("function f(r:rat) -> int requires true; ensures true; {return 1;}");
    ASSERT_EQ(rational.size(), 2u);
    EXPECT_EQ(rational[1].status, SolverStatus::Sat);
    const auto index = solve("function f(p:poly[2], i:int) -> rat requires i=3; ensures true; {return coeff(p,i);}");
    EXPECT_EQ(index[0].status, SolverStatus::Sat);
}

TEST(Verification, AssertionsAndAssumptionsDiffer) {
    EXPECT_EQ(solve("function f() -> int requires true; ensures true; {assert false; return 0;}")[0].status,
              SolverStatus::Sat);
    expect_proved("function f() -> int requires true; ensures false; {assume false; return 0;}");
    EXPECT_EQ(solve("function f() -> int requires true; ensures false; {assume 1%0=0; return 0;}")[0].status,
              SolverStatus::Sat);
}

TEST(Verification, LoopExitUsesTheWholeContinuation) {
    expect_proved("function f(a:int) -> int requires a>=0; ensures result=3; {var x:int:=a;"
                  "while(x>0) invariant x>=0; {x:=x-1;} x:=x+3; return x;}");
}

TEST(Verification, FindsBrokenPreservationAndBrokenExit) {
    const auto preservation = solve("function f() -> int requires true; ensures true; {var x:int:=1;"
                                    "while(x>0) invariant x>=0; {x:=x-2;} return x;}");
    ASSERT_EQ(preservation.size(), 3u);
    EXPECT_EQ(preservation[1].status, SolverStatus::Sat);
    const auto exit = solve("function f(a:int) -> int requires a>=0; ensures result=1; {var x:int:=a;"
                            "while(x>0) invariant x>=0; {x:=x-1;} return x;}");
    EXPECT_EQ(exit[2].status, SolverStatus::Sat);
}

TEST(Verification, SeparatelyFindsUndefinedLoopGuard) {
    const auto statuses = solve("function f() -> int requires true; ensures true; {var x:int:=0;"
                                "while(10 div x>0) invariant x>=0; {x:=0;} return x;}");
    ASSERT_EQ(statuses.size(), 4u);
    EXPECT_EQ(statuses[3].status, SolverStatus::Sat);
}

TEST(Verification, UnreachableBranchKeepsRelevantPathFacts) {
    expect_proved("function f(a:int) -> int requires a>=0; ensures true; {var x:int:=a;"
                  "if(a<0){while(x>0) invariant x>=0; {x:=-1;}} else {} return x;}");
}

TEST(Verification, DoesNotReuseLoopEntryFactsAfterMutation) {
    const auto statuses = solve("function f() -> int requires true; ensures result=0; {var x:int:=0;"
                                "if(x=0){while(x<2) invariant x>=0; {x:=x+1;}} else {} return x;}");
    ASSERT_EQ(statuses.size(), 3u);
    EXPECT_EQ(statuses[2].status, SolverStatus::Sat);
}

TEST(Verification, NestedLoopsAndPostcondition) {
    expect_proved("function f(a:int) -> int requires a>=0; ensures result=0; {var x:int:=a; var y:int:=0;"
                  "while(x>0) invariant x>=0; {y:=x;"
                  "while(y>0) invariant y>=0; {y:=y-1;} x:=x-1;} return x;}");
}

TEST(Verification, EmptyLoopBodyWithFalseCondition) {
    expect_proved("function f(a:int) -> int requires true; ensures result=a; {"
                  "while(false) invariant true; {} return a;}");
}

TEST(ResultProcessor, AllUnsatAndUnknownDoNotCreateReports) {
    TestDirectory temp;
    const auto directory = temp.path / "reports";
    const std::vector<VerificationCondition> conditions = {{7, VCKind::Main, boolean(true), {}, "Контракт"}};
    std::ostringstream text;
    auto proved = process_results("f", "f.vfy", conditions, {{7, SolverStatus::Unsat, {}, {}}}, text, directory);
    EXPECT_EQ(proved.verdict, Verdict::Proved);
    EXPECT_FALSE(std::filesystem::exists(directory));
    auto unknown = process_results("f", "f.vfy", conditions, {{7, SolverStatus::Unknown, {}, "timeout"}}, text, directory);
    EXPECT_EQ(unknown.verdict, Verdict::Unknown);
    EXPECT_FALSE(std::filesystem::exists(directory));
    EXPECT_NE(text.str().find("timeout"), std::string::npos);
}

TEST(ResultProcessor, IdentifiesAndWritesEveryCounterexampleInVcOrder) {
    TestDirectory temp;
    const std::vector<VerificationCondition> conditions = {
        {1, VCKind::Main, boolean(false), {2, 1}, "Контракт"},
        {2, VCKind::LoopExit, boolean(false), {4, 2}, "Выход"},
        {3, VCKind::LoopPreservation, boolean(true), {}, ""},
    };
    const Counterexample model{{{1, "x", int_type, "37"s}}, {}};
    const std::vector<SolverResult> statuses = {
        {3, SolverStatus::Unknown, {}, {}}, {2, SolverStatus::Sat, Counterexample{}, {}},
        {1, SolverStatus::Sat, model, {}},
    };
    std::ostringstream stdout1, stdout2;
    const auto first = process_results("../f/name", "sample file.vfy", conditions, statuses, stdout1, temp.path);
    const auto second = process_results("../f/name", "sample file.vfy", conditions, statuses, stdout2, temp.path);
    EXPECT_EQ(first.verdict, Verdict::Failed);
    ASSERT_TRUE(first.counterexample_file);
    ASSERT_TRUE(second.counterexample_file);
    EXPECT_NE(first.counterexample_file, second.counterexample_file);
    EXPECT_EQ(first.counterexample_file->parent_path(), temp.path);
    std::ifstream input(*first.counterexample_file, std::ios::binary);
    ASSERT_TRUE(input);
    std::ostringstream stored;
    stored << input.rdbuf();
    EXPECT_NE(stdout1.str().find(stored.str()), std::string::npos);
    EXPECT_LT(stored.str().find("VC #1"), stored.str().find("VC #2"));
    EXPECT_NE(stored.str().find("x (int) = 37"), std::string::npos);
    EXPECT_EQ(stored.str().find("VC #3"), std::string::npos);
    EXPECT_NE(stdout1.str().find("не указана"), std::string::npos);
}

TEST(ResultProcessor, KeepsFailedVerdictOnWriteError) {
    TestDirectory temp;
    const auto directory = temp.path / "occupied";
    std::ofstream(directory) << "existing";
    std::ostringstream output;
    const auto report = process_results("f", "f.vfy", {{1, VCKind::Main, boolean(false), {}, ""}},
                                        {{1, SolverStatus::Sat, Counterexample{}, {}}}, output, directory);
    EXPECT_EQ(report.verdict, Verdict::Failed);
    EXPECT_FALSE(report.counterexample_file);
    EXPECT_EQ(report.warnings.size(), 1u);
    EXPECT_NE(output.str().find("КОНТРПРИМЕРЫ"), std::string::npos);
}

TEST(ResultProcessor, RejectsInconsistentSetsBeforeOutput) {
    std::ostringstream output;
    const VerificationCondition vc{1, VCKind::Main, boolean(false), {}, ""};
    const SolverResult sat{1, SolverStatus::Sat, Counterexample{}, {}};
    EXPECT_THROW(process_results("f", "f.vfy", {vc}, {}, output), Diagnostic);
    EXPECT_THROW(process_results("f", "f.vfy", {vc}, {{2, SolverStatus::Unsat, {}, {}}}, output), Diagnostic);
    EXPECT_THROW(process_results("f", "f.vfy", {vc, vc}, {sat, sat}, output), Diagnostic);
    EXPECT_THROW(process_results("f", "f.vfy", {vc}, {{1, SolverStatus::Sat, {}, {}}}, output), Diagnostic);
    EXPECT_TRUE(output.str().empty());
}

TEST(Verifier, ReadsPathWithSpacesAndStopsOnDiagnostics) {
    TestDirectory temp;
    const auto file = temp.path / "file with spaces.vfy";
    std::ofstream(file) << "function f() -> int requires true; ensures result=7; {return 7;}";
    std::ostringstream output;
    EXPECT_EQ(verify_file(file, output).verdict, Verdict::Proved);
    EXPECT_THROW(verify_file(temp.path / "missing", output), Diagnostic);
    try {
        verify_file(temp.path, output);
        FAIL() << "Ожидалась ошибка чтения каталога";
    } catch (const Diagnostic& error) {
        EXPECT_EQ(error.stage, "Чтение файла");
    }

    for (const auto& wrong : {"@", "function", "function f() -> int requires true; ensures true; {return x;}"}) {
        std::ofstream(file) << wrong;
        std::ostringstream silent;
        EXPECT_THROW(verify_file(file, silent), Diagnostic);
        EXPECT_TRUE(silent.str().empty());
    }
}

TEST(Verifier, ExampleContractsRunThroughAllStages) {
    TestDirectory temp;
    const auto examples = std::filesystem::path(VFY_EXAMPLES_DIR);
    std::ostringstream output;
    VerifierOptions options;
    options.output_directory = temp.path;
    options.solver.timeout_ms = 3000;
    for (const auto* file : {"derivative.vfy", "gcd.vfy", "simplify.vfy", "gcd_rational.vfy", "quotient.vfy"}) {
        const auto result = verify_file(examples / file, output, options);
        EXPECT_EQ(result.verdict, Verdict::Proved) << file << '\n' << output.str();
        ASSERT_FALSE(result.conditions.empty());
        EXPECT_EQ(result.conditions[0].condition.kind, VCKind::Main);
        for (const auto& entry : result.conditions) {
            EXPECT_EQ(entry.result.status, SolverStatus::Unsat) << file << ", VC #" << entry.condition.id;
        }
    }
}

TEST(Verifier, BrokenExamplesProduceConcreteModelsAndSourceLocations) {
    TestDirectory temp;
    VerifierOptions options;
    options.output_directory = temp.path;
    const auto examples = std::filesystem::path(VFY_EXAMPLES_DIR) / "broken";
    for (const auto* file : {"derivative.vfy", "gcd.vfy", "simplify.vfy"}) {
        std::ostringstream output;
        const auto result = verify_file(examples / file, output, options);
        EXPECT_EQ(result.verdict, Verdict::Failed) << file;
        ASSERT_TRUE(result.counterexample_file) << file;
        bool witnessed_input = false;
        for (const auto& entry : result.conditions) {
            if (!entry.result.counterexample) continue;
            for (const auto& value : entry.result.counterexample->values) {
                if (value.name == "p" || value.name == "a" || value.name == "r") witnessed_input = true;
            }
        }
        EXPECT_TRUE(witnessed_input) << file;
        EXPECT_NE(output.str().find("^\n"), std::string::npos) << file;
        EXPECT_NE(output.str().find("Модель отрицания VC"), std::string::npos) << file;
    }
}

TEST(Verifier, ExportsSmtLibAndShowsExternalSatCrossCheck) {
    TestDirectory temp;
    const auto examples = std::filesystem::path(VFY_EXAMPLES_DIR);
    std::ostringstream output;
    VerifierOptions options;
    options.solver.cross_check = true;
    options.smtlib_directory = temp.path / "SMT queries";
    const auto result = verify_file(examples / "flags.vfy", output, options);
    EXPECT_EQ(result.verdict, Verdict::Proved);
    EXPECT_NE(output.str().find("PicoSAT: UNSAT"), std::string::npos);
    std::ifstream input(*options.smtlib_directory / "flags_vc_1.smt2");
    ASSERT_TRUE(input);
    std::ostringstream exported;
    exported << input.rdbuf();
    EXPECT_NE(exported.str().find("(assert"), std::string::npos);
    EXPECT_NE(exported.str().find("(check-sat)"), std::string::npos);
}

} // namespace
