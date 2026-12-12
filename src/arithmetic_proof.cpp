#include "arithmetic_proof.hpp"

#include <algorithm>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace vfy {
namespace {

bool operation(const z3::expr& expr, Z3_decl_kind kind) {
    return expr.is_app() && expr.decl().decl_kind() == kind;
}

bool is_div_or_mod(const z3::expr& expr) {
    return operation(expr, Z3_OP_IDIV) || operation(expr, Z3_OP_MOD);
}

struct Terms {
    std::unordered_set<unsigned> seen;
    std::vector<z3::expr> ordered;
    bool quantified = false;
};

// Постфиксный обход DAG Z3. В режиме ground не заходит под связывание.
void collect_terms(Terms& terms, const z3::expr& expr, bool visit_quantifiers) {
    if (!terms.seen.insert(expr.id()).second) return;
    if (expr.is_quantifier()) {
        terms.quantified = true;
        if (visit_quantifiers) collect_terms(terms, expr.body(), true);
    } else if (expr.is_app()) {
        for (unsigned i = 0; i < expr.num_args(); ++i) {
            collect_terms(terms, expr.arg(i), visit_quantifiers);
        }
        terms.ordered.push_back(expr);
    }
}

bool int_forall(const z3::expr& expr) {
    return expr.is_quantifier() && expr.is_forall()
           && Z3_get_quantifier_num_bound(expr.ctx(), expr) == 1
           && Z3_get_sort_kind(expr.ctx(), Z3_get_quantifier_bound_sort(expr.ctx(), expr, 0)) == Z3_INT_SORT;
}

z3::expr instance(z3::expr body, const z3::expr& value) {
    z3::expr_vector variables(body.ctx());
    variables.push_back(value);
    return body.substitute(variables);
}

z3::expr fresh_int(z3::context& ctx) {
    return z3::expr(ctx, Z3_mk_fresh_const(ctx, "vfy_witness", ctx.int_sort()));
}

// Переносит отрицания внутрь связок. Отрицательный forall на верхнем
// булевом уровне эквивалентен существованию свежего свидетеля.
z3::expr negation_normal_form(const z3::expr& expr, bool negative) {
    if (expr.is_not()) return negation_normal_form(expr.arg(0), !negative);
    if (expr.is_and() || expr.is_or()) {
        z3::expr_vector terms(expr.ctx());
        for (unsigned i = 0; i < expr.num_args(); ++i) {
            terms.push_back(negation_normal_form(expr.arg(i), negative));
        }
        return expr.is_and() != negative ? z3::mk_and(terms) : z3::mk_or(terms);
    }
    if (expr.is_implies()) {
        const auto lhs = negation_normal_form(expr.arg(0), !negative);
        const auto rhs = negation_normal_form(expr.arg(1), negative);
        return negative ? lhs && rhs : lhs || rhs;
    }
    if (negative && int_forall(expr)) {
        return negation_normal_form(instance(expr.body(), fresh_int(expr.ctx())), true);
    }
    return negative ? !expr : expr;
}

// Положительный forall в конъюнкции или дизъюнкции можно ослабить до
// нескольких экземпляров. Другие контексты сохраняем без изменений.
z3::expr instantiate(const z3::expr& expr, const std::vector<z3::expr>& candidates) {
    if (int_forall(expr)) {
        z3::expr_vector instances(expr.ctx());
        for (const auto& candidate : candidates) instances.push_back(instance(expr.body(), candidate));
        return z3::mk_and(instances);
    }
    if (expr.is_and() || expr.is_or()) {
        z3::expr_vector terms(expr.ctx());
        for (unsigned i = 0; i < expr.num_args(); ++i) {
            terms.push_back(instantiate(expr.arg(i), candidates));
        }
        return expr.is_and() ? z3::mk_and(terms) : z3::mk_or(terms);
    }
    return expr;
}

z3::expr absolute(const z3::expr& value) {
    return z3::ite(value >= 0, value, -value);
}

z3::expr divides(const z3::expr& value, const z3::expr& divisor) {
    return z3::mod(value, divisor) == 0;
}

void add_sign_lemma(z3::expr_vector& facts, const z3::expr& value, const z3::expr& divisor) {
    const auto magnitude = absolute(value).simplify();
    facts.push_back(z3::implies(divisor > 0, divides(value, divisor) == divides(magnitude, divisor)));
}

// В ветвях sign/abs выделяем альтернативы x и -x. Обе имеют одно
// и то же множество положительных делителей, независимо от условия ite.
void signed_choices(const z3::expr& value, std::vector<z3::expr>& choices) {
    choices.push_back(value);
    if (operation(value, Z3_OP_ITE) && z3::eq((value.arg(1) + value.arg(2)).simplify(), value.ctx().int_val(0))) {
        signed_choices(value.arg(1), choices);
        signed_choices(value.arg(2), choices);
    }
}

// Для остатка по d подставляет два факта. При d|b вычитание b*q
// сохраняет делимость на d. Если b|a, d|(a/b) эквивалентно (b*d)|a.
void add_divisibility_facts(z3::expr_vector& facts, const z3::expr& remainder) {
    const auto value = remainder.arg(0), divisor = remainder.arg(1);
    const auto is_divisible = remainder == 0;
    add_sign_lemma(facts, value, divisor);
    std::vector<z3::expr> choices;
    signed_choices(value, choices);
    for (const auto& choice : choices) {
        if (!z3::eq(choice, value)) {
            facts.push_back(z3::implies(divisor > 0, divides(choice, divisor) == is_divisible));
        }
        if (!is_div_or_mod(choice)) continue;
        const auto a = choice.arg(0), b = choice.arg(1);
        const auto guard = divisor > 0 && b > 0;
        if (operation(choice, Z3_OP_MOD)) {
            facts.push_back(z3::implies(guard && divides(b, divisor),
                                       divides(a, divisor) == is_divisible));
        } else {
            const auto factor = b * divisor;
            facts.push_back(z3::implies(guard && divides(a, b), divides(a, factor) == is_divisible));
            // При d > 1 число b лежит строго между 0 и b*d.
            facts.push_back(z3::implies(b > 0 && divisor > 1, !divides(b, factor)));
            add_sign_lemma(facts, a, factor);
        }
    }
}

// Все леммы действуют только при положительном делителе. Они следуют
// из единственности пары (частное, остаток) при 0 <= остаток < делителя.
void add_local_facts(z3::expr_vector& facts, const Terms& terms) {
    std::unordered_map<unsigned, z3::expr> first_quotient;
    for (const auto& expr : terms.ordered) {
        if (!is_div_or_mod(expr)) continue;
        const auto a = expr.arg(0), b = expr.arg(1);
        const auto r = z3::mod(a, b);
        const auto positive = b > 0;
        facts.push_back(z3::implies(positive, r >= 0 && r < b));
        if (operation(expr, Z3_OP_IDIV)) {
            facts.push_back(z3::implies(positive, a == b * expr + r));
            facts.push_back(z3::implies(positive && a > 0 && r == 0, expr > 0));
            // При точном делении a и c на общий b сохраняется отношение:
            // (a div b) * c = a * (c div b). Достаточно одной пары
            // с первым частным на каждый новый терм с тем же делителем.
            const auto [first, inserted] = first_quotient.emplace(b.id(), expr);
            if (!inserted) {
                const auto& other = first->second;
                const auto c = other.arg(0);
                facts.push_back(z3::implies(positive && r == 0 && divides(c, b),
                                            expr * c == a * other));
            }
            add_sign_lemma(facts, a, b);
        } else {
            facts.push_back(z3::implies(positive && (a == 0 || a == b), r == 0));
            facts.push_back(z3::implies(positive && a >= 0 && a < b, r == a));
            facts.push_back(z3::implies(positive && a > 0 && r == 0, b <= a));
            add_divisibility_facts(facts, expr);
        }
    }
}

z3::func_decl fresh_binary_int_function(z3::context& ctx, const char* prefix) {
    const auto integers = ctx.int_sort();
    const Z3_sort arguments[] = {integers, integers};
    return z3::func_decl(ctx, Z3_mk_fresh_func_decl(ctx, prefix, 2, arguments, integers));
}

// Даёт решателю рассуждать о введённых леммах без повторного запуска
// встроенных дорогих правил для div/mod. Настоящие div/mod служат одной
// из интерпретаций этих свободных функций, поэтому UNSAT переносится назад.
void add_abstract_assertions(z3::solver& solver, const z3::expr_vector& assertions) {
    Terms terms;
    for (const auto& assertion : assertions) collect_terms(terms, assertion, false);
    auto& ctx = solver.ctx();
    const auto quotient = fresh_binary_int_function(ctx, "vfy_quotient");
    const auto remainder = fresh_binary_int_function(ctx, "vfy_remainder");
    z3::expr_vector originals(ctx), replacements(ctx);
    for (const auto& term : terms.ordered) {
        if (!is_div_or_mod(term)) continue;
        const auto a = term.arg(0).substitute(originals, replacements);
        const auto b = term.arg(1).substitute(originals, replacements);
        originals.push_back(term);
        replacements.push_back(operation(term, Z3_OP_IDIV) ? quotient(a, b) : remainder(a, b));
    }
    for (auto assertion : assertions) solver.add(assertion.substitute(originals, replacements));
}

bool add_candidate_products(std::vector<z3::expr>& candidates,
                            const std::vector<z3::expr>& denominators,
                            std::unordered_set<unsigned>& chosen) {
    // Для сокращения дробей полезны произведения кандидата и делителя.
    constexpr std::size_t max_candidates = 64;
    const auto simple_count = candidates.size();
    if (simple_count > max_candidates || denominators.size() > max_candidates) return false;
    for (const auto& divisor : denominators) {
        for (std::size_t i = 0; i < simple_count; ++i) {
            const auto factor = (divisor * candidates[i]).simplify();
            if (chosen.insert(factor.id()).second) candidates.push_back(factor);
            if (candidates.size() > max_candidates) return false;
        }
    }
    return true;
}

bool check_instances(z3::solver& proof, const z3::expr& normal,
                     const std::vector<z3::expr>& candidates) {
    const auto expanded = instantiate(normal, candidates).simplify();
    Terms expanded_terms;
    collect_terms(expanded_terms, expanded, false);
    if (expanded_terms.quantified || expanded_terms.ordered.size() > 4096) return false;

    z3::expr_vector assertions(proof.ctx());
    assertions.push_back(expanded);
    add_local_facts(assertions, expanded_terms);
    add_abstract_assertions(proof, assertions);
    return proof.check() == z3::unsat;
}

} // namespace

