#include "internal.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef struct {
    RookVM *vm;
    Lexer lx;
    Token cur, prev;
    jmp_buf jb;
    char *err;
    size_t errlen;
    const char *chunk;
    int fn_depth;
    int loop_depth;
    int class_depth;
    int in_subclass;
    int in_init;
} Parser;

typedef struct { Node **v; int n, cap; } NodeVec;

static Node *expression(Parser *p);
static Node *declaration(Parser *p);

static void fail_at(Parser *p, const Token *t, const char *msg)
{
    if (t->type == T_ERROR)
        snprintf(p->err, p->errlen, "%s:%d: %.*s", p->chunk, t->line, t->len, t->start);
    else if (t->type == T_EOF)
        snprintf(p->err, p->errlen, "%s:%d: %s at end of input", p->chunk, t->line, msg);
    else
        snprintf(p->err, p->errlen, "%s:%d: %s near '%.*s'", p->chunk, t->line, msg, t->len, t->start);
    longjmp(p->jb, 1);
}

static void advance(Parser *p)
{
    p->prev = p->cur;
    p->cur = lexer_next(&p->lx);
    if (p->cur.type == T_ERROR) fail_at(p, &p->cur, "");
}

static int check(const Parser *p, TokType t) { return p->cur.type == t; }

static int match(Parser *p, TokType t)
{
    if (!check(p, t)) return 0;
    advance(p);
    return 1;
}

static void expect(Parser *p, TokType t, const char *msg)
{
    if (!match(p, t)) fail_at(p, &p->cur, msg);
}

static Token peek_next(const Parser *p)
{
    Lexer copy = p->lx;
    return lexer_next(&copy);
}

static Node *node(Parser *p, NodeKind k, int line)
{
    Node *n = arena_alloc(p->vm, sizeof(Node));
    memset(n, 0, sizeof *n);
    n->kind = k;
    n->line = line;
    return n;
}

static ObjString *pin_string(Parser *p, const char *s, int len)
{
    ObjString *str = rook_intern(p->vm, s, len);
    vm_pin(p->vm, (Obj *)str);
    return str;
}

static ObjString *name_of(Parser *p, const Token *t) { return pin_string(p, t->start, t->len); }

static void nv_push(Parser *p, NodeVec *a, Node *x)
{
    if (a->n == a->cap) {
        int cap = a->cap ? a->cap * 2 : 8;
        Node **v = arena_alloc(p->vm, sizeof(Node *) * (size_t)cap);
        if (a->n) memcpy(v, a->v, sizeof(Node *) * (size_t)a->n);
        a->v = v;
        a->cap = cap;
    }
    a->v[a->n++] = x;
}

static NodeList nv_list(const NodeVec *a)
{
    NodeList l;
    l.items = a->v;
    l.count = a->n;
    return l;
}

static Node *string_literal(Parser *p, const Token *t)
{
    int n = t->len - 2;
    char *buf = arena_alloc(p->vm, (size_t)n + 1);
    int o = 0;
    for (int i = 0; i < n; i++) {
        char c = t->start[1 + i];
        if (c == '\\' && i + 1 < n) {
            char e = t->start[1 + ++i];
            switch (e) {
            case 'n': c = '\n'; break;
            case 't': c = '\t'; break;
            case 'r': c = '\r'; break;
            case '0': c = '\0'; break;
            case '\\': c = '\\'; break;
            case '"': c = '"'; break;
            default: fail_at(p, t, "unknown escape sequence in string");
            }
        }
        buf[o++] = c;
    }
    Node *s = node(p, N_STR, t->line);
    s->as.str = pin_string(p, buf, o);
    return s;
}

static Node *function_rest(Parser *p, NodeKind kind, ObjString *name, int line, int is_init);

