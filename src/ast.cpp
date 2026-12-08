#include "vfy/ast.hpp"

#include <utility>

namespace vfy {

Diagnostic::Diagnostic(std::string stage, SourceLocation location, std::string message)
    : std::runtime_error(std::move(message)), stage(std::move(stage)), location(location) {}

std::string type_name(Type type) {
    switch (type.kind) {
    case TypeKind::Int: return "int";
    case TypeKind::Rat: return "rat";
    case TypeKind::Poly: return "poly[" + std::to_string(type.degree) + "]";
    case TypeKind::Unknown: return "неизвестный тип";
    }
    throw std::logic_error("Неизвестный вид типа");
}

// Форматирование AST для диагностики и отчётов. Скобки сохраняют структуру.
std::string format(const Expression& expression) {
    switch (expression.kind) {
    case ExprKind::Integer: return expression.literal;
    case ExprKind::Variable: return expression.name.text;
    case ExprKind::Unary:
        return "(" + std::string(spelling(expression.op)) + format(*expression.arguments[0]) + ")";
    case ExprKind::Binary:
        return "(" + format(*expression.arguments[0]) + " " + std::string(spelling(expression.op))
               + " " + format(*expression.arguments[1]) + ")";
    case ExprKind::Builtin:
        std::string text = std::string(spelling(expression.op)) + "(";
        for (const auto& argument : expression.arguments) {
            if (text.back() != '(') text += ", ";
            text += format(*argument);
        }
        return text + ")";
    }
    throw std::logic_error("Неизвестный вид выражения");
}

std::string format(const Formula& formula) {
    switch (formula.kind) {
    case FormulaKind::Boolean: return formula.value ? "true" : "false";
    case FormulaKind::Compare:
        return "(" + format(*formula.lhs) + " " + std::string(spelling(formula.op)) + " "
               + format(*formula.rhs) + ")";
    case FormulaKind::Not: return "(!" + format(*formula.left) + ")";
    case FormulaKind::ForAll:
        return "(forall (" + formula.binder.text + ": int). " + format(*formula.left) + ")";
    case FormulaKind::And:
    case FormulaKind::Or:
    case FormulaKind::Implies:
        return "(" + format(*formula.left) + " " + std::string(spelling(formula.op)) + " "
               + format(*formula.right) + ")";
    }
    throw std::logic_error("Неизвестный вид формулы");
}

} // namespace vfy
