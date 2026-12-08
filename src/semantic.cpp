#include "vfy/frontend.hpp"

#include <charconv>
#include <limits>
#include <unordered_map>
#include <utility>

namespace vfy {
namespace {

using enum TokenType;

struct Context {
    std::vector<Symbol> symbols;
    std::unordered_map<std::string, SymbolId> visible;
    SymbolId result = unresolved;
    bool in_postcondition = false;
};

[[noreturn]] void error(SourceSpan span, const std::string& message) {
    throw Diagnostic("Semantic Analyzer", span.begin, message);
}

void require_type(Type actual, Type expected, SourceSpan span) {
    if (actual != expected) {
        error(span, "Ожидался тип " + type_name(expected) + ", получен " + type_name(actual));
    }
}

SymbolId register_symbol(Context& context, Name& name, Type type, SymbolKind kind) {
    name.symbol = context.symbols.size() + 1;
    context.symbols.push_back({name, type, kind});
    return name.symbol;
}

const Symbol& resolve(Context& context, Name& name) {
    if (name.text == "result") {
        if (!context.in_postcondition) error(name.span, "result доступен только в ensures");
        name.symbol = context.result;
    } else {
        const auto found = context.visible.find(name.text);
        if (found == context.visible.end()) error(name.span, "Имя не объявлено: " + name.text);
        name.symbol = found->second;
    }
    return context.symbols.at(name.symbol - 1);
}

void declare(Context& context, Declaration& declaration, SymbolKind kind) {
    const auto& text = declaration.name.text;
    if (context.visible.contains(text)) error(declaration.name.span, "Имя уже объявлено: " + text);
    context.visible.emplace(text, register_symbol(context, declaration.name, declaration.type, kind));
}

std::size_t magnitude(const Expression& expression) {
    std::size_t value = 0;
    const auto& text = expression.literal;
    const auto parsed = std::from_chars(text.data(), text.data() + text.size(), value);
    if (parsed.ec != std::errc{}) return std::numeric_limits<std::size_t>::max();
    return value;
}

void check_index(const Expression& index, std::size_t degree) {
    const Expression* literal = &index;
    bool negative = false;
    while (literal->kind == ExprKind::Unary) {
        if (literal->op == OP_MINUS) negative = !negative;
        literal = literal->arguments[0].get();
    }
    if (literal->kind != ExprKind::Integer) return;
    const auto value = magnitude(*literal);
    if ((negative && value != 0) || value > degree) {
        error(index.span, "Индекс находится вне диапазона 0..." + std::to_string(degree));
    }
}

// Возвращает тип встроенного вызова по сигнатуре. Заведомо неверные
// литеральные индексы отклоняются здесь, символьные проверяются в VC.
Type builtin_type(const Expression& expression) {
    const auto& first = *expression.arguments[0];
    switch (expression.op) {
    case BUILTIN_ABS:
        require_type(first.type, int_type, first.span);
        return int_type;
    case BUILTIN_NUM:
    case BUILTIN_DEN:
        require_type(first.type, rat_type, first.span);
        return int_type;
    case TYPE_RAT: {
        const auto& second = *expression.arguments[1];
        require_type(first.type, int_type, first.span);
        require_type(second.type, int_type, second.span);
        return rat_type;
    }
    case BUILTIN_ZERO_POLY: {
        if (first.kind != ExprKind::Integer) error(first.span, "zero_poly ожидает неотрицательный литерал");
        const auto degree = magnitude(first);
        if (degree == std::numeric_limits<std::size_t>::max()) {
            error(first.span, "Число коэффициентов zero_poly слишком велико");
        }
        return {TypeKind::Poly, degree};
    }
    case BUILTIN_SIZE:
    case BUILTIN_COEFF:
    case BUILTIN_SET_COEFF: {
        if (first.type.kind != TypeKind::Poly) error(first.span, "Ожидалось выражение типа poly[N]");
        if (expression.op == BUILTIN_SIZE) return int_type;
        const auto& index = *expression.arguments[1];
        require_type(index.type, int_type, index.span);
        check_index(index, first.type.degree);
        if (expression.op == BUILTIN_COEFF) return rat_type;
        const auto& value = *expression.arguments[2];
        require_type(value.type, rat_type, value.span);
        return first.type;
    }
    default:
        throw std::logic_error("Неизвестный встроенный вызов");
    }
}

bool scalar(Type type) {
    return type == int_type || type == rat_type;
}

Type operator_type(const Expression& expression) {
    const auto first = expression.arguments[0]->type;
    if (!scalar(first)) error(expression.span, "Арифметическая операция требует int или rat");
    if (expression.kind == ExprKind::Unary) return first;

    const auto second = expression.arguments[1]->type;
    if (!scalar(second)) error(expression.span, "Арифметическая операция требует int или rat");
    switch (expression.op) {
    case OP_MULTIPLY:
        return first == rat_type || second == rat_type ? rat_type : int_type;
    case OP_DIVIDE:
        require_type(first, rat_type, expression.arguments[0]->span);
        require_type(second, rat_type, expression.arguments[1]->span);
        return rat_type;
    case OP_INT_DIVIDE:
    case OP_MODULO:
        require_type(first, int_type, expression.arguments[0]->span);
        require_type(second, int_type, expression.arguments[1]->span);
        return int_type;
    default:
        require_type(second, first, expression.arguments[1]->span);
        return first;
    }
}

// Разрешает ссылки в текущей области и вычисляет тип снизу вверх.
// Результат записывается в исходный узел для следующих модулей.
Type check_expression(Context& context, Expression& expression) {
    for (const auto& argument : expression.arguments) check_expression(context, *argument);
    switch (expression.kind) {
    case ExprKind::Integer:
        expression.type = int_type;
        break;
    case ExprKind::Variable:
        expression.type = resolve(context, expression.name).type;
        break;
    case ExprKind::Unary:
    case ExprKind::Binary:
        expression.type = operator_type(expression);
        break;
    case ExprKind::Builtin:
        expression.type = builtin_type(expression);
        break;
    }
    return expression.type;
}

// Проверяет сравнения и формулы. Для forall создаёт новую привязку
// на время обхода тела, затем восстанавливает затенённое имя.
void check_formula(Context& context, Formula& formula) {
    switch (formula.kind) {
    case FormulaKind::Boolean:
        return;
    case FormulaKind::Compare: {
        const auto left = check_expression(context, *formula.lhs);
        const auto right = check_expression(context, *formula.rhs);
        if (!scalar(left)) error(formula.lhs->span, "Сравнение требует int или rat");
        require_type(right, left, formula.rhs->span);
        return;
    }
    case FormulaKind::ForAll: {
        const auto& name = formula.binder.text;
        const auto found = context.visible.find(name);
        const auto previous = found == context.visible.end() ? unresolved : found->second;
        context.visible[name] = register_symbol(context, formula.binder, int_type, SymbolKind::Quantified);
        check_formula(context, *formula.left);
        if (previous == unresolved) context.visible.erase(name);
        else context.visible[name] = previous;
        return;
    }
    case FormulaKind::Not:
        check_formula(context, *formula.left);
        return;
    case FormulaKind::And:
    case FormulaKind::Or:
    case FormulaKind::Implies:
        check_formula(context, *formula.left);
        check_formula(context, *formula.right);
        return;
    }
}

void check_block(Context& context, Block& block) {
    for (Statement& statement : block) {
        if (statement.kind == StatementKind::Assignment) {
            const Symbol& symbol = resolve(context, statement.target);
            if (symbol.kind != SymbolKind::Local) {
                error(statement.target.span, "Присваивание разрешено только локальной переменной");
            }
            const auto type = check_expression(context, *statement.value);
            require_type(type, symbol.type, statement.value->span);
        } else {
            check_formula(context, *statement.condition);
            if (statement.invariant) check_formula(context, *statement.invariant);
            check_block(context, statement.body);
            check_block(context, statement.alternative);
        }
    }
}

} // namespace

// Контракт разбирается в контексте параметров. Тело видит также ранее
// объявленные локальные переменные. При первой ошибке анализ прекращается.
AnalyzedProgram analyze(Program program) {
    Context context;
    for (auto& parameter : program.parameters) declare(context, parameter, SymbolKind::Parameter);
    check_formula(context, *program.precondition);
    context.result = register_symbol(context, program.result, program.return_type, SymbolKind::Result);
    context.in_postcondition = true;
    check_formula(context, *program.postcondition);
    context.in_postcondition = false;
    for (auto& local : program.locals) {
        if (context.visible.contains(local.name.text)) error(local.name.span, "Имя уже объявлено: " + local.name.text);
        const auto type = check_expression(context, *local.initializer);
        require_type(type, local.type, local.initializer->span);
        declare(context, local, SymbolKind::Local);
    }
    check_block(context, program.statements);
    const auto returned_type = check_expression(context, *program.returned);
    require_type(returned_type, program.return_type, program.returned->span);
    return {std::move(program), std::move(context.symbols)};
}

} // namespace vfy