static Node *primary(Parser *p)
{
    Token t = p->cur;
    int line = t.line;

    if (match(p, T_NUMBER)) {
        char buf[64];
        int n = t.len < 63 ? t.len : 63;
        memcpy(buf, t.start, (size_t)n);
        buf[n] = 0;
        Node *num = node(p, N_NUM, line);
        num->as.num = (n > 2 && buf[0] == '0' && (buf[1] == 'x' || buf[1] == 'X'))
                          ? (double)strtoull(buf + 2, NULL, 16)
                          : strtod(buf, NULL);
        return num;
    }
    if (match(p, T_STRING)) return string_literal(p, &t);
    if (match(p, T_TRUE)) { Node *b = node(p, N_BOOL, line); b->as.boolean = 1; return b; }
    if (match(p, T_FALSE)) { Node *b = node(p, N_BOOL, line); b->as.boolean = 0; return b; }
    if (match(p, T_NIL)) return node(p, N_NIL, line);
    if (match(p, T_THIS)) {
        if (!p->class_depth) fail_at(p, &t, "'this' used outside of a class");
        Node *n = node(p, N_THIS, line);
        n->as.name = p->vm->s_this;
        return n;
    }
    if (match(p, T_SUPER)) {
        if (!p->class_depth) fail_at(p, &t, "'super' used outside of a class");
        if (!p->in_subclass) fail_at(p, &t, "'super' used in a class with no superclass");
        expect(p, T_DOT, "expected '.' after 'super'");
        expect(p, T_IDENT, "expected superclass method name");
        Node *n = node(p, N_SUPER, line);
        n->as.name = name_of(p, &p->prev);
        return n;
    }
    if (match(p, T_IDENT)) {
        Node *n = node(p, N_VAR, line);
        n->as.name = name_of(p, &t);
        return n;
    }
    if (match(p, T_LPAREN)) {
        Node *e = expression(p);
        expect(p, T_RPAREN, "expected ')'");
        return e;
    }
    if (match(p, T_LBRACK)) {
        NodeVec items = { 0 };
        if (!check(p, T_RBRACK)) {
            do {
                if (check(p, T_RBRACK)) break;
                nv_push(p, &items, expression(p));
            } while (match(p, T_COMMA));
        }
        expect(p, T_RBRACK, "expected ']' after list items");
        Node *l = node(p, N_LIST, line);
        l->as.list = nv_list(&items);
        return l;
    }
    if (match(p, T_FN)) return function_rest(p, N_FUNC, pin_string(p, "<lambda>", 8), line, 0);

    fail_at(p, &t, "expected an expression");
    return NULL;
}

static Node *call(Parser *p)
{
    Node *e = primary(p);
    for (;;) {
        int line = p->cur.line;
        if (match(p, T_LPAREN)) {
            NodeVec args = { 0 };
            if (!check(p, T_RPAREN)) {
                do {
                    if (args.n >= 255) fail_at(p, &p->cur, "too many arguments");
                    nv_push(p, &args, expression(p));
                } while (match(p, T_COMMA));
            }
            expect(p, T_RPAREN, "expected ')' after arguments");
            Node *c = node(p, N_CALL, line);
            c->as.call.callee = e;
            c->as.call.args = nv_list(&args);
            e = c;
        } else if (match(p, T_DOT)) {
            expect(p, T_IDENT, "expected property name after '.'");
            Node *g = node(p, N_GET, line);
            g->as.prop.obj = e;
            g->as.prop.name = name_of(p, &p->prev);
            e = g;
        } else if (match(p, T_LBRACK)) {
            Node *ix = node(p, N_INDEX, line);
            ix->as.idx.obj = e;
            ix->as.idx.index = expression(p);
            expect(p, T_RBRACK, "expected ']' after index");
            e = ix;
        } else {
            return e;
        }
    }
}

static Node *unary(Parser *p)
{
    if (check(p, T_BANG) || check(p, T_MINUS)) {
        advance(p);
        Node *u = node(p, N_UNARY, p->prev.line);
        u->as.un.op = p->prev.type;
        u->as.un.e = unary(p);
        return u;
    }
    return call(p);
}

