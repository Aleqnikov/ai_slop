#pragma once

#include <z3++.h>

namespace vfy {

// Добавляет следствия евклидова деления для конкретных термов исходного запроса.
void add_division_bounds(z3::solver& solver, const z3::expr& query);

// Пытается доказать UNSAT через конечные экземпляры кванторов и леммы
// делимости. Модель этого ослабленного запроса использовать нельзя.
bool prove_arithmetic(z3::context& context, const z3::expr& query,
                      unsigned timeout_ms, unsigned resource_limit);

} // namespace vfy
