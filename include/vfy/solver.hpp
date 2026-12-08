#pragma once

#include "vfy/verification.hpp"

#include <optional>
#include <variant>

namespace vfy {

struct RationalValue {
    std::string numerator, denominator;
};

using ModelData = std::variant<std::string, RationalValue, std::vector<RationalValue>>;

struct ModelValue {
    SymbolId id;
    std::string name;
    Type type;
    ModelData value;
    bool completed = false;
};

struct Counterexample {
    std::vector<ModelValue> values;
    std::vector<std::string> unavailable;
};

enum class SolverStatus { Unsat, Sat, Unknown };

struct SolverResult {
    std::size_t vc_id;
    SolverStatus status;
    std::optional<Counterexample> counterexample;
    std::string reason;
    std::optional<SolverStatus> propositional_status = std::nullopt;
};

struct SolverOptions {
    unsigned timeout_ms = 3000; // 0 отключает ограничение времени.
    bool cross_check = false;
    unsigned resource_limit = 0; // 0 отключает лимит внутренних операций Z3.
};

// nullopt означает, что VC выходит за пределы фрагмента независимых флагов.
std::optional<SolverStatus> check_propositional(const FormulaPtr& formula);

// Возвращает запрос к Z3 для проверки отрицания одного VC.
std::string to_smtlib(const VerificationCondition& condition);

std::vector<SolverResult> check_conditions(const std::vector<VerificationCondition>& conditions,
                                           const std::vector<Symbol>& symbols, SolverOptions options = {});

} // namespace vfy
