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
};

struct SolverOptions {
    unsigned timeout_ms = 3000; // 0 отключает ограничение времени.
};

std::vector<SolverResult> check_conditions(const std::vector<VerificationCondition>& conditions,
                                           const std::vector<Symbol>& symbols, SolverOptions options = {});

} // namespace vfy
