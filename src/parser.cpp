#include "vfy/frontend.hpp"

#include <charconv>
#include <limits>
#include <utility>

namespace vfy {
namespace {

using enum TokenType;

struct Parser {
    const std::vector<Token>& tokens;
    std::size_t index = 0;
};

// Временный результат разбора скобок и выражений: скобка может начинать
// арифметическое выражение или формулу. Тип узла определяется без перебора.
struct Parsed {
    ExpressionPtr expression;
    FormulaPtr formula;
};

const Token& current(const Parser& parser) {
    return parser.tokens.at(parser.index);
}

bool accept(Parser& parser, TokenType type) {
    if (current(parser).type != type) return false;
    if (type != END_OF_FILE) ++parser.index;
    return true;
}

[[noreturn]] void expected(const Parser& parser, const std::string& what) {
    const Token& token = current(parser);
    std::string found = token.lexeme.empty() ? "конец файла" : "'" + token.lexeme + "'";
    throw Diagnostic("Parser", token.location, "Ожидалось " + what + ", получено " + found);
}

const Token& require(Parser& parser, TokenType type) {
    const Token& result = current(parser);
    if (!accept(parser, type)) expected(parser, std::string(spelling(type)));
    return result;
}

SourceSpan span_from(const Parser& parser, SourceLocation begin) {
    const Token& last = parser.tokens.at(parser.index - 1);
    SourceLocation end = last.location;
    end.column += last.lexeme.size();
    return {begin, end};
}

Name read_name(Parser& parser, TokenType type = IDENTIFIER) {
    const Token& token = require(parser, type);
    return {token.lexeme, span_from(parser, token.location)};
}

Type read_type(Parser& parser) {
    if (accept(parser, TYPE_INT)) return int_type;
    if (accept(parser, TYPE_RAT)) return rat_type;
    if (!accept(parser, TYPE_POLY)) expected(parser, "тип int, rat или poly[N]");
    require(parser, LEFT_BRACKET);
    const Token& literal = require(parser, INTEGER_LITERAL);
    std::size_t degree = 0;
    auto parsed = std::from_chars(literal.lexeme.data(),
                                  literal.lexeme.data() + literal.lexeme.size(), degree);
    if (parsed.ec != std::errc{} || degree == std::numeric_limits<std::size_t>::max()) {
        throw Diagnostic("Parser", literal.location, "Число коэффициентов poly[N] слишком велико");
    }
    require(parser, RIGHT_BRACKET);
    return {TypeKind::Poly, degree};
}

int precedence(TokenType type) {
    switch (type) {
    case ARROW: return 10;
    case OP_OR: return 20;
    case OP_AND: return 30;
    case OP_EQUAL: case OP_NOT_EQUAL: case OP_LESS: case OP_LESS_EQUAL:
    case OP_GREATER: case OP_GREATER_EQUAL: return 40;
    case OP_PLUS: case OP_MINUS: return 50;
    case OP_MULTIPLY: case OP_DIVIDE: case OP_INT_DIVIDE: case OP_MODULO: return 60;
    default: return 0;
    }
}

std::size_t argument_count(TokenType type) {
    switch (type) {
    case BUILTIN_ABS: case BUILTIN_NUM: case BUILTIN_DEN:
    case BUILTIN_ZERO_POLY: case BUILTIN_SIZE: return 1;
    case TYPE_RAT: case BUILTIN_COEFF: return 2;
    case BUILTIN_SET_COEFF: return 3;
    default: return 0;
    }
}

Parsed read_node(Parser& parser, int minimum);
ExpressionPtr read_expression(Parser& parser);
FormulaPtr read_formula(Parser& parser);

ExpressionPtr as_expression(Parsed node, SourceLocation location) {
    if (!node.expression) throw Diagnostic("Parser", location, "Ожидалось выражение");
    return std::move(node.expression);
}

FormulaPtr as_formula(Parsed node, SourceLocation location) {
    if (!node.formula) throw Diagnostic("Parser", location, "Ожидалась формула со сравнением или логической связкой");
    return std::move(node.formula);
}

// Разбирает префиксные узлы. Тело forall охватывает формулу до конца
// текущего контекста, а вызов встроенной операции имеет фиксированную арность.
Parsed read_atom(Parser& parser, int minimum) {
    const Token& token = current(parser);
    const auto type = token.type;
    if (accept(parser, LEFT_PAREN)) {
        auto node = read_node(parser, 10);
        require(parser, RIGHT_PAREN);
        if (node.expression) node.expression->span = span_from(parser, token.location);
        else node.formula->span = span_from(parser, token.location);
        return node;
    }
    if (accept(parser, OP_NOT)) {
        if (minimum > 40) throw Diagnostic("Parser", token.location, "Ожидалось арифметическое выражение");
        auto node = std::make_shared<Formula>();
        node->kind = FormulaKind::Not;
        node->op = type;
        const auto start = current(parser).location;
        node->left = as_formula(read_node(parser, 40), start);
        node->span = span_from(parser, token.location);
        return {nullptr, node};
    }
    if (accept(parser, KW_FORALL)) {
        if (minimum > 40) throw Diagnostic("Parser", token.location, "Ожидалось арифметическое выражение");
        auto node = std::make_shared<Formula>();
        node->kind = FormulaKind::ForAll;
        require(parser, LEFT_PAREN);
        node->binder = read_name(parser);
        require(parser, COLON);
        require(parser, TYPE_INT);
        require(parser, RIGHT_PAREN);
        require(parser, DOT);
        node->left = read_formula(parser);
        node->span = span_from(parser, token.location);
        return {nullptr, node};
    }
    if (accept(parser, KW_TRUE) || accept(parser, KW_FALSE)) {
        auto node = std::make_shared<Formula>();
        node->value = type == KW_TRUE;
        node->span = span_from(parser, token.location);
        return {nullptr, node};
    }

    auto node = std::make_shared<Expression>();
    node->op = type;
    if (accept(parser, INTEGER_LITERAL)) {
        node->kind = ExprKind::Integer;
        node->literal = token.lexeme;
    } else if (type == IDENTIFIER || type == KW_RESULT) {
        node->kind = ExprKind::Variable;
        node->name = read_name(parser, type);
    } else if (accept(parser, OP_PLUS) || accept(parser, OP_MINUS)) {
        node->kind = ExprKind::Unary;
        const auto start = current(parser).location;
        node->arguments.push_back(as_expression(read_node(parser, 70), start));
    } else if (const auto count = argument_count(type)) {
        node->kind = ExprKind::Builtin;
        require(parser, type);
        require(parser, LEFT_PAREN);
        for (std::size_t i = 0; i < count; ++i) {
            if (i != 0) require(parser, COMMA);
            node->arguments.push_back(read_expression(parser));
        }
        require(parser, RIGHT_PAREN);
    } else {
        expected(parser, "выражение или формула");
    }
    node->span = span_from(parser, token.location);
    return {node, nullptr};
}

// Алгоритм подъёма по приоритетам: левосвязные операции повышают порог
// справа, импликация сохраняет его. В сравнении оба операнда арифметические.
Parsed read_node(Parser& parser, int minimum) {
    const auto begin = current(parser).location;
    Parsed left = read_atom(parser, minimum);
    while (precedence(current(parser).type) >= minimum) {
        const Token& operation = current(parser);
        const int priority = precedence(operation.type);
        if (priority >= 40 && !left.expression) {
            throw Diagnostic("Parser", operation.location, "Левый операнд должен быть выражением");
        }
        if (priority < 40 && !left.formula) {
            throw Diagnostic("Parser", operation.location, "Левый операнд должен быть формулой");
        }

        require(parser, operation.type);
        const auto right_start = current(parser).location;
        Parsed right = read_node(parser, priority + (operation.type == ARROW ? 0 : 1));
        if (priority > 40) {
            auto node = std::make_shared<Expression>();
            node->kind = ExprKind::Binary;
            node->op = operation.type;
            node->arguments = {std::move(left.expression), as_expression(std::move(right), right_start)};
            node->span = span_from(parser, begin);
            left = {node, nullptr};
        } else {
            auto node = std::make_shared<Formula>();
            node->op = operation.type;
            if (priority == 40) {
                node->kind = FormulaKind::Compare;
                node->lhs = std::move(left.expression);
                node->rhs = as_expression(std::move(right), right_start);
            } else {
                if (operation.type == OP_AND) node->kind = FormulaKind::And;
                else if (operation.type == OP_OR) node->kind = FormulaKind::Or;
                else node->kind = FormulaKind::Implies;
                node->left = std::move(left.formula);
                node->right = as_formula(std::move(right), right_start);
            }
            node->span = span_from(parser, begin);
            left = {nullptr, node};
        }
    }
    return left;
}

ExpressionPtr read_expression(Parser& parser) {
    const auto location = current(parser).location;
    return as_expression(read_node(parser, 50), location);
}

FormulaPtr read_formula(Parser& parser) {
    const auto location = current(parser).location;
    return as_formula(read_node(parser, 10), location);
}

Declaration read_declaration(Parser& parser, bool local);

Block read_block(Parser& parser);
Statement read_statement(Parser& parser);

// Возвращает команду с исходным диапазоном. Локальные объявления и return
// разбираются только в read_program, поэтому здесь они вызовут диагностику.
Statement read_statement(Parser& parser) {
    const auto begin = current(parser).location;
    const auto type = current(parser).type;
    Statement statement{};
    switch (type) {
    case IDENTIFIER:
        statement.kind = StatementKind::Assignment;
        statement.target = read_name(parser);
        require(parser, ASSIGN);
        statement.value = read_expression(parser);
        require(parser, SEMICOLON);
        break;
    case KW_IF:
    case KW_WHILE:
        require(parser, type);
        require(parser, LEFT_PAREN);
        statement.condition = read_formula(parser);
        require(parser, RIGHT_PAREN);
        if (type == KW_WHILE) {
            statement.kind = StatementKind::While;
            require(parser, KW_INVARIANT);
            statement.invariant = read_formula(parser);
            require(parser, SEMICOLON);
            statement.body = read_block(parser);
        } else {
            statement.kind = StatementKind::If;
            statement.body = read_block(parser);
            require(parser, KW_ELSE);
            statement.alternative = read_block(parser);
        }
        break;
    case KW_ASSERT:
    case KW_ASSUME:
        require(parser, type);
        statement.kind = type == KW_ASSERT ? StatementKind::Assert : StatementKind::Assume;
        statement.condition = read_formula(parser);
        require(parser, SEMICOLON);
        break;
    default:
        expected(parser, "присваивание, if, while, assert или assume");
    }
    statement.span = span_from(parser, begin);
    return statement;
}

Block read_block(Parser& parser) {
    require(parser, LEFT_BRACE);
    Block statements;
    while (!accept(parser, RIGHT_BRACE)) statements.push_back(read_statement(parser));
    return statements;
}

Declaration read_declaration(Parser& parser, bool local) {
    const auto begin = current(parser).location;
    Declaration declaration;
    if (local) require(parser, KW_VAR);
    declaration.name = read_name(parser);
    require(parser, COLON);
    declaration.type = read_type(parser);
    if (local) {
        require(parser, ASSIGN);
        declaration.initializer = read_expression(parser);
        require(parser, SEMICOLON);
    }
    declaration.span = span_from(parser, begin);
    return declaration;
}

} // namespace

// Разбирает ровно одну функцию. Нарушение порядка секций или лишние
// токены после функции приводят к диагностике в первой ошибочной позиции.
Program parse(const std::vector<Token>& tokens) {
    if (tokens.empty() || tokens.back().type != END_OF_FILE) {
        throw Diagnostic("Parser", {}, "Ожидался поток токенов, завершающийся концом файла");
    }
    Parser parser{tokens};
    const auto begin = require(parser, KW_FUNCTION).location;
    Program program;
    program.name = read_name(parser).text;
    require(parser, LEFT_PAREN);
    if (!accept(parser, RIGHT_PAREN)) {
        do {
            program.parameters.push_back(read_declaration(parser, false));
        } while (accept(parser, COMMA));
        require(parser, RIGHT_PAREN);
    }
    require(parser, ARROW);
    program.return_type = read_type(parser);
    require(parser, KW_REQUIRES);
    program.precondition = read_formula(parser);
    require(parser, SEMICOLON);
    const auto post = require(parser, KW_ENSURES).location;
    program.result = {"result", {post, post}};
    program.postcondition = read_formula(parser);
    require(parser, SEMICOLON);
    require(parser, LEFT_BRACE);
    while (current(parser).type == KW_VAR) program.locals.push_back(read_declaration(parser, true));
    while (current(parser).type != KW_RETURN) {
        if (current(parser).type == RIGHT_BRACE || current(parser).type == END_OF_FILE) {
            expected(parser, "return");
        }
        program.statements.push_back(read_statement(parser));
    }
    const auto return_start = require(parser, KW_RETURN).location;
    program.returned = read_expression(parser);
    require(parser, SEMICOLON);
    program.return_span = span_from(parser, return_start);
    require(parser, RIGHT_BRACE);
    program.span = span_from(parser, begin);
    require(parser, END_OF_FILE);
    return program;
}

} // namespace vfy