void add_division_bounds(z3::solver& solver, const z3::expr& query) {
    Terms terms;
    collect_terms(terms, query, false);
    for (const auto& q : terms.ordered) {
        if (!operation(q, Z3_OP_IDIV)) continue;
        const auto a = q.arg(0), b = q.arg(1);
        solver.add(z3::implies(b > 0, b * q <= a && a < b * (q + 1)));
    }
}

bool prove_arithmetic(z3::context& context, const z3::expr& query,
                      unsigned timeout_ms, unsigned resource_limit) {
    Terms original;
    collect_terms(original, query, true);
    if (!original.quantified) return false;
    bool modulo = false;
    for (const auto& term : original.ordered) {
        if (is_div_or_mod(term)) modulo = true;
    }
    if (!modulo) return false;

    const auto normal = negation_normal_form(query, false);
    Terms terms;
    collect_terms(terms, normal, false);
    const auto one = context.int_val(1);
    std::vector<z3::expr> denominators;
    std::unordered_set<unsigned> denominator_ids;
    for (const auto& term : terms.ordered) {
        if (operation(term, Z3_OP_IDIV) && denominator_ids.insert(term.arg(1).id()).second) {
            denominators.push_back(term.arg(1));
        }
    }

    // Начинаем с делителей из запроса. Для них обычно уже есть нужные
    // леммы, а меньше экземпляров forall означает меньше работы для Z3.
    const auto initial_budget = timeout_ms == 0 ? std::min(resource_limit / 4, 500'000u) : 0u;
    if (initial_budget != 0 && !denominators.empty()) {
        std::vector<z3::expr> divisors{one};
        std::unordered_set<unsigned> chosen{one.id()};
        for (const auto& term : terms.ordered) {
            if (is_div_or_mod(term) && chosen.insert(term.arg(1).id()).second) {
                divisors.push_back(term.arg(1));
            }
        }
        if (add_candidate_products(divisors, denominators, chosen)) {
            auto tactic = z3::tactic(context, "elim-term-ite") & z3::tactic(context, "smt");
            auto proof = tactic.mk_solver();
            proof.set("rlimit", initial_budget);
            if (check_instances(proof, normal, divisors)) return true;
            resource_limit -= initial_budget;
        }
    }

    std::vector<z3::expr> candidates{one};
    std::unordered_set<unsigned> chosen{one.id()};
    for (const auto& term : terms.ordered) {
        if (term.is_const() && term.is_int() && !term.is_numeral() && chosen.insert(term.id()).second) {
            candidates.push_back(term);
        }
    }
    if (!add_candidate_products(candidates, denominators, chosen)) return false;

    // Автоматическая стратегия Z3 может запускать тактики с собственным
    // таймером. При лимите операций используем однопоточную SMT-тактику.
    auto proof = resource_limit == 0 ? z3::solver(context) : z3::tactic(context, "smt").mk_solver();
    if (timeout_ms != 0) proof.set("timeout", timeout_ms);
    if (resource_limit != 0) proof.set("rlimit", resource_limit);
    return check_instances(proof, normal, candidates);
}

} // namespace vfy
