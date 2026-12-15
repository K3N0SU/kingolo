#include "internal.h"

#include <ctype.h>
#include <string.h>

void lexer_init(Lexer *lx, const char *src)
{
    lx->cur = lx->start = src;
    lx->line = 1;
    if (lx->cur[0] == '#' && lx->cur[1] == '!')
        while (*lx->cur && *lx->cur != '\n') lx->cur++;
}

static Token make(const Lexer *lx, TokType t)
{
    Token k = { t, lx->start, (int)(lx->cur - lx->start), lx->line };
    return k;
}

static Token error_token(const Lexer *lx, const char *msg)
{
    Token k = { T_ERROR, msg, (int)strlen(msg), lx->line };
    return k;
}

static int accept(Lexer *lx, char c)
{
    if (*lx->cur != c) return 0;
    lx->cur++;
    return 1;
}

static void skip_space(Lexer *lx)
{
    for (;;) {
        switch (*lx->cur) {
        case ' ': case '\t': case '\r':
            lx->cur++;
            break;
        case '\n':
            lx->line++;
            lx->cur++;
            break;
        case '/':
            if (lx->cur[1] == '/') {
                while (*lx->cur && *lx->cur != '\n') lx->cur++;
            } else if (lx->cur[1] == '*') {
                lx->cur += 2;
                while (*lx->cur && !(lx->cur[0] == '*' && lx->cur[1] == '/')) {
                    if (*lx->cur == '\n') lx->line++;
                    lx->cur++;
                }
                if (*lx->cur) lx->cur += 2;
            } else {
                return;
            }
            break;
        default:
            return;
        }
    }
}

static const struct { const char *word; TokType type; } keywords[] = {
    { "let", T_LET },       { "fn", T_FN },         { "class", T_CLASS },
    { "if", T_IF },         { "else", T_ELSE },     { "while", T_WHILE },
    { "for", T_FOR },       { "in", T_IN },         { "return", T_RETURN },
    { "true", T_TRUE },     { "false", T_FALSE },   { "nil", T_NIL },
    { "this", T_THIS },     { "super", T_SUPER },   { "break", T_BREAK },
    { "continue", T_CONTINUE },
    { "and", T_AND },       { "or", T_OR },         { "not", T_BANG },
    { NULL, T_EOF }
};

static Token identifier(Lexer *lx)
{
    while (isalnum((unsigned char)*lx->cur) || *lx->cur == '_') lx->cur++;
    int n = (int)(lx->cur - lx->start);
    for (int i = 0; keywords[i].word; i++)
        if ((int)strlen(keywords[i].word) == n && memcmp(keywords[i].word, lx->start, (size_t)n) == 0)
            return make(lx, keywords[i].type);
    return make(lx, T_IDENT);
}

static Token number(Lexer *lx)
{
    if (lx->start[0] == '0' && (*lx->cur == 'x' || *lx->cur == 'X')) {
        lx->cur++;
        if (!isxdigit((unsigned char)*lx->cur)) return error_token(lx, "malformed hex literal");
        while (isxdigit((unsigned char)*lx->cur)) lx->cur++;
        return make(lx, T_NUMBER);
    }
    while (isdigit((unsigned char)*lx->cur)) lx->cur++;
    if (*lx->cur == '.' && isdigit((unsigned char)lx->cur[1])) {
        lx->cur++;
        while (isdigit((unsigned char)*lx->cur)) lx->cur++;
    }
    if (*lx->cur == 'e' || *lx->cur == 'E') {
        const char *save = lx->cur++;
        if (*lx->cur == '+' || *lx->cur == '-') lx->cur++;
        if (!isdigit((unsigned char)*lx->cur)) {
            lx->cur = save;
        } else {
            while (isdigit((unsigned char)*lx->cur)) lx->cur++;
        }
    }
    return make(lx, T_NUMBER);
}

static Token string(Lexer *lx)
{
    while (*lx->cur && *lx->cur != '"') {
        if (*lx->cur == '\\' && lx->cur[1]) lx->cur++;
        if (*lx->cur == '\n') lx->line++;
        lx->cur++;
    }
    if (!*lx->cur) return error_token(lx, "unterminated string");
    lx->cur++;
    return make(lx, T_STRING);
}

Token lexer_next(Lexer *lx)
{
    skip_space(lx);
    lx->start = lx->cur;
    char c = *lx->cur;
    if (!c) return make(lx, T_EOF);
    lx->cur++;

    if (isalpha((unsigned char)c) || c == '_') return identifier(lx);
    if (isdigit((unsigned char)c)) return number(lx);

    switch (c) {
    case '(': return make(lx, T_LPAREN);
    case ')': return make(lx, T_RPAREN);
    case '{': return make(lx, T_LBRACE);
    case '}': return make(lx, T_RBRACE);
    case '[': return make(lx, T_LBRACK);
    case ']': return make(lx, T_RBRACK);
    case ',': return make(lx, T_COMMA);
    case '.': return make(lx, T_DOT);
    case ';': return make(lx, T_SEMI);
    case '%': return make(lx, T_PERCENT);
    case '+': return make(lx, accept(lx, '=') ? T_PLUS_EQ : T_PLUS);
    case '-': return make(lx, accept(lx, '=') ? T_MINUS_EQ : T_MINUS);
    case '*': return make(lx, accept(lx, '=') ? T_STAR_EQ : T_STAR);
    case '/': return make(lx, accept(lx, '=') ? T_SLASH_EQ : T_SLASH);
    case '!': return make(lx, accept(lx, '=') ? T_BANG_EQ : T_BANG);
    case '=': return make(lx, accept(lx, '=') ? T_EQ_EQ : T_EQ);
    case '<': return make(lx, accept(lx, '=') ? T_LE : T_LT);
    case '>': return make(lx, accept(lx, '=') ? T_GE : T_GT);
    case '&': if (accept(lx, '&')) return make(lx, T_AND); break;
    case '|': if (accept(lx, '|')) return make(lx, T_OR); break;
    case '"': return string(lx);
    default: break;
    }
    return error_token(lx, "unexpected character");
}
