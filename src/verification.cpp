#include "vfy/verification.hpp"

#include <algorithm>
#include <charconv>
#include <iterator>
#include <utility>

namespace vfy {

ExpressionPtr integer(std::string literal, SourceSpan span) {
    auto result = std::make_shared<Expression>();
    result->kind = ExprKind::Integer;
    result->span = span;
    result->type = int_type;
    result->literal = std::move(literal);
    return result;
}

ExpressionPtr variable(Name name, Type type) {
    auto result = std::make_shared<Expression>();
    result->kind = ExprKind::Variable;
    result->type = type;
    result->span = name.span;
    result->name = std::move(name);
    return result;
}

ExpressionPtr builtin(TokenType op, Type type, std::vector<ExpressionPtr> arguments, SourceSpan span) {
    auto result = std::make_shared<Expression>();
    result->kind = ExprKind::Builtin;
    result->type = type;
    result->op = op;
    result->span = span;
    result->arguments = std::move(arguments);
    return result;
}

FormulaPtr boolean(bool value, SourceSpan span) {
    auto result = std::make_shared<Formula>();
    result->value = value;
    result->span = span;
    return result;
}

FormulaPtr compare(TokenType op, ExpressionPtr lhs, ExpressionPtr rhs, SourceSpan span) {
    auto result = std::make_shared<Formula>();
    result->kind = FormulaKind::Compare;
    result->op = op;
    result->lhs = std::move(lhs);
    result->rhs = std::move(rhs);
    result->span = span;
    return result;
}

namespace {

using enum TokenType;

bool literal(const FormulaPtr& formula, bool value) {
    return formula->kind == FormulaKind::Boolean && formula->value == value;
}

FormulaPtr binary(FormulaKind kind, TokenType op, FormulaPtr left, FormulaPtr right) {
    auto result = std::make_shared<Formula>();
    result->kind = kind;
    result->op = op;
    result->span = left->span;
    result->left = std::move(left);
    result->right = std::move(right);
    return result;
}

FormulaPtr conjunction(const FormulaPtr& left, const FormulaPtr& right) {
    if (literal(left, true)) return right;
    if (literal(right, true) || left == right) return left;
    if (literal(left, false)) return left;
    if (literal(right, false)) return right;
    return binary(FormulaKind::And, OP_AND, left, right);
}

FormulaPtr negation(const FormulaPtr& formula) {
    if (formula->kind == FormulaKind::Boolean) return boolean(!formula->value, formula->span);
    if (formula->kind == FormulaKind::Not) return formula->left;
    auto result = std::make_shared<Formula>();
    result->kind = FormulaKind::Not;
    result->op = OP_NOT;
    result->span = formula->span;
    result->left = formula;
    return result;
}

FormulaPtr implication(const FormulaPtr& left, const FormulaPtr& right) {
    if (literal(right, true) || literal(left, false) || left == right) return boolean(true, left->span);
    if (literal(left, true)) return right;
    return binary(FormulaKind::Implies, ARROW, left, right);
}

FormulaPtr guarded(const FormulaPtr& formula) {
    return conjunction(defined(formula), formula);
}

FormulaPtr store(SymbolId target, const ExpressionPtr& value, const FormulaPtr& after) {
    return conjunction(defined(value), substitute(after, target, value));
}

FormulaPtr branch_wp(const FormulaPtr& test, const FormulaPtr& yes, const FormulaPtr& no) {
    return conjunction(defined(test), conjunction(implication(test, yes), implication(negation(test), no)));
}

FormulaPtr index_bounds(const ExpressionPtr& poly, const ExpressionPtr& index) {
    if (index->kind == ExprKind::Integer) {
        std::size_t value = 0;
        const auto& text = index->literal;
        const auto parsed = std::from_chars(text.data(), text.data() + text.size(), value);
        const bool valid = parsed.ec == std::errc{} && parsed.ptr == text.data() + text.size();
        return boolean(valid && value <= poly->type.degree, index->span);
    }
    const auto low = compare(OP_GREATER_EQUAL, index, integer("0"), index->span);
    const auto high = compare(OP_LESS_EQUAL, index, integer(std::to_string(poly->type.degree)), index->span);
    return conjunction(low, high);
}

FormulaPtr positive_denominator(const ExpressionPtr& expression) {
    return compare(OP_GREATER, builtin(BUILTIN_DEN, int_type, {expression}, expression->span),
                   integer("0"), expression->span);
}

FormulaPtr nonzero_denominator(const ExpressionPtr& expression) {
    if (expression->kind == ExprKind::Integer) {
        return boolean(expression->literal.find_first_not_of('0') != std::string::npos, expression->span);
    }
    return compare(OP_NOT_EQUAL, expression, integer("0"), expression->span);
}

// Допустимые значения poly[N] состоят из корректных дробей. При входе
// в функцию это область параметра, а для локальных значений — свойство типа.
FormulaPtr valid_value(Name name, Type type) {
    if (type.kind == TypeKind::Int) return boolean(true);
    const auto value = variable(std::move(name), type);
    if (type.kind == TypeKind::Rat) return positive_denominator(value);
    auto result = boolean(true);
    for (std::size_t i = 0; i <= type.degree; ++i) {
        const auto coefficient = builtin(BUILTIN_COEFF, rat_type, {value, integer(std::to_string(i))});
        result = conjunction(result, positive_denominator(coefficient));
    }
    return result;
}

} // namespace

// Строит Def(e) как конъюнкцию Def для аргументов и локального требования
// к делителю, знаменателю конструктора или индексу коэффициента.
FormulaPtr defined(const ExpressionPtr& expression) {
    auto result = boolean(true, expression->span);
    for (const auto& argument : expression->arguments) result = conjunction(result, defined(argument));
    const auto& args = expression->arguments;
    switch (expression->op) {
    case OP_INT_DIVIDE:
    case OP_MODULO:
        return conjunction(result, compare(OP_GREATER, args[1], integer("0"), args[1]->span));
    case OP_DIVIDE:
        return conjunction(result, compare(OP_NOT_EQUAL, builtin(BUILTIN_NUM, int_type, {args[1]}),
                                           integer("0"), args[1]->span));
    case TYPE_RAT:
        return conjunction(result, nonzero_denominator(args[1]));
    case BUILTIN_COEFF:
    case BUILTIN_SET_COEFF:
        return conjunction(result, index_bounds(args[0], args[1]));
    default:
        return result;
    }
}

// Определённость правой части &&, || и -> нужна только тогда, когда
// левый операнд не определяет результат сам. Тело forall проверяется
// для каждого значения связанной переменной.
FormulaPtr defined(const FormulaPtr& formula) {
    switch (formula->kind) {
    case FormulaKind::Boolean: return boolean(true, formula->span);
    case FormulaKind::Compare: return conjunction(defined(formula->lhs), defined(formula->rhs));
    case FormulaKind::Not: return defined(formula->left);
    case FormulaKind::And:
    case FormulaKind::Implies:
        return conjunction(defined(formula->left), implication(formula->left, defined(formula->right)));
    case FormulaKind::Or:
        return conjunction(defined(formula->left), implication(negation(formula->left), defined(formula->right)));
    case FormulaKind::ForAll: {
        auto body = defined(formula->left);
        if (literal(body, true)) return body;
        auto result = std::make_shared<Formula>(*formula);
        result->left = std::move(body);
        return result;
    }
    }
    throw std::logic_error("Неизвестный вид формулы Def");
}

// Один шаг обратного обхода. Для цикла возвращает определённый инвариант,
// а отдельные обязательства сохранения и выхода создаёт генератор VC.
FormulaPtr weakest_precondition(const Statement& statement, const FormulaPtr& after) {
    switch (statement.kind) {
    case StatementKind::Assignment: return store(statement.target.symbol, statement.value, after);
    case StatementKind::Assert: return conjunction(guarded(statement.condition), after);
    case StatementKind::Assume:
        return conjunction(defined(statement.condition), implication(statement.condition, after));
    case StatementKind::If:
        return branch_wp(statement.condition, weakest_precondition(statement.body, after),
                        weakest_precondition(statement.alternative, after));
    case StatementKind::While: return guarded(statement.invariant);
    }
    throw std::logic_error("Неизвестный вид команды WP");
}

FormulaPtr weakest_precondition(const Block& block, FormulaPtr after) {
    for (auto statement = block.rbegin(); statement != block.rend(); ++statement) {
        after = weakest_precondition(*statement, after);
    }
    return after;
}

std::string_view kind_name(VCKind kind) {
    switch (kind) {
    case VCKind::Main: return "Main";
    case VCKind::LoopPreservation: return "LoopPreservation";
    case VCKind::LoopExit: return "LoopExit";
    case VCKind::LoopConditionSafety: return "LoopConditionSafety";
    case VCKind::PreconditionSafety: return "PreconditionSafety";
    }
    throw std::logic_error("Неизвестный вид VC");
}

namespace {

using Facts = std::vector<FormulaPtr>;

void add_facts(Facts& facts, const FormulaPtr& formula) {
    if (formula->kind == FormulaKind::And) {
        add_facts(facts, formula->left);
        add_facts(facts, formula->right);
    } else if (!literal(formula, true)) {
        facts.push_back(formula);
    }
}

FormulaPtr all_facts(const Facts& facts) {
    auto result = boolean(true);
    for (const auto& fact : facts) result = conjunction(result, fact);
    return result;
}

void collect_writes(const Statement& statement, std::set<SymbolId>& writes) {
    if (statement.kind == StatementKind::Assignment) writes.insert(statement.target.symbol);
    for (const Statement& child : statement.body) collect_writes(child, writes);
    for (const Statement& child : statement.alternative) collect_writes(child, writes);
}

bool mentions_write(const FormulaPtr& formula, const std::set<SymbolId>& writes) {
    if (writes.empty()) return false;
    const auto symbols = free_symbols(formula);
    for (const SymbolId id : writes) {
        if (symbols.contains(id)) return true;
    }
    return false;
}

// Факты описывают текущее состояние. После присваивания или цикла сведения
// о прежних значениях изменённых символов использовать больше нельзя.
Facts forget_writes(const Facts& incoming, const Statement& statement) {
    std::set<SymbolId> writes;
    collect_writes(statement, writes);
    Facts result;
    for (const auto& fact : incoming) {
        if (!mentions_write(fact, writes)) result.push_back(fact);
    }
    return result;
}

void add_assignment_fact(Facts& facts, const Name& name, const ExpressionPtr& value) {
    if (value->type == int_type) {
        const auto equality = compare(OP_EQUAL, variable(name, value->type), value);
        const auto rhs_probe = compare(OP_EQUAL, value, integer("0"));
        if (!free_symbols(rhs_probe).contains(name.symbol)) add_facts(facts, equality);
    }
}

// До обратного вычисления WP собирает достаточные факты на входе каждой
// команды. После ветвления сохраняются только факты о неизменённых символах.
Facts facts_after(const Facts& incoming, const Statement& statement) {
    Facts result = forget_writes(incoming, statement);
    switch (statement.kind) {
    case StatementKind::Assignment: add_assignment_fact(result, statement.target, statement.value); break;
    case StatementKind::Assert:
    case StatementKind::Assume: add_facts(result, statement.condition); break;
    case StatementKind::While:
        add_facts(result, statement.invariant);
        add_facts(result, negation(statement.condition));
        break;
    case StatementKind::If: break;
    }
    return result;
}

struct Generator {
    const AnalyzedProgram& analyzed;
    std::vector<VerificationCondition> conditions;
};

// Для любого свободного локального значения в VC действует область его
// типа. Входные rat проверяются отдельно по requires.
void add_condition(Generator& generator, VCKind kind, FormulaPtr formula,
                   SourceLocation location, std::string description) {
    auto domain = boolean(true);
    if (kind == VCKind::LoopPreservation || kind == VCKind::LoopExit || kind == VCKind::LoopConditionSafety) {
        for (const auto symbol : free_symbols(formula)) {
            const auto& entry = generator.analyzed.symbols.at(symbol - 1);
            if (entry.kind == SymbolKind::Local && entry.type.kind != TypeKind::Int) {
                domain = conjunction(domain, valid_value(entry.name, entry.type));
            }
        }
    }
    generator.conditions.push_back({0, kind, implication(domain, formula), location, std::move(description)});
}

FormulaPtr collect(Generator& generator, const Block& block, FormulaPtr after, const Facts& initial_facts);

FormulaPtr collect_statement(Generator& generator, const Statement& statement,
                             const FormulaPtr& after, const Facts& incoming) {
    const auto location = statement.span.begin;
    if (statement.kind == StatementKind::If) {
        Facts yes = incoming;
        Facts no = incoming;
        add_facts(yes, statement.condition);
        add_facts(no, negation(statement.condition));
        const auto yes_wp = collect(generator, statement.body, after, yes);
        const auto no_wp = collect(generator, statement.alternative, after, no);
        return branch_wp(statement.condition, yes_wp, no_wp);
    }
    if (statement.kind != StatementKind::While) return weakest_precondition(statement, after);

    // Условие ветви на входе может измениться между итерациями. Для
    // обязательств каждой итерации сохраняем только устойчивые факты.
    Facts loop_facts = forget_writes(incoming, statement);
    const auto invariant = guarded(statement.invariant);
    add_facts(loop_facts, invariant);
    const auto at_loop = all_facts(loop_facts);
    const auto guard_def = defined(statement.condition);
    const auto in_iteration = conjunction(at_loop, statement.condition);
    const auto on_exit = conjunction(at_loop, negation(statement.condition));

    Facts iteration_facts = loop_facts;
    add_facts(iteration_facts, statement.condition);
    const auto body_wp = collect(generator, statement.body, invariant, iteration_facts);
    add_condition(generator, VCKind::LoopPreservation, implication(in_iteration, body_wp),
                  location, "Сохранение инварианта");
    add_condition(generator, VCKind::LoopExit, implication(on_exit, after), location, "Выход из цикла");
    if (!literal(guard_def, true)) {
        add_condition(generator, VCKind::LoopConditionSafety, implication(at_loop, guard_def),
                      location, "Определённость условия цикла");
    }
    return invariant;
}

// Прямой проход сохраняет факты в позициях команд. Обратный проход
// использует их при генерации VC и передаёт вычисленное WP предыдущей команде.
FormulaPtr collect(Generator& generator, const Block& block, FormulaPtr after, const Facts& initial_facts) {
    std::vector<Facts> before;
    before.reserve(block.size());
    Facts incoming = initial_facts;
    for (const Statement& statement : block) {
        before.push_back(incoming);
        incoming = facts_after(incoming, statement);
    }
    for (std::size_t i = block.size(); i > 0; --i) {
        after = collect_statement(generator, block[i - 1], after, before[i - 1]);
    }
    return after;
}

} // namespace

// Главное VC связывает requires с WP всего тела и проверяет вход в циклы.
// Отдельные VC отвечают за определённость requires и контракт входных rat.
std::vector<VerificationCondition> generate_conditions(const AnalyzedProgram& analyzed) {
    const auto& program = analyzed.program;
    Generator generator{analyzed, {}};
    auto domain = boolean(true);
    auto rational_inputs = boolean(true);
    for (const auto& parameter : program.parameters) {
        if (parameter.type.kind == TypeKind::Poly) {
            domain = conjunction(domain, valid_value(parameter.name, parameter.type));
        } else if (parameter.type == rat_type) {
            rational_inputs = conjunction(rational_inputs, valid_value(parameter.name, parameter.type));
        }
    }
    const auto allowed = conjunction(domain, program.precondition);
    Facts facts;
    add_facts(facts, allowed);
    for (const auto& local : program.locals) add_assignment_fact(facts, local.name, local.initializer);

    auto after = store(program.result.symbol, program.returned, guarded(program.postcondition));
    after = collect(generator, program.statements, after, facts);
    for (auto local = program.locals.rbegin(); local != program.locals.rend(); ++local) {
        after = store(local->name.symbol, local->initializer, after);
    }
    const auto main = implication(allowed, after);
    generator.conditions.insert(generator.conditions.begin(),
        {0, VCKind::Main, main, program.span.begin, "Контракт функции и вход в циклы"});

    const auto needs = conjunction(defined(program.precondition), implication(program.precondition, rational_inputs));
    if (!literal(needs, true)) {
        add_condition(generator, VCKind::PreconditionSafety, implication(domain, needs),
                      program.precondition->span.begin, "Определённость requires и корректность входных rat");
    }
    for (std::size_t i = 0; i < generator.conditions.size(); ++i) generator.conditions[i].id = i + 1;
    return std::move(generator.conditions);
}

} // namespace vfy