static Node *binary_node(Parser *p, NodeKind k, TokType op, int line, Node *l, Node *r)
{
    Node *b = node(p, k, line);
    b->as.bin.op = op;
    b->as.bin.l = l;
    b->as.bin.r = r;
    return b;
}

static Node *factor(Parser *p)
{
    Node *e = unary(p);
    while (check(p, T_STAR) || check(p, T_SLASH) || check(p, T_PERCENT)) {
        advance(p);
        Token op = p->prev;
        e = binary_node(p, N_BINARY, op.type, op.line, e, unary(p));
    }
    return e;
}

static Node *term(Parser *p)
{
    Node *e = factor(p);
    while (check(p, T_PLUS) || check(p, T_MINUS)) {
        advance(p);
        Token op = p->prev;
        e = binary_node(p, N_BINARY, op.type, op.line, e, factor(p));
    }
    return e;
}

static Node *comparison(Parser *p)
{
    Node *e = term(p);
    while (check(p, T_LT) || check(p, T_LE) || check(p, T_GT) || check(p, T_GE)) {
        advance(p);
        Token op = p->prev;
        e = binary_node(p, N_BINARY, op.type, op.line, e, term(p));
    }
    return e;
}

static Node *equality(Parser *p)
{
    Node *e = comparison(p);
    while (check(p, T_EQ_EQ) || check(p, T_BANG_EQ)) {
        advance(p);
        Token op = p->prev;
        e = binary_node(p, N_BINARY, op.type, op.line, e, comparison(p));
    }
    return e;
}

static Node *and_expr(Parser *p)
{
    Node *e = equality(p);
    while (match(p, T_AND)) e = binary_node(p, N_LOGICAL, T_AND, p->prev.line, e, equality(p));
    return e;
}

static Node *or_expr(Parser *p)
{
    Node *e = and_expr(p);
    while (match(p, T_OR)) e = binary_node(p, N_LOGICAL, T_OR, p->prev.line, e, and_expr(p));
    return e;
}

static TokType compound_base(TokType t)
{
    switch (t) {
    case T_PLUS_EQ: return T_PLUS;
    case T_MINUS_EQ: return T_MINUS;
    case T_STAR_EQ: return T_STAR;
    case T_SLASH_EQ: return T_SLASH;
    default: return T_EQ;
    }
}

static Node *assignment(Parser *p)
{
    Node *e = or_expr(p);
    if (check(p, T_EQ) || check(p, T_PLUS_EQ) || check(p, T_MINUS_EQ) || check(p, T_STAR_EQ) ||
        check(p, T_SLASH_EQ)) {
        advance(p);
        Token eq = p->prev;
        TokType op = compound_base(eq.type);
        Node *value = assignment(p);
        if (e->kind == N_VAR) {
            Node *a = node(p, N_ASSIGN, eq.line);
            a->as.assign.name = e->as.name;
            a->as.assign.value = value;
            a->as.assign.op = op;
            return a;
        }
        if (e->kind == N_GET) {
            e->kind = N_SET;
            e->as.prop.value = value;
            e->as.prop.op = op;
            return e;
        }
        if (e->kind == N_INDEX) {
            e->kind = N_INDEX_SET;
            e->as.idx.value = value;
            e->as.idx.op = op;
            return e;
        }
        fail_at(p, &eq, "invalid assignment target");
    }
    return e;
}

static Node *expression(Parser *p) { return assignment(p); }

static Node *block(Parser *p)
{
    int line = p->prev.line;
    NodeVec v = { 0 };
    int scoped = 0;
    while (!check(p, T_RBRACE) && !check(p, T_EOF)) {
        Node *s = declaration(p);
        if (s->kind == N_LET || s->kind == N_FNDECL || s->kind == N_CLASS) scoped = 1;
        nv_push(p, &v, s);
    }
    expect(p, T_RBRACE, "expected '}' to close block");
    Node *b = node(p, N_BLOCK, line);
    b->as.block.stmts = nv_list(&v);
    b->as.block.scoped = scoped;
    return b;
}

