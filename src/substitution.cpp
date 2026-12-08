#include "vfy/verification.hpp"

#include <limits>
#include <utility>

namespace vfy {
namespace {

void expression_symbols(const ExpressionPtr& expression, std::set<SymbolId>& symbols) {
    if (!expression) return;
    if (expression->kind == ExprKind::Variable) symbols.insert(expression->name.symbol);
    for (const auto& child : expression->arguments) expression_symbols(child, symbols);
}

void formula_symbols(const FormulaPtr& formula, std::set<SymbolId>& symbols, bool include_bound) {
    if (!formula) return;
    if (formula->kind == FormulaKind::ForAll && !include_bound) {
        std::set<SymbolId> inner;
        formula_symbols(formula->left, inner, false);
        inner.erase(formula->binder.symbol);
        symbols.merge(inner);
        return;
    }
    if (formula->kind == FormulaKind::ForAll) symbols.insert(formula->binder.symbol);
    expression_symbols(formula->lhs, symbols);
    expression_symbols(formula->rhs, symbols);
    formula_symbols(formula->left, symbols, include_bound);
    formula_symbols(formula->right, symbols, include_bound);
}

struct Substitution {
    const ExpressionPtr& replacement;
    std::set<SymbolId> replacement_symbols;
    std::set<SymbolId> used_symbols;
    SymbolId fresh = std::numeric_limits<SymbolId>::max();
};

FormulaPtr rewrite(const FormulaPtr& formula, SymbolId target, Substitution& substitution);

// Рекурсивно заменяет свободные ссылки. При совпадении идентификатора
// связанной переменной с идентификатором в подставляемом выражении
// сначала переименовывает эту связанную переменную в свежий символ.
FormulaPtr rewrite(const FormulaPtr& formula, SymbolId target, Substitution& substitution) {
    if (!formula) return nullptr;
    if (formula->kind == FormulaKind::ForAll && formula->binder.symbol == target) return formula;

    auto left = formula->left;
    Name binder = formula->binder;
    if (formula->kind == FormulaKind::ForAll && substitution.replacement_symbols.contains(binder.symbol)
        && free_symbols(left).contains(target)) {
        while (substitution.used_symbols.contains(substitution.fresh)
               || substitution.replacement_symbols.contains(substitution.fresh)
               || substitution.fresh == target) {
            --substitution.fresh;
        }
        binder.symbol = substitution.fresh--;
        binder.text += "_" + std::to_string(binder.symbol);
        const auto renamed = variable(binder, int_type);
        Substitution alpha{renamed, {binder.symbol}, {}, substitution.fresh};
        left = rewrite(left, formula->binder.symbol, alpha);
    }
    left = rewrite(left, target, substitution);
    const auto right = rewrite(formula->right, target, substitution);
    const auto lhs = formula->lhs ? substitute(formula->lhs, target, substitution.replacement) : nullptr;
    const auto rhs = formula->rhs ? substitute(formula->rhs, target, substitution.replacement) : nullptr;
    if (left == formula->left && right == formula->right && lhs == formula->lhs && rhs == formula->rhs) {
        return formula;
    }
    auto result = std::make_shared<Formula>(*formula);
    result->binder = std::move(binder);
    result->left = std::move(left);
    result->right = right;
    result->lhs = lhs;
    result->rhs = rhs;
    return result;
}

} // namespace

std::set<SymbolId> free_symbols(const FormulaPtr& formula) {
    std::set<SymbolId> symbols;
    formula_symbols(formula, symbols, false);
    return symbols;
}

// Заменяет переменную с заданным SymbolId типизированным выражением.
// Неизменившиеся поддеревья возвращаются по исходным указателям.
ExpressionPtr substitute(const ExpressionPtr& expression, SymbolId target, const ExpressionPtr& replacement) {
    if (expression->kind == ExprKind::Variable && expression->name.symbol == target) {
        if (expression->type != replacement->type) {
            throw std::logic_error("Тип подстановки не совпадает с типом переменной");
        }
        return replacement;
    }

    ExpressionPtr copy;
    for (std::size_t i = 0; i < expression->arguments.size(); ++i) {
        const auto& original = expression->arguments[i];
        auto changed = substitute(original, target, replacement);
        if (changed != original) {
            if (!copy) copy = std::make_shared<Expression>(*expression);
            copy->arguments[i] = std::move(changed);
        }
    }
    return copy ? copy : expression;
}

FormulaPtr substitute(const FormulaPtr& formula, SymbolId target, const ExpressionPtr& replacement) {
    Substitution substitution{replacement, {}, {}};
    expression_symbols(replacement, substitution.replacement_symbols);
    if (!substitution.replacement_symbols.empty()) {
        formula_symbols(formula, substitution.used_symbols, true);
    }
    return rewrite(formula, target, substitution);
}

} // namespace vfy
