#pragma once

#include "vfy/ast.hpp"

#include <set>

namespace vfy {

ExpressionPtr integer(std::string literal, SourceSpan span = {});
ExpressionPtr variable(Name name, Type type);
ExpressionPtr builtin(TokenType op, Type type, std::vector<ExpressionPtr> arguments, SourceSpan span = {});
FormulaPtr boolean(bool value, SourceSpan span = {});
FormulaPtr compare(TokenType op, ExpressionPtr lhs, ExpressionPtr rhs, SourceSpan span = {});

ExpressionPtr substitute(const ExpressionPtr& expression, SymbolId target, const ExpressionPtr& replacement);
FormulaPtr substitute(const FormulaPtr& formula, SymbolId target, const ExpressionPtr& replacement);
std::set<SymbolId> free_symbols(const FormulaPtr& formula);

FormulaPtr defined(const ExpressionPtr& expression);
FormulaPtr defined(const FormulaPtr& formula);
FormulaPtr weakest_precondition(const Statement& statement, const FormulaPtr& postcondition);
FormulaPtr weakest_precondition(const Block& block, FormulaPtr postcondition);

enum class VCKind { Main, LoopPreservation, LoopExit, LoopConditionSafety, PreconditionSafety };

struct VerificationCondition {
    std::size_t id;
    VCKind kind;
    FormulaPtr formula;
    SourceLocation location;
    std::string description;
};

std::string_view kind_name(VCKind kind);
std::vector<VerificationCondition> generate_conditions(const AnalyzedProgram& analyzed);

} // namespace vfy
