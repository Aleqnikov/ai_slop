#pragma once

#include "vfy/ast.hpp"

namespace vfy {

std::vector<Token> tokenize(std::string_view source);
Program parse(const std::vector<Token>& tokens);
// Принимает дерево от Parser и возвращает то же дерево с типами и SymbolId.
AnalyzedProgram analyze(Program program);

} // namespace vfy
