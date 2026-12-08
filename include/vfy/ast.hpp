#pragma once

#include <cstddef>
#include <cstdint>
#include <memory>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

namespace vfy {

struct SourceLocation {
    std::size_t line = 1;
    std::size_t column = 1;
    bool operator==(const SourceLocation&) const = default;
};

struct SourceSpan {
    SourceLocation begin;
    SourceLocation end; // Позиция сразу после последнего символа.
};

struct Diagnostic : std::runtime_error {
    Diagnostic(std::string stage, SourceLocation location, std::string message);
    std::string stage;
    SourceLocation location;
};

enum class TokenType {
    KW_FUNCTION, KW_REQUIRES, KW_ENSURES, KW_VAR, KW_RETURN,
    KW_IF, KW_ELSE, KW_WHILE, KW_INVARIANT, KW_ASSERT, KW_ASSUME,
    KW_FORALL, KW_TRUE, KW_FALSE, KW_RESULT,
    TYPE_INT, TYPE_RAT, TYPE_POLY, IDENTIFIER, INTEGER_LITERAL,
    BUILTIN_ABS, BUILTIN_NUM, BUILTIN_DEN, BUILTIN_ZERO_POLY,
    BUILTIN_SIZE, BUILTIN_COEFF, BUILTIN_SET_COEFF,
    OP_PLUS, OP_MINUS, OP_MULTIPLY, OP_DIVIDE, OP_INT_DIVIDE, OP_MODULO,
    OP_EQUAL, OP_NOT_EQUAL, OP_LESS, OP_LESS_EQUAL, OP_GREATER, OP_GREATER_EQUAL,
    OP_AND, OP_OR, OP_NOT, ASSIGN, ARROW, LEFT_PAREN, RIGHT_PAREN,
    LEFT_BRACE, RIGHT_BRACE, LEFT_BRACKET, RIGHT_BRACKET, COMMA, COLON,
    SEMICOLON, DOT, END_OF_FILE
};

struct Token {
    TokenType type;
    std::string lexeme;
    SourceLocation location;
};

enum class TypeKind { Unknown, Int, Rat, Poly };

struct Type {
    TypeKind kind = TypeKind::Unknown;
    std::size_t degree = 0;
    bool operator==(const Type&) const = default;
};

inline constexpr Type int_type{TypeKind::Int};
inline constexpr Type rat_type{TypeKind::Rat};

using SymbolId = std::uint64_t;
inline constexpr SymbolId unresolved = 0;

// Идентификатор 0 означает ссылку, которую ещё не связал семантический анализатор.
struct Name {
    std::string text;
    SourceSpan span;
    SymbolId symbol = unresolved;
};

struct Expression;
struct Formula;
using ExpressionPtr = std::shared_ptr<Expression>;
using FormulaPtr = std::shared_ptr<Formula>;

enum class ExprKind { Integer, Variable, Unary, Binary, Builtin };
enum class FormulaKind { Boolean, Compare, Not, And, Or, Implies, ForAll };

// Parser создаёт узлы, Semantic Analyzer заполняет type и symbol.
// Преобразования верификатора строят новые узлы и разделяют общие поддеревья.
struct Expression {
    ExprKind kind = ExprKind::Integer;
    SourceSpan span;
    Type type;
    TokenType op = TokenType::END_OF_FILE;
    std::string literal;
    Name name;
    std::vector<ExpressionPtr> arguments;
};

struct Formula {
    FormulaKind kind = FormulaKind::Boolean;
    SourceSpan span;
    bool value = false;
    TokenType op = TokenType::END_OF_FILE;
    Name binder;
    ExpressionPtr lhs, rhs;
    FormulaPtr left, right;
};

enum class StatementKind { Assignment, If, While, Assert, Assume };
struct Statement;
using Block = std::vector<Statement>;

struct Statement {
    StatementKind kind;
    SourceSpan span;
    Name target;
    ExpressionPtr value;
    FormulaPtr condition, invariant;
    Block body, alternative;
};

struct Declaration {
    Name name;
    Type type;
    ExpressionPtr initializer;
    SourceSpan span;
};

struct Program {
    std::string name;
    SourceSpan span;
    std::vector<Declaration> parameters, locals;
    Type return_type;
    Name result;
    FormulaPtr precondition, postcondition;
    Block statements;
    ExpressionPtr returned;
    SourceSpan return_span;
};

enum class SymbolKind { Parameter, Local, Result, Quantified };

struct Symbol {
    Name name;
    Type type;
    SymbolKind kind;
};

struct AnalyzedProgram {
    Program program;
    std::vector<Symbol> symbols; // Индекс равен SymbolId - 1.
};

std::string_view spelling(TokenType token);
std::string type_name(Type type);
std::string format(const Expression& expression);
std::string format(const Formula& formula);

} // namespace vfy
