#ifndef ROOK_INTERNAL_H
#define ROOK_INTERNAL_H

#include "rook.h"
#include <setjmp.h>
#include <stdint.h>
#include <stddef.h>

typedef RookValue Value;
typedef struct RookObj Obj;

typedef enum {
    T_LPAREN, T_RPAREN, T_LBRACE, T_RBRACE, T_LBRACK, T_RBRACK,
    T_COMMA, T_DOT, T_SEMI,
    T_PLUS, T_MINUS, T_STAR, T_SLASH, T_PERCENT,
    T_PLUS_EQ, T_MINUS_EQ, T_STAR_EQ, T_SLASH_EQ,
    T_BANG, T_BANG_EQ, T_EQ, T_EQ_EQ, T_LT, T_LE, T_GT, T_GE,
    T_AND, T_OR,
    T_IDENT, T_STRING, T_NUMBER,
    T_LET, T_FN, T_CLASS, T_IF, T_ELSE, T_WHILE, T_FOR, T_IN, T_RETURN,
    T_TRUE, T_FALSE, T_NIL, T_THIS, T_SUPER, T_BREAK, T_CONTINUE,
    T_EOF, T_ERROR
} TokType;

typedef struct {
    TokType type;
    const char *start;
    int len;
    int line;
} Token;

typedef struct {
    const char *cur;
    const char *start;
    int line;
} Lexer;

void lexer_init(Lexer *lx, const char *src);
Token lexer_next(Lexer *lx);

typedef enum { O_STRING, O_LIST, O_FUNC, O_NATIVE, O_CLASS, O_INSTANCE, O_BOUND, O_ENV } ObjType;

struct RookObj {
    ObjType type;
    uint8_t marked;
    uint8_t pinned;
    struct RookObj *next;
};

typedef struct ObjString {
    Obj obj;
    uint32_t hash;
    int len;
    char chars[];
} ObjString;

typedef struct { ObjString *key; Value value; } Entry;
typedef struct { int count; int cap; Entry *entries; } Table;

typedef struct ObjList { Obj obj; int count; int cap; Value *items; } ObjList;
typedef struct ObjEnv { Obj obj; Table vars; struct ObjEnv *parent; } ObjEnv;

struct Node;
typedef struct ObjFunc {
    Obj obj;
    struct Node *decl;
    ObjEnv *closure;
    ObjString *name;
    int is_init;
} ObjFunc;

typedef struct ObjNative { Obj obj; ObjString *name; RookNative fn; int arity; } ObjNative;
typedef struct ObjClass { Obj obj; ObjString *name; struct ObjClass *super; Table methods; } ObjClass;
typedef struct ObjInstance { Obj obj; ObjClass *cls; Table fields; } ObjInstance;
typedef struct ObjBound { Obj obj; Value recv; ObjFunc *method; } ObjBound;

#define IS_NIL(v)      ((v).type == ROOK_NIL)
#define IS_BOOL(v)     ((v).type == ROOK_BOOL)
#define IS_NUM(v)      ((v).type == ROOK_NUM)
#define IS_OBJ(v)      ((v).type == ROOK_OBJ)
#define OBJ_TYPE(v)    ((v).as.obj->type)
#define IS_A(v, t)     (IS_OBJ(v) && OBJ_TYPE(v) == (t))
#define IS_STRING(v)   IS_A(v, O_STRING)
#define IS_LIST(v)     IS_A(v, O_LIST)
#define IS_CLASS(v)    IS_A(v, O_CLASS)
#define IS_INSTANCE(v) IS_A(v, O_INSTANCE)

#define AS_STRING(v)   ((ObjString *)(v).as.obj)
#define AS_LIST(v)     ((ObjList *)(v).as.obj)
#define AS_FUNC(v)     ((ObjFunc *)(v).as.obj)
#define AS_NATIVE(v)   ((ObjNative *)(v).as.obj)
#define AS_CLASS(v)    ((ObjClass *)(v).as.obj)
#define AS_INSTANCE(v) ((ObjInstance *)(v).as.obj)
#define AS_BOUND(v)    ((ObjBound *)(v).as.obj)

static inline Value obj_val(void *o) { Value v; v.type = ROOK_OBJ; v.as.obj = (Obj *)o; return v; }

typedef enum {
    N_NUM, N_STR, N_BOOL, N_NIL, N_VAR, N_THIS, N_ASSIGN, N_BINARY, N_LOGICAL,
    N_UNARY, N_CALL, N_GET, N_SET, N_INDEX, N_INDEX_SET, N_LIST, N_SUPER, N_FUNC,
    N_EXPR, N_LET, N_BLOCK, N_IF, N_WHILE, N_FOR, N_FORIN, N_RETURN, N_BREAK,
    N_CONTINUE, N_FNDECL, N_CLASS
} NodeKind;

typedef struct Node Node;
typedef struct { Node **items; int count; } NodeList;

struct Node {
    NodeKind kind;
    int line;
    union {
        double num;
        ObjString *str;
        int boolean;
        ObjString *name;
        struct { ObjString *name; Node *value; TokType op; } assign;
        struct { TokType op; Node *l, *r; } bin;
        struct { TokType op; Node *e; } un;
        struct { Node *callee; NodeList args; } call;
        struct { Node *obj; ObjString *name; Node *value; TokType op; } prop;
        struct { Node *obj; Node *index; Node *value; TokType op; } idx;
        NodeList list;
        struct { NodeList stmts; int scoped; } block;
        struct { ObjString *name; ObjString **params; int nparams; NodeList body; } fn;
        struct { Node *e; } expr;
        struct { Node *cond, *then, *els; } ifs;
        struct { Node *cond, *body; } wh;
        struct { Node *init, *cond, *step, *body; } fr;
        struct { ObjString *name; Node *iter, *body; } forin;
        struct { ObjString *name; ObjString *super; NodeList methods; } cls;
    } as;
};

Node *rook_parse(RookVM *vm, const char *src, const char *chunk, char *err, size_t errlen);

#define STACK_MAX 8192
#define FRAMES_MAX 2000

typedef struct {
    ObjEnv *env;
    ObjString *fn;
    int line;
} Frame;

struct Arena;

struct RookVM {
    Obj *objects;
    size_t bytes;
    size_t next_gc;
    int gc_pending;
    int gc_stress;
    size_t collections;
    double last_pause_ms, max_pause_ms;

    Table strings;
    ObjEnv *globals;
    ObjEnv *env;

    Value stack[STACK_MAX];
    int sp;
    Frame frames[FRAMES_MAX];
    int depth;

    Obj **pinned;
    int npinned, cappinned;
    Obj **gray;
    int ngray, capgray;

    Value ret;
    struct Arena *arenas;

    jmp_buf *err;
    char errmsg[1024];
    int cur_line;
    const char *chunk;

    RookWriter write;
    void *write_ud;

    ObjString *s_init, *s_this, *s_super;
};

void *arena_alloc(RookVM *vm, size_t n);
ObjString *rook_intern(RookVM *vm, const char *chars, int len);
void vm_pin(RookVM *vm, Obj *o);

#endif
