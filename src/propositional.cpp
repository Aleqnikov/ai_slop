#include "vfy/solver.hpp"

extern "C" {
#include <picosat.h>
}

#include <initializer_list>
#include <limits>
#include <unordered_map>
#include <utility>

namespace vfy {
namespace {

struct Encoding {
    PicoSAT* solver;
    int count = 0;
    std::unordered_map<SymbolId, int> flags;
    std::unordered_map<const Formula*, int> encoded;
};

int next_variable(Encoding& encoding) {
    if (encoding.count == std::numeric_limits<int>::max()) {
        throw std::length_error("Слишком много переменных в булевой формуле");
    }
    return ++encoding.count;
}

void add_clause(PicoSAT* solver, std::initializer_list<int> literals) {
    for (const int literal : literals) picosat_add(solver, literal);
    picosat_add(solver, 0);
}

bool zero(const Expression& expression) {
    return expression.type == int_type && expression.kind == ExprKind::Integer
           && !expression.literal.empty() && expression.literal.find_first_not_of('0') == std::string::npos;
}

// Независимый флаг представляется проверкой x = 0. Для каждого x можно
// независимо выбрать 0 или 1, поэтому булева и целочисленная модели эквивалентны.
int flag_literal(Encoding& encoding, const Formula& formula) {
    if (formula.op != TokenType::OP_EQUAL && formula.op != TokenType::OP_NOT_EQUAL) return 0;
    const auto* variable = formula.lhs.get();
    const auto* value = formula.rhs.get();
    if (zero(*variable)) std::swap(variable, value);
    if (variable->kind != ExprKind::Variable || variable->type != int_type || !zero(*value)) return 0;
    if (variable->name.symbol == unresolved) throw std::logic_error("Флаг без SymbolId");
    auto [binding, inserted] = encoding.flags.try_emplace(variable->name.symbol, 0);
    if (inserted) binding->second = next_variable(encoding);
    return formula.op == TokenType::OP_EQUAL ? binding->second : -binding->second;
}

int encode(Encoding& encoding, const Formula& formula);

// Кодирование Цейтина связывает каждый внутренний узел с одной новой
// переменной. Число дизъюнктов линейно по числу различных узлов AST.
int encode_node(Encoding& encoding, const Formula& formula) {
    switch (formula.kind) {
    case FormulaKind::Boolean: {
        const int id = next_variable(encoding);
        add_clause(encoding.solver, {formula.value ? id : -id});
        return id;
    }
    case FormulaKind::Compare: return flag_literal(encoding, formula);
    case FormulaKind::ForAll: return 0;
    case FormulaKind::Not: return -encode(encoding, *formula.left);
    case FormulaKind::And:
    case FormulaKind::Or:
    case FormulaKind::Implies: {
        int left = encode(encoding, *formula.left);
        const int right = encode(encoding, *formula.right);
        if (left == 0 || right == 0) return 0;
        if (formula.kind == FormulaKind::Implies) left = -left;
        const int id = next_variable(encoding);
        if (formula.kind == FormulaKind::And) {
            add_clause(encoding.solver, {-id, left});
            add_clause(encoding.solver, {-id, right});
            add_clause(encoding.solver, {id, -left, -right});
        } else {
            add_clause(encoding.solver, {id, -left});
            add_clause(encoding.solver, {id, -right});
            add_clause(encoding.solver, {-id, left, right});
        }
        return id;
    }
    }
    throw std::logic_error("Неизвестный вид булевой формулы");
}

int encode(Encoding& encoding, const Formula& formula) {
    const auto found = encoding.encoded.find(&formula);
    if (found != encoding.encoded.end()) return found->second;
    const int literal = encode_node(encoding, formula);
    encoding.encoded.emplace(&formula, literal);
    return literal;
}

} // namespace

// Передаёт отрицание булева VC библиотеке PicoSAT. Арифметические атомы
// вне фрагмента независимых флагов оставляет обычной проверке Z3.
std::optional<SolverStatus> check_propositional(const FormulaPtr& formula) {
    if (!formula) throw std::logic_error("Отсутствует формула");
    std::unique_ptr<PicoSAT, decltype(&picosat_reset)> solver(picosat_init(), picosat_reset);
    Encoding encoding{solver.get(), 0, {}, {}};
    const int root = encode(encoding, *formula);
    if (root == 0) return std::nullopt;
    add_clause(encoding.solver, {-root});
    switch (picosat_sat(encoding.solver, 100000)) {
    case PICOSAT_UNSATISFIABLE: return SolverStatus::Unsat;
    case PICOSAT_SATISFIABLE: return SolverStatus::Sat;
    default: return SolverStatus::Unknown;
    }
}

} // namespace vfy
