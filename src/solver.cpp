#include "vfy/solver.hpp"
#include "arithmetic_proof.hpp"

#include <z3++.h>

#include <algorithm>
#include <chrono>
#include <unordered_map>
#include <utility>

namespace vfy {
namespace {

using enum TokenType;

struct Rational {
    z3::expr numerator, denominator;
};

using Polynomial = std::vector<Rational>;
using Encoded = std::variant<z3::expr, Rational, Polynomial>;

struct Translation {
    z3::context& context;
    std::unordered_map<const Expression*, Encoded> expressions;
    std::unordered_map<const Formula*, z3::expr> formulas;
};

z3::expr encode_formula(Translation& state, const Formula& formula);
const Encoded& encode_expression(Translation& state, const Expression& expression);

z3::expr integer_constant(z3::context& context, std::size_t value) {
    return context.int_val(std::to_string(value).c_str());
}

z3::expr absolute(const z3::expr& value) {
    return z3::ite(value >= 0, value, -value);
}

Rational normalized(const z3::expr& numerator, const z3::expr& denominator) {
    return {z3::ite(denominator > 0, numerator, -numerator), absolute(denominator)};
}

Rational choose(const z3::expr& condition, const Rational& yes, const Rational& no) {
    return {z3::ite(condition, yes.numerator, no.numerator),
            z3::ite(condition, yes.denominator, no.denominator)};
}

z3::expr scalar_symbol(z3::context& context, SymbolId id) {
    const std::string name = "v" + std::to_string(id);
    return context.int_const(name.c_str());
}

Rational rational_symbol(z3::context& context, std::string_view prefix) {
    const std::string base(prefix);
    return {context.int_const((base + "_n").c_str()), context.int_const((base + "_d").c_str())};
}

// Каждый SymbolId задаёт собственные SMT-константы. У rat есть две
// компоненты, у poly[N] — N+1 пар с различными именами.
Encoded encode_symbol(z3::context& context, SymbolId id, Type type) {
    if (id == unresolved) throw std::logic_error("Переменная без SymbolId");
    if (type == int_type) return scalar_symbol(context, id);

    const std::string prefix = "v" + std::to_string(id);
    if (type == rat_type) return rational_symbol(context, prefix);
    if (type.kind != TypeKind::Poly) throw std::logic_error("Символ неизвестного типа");
    Polynomial coefficients;
    coefficients.reserve(type.degree + 1);
    for (std::size_t i = 0; i <= type.degree; ++i) {
        coefficients.push_back(rational_symbol(context, prefix + "_" + std::to_string(i)));
    }
    return coefficients;
}

Rational in_rational(z3::context& context, const Encoded& value) {
    if (const auto* integer = std::get_if<z3::expr>(&value)) return {*integer, context.int_val(1)};
    return std::get<Rational>(value);
}

// Вычисляет SMT-представление встроенной операции. Для символьного
// индекса строит ite по конечному набору позиций. Значение за пределами
// набора исключается отдельной проверкой определённости в VC.
Encoded encode_builtin(Translation& state, const Expression& expression) {
    z3::context& context = state.context;
    const auto& arguments = expression.arguments;
    const auto& first = encode_expression(state, *arguments.at(0));
    switch (expression.op) {
    case BUILTIN_ABS: return absolute(std::get<z3::expr>(first));
    case BUILTIN_NUM: return std::get<Rational>(first).numerator;
    case BUILTIN_DEN: return std::get<Rational>(first).denominator;
    case TYPE_RAT:
        return normalized(std::get<z3::expr>(first),
                          std::get<z3::expr>(encode_expression(state, *arguments.at(1))));
    case BUILTIN_ZERO_POLY:
        return Polynomial(expression.type.degree + 1, {context.int_val(0), context.int_val(1)});
    case BUILTIN_SIZE:
        return integer_constant(context, std::get<Polynomial>(first).size());
    case BUILTIN_COEFF:
    case BUILTIN_SET_COEFF: {
        const auto& poly = std::get<Polynomial>(first);
        const auto index = std::get<z3::expr>(encode_expression(state, *arguments.at(1))).simplify();
        uint64_t position = 0;
        const bool constant = index.is_numeral_u64(position) && position < poly.size();
        if (expression.op == BUILTIN_COEFF) {
            if (constant) return poly[position];
            Rational selected = poly.back();
            for (std::size_t i = poly.size() - 1; i > 0; --i) {
                selected = choose(index == integer_constant(context, i - 1), poly[i - 1], selected);
            }
            return selected;
        }

        const auto& replacement = std::get<Rational>(encode_expression(state, *arguments.at(2)));
        Polynomial updated = poly;
        if (constant) updated[position] = replacement;
        else {
            for (std::size_t i = 0; i < poly.size(); ++i) {
                updated[i] = choose(index == integer_constant(context, i), replacement, poly[i]);
            }
        }
        return updated;
    }
    default: throw std::logic_error("Неизвестный встроенный вызов при трансляции");
    }
}

// Реализует евклидово целочисленное деление и точную арифметику пар.
// Смешанное произведение заменяет целый множитель эквивалентной парой n/1.
Encoded encode_binary(Translation& state, const Expression& expression) {
    const auto& first = encode_expression(state, *expression.arguments.at(0));
    const auto& second = encode_expression(state, *expression.arguments.at(1));
    if (expression.type == int_type) {
        const auto& a = std::get<z3::expr>(first);
        const auto& b = std::get<z3::expr>(second);
        switch (expression.op) {
        case OP_PLUS: return a + b;
        case OP_MINUS: return a - b;
        case OP_MULTIPLY: return a * b;
        case OP_INT_DIVIDE: return a / b;
        case OP_MODULO: return z3::mod(a, b);
        default: throw std::logic_error("Недопустимый оператор int");
        }
    }

    if (expression.type != rat_type) throw std::logic_error("Недопустимый тип бинарного выражения");
    const auto a = in_rational(state.context, first);
    const auto b = in_rational(state.context, second);
    switch (expression.op) {
    case OP_PLUS:
        return Rational{a.numerator * b.denominator + b.numerator * a.denominator,
                        a.denominator * b.denominator};
    case OP_MINUS:
        return Rational{a.numerator * b.denominator - b.numerator * a.denominator,
                        a.denominator * b.denominator};
    case OP_MULTIPLY:
        return Rational{a.numerator * b.numerator, a.denominator * b.denominator};
    case OP_DIVIDE: {
        const auto inverse = normalized(b.denominator, b.numerator);
        return Rational{a.numerator * inverse.numerator, a.denominator * inverse.denominator};
    }
    default: throw std::logic_error("Недопустимый оператор rat");
    }
}

Encoded translate_expression(Translation& state, const Expression& expression) {
    switch (expression.kind) {
    case ExprKind::Integer:
        return state.context.int_val(expression.literal.c_str());
    case ExprKind::Variable:
        return encode_symbol(state.context, expression.name.symbol, expression.type);
    case ExprKind::Unary: {
        const auto& value = encode_expression(state, *expression.arguments.at(0));
        if (expression.op == OP_PLUS) return value;
        if (expression.op != OP_MINUS) throw std::logic_error("Недопустимый унарный оператор");
        if (const auto* integer = std::get_if<z3::expr>(&value)) return -*integer;
        const auto& rational = std::get<Rational>(value);
        return Rational{-rational.numerator, rational.denominator};
    }
    case ExprKind::Binary: return encode_binary(state, expression);
    case ExprKind::Builtin: return encode_builtin(state, expression);
    }
    throw std::logic_error("Неизвестное выражение для Z3");
}

const Encoded& encode_expression(Translation& state, const Expression& expression) {
    const auto found = state.expressions.find(&expression);
    if (found != state.expressions.end()) return found->second;
    auto value = translate_expression(state, expression);
    return state.expressions.emplace(&expression, std::move(value)).first->second;
}

z3::expr relation(TokenType op, const z3::expr& left, const z3::expr& right) {
    switch (op) {
    case OP_EQUAL: return left == right;
    case OP_NOT_EQUAL: return left != right;
    case OP_LESS: return left < right;
    case OP_LESS_EQUAL: return left <= right;
    case OP_GREATER: return left > right;
    case OP_GREATER_EQUAL: return left >= right;
    default: throw std::logic_error("Недопустимый оператор сравнения");
    }
}

// Квантор абстрагирует ровно SMT-константу своего SymbolId.
// Сравнение rat использует перекрёстные произведения при положительных den.
z3::expr translate_formula(Translation& state, const Formula& formula) {
    switch (formula.kind) {
    case FormulaKind::Boolean: return state.context.bool_val(formula.value);
    case FormulaKind::Compare: {
        const auto& left = encode_expression(state, *formula.lhs);
        const auto& right = encode_expression(state, *formula.rhs);
        if (formula.lhs->type == int_type) {
            return relation(formula.op, std::get<z3::expr>(left), std::get<z3::expr>(right));
        }
        const auto& a = std::get<Rational>(left);
        const auto& b = std::get<Rational>(right);
        return relation(formula.op, a.numerator * b.denominator, b.numerator * a.denominator);
    }
    case FormulaKind::Not: return !encode_formula(state, *formula.left);
    case FormulaKind::And: return encode_formula(state, *formula.left) && encode_formula(state, *formula.right);
    case FormulaKind::Or: return encode_formula(state, *formula.left) || encode_formula(state, *formula.right);
    case FormulaKind::Implies:
        return z3::implies(encode_formula(state, *formula.left), encode_formula(state, *formula.right));
    case FormulaKind::ForAll:
        return z3::forall(scalar_symbol(state.context, formula.binder.symbol), encode_formula(state, *formula.left));
    }
    throw std::logic_error("Неизвестная формула для Z3");
}

z3::expr encode_formula(Translation& state, const Formula& formula) {
    const auto found = state.formulas.find(&formula);
    if (found != state.formulas.end()) return found->second;
    auto value = translate_formula(state, formula);
    return state.formulas.emplace(&formula, std::move(value)).first->second;
}

std::optional<std::string> numeral(const z3::model& model, const z3::expr& expression, bool complete = false) {
    std::string value;
    if (model.eval(expression, complete).is_numeral(value)) return value;
    return std::nullopt;
}

std::optional<RationalValue> rational_value(const z3::model& model, const Rational& rational, bool complete) {
    auto numerator = numeral(model, rational.numerator, complete);
    auto denominator = numeral(model, rational.denominator, complete);
    if (!numerator || !denominator) return std::nullopt;
    return RationalValue{std::move(*numerator), std::move(*denominator)};
}

std::optional<ModelData> model_value(const z3::model& model, const Encoded& encoded, bool complete = false) {
    if (const auto* expression = std::get_if<z3::expr>(&encoded)) {
        auto value = numeral(model, *expression, complete);
        if (value) return ModelData{std::move(*value)};
        return std::nullopt;
    }
    if (const auto* rational = std::get_if<Rational>(&encoded)) {
        auto value = rational_value(model, *rational, complete);
        if (value) return ModelData{std::move(*value)};
        return std::nullopt;
    }
    std::vector<RationalValue> coefficients;
    for (const Rational& coefficient : std::get<Polynomial>(encoded)) {
        auto value = rational_value(model, coefficient, complete);
        if (!value) return std::nullopt;
        coefficients.push_back(std::move(*value));
    }
    return ModelData{std::move(coefficients)};
}

bool has_component(const z3::model& model, const Rational& rational) {
    return numeral(model, rational.numerator) || numeral(model, rational.denominator);
}

bool has_structured_component(const z3::model& model, const Encoded& encoded) {
    if (const auto* rational = std::get_if<Rational>(&encoded)) return has_component(model, *rational);
    if (const auto* poly = std::get_if<Polynomial>(&encoded)) {
        for (const auto& coefficient : *poly) {
            if (has_component(model, coefficient)) return true;
        }
    }
    return false;
}

// Извлекает свободные символы данного VC. Если у составного значения
// задана только часть полей, Z3 дополняет их в собственной модели.
Counterexample extract(z3::context& context, const z3::model& model, const VerificationCondition& condition,
                       const std::vector<Symbol>& symbols) {
    Counterexample example;
    for (const SymbolId id : free_symbols(condition.formula)) {
        const auto& symbol = symbols.at(id - 1);
        const auto encoded = encode_symbol(context, id, symbol.type);
        auto value = model_value(model, encoded);
        const bool complete = !value && has_structured_component(model, encoded);
        if (complete) value = model_value(model, encoded, true);
        if (value) example.values.push_back({id, symbol.name.text, symbol.type, std::move(*value), complete});
        else example.unavailable.push_back(symbol.name.text);
    }
    return example;
}

} // namespace

std::string to_smtlib(const VerificationCondition& condition) {
    if (!condition.formula) throw std::logic_error("Отсутствует формула");
    z3::context context;
    Translation state{context, {}, {}};
    z3::solver solver(context);
    const auto query = (!encode_formula(state, *condition.formula)).simplify();
    solver.add(query);
    add_division_bounds(solver, query);
    return solver.to_smt2();
}

// Отдельный solver для каждого отрицания исключает перенос предположений
// между VC. Ошибки построения запроса поднимаются как диагностика этапа.
std::vector<SolverResult> check_conditions(const std::vector<VerificationCondition>& conditions,
                                           const std::vector<Symbol>& symbols, SolverOptions options) {
    z3::context context;
    std::vector<SolverResult> results;
    results.reserve(conditions.size());
    for (const auto& condition : conditions) {
        try {
            if (!condition.formula) throw std::logic_error("Отсутствует формула");
            Translation state{context, {}, {}};
            // Режим rlimit используется в браузере, где тактики с
            // внутренними системными таймерами недоступны.
            auto solver = options.resource_limit == 0
                ? z3::solver(context) : z3::tactic(context, "smt").mk_solver();
            const auto query = (!encode_formula(state, *condition.formula)).simplify();
            solver.add(query);
            add_division_bounds(solver, query);
            const auto started = std::chrono::steady_clock::now();
            const auto proof_budget = options.timeout_ms == 0
                ? (options.resource_limit == 0 ? 2000u : 0u)
                : std::max(1u, options.timeout_ms - options.timeout_ms / 3);
            const bool proved = prove_arithmetic(context, query, proof_budget, options.resource_limit);
            if (options.resource_limit != 0) solver.set("rlimit", options.resource_limit);
            if (options.timeout_ms != 0) {
                const auto elapsed = std::chrono::duration_cast<std::chrono::milliseconds>(
                    std::chrono::steady_clock::now() - started).count();
                const auto remaining = std::max<std::int64_t>(1, static_cast<std::int64_t>(options.timeout_ms) - elapsed);
                solver.set("timeout", static_cast<unsigned>(remaining));
            }
            const auto checked = proved ? z3::unsat : solver.check();
            if (checked == z3::unsat) {
                results.push_back({condition.id, SolverStatus::Unsat, std::nullopt, {}});
            } else if (checked == z3::sat) {
                results.push_back({condition.id, SolverStatus::Sat,
                                   extract(context, solver.get_model(), condition, symbols), {}});
            } else {
                results.push_back({condition.id, SolverStatus::Unknown, std::nullopt, solver.reason_unknown()});
            }
            if (options.cross_check) {
                auto& result = results.back();
                result.propositional_status = check_propositional(condition.formula);
                if (result.propositional_status && *result.propositional_status != SolverStatus::Unknown
                    && result.status != SolverStatus::Unknown && result.status != *result.propositional_status) {
                    throw std::logic_error("Результаты Z3 и PicoSAT расходятся на булевом VC");
                }
            }
        } catch (const std::exception& error) {
            throw Diagnostic("Z3 Adapter", condition.location,
                             "VC #" + std::to_string(condition.id) + ": " + error.what());
        }
    }
    return results;
}

} // namespace vfy
