#include "vfy/frontend.hpp"

namespace vfy {
namespace {

using enum TokenType;

struct Lexeme {
    std::string_view text;
    TokenType type;
};

constexpr Lexeme words[] = {
    {"function", KW_FUNCTION}, {"requires", KW_REQUIRES}, {"ensures", KW_ENSURES},
    {"var", KW_VAR}, {"return", KW_RETURN}, {"if", KW_IF}, {"else", KW_ELSE},
    {"while", KW_WHILE}, {"invariant", KW_INVARIANT}, {"assert", KW_ASSERT},
    {"assume", KW_ASSUME}, {"forall", KW_FORALL}, {"true", KW_TRUE},
    {"false", KW_FALSE}, {"result", KW_RESULT}, {"int", TYPE_INT},
    {"rat", TYPE_RAT}, {"poly", TYPE_POLY}, {"div", OP_INT_DIVIDE},
    {"abs", BUILTIN_ABS}, {"num", BUILTIN_NUM}, {"den", BUILTIN_DEN},
    {"zero_poly", BUILTIN_ZERO_POLY}, {"size", BUILTIN_SIZE},
    {"coeff", BUILTIN_COEFF}, {"set_coeff", BUILTIN_SET_COEFF},
};

constexpr Lexeme signs[] = {
    {":=", ASSIGN}, {"->", ARROW}, {"!=", OP_NOT_EQUAL}, {"<=", OP_LESS_EQUAL},
    {">=", OP_GREATER_EQUAL}, {"&&", OP_AND}, {"||", OP_OR},
    {"+", OP_PLUS}, {"-", OP_MINUS}, {"*", OP_MULTIPLY}, {"/", OP_DIVIDE},
    {"%", OP_MODULO}, {"=", OP_EQUAL}, {"<", OP_LESS}, {">", OP_GREATER},
    {"!", OP_NOT}, {"(", LEFT_PAREN}, {")", RIGHT_PAREN}, {"{", LEFT_BRACE},
    {"}", RIGHT_BRACE}, {"[", LEFT_BRACKET}, {"]", RIGHT_BRACKET},
    {",", COMMA}, {":", COLON}, {";", SEMICOLON}, {".", DOT},
};

bool letter(char ch) {
    return (ch >= 'A' && ch <= 'Z') || (ch >= 'a' && ch <= 'z') || ch == '_';
}

bool digit(char ch) {
    return ch >= '0' && ch <= '9';
}

TokenType word_type(std::string_view word) {
    for (const Lexeme& entry : words) {
        if (entry.text == word) return entry.type;
    }
    return IDENTIFIER;
}

const Lexeme* match_sign(std::string_view source) {
    for (const Lexeme& sign : signs) {
        if (source.starts_with(sign.text)) return &sign;
    }
    return nullptr;
}

} // namespace

std::string_view spelling(TokenType token) {
    for (const Lexeme& entry : words) {
        if (entry.type == token) return entry.text;
    }
    for (const Lexeme& entry : signs) {
        if (entry.type == token) return entry.text;
    }
    switch (token) {
    case IDENTIFIER: return "идентификатор";
    case INTEGER_LITERAL: return "целочисленный литерал";
    case END_OF_FILE: return "конец файла";
    default: throw std::logic_error("Неизвестный вид токена");
    }
}

// Проходит по тексту слева направо. Возвращает токены и EOF либо сообщает
// о первом неизвестном символе. Двухсимвольные операторы проверяются первыми.
std::vector<Token> tokenize(std::string_view source) {
    std::vector<Token> tokens;
    SourceLocation location;
    std::size_t index = 0;
    while (index < source.size()) {
        char ch = source[index];
        if (ch == '\r' || ch == '\n') {
            ++index;
            if (ch == '\r' && index < source.size() && source[index] == '\n') ++index;
            ++location.line;
            location.column = 1;
            continue;
        }
        if (ch == ' ' || ch == '\t') {
            ++index;
            ++location.column;
            continue;
        }
        if (source.substr(index).starts_with("//")) {
            while (index < source.size() && source[index] != '\n' && source[index] != '\r') {
                ++index;
                ++location.column;
            }
            continue;
        }

        const std::size_t begin = index;
        TokenType type;
        if (letter(ch)) {
            do {
                ++index;
            } while (index < source.size() && (letter(source[index]) || digit(source[index])));
            type = word_type(source.substr(begin, index - begin));
        } else if (digit(ch)) {
            do {
                ++index;
            } while (index < source.size() && digit(source[index]));
            type = INTEGER_LITERAL;
        } else {
            const Lexeme* sign = match_sign(source.substr(index));
            if (!sign) {
                std::string description = ch >= ' ' && ch <= '~'
                    ? "'" + std::string(1, ch) + "'"
                    : "байт " + std::to_string(static_cast<unsigned char>(ch));
                throw Diagnostic("Lexer", location, "Недопустимый символ " + description);
            }
            type = sign->type;
            index += sign->text.size();
        }
        const std::size_t length = index - begin;
        tokens.push_back({type, std::string(source.substr(begin, length)), location});
        location.column += length;
    }
    tokens.push_back({END_OF_FILE, "", location});
    return tokens;
}

} // namespace vfy
