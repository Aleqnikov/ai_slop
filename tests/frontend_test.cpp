#include "vfy/frontend.hpp"

#include <gtest/gtest.h>

namespace {

using namespace vfy;
using enum TokenType;

Program syntax(std::string_view text) {
    return parse(tokenize(text));
}

AnalyzedProgram semantics(std::string_view text) {
    return analyze(syntax(text));
}

TEST(Lexer, EmptySourceAndComment) {
    const auto empty = tokenize("");
    ASSERT_EQ(empty.size(), 1u);
    EXPECT_EQ(empty[0].type, END_OF_FILE);
    EXPECT_EQ(empty[0].location, (SourceLocation{1, 1}));
    const auto comment = tokenize("// комментарий");
    EXPECT_EQ(comment.size(), 1u);
}

TEST(Lexer, OperatorsUseLongestMatch) {
    const auto tokens = tokenize("-> >= > <= < != ! := : && || == 1.25");
    const std::vector<TokenType> expected = {
        ARROW, OP_GREATER_EQUAL, OP_GREATER, OP_LESS_EQUAL, OP_LESS, OP_NOT_EQUAL, OP_NOT,
        ASSIGN, COLON, OP_AND, OP_OR, OP_EQUAL, OP_EQUAL, INTEGER_LITERAL, DOT, INTEGER_LITERAL,
        END_OF_FILE,
    };
    ASSERT_EQ(tokens.size(), expected.size());
    for (std::size_t i = 0; i < expected.size(); ++i) EXPECT_EQ(tokens[i].type, expected[i]);
}

TEST(Lexer, NamesAndExactIntegers) {
    const auto tokens = tokenize("while while1 While div divisor rat result _result -99999999999999999999999");
    ASSERT_EQ(tokens.size(), 11u);
    EXPECT_EQ(tokens[0].type, KW_WHILE);
    EXPECT_EQ(tokens[1].type, IDENTIFIER);
    EXPECT_EQ(tokens[2].type, IDENTIFIER);
    EXPECT_EQ(tokens[3].type, OP_INT_DIVIDE);
    EXPECT_EQ(tokens[4].type, IDENTIFIER);
    EXPECT_EQ(tokens[5].type, TYPE_RAT);
    EXPECT_EQ(tokens[6].type, KW_RESULT);
    EXPECT_EQ(tokens[7].type, IDENTIFIER);
    EXPECT_EQ(tokens[8].type, OP_MINUS);
    EXPECT_EQ(tokens[9].lexeme, "99999999999999999999999");
}

TEST(Lexer, PositionsThroughCrLfAndTabs) {
    const auto tokens = tokenize("// skip\r\n\tvar\nx");
    ASSERT_EQ(tokens.size(), 3u);
    EXPECT_EQ(tokens[0].location, (SourceLocation{2, 2}));
    EXPECT_EQ(tokens[1].location, (SourceLocation{3, 1}));
    EXPECT_EQ(tokens[2].location, (SourceLocation{3, 2}));
}

TEST(Lexer, InvalidCharactersReportFirstLocation) {
    EXPECT_THROW(tokenize("&"), Diagnostic);
    EXPECT_THROW(tokenize("|"), Diagnostic);
    EXPECT_THROW(tokenize("\"x\""), Diagnostic);
    try {
        tokenize("true\n  @ $");
        FAIL() << "Ожидалась лексическая ошибка";
    } catch (const Diagnostic& error) {
        EXPECT_EQ(error.stage, "Lexer");
        EXPECT_EQ(error.location, (SourceLocation{2, 3}));
        EXPECT_NE(std::string(error.what()).find('@'), std::string::npos);
    }
}

TEST(Parser, ArithmeticAndLogicalPrecedence) {
    const auto program = syntax(R"(
        function f(a: int, b: int) -> int
        requires (a + 2) * b >= 1 && !a = 3 || a = 0 -> b > 0 -> a < b;
        ensures true;
        { return -a + 2 * +b div 3 - 1; }
    )");
    EXPECT_EQ(format(*program.precondition),
              "((((((a + 2) * b) >= 1) && (!(a = 3))) || (a = 0)) -> ((b > 0) -> (a < b)))");
    EXPECT_EQ(format(*program.returned), "(((-a) + ((2 * (+b)) div 3)) - 1)");
}

TEST(Parser, QuantifierScopeAndSpans) {
    const auto program = syntax("function f() -> int\nrequires (forall (i: int). i >= 0 -> i + 1 > 0) && true;\n"
                                "ensures true;\n{ return 0; }");
    ASSERT_EQ(program.precondition->kind, FormulaKind::And);
    ASSERT_EQ(program.precondition->left->kind, FormulaKind::ForAll);
    EXPECT_EQ(program.precondition->left->left->kind, FormulaKind::Implies);
    EXPECT_EQ(program.precondition->left->span.begin, (SourceLocation{2, 10}));
    EXPECT_EQ(program.span.end, (SourceLocation{4, 14}));
}

TEST(Parser, OneFunctionMandatoryContractsAndReturn) {
    EXPECT_THROW(syntax(""), Diagnostic);
    EXPECT_THROW(syntax("function f() -> int ensures true; {return 1;}"), Diagnostic);
    EXPECT_THROW(syntax("function f() -> int requires true; ensures true; {}"), Diagnostic);
    EXPECT_THROW(syntax("function f() -> int requires true; ensures true; {return 1; assert true;}"), Diagnostic);
    EXPECT_THROW(syntax("function f() -> int requires true; ensures true; {return 1;} ;"), Diagnostic);
}

TEST(Parser, StructuredCommandsAndBlocks) {
    const auto program = syntax("function f() -> int requires true; ensures true; {"
                                "if (true) { while(false) invariant true; {} } else {} return 0; }");
    ASSERT_EQ(program.statements.size(), 1u);
    EXPECT_EQ(program.statements[0].kind, StatementKind::If);
    EXPECT_EQ(program.statements[0].body.at(0).kind, StatementKind::While);
    EXPECT_TRUE(program.statements[0].alternative.empty());
}

TEST(Parser, RejectsInvalidBlocks) {
    EXPECT_THROW(syntax("function f() -> int requires true; ensures true; {if(true) {} return 0;}"), Diagnostic);
    EXPECT_THROW(syntax("function f() -> int requires true; ensures true; {while(true) {} return 0;}"), Diagnostic);
    EXPECT_THROW(syntax("function f() -> int requires true; ensures true; {if(true) {return 0;} else {} return 0;}"),
                 Diagnostic);
    EXPECT_THROW(syntax("function f() -> int requires true; ensures true; {assert true; var x:int:=1; return x;}"),
                 Diagnostic);
    EXPECT_THROW(syntax("function f() -> int requires true; ensures true; {if(true) {var x:int:=1;} else {} return 0;}"),
                 Diagnostic);
}

TEST(Parser, RejectsUnknownCallsAndInvalidFormulaShape) {
    EXPECT_THROW(syntax("function f() -> int requires 1 < 2 < 3; ensures true; {return 0;}"), Diagnostic);
    EXPECT_THROW(syntax("function f() -> int requires forall (i: rat). true; ensures true; {return 0;}"), Diagnostic);
    EXPECT_THROW(syntax("function f() -> int requires 1; ensures true; {return 0;}"), Diagnostic);
    EXPECT_THROW(syntax("function f() -> int requires true; ensures true; {return other(0);}"), Diagnostic);
    EXPECT_THROW(syntax("function f() -> int requires true; ensures true; {return abs(1,2);}"), Diagnostic);
    EXPECT_THROW(syntax("function f(p:poly[1+2]) -> int requires true; ensures true; {return 0;}"), Diagnostic);
}

TEST(Parser, HugeArithmeticLiteralPreservedAndDegreeOverflowRejected) {
    constexpr std::string_view digits = "1234567890123456789012345678901234567890";
    const auto program = syntax("function f() -> int requires true; ensures true; {return " + std::string(digits) + ";}");
    EXPECT_EQ(program.returned->literal, digits);
    EXPECT_THROW(syntax("function f(p:poly[" + std::string(digits) + "]) -> int requires true; ensures true; {return 0;}"),
                 Diagnostic);
}

TEST(Semantic, AssignsSymbolsAndTypesInDeclarationOrder) {
    const auto analyzed = semantics("function f(a:int) -> int requires a >= 0; ensures result = a; {"
                                    "var x:int:=a; var y:int:=x+1; y:=x; return y;}");
    const auto& program = analyzed.program;
    EXPECT_EQ(analyzed.symbols.size(), 4u);
    EXPECT_EQ(program.result.symbol, program.postcondition->lhs->name.symbol);
    EXPECT_EQ(program.locals[0].name.symbol, program.locals[1].initializer->arguments[0]->name.symbol);
    EXPECT_EQ(program.locals[1].name.symbol, program.statements[0].target.symbol);
    EXPECT_EQ(program.returned->type, int_type);
}

TEST(Semantic, QuantifierShadowsAndRestoresNames) {
    const auto analyzed = semantics("function f(k:int) -> int requires true; "
                                    "ensures (forall(k:int). (forall(k:int). k=k) && k=k) && result=k; {return k;}");
    const auto& program = analyzed.program;
    const auto& outer = *program.postcondition->left;
    const auto& inner = *outer.left->left;
    EXPECT_NE(outer.binder.symbol, inner.binder.symbol);
    EXPECT_NE(outer.binder.symbol, program.parameters[0].name.symbol);
    EXPECT_EQ(inner.left->lhs->name.symbol, inner.binder.symbol);
    EXPECT_EQ(outer.left->right->lhs->name.symbol, outer.binder.symbol);
    EXPECT_EQ(program.postcondition->right->rhs->name.symbol, program.parameters[0].name.symbol);
}

TEST(Semantic, RejectsDuplicateAndForwardReferences) {
    EXPECT_THROW(semantics("function f(a:int,a:int) -> int requires true; ensures true; {return a;}"), Diagnostic);
    EXPECT_THROW(semantics("function f(a:int) -> int requires true; ensures true; {var a:int:=1; return a;}"), Diagnostic);
    EXPECT_THROW(semantics("function f() -> int requires true; ensures true; {var x:int:=y; var y:int:=1; return x;}"),
                 Diagnostic);
}

TEST(Semantic, RestrictsResultAndContractScope) {
    EXPECT_THROW(semantics("function f() -> int requires result=0; ensures true; {return 0;}"), Diagnostic);
    EXPECT_THROW(semantics("function f() -> int requires true; ensures true; {return result;}"), Diagnostic);
    EXPECT_THROW(semantics("function f() -> int requires x=0; ensures true; {var x:int:=0; return x;}"), Diagnostic);
    EXPECT_THROW(semantics("function f() -> int requires true; ensures x=0; {var x:int:=0; return x;}"), Diagnostic);
    EXPECT_THROW(semantics("function f() -> int requires (forall (i:int). true) && i=0; ensures true; {return 0;}"),
                 Diagnostic);
}

TEST(Semantic, RejectsParameterAssignmentAndMismatchedTypes) {
    EXPECT_THROW(semantics("function f(a:int) -> int requires true; ensures true; {a:=1; return a;}"), Diagnostic);
    EXPECT_THROW(semantics("function f() -> int requires true; ensures true; {var x:int:=0; x:=rat(1,1); return x;}"),
                 Diagnostic);
    EXPECT_THROW(semantics("function f() -> int requires true; ensures true; {return rat(1,1);}"), Diagnostic);
    EXPECT_THROW(semantics("function f() -> int requires true; ensures true; {return 1 / 2;}"), Diagnostic);
    EXPECT_THROW(semantics("function f() -> rat requires true; ensures true; {return rat(1,1) + 2;}"), Diagnostic);
    EXPECT_THROW(semantics("function f(p:poly[0]) -> int requires p=p; ensures true; {return 0;}"), Diagnostic);
}

TEST(Semantic, PolynomialShapeAndBuiltinTypes) {
    EXPECT_THROW(semantics("function f() -> poly[0] requires true; ensures true; {return zero_poly(1);}"), Diagnostic);
    EXPECT_THROW(semantics("function f(k:int) -> poly[0] requires true; ensures true; {return zero_poly(k);}"), Diagnostic);
    EXPECT_THROW(semantics("function f(p:poly[1]) -> rat requires true; ensures true; {return coeff(p,2);}"), Diagnostic);
    EXPECT_THROW(semantics("function f(p:poly[1]) -> rat requires true; ensures true; {return coeff(p,-1);}"), Diagnostic);
    EXPECT_THROW(semantics("function f(p:poly[1]) -> poly[1] requires true; ensures true; {return set_coeff(p,0,1);}"),
                 Diagnostic);
    const auto program = semantics("function f(p:poly[0], k:int) -> rat requires true; ensures true; {return coeff(p,k)*2;}");
    EXPECT_EQ(program.program.returned->type, rat_type);
}

} // namespace