static Node *loop_body(Parser *p, const char *what)
{
    expect(p, T_LBRACE, what);
    p->loop_depth++;
    Node *b = block(p);
    p->loop_depth--;
    return b;
}

static Node *function_rest(Parser *p, NodeKind kind, ObjString *name, int line, int is_init)
{
    expect(p, T_LPAREN, "expected '(' to start parameter list");
    ObjString *tmp[255];
    int n = 0;
    if (!check(p, T_RPAREN)) {
        do {
            if (n >= 255) fail_at(p, &p->cur, "too many parameters");
            expect(p, T_IDENT, "expected parameter name");
            ObjString *pn = name_of(p, &p->prev);
            for (int i = 0; i < n; i++)
                if (tmp[i] == pn) fail_at(p, &p->prev, "duplicate parameter name");
            tmp[n++] = pn;
        } while (match(p, T_COMMA));
    }
    expect(p, T_RPAREN, "expected ')' after parameters");
    expect(p, T_LBRACE, "expected '{' before function body");

    int saved_loop = p->loop_depth, saved_init = p->in_init;
    p->loop_depth = 0;
    p->in_init = is_init;
    p->fn_depth++;
    Node *body = block(p);
    p->fn_depth--;
    p->loop_depth = saved_loop;
    p->in_init = saved_init;

    Node *f = node(p, kind, line);
    f->as.fn.name = name;
    f->as.fn.nparams = n;
    f->as.fn.params = n ? arena_alloc(p->vm, sizeof(ObjString *) * (size_t)n) : NULL;
    if (n) memcpy(f->as.fn.params, tmp, sizeof(ObjString *) * (size_t)n);
    f->as.fn.body = body->as.block.stmts;
    return f;
}

static Node *let_decl(Parser *p)
{
    int line = p->prev.line;
    expect(p, T_IDENT, "expected variable name after 'let'");
    Node *d = node(p, N_LET, line);
    d->as.assign.name = name_of(p, &p->prev);
    if (match(p, T_EQ)) d->as.assign.value = expression(p);
    expect(p, T_SEMI, "expected ';' after variable declaration");
    return d;
}

static Node *class_decl(Parser *p)
{
    int line = p->prev.line;
    expect(p, T_IDENT, "expected class name");
    Token name_tok = p->prev;
    Node *c = node(p, N_CLASS, line);
    c->as.cls.name = name_of(p, &name_tok);
    if (match(p, T_LT)) {
        expect(p, T_IDENT, "expected superclass name after '<'");
        c->as.cls.super = name_of(p, &p->prev);
        if (c->as.cls.super == c->as.cls.name) fail_at(p, &p->prev, "a class cannot inherit from itself");
    }
    expect(p, T_LBRACE, "expected '{' before class body");

    int saved_sub = p->in_subclass;
    p->in_subclass = c->as.cls.super != NULL;
    p->class_depth++;
    NodeVec methods = { 0 };
    while (!check(p, T_RBRACE) && !check(p, T_EOF)) {
        match(p, T_FN);
        expect(p, T_IDENT, "expected method name");
        Token mt = p->prev;
        ObjString *mn = name_of(p, &mt);
        nv_push(p, &methods, function_rest(p, N_FUNC, mn, mt.line, mn == p->vm->s_init));
    }
    p->class_depth--;
    p->in_subclass = saved_sub;
    expect(p, T_RBRACE, "expected '}' after class body");
    c->as.cls.methods = nv_list(&methods);
    return c;
}

