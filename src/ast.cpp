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

namespace {

struct PrintScope {
    SymbolId id;
    std::string label;
    const PrintScope* parent;
};

std::string display_name(const Name& name, const PrintScope* scope) {
    for (const PrintScope* binding = scope; binding; binding = binding->parent) {
        if (binding->id == name.symbol) return binding->label;
    }
    return name.text;
}

// Скобки сохраняют структуру формулы. Номер связанного символа позволяет
// различить ссылки с одинаковым именем после подстановки в квантор.
std::string print_expression(const Expression& expression, const PrintScope* scope) {
    switch (expression.kind) {
    case ExprKind::Integer: return expression.literal;
    case ExprKind::Variable: return display_name(expression.name, scope);
    case ExprKind::Unary:
        return "(" + std::string(spelling(expression.op)) + print_expression(*expression.arguments[0], scope) + ")";
    case ExprKind::Binary:
        return "(" + print_expression(*expression.arguments[0], scope) + " " + std::string(spelling(expression.op))
               + " " + print_expression(*expression.arguments[1], scope) + ")";
    case ExprKind::Builtin:
        std::string text = std::string(spelling(expression.op)) + "(";
        for (const auto& argument : expression.arguments) {
            if (text.back() != '(') text += ", ";
            text += print_expression(*argument, scope);
        }
        return text + ")";
    }
    throw std::logic_error("Неизвестный вид выражения");
}

std::string print_formula(const Formula& formula, const PrintScope* scope) {
    switch (formula.kind) {
    case FormulaKind::Boolean: return formula.value ? "true" : "false";
    case FormulaKind::Compare:
        return "(" + print_expression(*formula.lhs, scope) + " " + std::string(spelling(formula.op)) + " "
               + print_expression(*formula.rhs, scope) + ")";
    case FormulaKind::Not: return "(!" + print_formula(*formula.left, scope) + ")";
    case FormulaKind::ForAll: {
        if (formula.binder.symbol == unresolved) {
            return "(forall (" + formula.binder.text + ": int). " + print_formula(*formula.left, scope) + ")";
        }
        const PrintScope binding{formula.binder.symbol,
                                 formula.binder.text + "#" + std::to_string(formula.binder.symbol), scope};
        return "(forall (" + binding.label + ": int). " + print_formula(*formula.left, &binding) + ")";
    }
    case FormulaKind::And:
    case FormulaKind::Or:
    case FormulaKind::Implies:
        return "(" + print_formula(*formula.left, scope) + " " + std::string(spelling(formula.op)) + " "
               + print_formula(*formula.right, scope) + ")";
    }
    throw std::logic_error("Неизвестный вид формулы");
}

} // namespace

std::string format(const Expression& expression) {
    return print_expression(expression, nullptr);
}

std::string format(const Formula& formula) {
    return print_formula(formula, nullptr);
}

} // namespace vfy