static Node *if_rest(Parser *p)
{
    Node *n = node(p, N_IF, p->prev.line);
    n->as.ifs.cond = expression(p);
    expect(p, T_LBRACE, "expected '{' after if condition");
    n->as.ifs.then = block(p);
    if (match(p, T_ELSE)) {
        if (match(p, T_IF)) {
            n->as.ifs.els = if_rest(p);
        } else {
            expect(p, T_LBRACE, "expected '{' after else");
            n->as.ifs.els = block(p);
        }
    }
    return n;
}

static Node *expr_stmt(Parser *p)
{
    Node *s = node(p, N_EXPR, p->cur.line);
    s->as.expr.e = expression(p);
    expect(p, T_SEMI, "expected ';' after expression");
    return s;
}

static Node *for_stmt(Parser *p)
{
    int line = p->prev.line;
    if (check(p, T_IDENT) && peek_next(p).type == T_IN) {
        advance(p);
        Node *f = node(p, N_FORIN, line);
        f->as.forin.name = name_of(p, &p->prev);
        advance(p);
        f->as.forin.iter = expression(p);
        f->as.forin.body = loop_body(p, "expected '{' after for-in header");
        return f;
    }
    Node *f = node(p, N_FOR, line);
    if (match(p, T_SEMI)) {
    } else if (match(p, T_LET)) {
        f->as.fr.init = let_decl(p);
    } else {
        f->as.fr.init = expr_stmt(p);
    }
    if (!check(p, T_SEMI)) f->as.fr.cond = expression(p);
    expect(p, T_SEMI, "expected ';' after loop condition");
    if (!check(p, T_LBRACE)) f->as.fr.step = expression(p);
    f->as.fr.body = loop_body(p, "expected '{' after for header");
    return f;
}

static Node *statement(Parser *p)
{
    int line = p->cur.line;
    if (match(p, T_IF)) return if_rest(p);
    if (match(p, T_WHILE)) {
        Node *w = node(p, N_WHILE, line);
        w->as.wh.cond = expression(p);
        w->as.wh.body = loop_body(p, "expected '{' after while condition");
        return w;
    }
    if (match(p, T_FOR)) return for_stmt(p);
    if (match(p, T_RETURN)) {
        Token kw = p->prev;
        if (!p->fn_depth) fail_at(p, &kw, "'return' outside of a function");
        Node *r = node(p, N_RETURN, line);
        if (!check(p, T_SEMI)) {
            if (p->in_init) fail_at(p, &kw, "init() cannot return a value");
            r->as.expr.e = expression(p);
        }
        expect(p, T_SEMI, "expected ';' after return");
        return r;
    }
    if (match(p, T_BREAK) || match(p, T_CONTINUE)) {
        Token kw = p->prev;
        if (!p->loop_depth) fail_at(p, &kw, "loop control used outside of a loop");
        expect(p, T_SEMI, "expected ';'");
        return node(p, kw.type == T_BREAK ? N_BREAK : N_CONTINUE, line);
    }
    if (match(p, T_LBRACE)) return block(p);
    return expr_stmt(p);
}

static Node *declaration(Parser *p)
{
    if (match(p, T_LET)) return let_decl(p);
    if (check(p, T_FN) && peek_next(p).type == T_IDENT) {
        advance(p);
        advance(p);
        Token nt = p->prev;
        return function_rest(p, N_FNDECL, name_of(p, &nt), nt.line, 0);
    }
    if (match(p, T_CLASS)) return class_decl(p);
    return statement(p);
}

Node *rook_parse(RookVM *vm, const char *src, const char *chunk, char *err, size_t errlen)
{
    Parser p;
    memset(&p, 0, sizeof p);
    p.vm = vm;
    p.err = err;
    p.errlen = errlen;
    p.chunk = chunk;
    lexer_init(&p.lx, src);
    if (setjmp(p.jb)) return NULL;

    advance(&p);
    NodeVec v = { 0 };
    while (!check(&p, T_EOF)) nv_push(&p, &v, declaration(&p));
    Node *prog = node(&p, N_BLOCK, 1);
    prog->as.block.stmts = nv_list(&v);
    return prog;
}
