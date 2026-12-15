#include "internal.h"

#include <math.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#if defined(ROOK_NO_OS)
double rook_platform_ms(void);
static double now_ms(void) { return rook_platform_ms(); }
#elif defined(_WIN32)
#include <windows.h>
static double now_ms(void)
{
    LARGE_INTEGER f, c;
    QueryPerformanceFrequency(&f);
    QueryPerformanceCounter(&c);
    return (double)c.QuadPart * 1000.0 / (double)f.QuadPart;
}
#else
#include <time.h>
static double now_ms(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return ts.tv_sec * 1000.0 + ts.tv_nsec / 1e6;
}
#endif

typedef struct Arena {
    struct Arena *next;
    size_t used, cap;
    char data[];
} Arena;

static void oom(void)
{
    fputs("rook: out of memory\n", stderr);
    abort();
}

void *arena_alloc(RookVM *vm, size_t n)
{
    n = (n + 15) & ~(size_t)15;
    Arena *a = vm->arenas;
    if (!a || a->used + n > a->cap) {
        size_t cap = n > 65536 ? n : 65536;
        a = malloc(sizeof(Arena) + cap + 16);
        if (!a) oom();
        a->next = vm->arenas;
        a->used = 0;
        a->cap = cap;
        vm->arenas = a;
    }
    uintptr_t base = (uintptr_t)(a->data + a->used);
    uintptr_t aligned = (base + 15) & ~(uintptr_t)15;
    a->used += (size_t)(aligned - base) + n;
    return (void *)aligned;
}

static Obj *alloc_obj(RookVM *vm, size_t size, ObjType type)
{
    vm->bytes += size;
    if (vm->bytes > vm->next_gc || vm->gc_stress) vm->gc_pending = 1;
    Obj *o = malloc(size);
    if (!o) oom();
    o->type = type;
    o->marked = 0;
    o->pinned = 0;
    o->next = vm->objects;
    vm->objects = o;
    return o;
}

void vm_pin(RookVM *vm, Obj *o)
{
    if (o->pinned) return;
    o->pinned = 1;
    if (vm->npinned == vm->cappinned) {
        vm->cappinned = vm->cappinned ? vm->cappinned * 2 : 64;
        vm->pinned = realloc(vm->pinned, sizeof(Obj *) * (size_t)vm->cappinned);
        if (!vm->pinned) oom();
    }
    vm->pinned[vm->npinned++] = o;
}

void rook_raise(RookVM *vm, const char *fmt, ...)
{
    size_t cap = sizeof vm->errmsg;
    int n = snprintf(vm->errmsg, cap, "%s:%d: ", vm->chunk ? vm->chunk : "<host>", vm->cur_line);
    if (n < 0) n = 0;
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(vm->errmsg + n, cap - (size_t)n, fmt, ap);
    va_end(ap);

    size_t len = strlen(vm->errmsg);
    for (int i = vm->depth - 1, shown = 0; i >= 0 && len < cap - 64; i--, shown++) {
        if (shown == 8) {
            snprintf(vm->errmsg + len, cap - len, "\n  ... %d more", i + 1);
            break;
        }
        const Frame *f = &vm->frames[i];
        len += (size_t)snprintf(vm->errmsg + len, cap - len, "\n  in %s() called from line %d",
                                f->fn ? f->fn->chars : "?", f->line);
    }

    if (vm->err) longjmp(*vm->err, 1);
    fprintf(stderr, "%s\n", vm->errmsg);
    abort();
}

const char *rook_error(const RookVM *vm) { return vm->errmsg; }

static uint32_t hash_bytes(const char *s, int n)
{
    uint32_t h = 2166136261u;
    for (int i = 0; i < n; i++) {
        h ^= (uint8_t)s[i];
        h *= 16777619u;
    }
    return h;
}

#define TABLE_LOAD 0.75

static Entry *find_entry(Entry *entries, int cap, const ObjString *key)
{
    uint32_t i = key->hash & (uint32_t)(cap - 1);
    Entry *tomb = NULL;
    for (;;) {
        Entry *e = &entries[i];
        if (!e->key) {
            if (IS_NIL(e->value)) return tomb ? tomb : e;
            if (!tomb) tomb = e;
        } else if (e->key == key) {
            return e;
        }
        i = (i + 1) & (uint32_t)(cap - 1);
    }
}

static void table_resize(RookVM *vm, Table *t, int cap)
{
    Entry *entries = calloc((size_t)cap, sizeof(Entry));
    if (!entries) oom();
    vm->bytes += sizeof(Entry) * (size_t)cap;
    t->count = 0;
    for (int i = 0; i < t->cap; i++) {
        Entry *src = &t->entries[i];
        if (!src->key) continue;
        Entry *dst = find_entry(entries, cap, src->key);
        *dst = *src;
        t->count++;
    }
    vm->bytes -= sizeof(Entry) * (size_t)t->cap;
    free(t->entries);
    t->entries = entries;
    t->cap = cap;
}

static int table_get(const Table *t, const ObjString *key, Value *out)
{
    if (!t->count) return 0;
    Entry *e = find_entry(t->entries, t->cap, key);
    if (!e->key) return 0;
    *out = e->value;
    return 1;
}

static void table_set(RookVM *vm, Table *t, ObjString *key, Value v)
{
    if (t->count + 1 > t->cap * TABLE_LOAD) table_resize(vm, t, t->cap < 8 ? 8 : t->cap * 2);
    Entry *e = find_entry(t->entries, t->cap, key);
    if (!e->key && IS_NIL(e->value)) t->count++;
    e->key = key;
    e->value = v;
}

static void table_delete(Table *t, const ObjString *key)
{
    if (!t->count) return;
    Entry *e = find_entry(t->entries, t->cap, key);
    if (!e->key) return;
    e->key = NULL;
    e->value = rook_bool(1);
}

static void table_free(RookVM *vm, Table *t)
{
    vm->bytes -= sizeof(Entry) * (size_t)t->cap;
    free(t->entries);
    t->entries = NULL;
    t->cap = t->count = 0;
}

static ObjString *find_interned(const Table *t, const char *s, int n, uint32_t h)
{
    if (!t->count) return NULL;
    uint32_t i = h & (uint32_t)(t->cap - 1);
    for (;;) {
        Entry *e = &t->entries[i];
        if (!e->key) {
            if (IS_NIL(e->value)) return NULL;
        } else if (e->key->hash == h && e->key->len == n && memcmp(e->key->chars, s, (size_t)n) == 0) {
            return e->key;
        }
        i = (i + 1) & (uint32_t)(t->cap - 1);
    }
}

ObjString *rook_intern(RookVM *vm, const char *s, int n)
{
    uint32_t h = hash_bytes(s, n);
    ObjString *found = find_interned(&vm->strings, s, n, h);
    if (found) return found;
    ObjString *str = (ObjString *)alloc_obj(vm, sizeof(ObjString) + (size_t)n + 1, O_STRING);
    str->hash = h;
    str->len = n;
    memcpy(str->chars, s, (size_t)n);
    str->chars[n] = 0;
    table_set(vm, &vm->strings, str, rook_nil());
    return str;
}

RookValue rook_string(RookVM *vm, const char *chars, size_t len) { return obj_val(rook_intern(vm, chars, (int)len)); }

const char *rook_cstring(RookValue v) { return IS_STRING(v) ? AS_STRING(v)->chars : NULL; }

static ObjList *new_list(RookVM *vm)
{
    ObjList *l = (ObjList *)alloc_obj(vm, sizeof(ObjList), O_LIST);
    l->count = l->cap = 0;
    l->items = NULL;
    return l;
}

static void list_push(RookVM *vm, ObjList *l, Value v)
{
    if (l->count == l->cap) {
        int cap = l->cap < 8 ? 8 : l->cap * 2;
        Value *items = realloc(l->items, sizeof(Value) * (size_t)cap);
        if (!items) oom();
        vm->bytes += sizeof(Value) * (size_t)(cap - l->cap);
        l->items = items;
        l->cap = cap;
    }
    l->items[l->count++] = v;
}

static ObjEnv *new_env(RookVM *vm, ObjEnv *parent)
{
    ObjEnv *e = (ObjEnv *)alloc_obj(vm, sizeof(ObjEnv), O_ENV);
    e->vars.count = e->vars.cap = 0;
    e->vars.entries = NULL;
    e->parent = parent;
    return e;
}

static ObjFunc *new_func(RookVM *vm, Node *decl, ObjEnv *closure)
{
    ObjFunc *f = (ObjFunc *)alloc_obj(vm, sizeof(ObjFunc), O_FUNC);
    f->decl = decl;
    f->closure = closure;
    f->name = decl->as.fn.name;
    f->is_init = 0;
    return f;
}

static ObjClass *new_class(RookVM *vm, ObjString *name)
{
    ObjClass *c = (ObjClass *)alloc_obj(vm, sizeof(ObjClass), O_CLASS);
    c->name = name;
    c->super = NULL;
    c->methods.count = c->methods.cap = 0;
    c->methods.entries = NULL;
    return c;
}

static ObjInstance *new_instance(RookVM *vm, ObjClass *cls)
{
    ObjInstance *i = (ObjInstance *)alloc_obj(vm, sizeof(ObjInstance), O_INSTANCE);
    i->cls = cls;
    i->fields.count = i->fields.cap = 0;
    i->fields.entries = NULL;
    return i;
}

static ObjBound *new_bound(RookVM *vm, Value recv, ObjFunc *m)
{
    ObjBound *b = (ObjBound *)alloc_obj(vm, sizeof(ObjBound), O_BOUND);
    b->recv = recv;
    b->method = m;
    return b;
}

static void mark_obj(RookVM *vm, Obj *o)
{
    if (!o || o->marked) return;
    o->marked = 1;
    if (vm->ngray == vm->capgray) {
        vm->capgray = vm->capgray < 64 ? 64 : vm->capgray * 2;
        vm->gray = realloc(vm->gray, sizeof(Obj *) * (size_t)vm->capgray);
        if (!vm->gray) oom();
    }
    vm->gray[vm->ngray++] = o;
}

static void mark_val(RookVM *vm, Value v)
{
    if (IS_OBJ(v)) mark_obj(vm, v.as.obj);
}

static void mark_table(RookVM *vm, const Table *t)
{
    for (int i = 0; i < t->cap; i++) {
        const Entry *e = &t->entries[i];
        if (!e->key) continue;
        mark_obj(vm, (Obj *)e->key);
        mark_val(vm, e->value);
    }
}

static void blacken(RookVM *vm, Obj *o)
{
    switch (o->type) {
    case O_STRING: break;
    case O_NATIVE: mark_obj(vm, (Obj *)((ObjNative *)o)->name); break;
    case O_LIST: {
        ObjList *l = (ObjList *)o;
        for (int i = 0; i < l->count; i++) mark_val(vm, l->items[i]);
        break;
    }
    case O_ENV: {
        ObjEnv *e = (ObjEnv *)o;
        mark_table(vm, &e->vars);
        mark_obj(vm, (Obj *)e->parent);
        break;
    }
    case O_FUNC: {
        ObjFunc *f = (ObjFunc *)o;
        mark_obj(vm, (Obj *)f->closure);
        mark_obj(vm, (Obj *)f->name);
        break;
    }
    case O_CLASS: {
        ObjClass *c = (ObjClass *)o;
        mark_obj(vm, (Obj *)c->name);
        mark_obj(vm, (Obj *)c->super);
        mark_table(vm, &c->methods);
        break;
    }
    case O_INSTANCE: {
        ObjInstance *i = (ObjInstance *)o;
        mark_obj(vm, (Obj *)i->cls);
        mark_table(vm, &i->fields);
        break;
    }
    case O_BOUND: {
        ObjBound *b = (ObjBound *)o;
        mark_val(vm, b->recv);
        mark_obj(vm, (Obj *)b->method);
        break;
    }
    }
}

static void free_obj(RookVM *vm, Obj *o)
{
    size_t size = 0;
    switch (o->type) {
    case O_STRING: size = sizeof(ObjString) + (size_t)((ObjString *)o)->len + 1; break;
    case O_NATIVE: size = sizeof(ObjNative); break;
    case O_LIST: {
        ObjList *l = (ObjList *)o;
        vm->bytes -= sizeof(Value) * (size_t)l->cap;
        free(l->items);
        size = sizeof(ObjList);
        break;
    }
    case O_ENV: table_free(vm, &((ObjEnv *)o)->vars); size = sizeof(ObjEnv); break;
    case O_FUNC: size = sizeof(ObjFunc); break;
    case O_CLASS: table_free(vm, &((ObjClass *)o)->methods); size = sizeof(ObjClass); break;
    case O_INSTANCE: table_free(vm, &((ObjInstance *)o)->fields); size = sizeof(ObjInstance); break;
    case O_BOUND: size = sizeof(ObjBound); break;
    }
    vm->bytes -= size;
    free(o);
}

static void collect(RookVM *vm)
{
    double t0 = now_ms();
    vm->gc_pending = 0;

    mark_obj(vm, (Obj *)vm->globals);
    mark_obj(vm, (Obj *)vm->env);
    for (int i = 0; i < vm->sp; i++) mark_val(vm, vm->stack[i]);
    for (int i = 0; i < vm->depth; i++) {
        mark_obj(vm, (Obj *)vm->frames[i].env);
        mark_obj(vm, (Obj *)vm->frames[i].fn);
    }
    for (int i = 0; i < vm->npinned; i++) mark_obj(vm, vm->pinned[i]);
    mark_val(vm, vm->ret);

    while (vm->ngray) blacken(vm, vm->gray[--vm->ngray]);

    for (int i = 0; i < vm->strings.cap; i++) {
        Entry *e = &vm->strings.entries[i];
        if (e->key && !e->key->obj.marked) table_delete(&vm->strings, e->key);
    }

    Obj **link = &vm->objects;
    while (*link) {
        Obj *o = *link;
        if (o->marked) {
            o->marked = 0;
            link = &o->next;
        } else {
            *link = o->next;
            free_obj(vm, o);
        }
    }

    size_t next = vm->bytes * 2;
    vm->next_gc = next < (1u << 20) ? (1u << 20) : next;
    vm->collections++;
    vm->last_pause_ms = now_ms() - t0;
    if (vm->last_pause_ms > vm->max_pause_ms) vm->max_pause_ms = vm->last_pause_ms;
}

static inline void safepoint(RookVM *vm)
{
    if (vm->gc_pending) collect(vm);
}

RookGCStats rook_gc_stats(const RookVM *vm)
{
    RookGCStats s;
    s.bytes_live = vm->bytes;
    s.collections = vm->collections;
    s.last_pause_ms = vm->last_pause_ms;
    s.max_pause_ms = vm->max_pause_ms;
    return s;
}

static inline void push(RookVM *vm, Value v)
{
    if (vm->sp >= STACK_MAX) rook_raise(vm, "value stack overflow");
    vm->stack[vm->sp++] = v;
}

static inline Value pop(RookVM *vm) { return vm->stack[--vm->sp]; }

static inline int truthy(Value v) { return !(IS_NIL(v) || (IS_BOOL(v) && !v.as.boolean)); }

static int values_equal(Value a, Value b)
{
    if (a.type != b.type) return 0;
    switch (a.type) {
    case ROOK_NIL: return 1;
    case ROOK_BOOL: return a.as.boolean == b.as.boolean;
    case ROOK_NUM: return a.as.number == b.as.number;
    case ROOK_OBJ: return a.as.obj == b.as.obj;
    }
    return 0;
}

const char *rook_typename(RookValue v)
{
    switch (v.type) {
    case ROOK_NIL: return "nil";
    case ROOK_BOOL: return "bool";
    case ROOK_NUM: return "number";
    case ROOK_OBJ:
        switch (OBJ_TYPE(v)) {
        case O_STRING: return "string";
        case O_LIST: return "list";
        case O_FUNC: case O_NATIVE: case O_BOUND: return "function";
        case O_CLASS: return "class";
        case O_INSTANCE: return "instance";
        case O_ENV: return "env";
        }
    }
    return "?";
}

typedef struct { char *s; size_t n, cap; } Buf;

static void buf_add(Buf *b, const char *s, size_t n)
{
    if (b->n + n + 1 > b->cap) {
        size_t cap = b->cap ? b->cap : 64;
        while (cap < b->n + n + 1) cap *= 2;
        b->s = realloc(b->s, cap);
        if (!b->s) oom();
        b->cap = cap;
    }
    memcpy(b->s + b->n, s, n);
    b->n += n;
    b->s[b->n] = 0;
}

static void buf_str(Buf *b, const char *s) { buf_add(b, s, strlen(s)); }

static void format_number(char *out, size_t cap, double d)
{
    if (isnan(d)) snprintf(out, cap, "nan");
    else if (isinf(d)) snprintf(out, cap, d > 0 ? "inf" : "-inf");
    else if (d == floor(d) && fabs(d) < 1e15) snprintf(out, cap, "%lld", (long long)d);
    else snprintf(out, cap, "%.14g", d);
}

static void write_value(Buf *b, Value v, int quote, int depth)
{
    char tmp[64];
    switch (v.type) {
    case ROOK_NIL: buf_str(b, "nil"); return;
    case ROOK_BOOL: buf_str(b, v.as.boolean ? "true" : "false"); return;
    case ROOK_NUM: format_number(tmp, sizeof tmp, v.as.number); buf_str(b, tmp); return;
    case ROOK_OBJ: break;
    }
    switch (OBJ_TYPE(v)) {
    case O_STRING:
        if (quote) buf_add(b, "\"", 1);
        buf_add(b, AS_STRING(v)->chars, (size_t)AS_STRING(v)->len);
        if (quote) buf_add(b, "\"", 1);
        return;
    case O_LIST: {
        ObjList *l = AS_LIST(v);
        if (depth > 6) { buf_str(b, "[...]"); return; }
        buf_add(b, "[", 1);
        for (int i = 0; i < l->count; i++) {
            if (i) buf_add(b, ", ", 2);
            write_value(b, l->items[i], 1, depth + 1);
        }
        buf_add(b, "]", 1);
        return;
    }
    case O_FUNC: buf_str(b, "<fn "); buf_str(b, AS_FUNC(v)->name->chars); buf_str(b, ">"); return;
    case O_BOUND: buf_str(b, "<method "); buf_str(b, AS_BOUND(v)->method->name->chars); buf_str(b, ">"); return;
    case O_NATIVE: buf_str(b, "<native "); buf_str(b, AS_NATIVE(v)->name->chars); buf_str(b, ">"); return;
    case O_CLASS: buf_str(b, "<class "); buf_str(b, AS_CLASS(v)->name->chars); buf_str(b, ">"); return;
    case O_INSTANCE: buf_str(b, "<"); buf_str(b, AS_INSTANCE(v)->cls->name->chars); buf_str(b, " instance>"); return;
    case O_ENV: buf_str(b, "<env>"); return;
    }
}

static Value to_string(RookVM *vm, Value v)
{
    if (IS_STRING(v)) return v;
    Buf b = { 0 };
    write_value(&b, v, 0, 0);
    Value s = rook_string(vm, b.s, b.n);
    free(b.s);
    return s;
}

static Value concat(RookVM *vm, Value a, Value b)
{
    Buf buf = { 0 };
    write_value(&buf, a, 0, 0);
    write_value(&buf, b, 0, 0);
    Value s = rook_string(vm, buf.s ? buf.s : "", buf.n);
    free(buf.s);
    return s;
}

static const char *op_name(TokType op)
{
    switch (op) {
    case T_PLUS: return "+";
    case T_MINUS: return "-";
    case T_STAR: return "*";
    case T_SLASH: return "/";
    case T_PERCENT: return "%";
    case T_LT: return "<";
    case T_LE: return "<=";
    case T_GT: return ">";
    case T_GE: return ">=";
    default: return "?";
    }
}

static Value arith(RookVM *vm, TokType op, Value a, Value b)
{
    if (op == T_PLUS && (IS_STRING(a) || IS_STRING(b))) return concat(vm, a, b);
    if (op == T_PLUS && IS_LIST(a) && IS_LIST(b)) {
        ObjList *x = AS_LIST(a), *y = AS_LIST(b), *r = new_list(vm);
        for (int i = 0; i < x->count; i++) list_push(vm, r, x->items[i]);
        for (int i = 0; i < y->count; i++) list_push(vm, r, y->items[i]);
        return obj_val(r);
    }
    if (IS_STRING(a) && IS_STRING(b) && op >= T_LT && op <= T_GE) {
        int c = strcmp(AS_STRING(a)->chars, AS_STRING(b)->chars);
        switch (op) {
        case T_LT: return rook_bool(c < 0);
        case T_LE: return rook_bool(c <= 0);
        case T_GT: return rook_bool(c > 0);
        default: return rook_bool(c >= 0);
        }
    }
    if (!IS_NUM(a) || !IS_NUM(b))
        rook_raise(vm, "cannot apply '%s' to %s and %s", op_name(op), rook_typename(a), rook_typename(b));
    double x = a.as.number, y = b.as.number;
    switch (op) {
    case T_PLUS: return rook_num(x + y);
    case T_MINUS: return rook_num(x - y);
    case T_STAR: return rook_num(x * y);
    case T_SLASH:
        if (y == 0) rook_raise(vm, "division by zero");
        return rook_num(x / y);
    case T_PERCENT:
        if (y == 0) rook_raise(vm, "modulo by zero");
        return rook_num(fmod(x, y));
    case T_LT: return rook_bool(x < y);
    case T_LE: return rook_bool(x <= y);
    case T_GT: return rook_bool(x > y);
    case T_GE: return rook_bool(x >= y);
    default: break;
    }
    rook_raise(vm, "bad operator");
    return rook_nil();
}

static int env_get(ObjEnv *e, ObjString *name, Value *out)
{
    for (; e; e = e->parent)
        if (table_get(&e->vars, name, out)) return 1;
    return 0;
}

static int env_assign(ObjEnv *e, ObjString *name, Value v)
{
    for (; e; e = e->parent) {
        if (!e->vars.count) continue;
        Entry *en = find_entry(e->vars.entries, e->vars.cap, name);
        if (en->key) {
            en->value = v;
            return 1;
        }
    }
    return 0;
}

static long check_index(RookVM *vm, Value idx, int count, const char *what)
{
    if (!IS_NUM(idx) || idx.as.number != floor(idx.as.number))
        rook_raise(vm, "%s index must be an integer, got %s", what, rook_typename(idx));
    long i = (long)idx.as.number;
    if (i < 0) i += count;
    if (i < 0 || i >= count) rook_raise(vm, "%s index %ld out of range (length %d)", what, (long)idx.as.number, count);
    return i;
}

typedef enum { X_NORMAL, X_RETURN, X_BREAK, X_CONTINUE } Exec;

static Value eval(RookVM *vm, Node *n);
static Exec exec(RookVM *vm, Node *n);
static Value call_value(RookVM *vm, Value callee, int argc, Value *args);
static Value invoke_builtin_method(RookVM *vm, Value recv, ObjString *name, int argc, Value *args);

static Exec exec_list(RookVM *vm, NodeList *l)
{
    for (int i = 0; i < l->count; i++) {
        Exec r = exec(vm, l->items[i]);
        if (r != X_NORMAL) return r;
    }
    return X_NORMAL;
}

static Exec exec_block(RookVM *vm, Node *b)
{
    if (!b->as.block.scoped) return exec_list(vm, &b->as.block.stmts);
    ObjEnv *saved = vm->env;
    vm->env = new_env(vm, saved);
    Exec r = exec_list(vm, &b->as.block.stmts);
    vm->env = saved;
    return r;
}

static Value call_func(RookVM *vm, ObjFunc *f, Value self, int has_self, int argc, Value *args)
{
    Node *d = f->decl;
    int np = d->as.fn.nparams;
    if (argc != np)
        rook_raise(vm, "%s() takes %d argument%s, got %d", f->name->chars, np, np == 1 ? "" : "s", argc);
    if (vm->depth >= FRAMES_MAX) rook_raise(vm, "stack overflow (call depth over %d)", FRAMES_MAX);

    ObjEnv *env = new_env(vm, f->closure);
    Frame *fr = &vm->frames[vm->depth++];
    fr->env = vm->env;
    fr->fn = f->name;
    fr->line = vm->cur_line;
    vm->env = env;

    if (has_self) table_set(vm, &env->vars, vm->s_this, self);
    for (int i = 0; i < np; i++) table_set(vm, &env->vars, d->as.fn.params[i], args[i]);

    safepoint(vm);
    Exec r = exec_list(vm, &d->as.fn.body);
    Value ret = rook_nil();
    if (r == X_RETURN) {
        ret = vm->ret;
        vm->ret = rook_nil();
    }
    vm->depth--;
    vm->env = vm->frames[vm->depth].env;
    vm->cur_line = vm->frames[vm->depth].line;
    return f->is_init ? self : ret;
}

static Value call_value(RookVM *vm, Value callee, int argc, Value *args)
{
    if (IS_OBJ(callee)) {
        switch (OBJ_TYPE(callee)) {
        case O_FUNC: return call_func(vm, AS_FUNC(callee), rook_nil(), 0, argc, args);
        case O_BOUND: {
            ObjBound *b = AS_BOUND(callee);
            return call_func(vm, b->method, b->recv, 1, argc, args);
        }
        case O_NATIVE: {
            ObjNative *nf = AS_NATIVE(callee);
            if (nf->arity >= 0 && argc != nf->arity)
                rook_raise(vm, "%s() takes %d argument%s, got %d", nf->name->chars, nf->arity,
                           nf->arity == 1 ? "" : "s", argc);
            return nf->fn(vm, argc, args);
        }
        case O_CLASS: {
            ObjClass *c = AS_CLASS(callee);
            Value inst = obj_val(new_instance(vm, c));
            push(vm, inst);
            Value init;
            if (table_get(&c->methods, vm->s_init, &init)) {
                call_func(vm, AS_FUNC(init), inst, 1, argc, args);
            } else if (argc) {
                rook_raise(vm, "%s() takes no arguments (class has no init)", c->name->chars);
            }
            pop(vm);
            return inst;
        }
        default: break;
        }
    }
    rook_raise(vm, "cannot call a %s", rook_typename(callee));
    return rook_nil();
}

static Value invoke(RookVM *vm, Value recv, ObjString *name, int argc, Value *args)
{
    if (IS_INSTANCE(recv)) {
        ObjInstance *inst = AS_INSTANCE(recv);
        Value v;
        if (table_get(&inst->fields, name, &v)) return call_value(vm, v, argc, args);
        if (table_get(&inst->cls->methods, name, &v)) return call_func(vm, AS_FUNC(v), recv, 1, argc, args);
        rook_raise(vm, "%s has no method '%s'", inst->cls->name->chars, name->chars);
    }
    return invoke_builtin_method(vm, recv, name, argc, args);
}

static Value get_property(RookVM *vm, Value obj, ObjString *name)
{
    if (IS_INSTANCE(obj)) {
        ObjInstance *inst = AS_INSTANCE(obj);
        Value v;
        if (table_get(&inst->fields, name, &v)) return v;
        if (table_get(&inst->cls->methods, name, &v)) return obj_val(new_bound(vm, obj, AS_FUNC(v)));
        rook_raise(vm, "%s has no property '%s'", inst->cls->name->chars, name->chars);
    }
    if (IS_LIST(obj) || IS_STRING(obj))
        rook_raise(vm, "'%s' on a %s is a method; call it as .%s()", name->chars, rook_typename(obj), name->chars);
    rook_raise(vm, "a %s has no properties", rook_typename(obj));
    return rook_nil();
}

static Value eval(RookVM *vm, Node *n)
{
    switch (n->kind) {
    case N_NUM: return rook_num(n->as.num);
    case N_STR: return obj_val(n->as.str);
    case N_BOOL: return rook_bool(n->as.boolean);
    case N_NIL: return rook_nil();

    case N_VAR:
    case N_THIS: {
        Value v;
        if (!env_get(vm->env, n->as.name, &v)) {
            vm->cur_line = n->line;
            rook_raise(vm, "undefined variable '%s'", n->as.name->chars);
        }
        return v;
    }

    case N_ASSIGN: {
        Value v;
        if (n->as.assign.op != T_EQ) {
            Value cur;
            if (!env_get(vm->env, n->as.assign.name, &cur)) {
                vm->cur_line = n->line;
                rook_raise(vm, "undefined variable '%s'", n->as.assign.name->chars);
            }
            push(vm, cur);
            Value r = eval(vm, n->as.assign.value);
            cur = pop(vm);
            vm->cur_line = n->line;
            v = arith(vm, n->as.assign.op, cur, r);
        } else {
            v = eval(vm, n->as.assign.value);
        }
        if (!env_assign(vm->env, n->as.assign.name, v)) {
            vm->cur_line = n->line;
            rook_raise(vm, "assignment to undeclared variable '%s' (use let)", n->as.assign.name->chars);
        }
        return v;
    }

    case N_BINARY: {
        Value l = eval(vm, n->as.bin.l);
        push(vm, l);
        Value r = eval(vm, n->as.bin.r);
        l = pop(vm);
        vm->cur_line = n->line;
        if (n->as.bin.op == T_EQ_EQ) return rook_bool(values_equal(l, r));
        if (n->as.bin.op == T_BANG_EQ) return rook_bool(!values_equal(l, r));
        return arith(vm, n->as.bin.op, l, r);
    }

    case N_LOGICAL: {
        Value l = eval(vm, n->as.bin.l);
        if (n->as.bin.op == T_OR ? truthy(l) : !truthy(l)) return l;
        return eval(vm, n->as.bin.r);
    }

    case N_UNARY: {
        Value v = eval(vm, n->as.un.e);
        if (n->as.un.op == T_BANG) return rook_bool(!truthy(v));
        if (!IS_NUM(v)) {
            vm->cur_line = n->line;
            rook_raise(vm, "cannot negate a %s", rook_typename(v));
        }
        return rook_num(-v.as.number);
    }

    case N_LIST: {
        ObjList *l = new_list(vm);
        push(vm, obj_val(l));
        for (int i = 0; i < n->as.list.count; i++) {
            Value v = eval(vm, n->as.list.items[i]);
            list_push(vm, l, v);
        }
        return pop(vm);
    }

    case N_CALL: {
        Node *callee = n->as.call.callee;
        int argc = n->as.call.args.count;
        int base = vm->sp;
        Value r;
        if (callee->kind == N_GET) {
            Value recv = eval(vm, callee->as.prop.obj);
            push(vm, recv);
            for (int i = 0; i < argc; i++) {
                Value a = eval(vm, n->as.call.args.items[i]);
                push(vm, a);
            }
            vm->cur_line = n->line;
            r = invoke(vm, vm->stack[base], callee->as.prop.name, argc, &vm->stack[base + 1]);
        } else {
            Value fn = eval(vm, callee);
            push(vm, fn);
            for (int i = 0; i < argc; i++) {
                Value a = eval(vm, n->as.call.args.items[i]);
                push(vm, a);
            }
            vm->cur_line = n->line;
            r = call_value(vm, vm->stack[base], argc, &vm->stack[base + 1]);
        }
        vm->sp = base;
        return r;
    }

    case N_GET: {
        Value o = eval(vm, n->as.prop.obj);
        vm->cur_line = n->line;
        return get_property(vm, o, n->as.prop.name);
    }

    case N_SET: {
        Value o = eval(vm, n->as.prop.obj);
        push(vm, o);
        Value v;
        if (n->as.prop.op != T_EQ) {
            vm->cur_line = n->line;
            Value cur = get_property(vm, o, n->as.prop.name);
            push(vm, cur);
            Value r = eval(vm, n->as.prop.value);
            cur = pop(vm);
            vm->cur_line = n->line;
            v = arith(vm, n->as.prop.op, cur, r);
        } else {
            v = eval(vm, n->as.prop.value);
        }
        o = pop(vm);
        vm->cur_line = n->line;
        if (!IS_INSTANCE(o)) rook_raise(vm, "cannot set a property on a %s", rook_typename(o));
        table_set(vm, &AS_INSTANCE(o)->fields, n->as.prop.name, v);
        return v;
    }

    case N_INDEX: {
        Value o = eval(vm, n->as.idx.obj);
        push(vm, o);
        Value ix = eval(vm, n->as.idx.index);
        o = pop(vm);
        vm->cur_line = n->line;
        if (IS_LIST(o)) return AS_LIST(o)->items[check_index(vm, ix, AS_LIST(o)->count, "list")];
        if (IS_STRING(o)) {
            ObjString *s = AS_STRING(o);
            long i = check_index(vm, ix, s->len, "string");
            return rook_string(vm, s->chars + i, 1);
        }
        rook_raise(vm, "cannot index a %s", rook_typename(o));
        return rook_nil();
    }

    case N_INDEX_SET: {
        Value o = eval(vm, n->as.idx.obj);
        push(vm, o);
        Value ix = eval(vm, n->as.idx.index);
        push(vm, ix);
        vm->cur_line = n->line;
        if (!IS_LIST(o)) rook_raise(vm, "cannot assign into a %s", rook_typename(o));
        ObjList *l = AS_LIST(o);
        long i = check_index(vm, ix, l->count, "list");
        Value v;
        if (n->as.idx.op != T_EQ) {
            Value cur = l->items[i];
            push(vm, cur);
            Value r = eval(vm, n->as.idx.value);
            cur = pop(vm);
            vm->cur_line = n->line;
            v = arith(vm, n->as.idx.op, cur, r);
        } else {
            v = eval(vm, n->as.idx.value);
        }
        vm->cur_line = n->line;
        i = check_index(vm, ix, l->count, "list");
        l->items[i] = v;
        vm->sp -= 2;
        return v;
    }

    case N_SUPER: {
        Value sup, self;
        vm->cur_line = n->line;
        if (!env_get(vm->env, vm->s_super, &sup) || !env_get(vm->env, vm->s_this, &self))
            rook_raise(vm, "'super' is not available here");
        Value m;
        if (!table_get(&AS_CLASS(sup)->methods, n->as.name, &m))
            rook_raise(vm, "superclass %s has no method '%s'", AS_CLASS(sup)->name->chars, n->as.name->chars);
        return obj_val(new_bound(vm, self, AS_FUNC(m)));
    }

    case N_FUNC: return obj_val(new_func(vm, n, vm->env));

    default: break;
    }
    rook_raise(vm, "internal error: bad expression node %d", (int)n->kind);
    return rook_nil();
}

static Exec exec(RookVM *vm, Node *n)
{
    safepoint(vm);
    vm->cur_line = n->line;

    switch (n->kind) {
    case N_EXPR: eval(vm, n->as.expr.e); return X_NORMAL;

    case N_LET: {
        Value v = n->as.assign.value ? eval(vm, n->as.assign.value) : rook_nil();
        table_set(vm, &vm->env->vars, n->as.assign.name, v);
        return X_NORMAL;
    }

    case N_BLOCK: return exec_block(vm, n);

    case N_IF: {
        if (truthy(eval(vm, n->as.ifs.cond))) return exec_block(vm, n->as.ifs.then);
        if (n->as.ifs.els) return n->as.ifs.els->kind == N_IF ? exec(vm, n->as.ifs.els) : exec_block(vm, n->as.ifs.els);
        return X_NORMAL;
    }

    case N_WHILE:
        while (truthy(eval(vm, n->as.wh.cond))) {
            Exec r = exec_block(vm, n->as.wh.body);
            if (r == X_BREAK) break;
            if (r == X_RETURN) return r;
            safepoint(vm);
        }
        return X_NORMAL;

    case N_FOR: {
        ObjEnv *saved = vm->env;
        vm->env = new_env(vm, saved);
        if (n->as.fr.init) exec(vm, n->as.fr.init);
        for (;;) {
            if (n->as.fr.cond && !truthy(eval(vm, n->as.fr.cond))) break;
            Exec r = exec_block(vm, n->as.fr.body);
            if (r == X_BREAK) break;
            if (r == X_RETURN) {
                vm->env = saved;
                return r;
            }
            if (n->as.fr.step) eval(vm, n->as.fr.step);
            safepoint(vm);
        }
        vm->env = saved;
        return X_NORMAL;
    }

    case N_FORIN: {
        Value it = eval(vm, n->as.forin.iter);
        int base = vm->sp;
        push(vm, it);
        ObjEnv *saved = vm->env;
        if (!IS_LIST(it) && !IS_STRING(it)) rook_raise(vm, "cannot iterate over a %s", rook_typename(it));
        for (int i = 0;; i++) {
            Value item;
            if (IS_LIST(it)) {
                if (i >= AS_LIST(it)->count) break;
                item = AS_LIST(it)->items[i];
            } else {
                if (i >= AS_STRING(it)->len) break;
                item = rook_string(vm, AS_STRING(it)->chars + i, 1);
            }
            ObjEnv *e = new_env(vm, saved);
            vm->env = e;
            table_set(vm, &e->vars, n->as.forin.name, item);
            Exec r = exec_list(vm, &n->as.forin.body->as.block.stmts);
            vm->env = saved;
            if (r == X_BREAK) break;
            if (r == X_RETURN) {
                vm->sp = base;
                return r;
            }
        }
        vm->sp = base;
        return X_NORMAL;
    }

    case N_RETURN:
        vm->ret = n->as.expr.e ? eval(vm, n->as.expr.e) : rook_nil();
        return X_RETURN;

    case N_BREAK: return X_BREAK;
    case N_CONTINUE: return X_CONTINUE;

    case N_FNDECL: {
        ObjFunc *f = new_func(vm, n, vm->env);
        table_set(vm, &vm->env->vars, f->name, obj_val(f));
        return X_NORMAL;
    }

    case N_CLASS: {
        int base = vm->sp;
        ObjClass *super = NULL;
        if (n->as.cls.super) {
            Value sv;
            if (!env_get(vm->env, n->as.cls.super, &sv)) rook_raise(vm, "undefined superclass '%s'", n->as.cls.super->chars);
            if (!IS_CLASS(sv)) rook_raise(vm, "superclass '%s' is not a class", n->as.cls.super->chars);
            super = AS_CLASS(sv);
        }
        ObjClass *c = new_class(vm, n->as.cls.name);
        c->super = super;
        push(vm, obj_val(c));
        ObjEnv *menv = vm->env;
        if (super) {
            for (int i = 0; i < super->methods.cap; i++) {
                Entry *e = &super->methods.entries[i];
                if (e->key) table_set(vm, &c->methods, e->key, e->value);
            }
            menv = new_env(vm, vm->env);
            push(vm, obj_val(menv));
            table_set(vm, &menv->vars, vm->s_super, obj_val(super));
        }
        for (int i = 0; i < n->as.cls.methods.count; i++) {
            Node *m = n->as.cls.methods.items[i];
            ObjFunc *f = new_func(vm, m, menv);
            f->is_init = f->name == vm->s_init;
            table_set(vm, &c->methods, f->name, obj_val(f));
        }
        table_set(vm, &vm->env->vars, c->name, obj_val(c));
        vm->sp = base;
        return X_NORMAL;
    }

    default:
        eval(vm, n);
        return X_NORMAL;
    }
}

static int is(ObjString *s, const char *lit) { return strcmp(s->chars, lit) == 0; }

static void want_args(RookVM *vm, ObjString *name, int argc, int lo, int hi)
{
    if (argc < lo || argc > hi) {
        if (lo == hi) rook_raise(vm, "%s() takes %d argument%s, got %d", name->chars, lo, lo == 1 ? "" : "s", argc);
        rook_raise(vm, "%s() takes %d to %d arguments, got %d", name->chars, lo, hi, argc);
    }
}

static double want_num(RookVM *vm, Value v, const char *what)
{
    if (!IS_NUM(v)) rook_raise(vm, "%s must be a number, got %s", what, rook_typename(v));
    return v.as.number;
}

static void slice_bounds(RookVM *vm, int argc, Value *args, int len, int *lo, int *hi)
{
    long a = argc > 0 ? (long)want_num(vm, args[0], "slice start") : 0;
    long b = argc > 1 ? (long)want_num(vm, args[1], "slice end") : len;
    if (a < 0) a += len;
    if (b < 0) b += len;
    if (a < 0) a = 0;
    if (b > len) b = len;
    if (b < a) b = a;
    *lo = (int)a;
    *hi = (int)b;
}

static int sort_num(const void *pa, const void *pb)
{
    double a = ((const Value *)pa)->as.number, b = ((const Value *)pb)->as.number;
    return (a > b) - (a < b);
}

static int sort_str(const void *pa, const void *pb)
{
    return strcmp(AS_STRING(*(const Value *)pa)->chars, AS_STRING(*(const Value *)pb)->chars);
}

static Value list_method(RookVM *vm, ObjList *l, Value self, ObjString *name, int argc, Value *args)
{
    if (is(name, "len")) { want_args(vm, name, argc, 0, 0); return rook_num(l->count); }
    if (is(name, "push")) {
        want_args(vm, name, argc, 1, 1);
        list_push(vm, l, args[0]);
        return self;
    }
    if (is(name, "pop")) {
        want_args(vm, name, argc, 0, 0);
        if (!l->count) rook_raise(vm, "pop() from an empty list");
        return l->items[--l->count];
    }
    if (is(name, "insert")) {
        want_args(vm, name, argc, 2, 2);
        long i = (long)want_num(vm, args[0], "insert index");
        if (i < 0) i += l->count + 1;
        if (i < 0 || i > l->count) rook_raise(vm, "insert index out of range");
        list_push(vm, l, rook_nil());
        memmove(&l->items[i + 1], &l->items[i], sizeof(Value) * (size_t)(l->count - 1 - i));
        l->items[i] = args[1];
        return self;
    }
    if (is(name, "remove")) {
        want_args(vm, name, argc, 1, 1);
        long i = check_index(vm, args[0], l->count, "list");
        Value v = l->items[i];
        memmove(&l->items[i], &l->items[i + 1], sizeof(Value) * (size_t)(l->count - 1 - i));
        l->count--;
        return v;
    }
    if (is(name, "contains") || is(name, "index")) {
        want_args(vm, name, argc, 1, 1);
        for (int i = 0; i < l->count; i++)
            if (values_equal(l->items[i], args[0])) return is(name, "index") ? rook_num(i) : rook_bool(1);
        return is(name, "index") ? rook_num(-1) : rook_bool(0);
    }
    if (is(name, "slice")) {
        want_args(vm, name, argc, 0, 2);
        int lo, hi;
        slice_bounds(vm, argc, args, l->count, &lo, &hi);
        ObjList *r = new_list(vm);
        for (int i = lo; i < hi; i++) list_push(vm, r, l->items[i]);
        return obj_val(r);
    }
    if (is(name, "join")) {
        want_args(vm, name, argc, 0, 1);
        const char *sep = argc ? rook_cstring(args[0]) : "";
        if (!sep) rook_raise(vm, "join() separator must be a string");
        Buf b = { 0 };
        for (int i = 0; i < l->count; i++) {
            if (i) buf_str(&b, sep);
            write_value(&b, l->items[i], 0, 0);
        }
        Value s = rook_string(vm, b.s ? b.s : "", b.n);
        free(b.s);
        return s;
    }
    if (is(name, "sort")) {
        want_args(vm, name, argc, 0, 0);
        if (l->count < 2) return self;
        int nums = 1, strs = 1;
        for (int i = 0; i < l->count; i++) {
            nums &= IS_NUM(l->items[i]);
            strs &= IS_STRING(l->items[i]);
        }
        if (!nums && !strs) rook_raise(vm, "sort() needs a list of all numbers or all strings");
        qsort(l->items, (size_t)l->count, sizeof(Value), nums ? sort_num : sort_str);
        return self;
    }
    if (is(name, "reverse")) {
        want_args(vm, name, argc, 0, 0);
        for (int i = 0, j = l->count - 1; i < j; i++, j--) {
            Value t = l->items[i];
            l->items[i] = l->items[j];
            l->items[j] = t;
        }
        return self;
    }
    if (is(name, "map") || is(name, "filter")) {
        want_args(vm, name, argc, 1, 1);
        int keep_filter = is(name, "filter");
        ObjList *r = new_list(vm);
        push(vm, obj_val(r));
        for (int i = 0; i < l->count; i++) {
            Value item = l->items[i];
            push(vm, item);
            Value out = call_value(vm, args[0], 1, &vm->stack[vm->sp - 1]);
            pop(vm);
            if (keep_filter) {
                if (truthy(out)) list_push(vm, r, item);
            } else {
                list_push(vm, r, out);
            }
        }
        return pop(vm);
    }
    rook_raise(vm, "list has no method '%s'", name->chars);
    return rook_nil();
}

static Value string_method(RookVM *vm, ObjString *s, ObjString *name, int argc, Value *args)
{
    if (is(name, "len")) { want_args(vm, name, argc, 0, 0); return rook_num(s->len); }
    if (is(name, "upper") || is(name, "lower")) {
        want_args(vm, name, argc, 0, 0);
        char *tmp = malloc((size_t)s->len + 1);
        if (!tmp) oom();
        int up = is(name, "upper");
        for (int i = 0; i < s->len; i++) {
            char c = s->chars[i];
            tmp[i] = (char)(up ? (c >= 'a' && c <= 'z' ? c - 32 : c) : (c >= 'A' && c <= 'Z' ? c + 32 : c));
        }
        Value r = rook_string(vm, tmp, (size_t)s->len);
        free(tmp);
        return r;
    }
    if (is(name, "slice")) {
        want_args(vm, name, argc, 0, 2);
        int lo, hi;
        slice_bounds(vm, argc, args, s->len, &lo, &hi);
        return rook_string(vm, s->chars + lo, (size_t)(hi - lo));
    }
    if (is(name, "find") || is(name, "contains") || is(name, "starts_with") || is(name, "ends_with")) {
        want_args(vm, name, argc, 1, 1);
        const char *sub = rook_cstring(args[0]);
        if (!sub) rook_raise(vm, "%s() needs a string", name->chars);
        size_t sl = strlen(sub);
        if (is(name, "starts_with")) return rook_bool(sl <= (size_t)s->len && memcmp(s->chars, sub, sl) == 0);
        if (is(name, "ends_with"))
            return rook_bool(sl <= (size_t)s->len && memcmp(s->chars + s->len - sl, sub, sl) == 0);
        const char *hit = strstr(s->chars, sub);
        if (is(name, "contains")) return rook_bool(hit != NULL);
        return rook_num(hit ? (double)(hit - s->chars) : -1);
    }
    if (is(name, "trim")) {
        want_args(vm, name, argc, 0, 0);
        int a = 0, b = s->len;
        while (a < b && (s->chars[a] == ' ' || s->chars[a] == '\t' || s->chars[a] == '\n' || s->chars[a] == '\r')) a++;
        while (b > a && (s->chars[b - 1] == ' ' || s->chars[b - 1] == '\t' || s->chars[b - 1] == '\n' || s->chars[b - 1] == '\r')) b--;
        return rook_string(vm, s->chars + a, (size_t)(b - a));
    }
    if (is(name, "split")) {
        want_args(vm, name, argc, 1, 1);
        const char *sep = rook_cstring(args[0]);
        if (!sep || !*sep) rook_raise(vm, "split() needs a non-empty string separator");
        size_t sl = strlen(sep);
        ObjList *r = new_list(vm);
        push(vm, obj_val(r));
        const char *p = s->chars, *end = s->chars + s->len;
        for (;;) {
            const char *hit = strstr(p, sep);
            if (!hit) {
                list_push(vm, r, rook_string(vm, p, (size_t)(end - p)));
                break;
            }
            list_push(vm, r, rook_string(vm, p, (size_t)(hit - p)));
            p = hit + sl;
        }
        return pop(vm);
    }
    rook_raise(vm, "string has no method '%s'", name->chars);
    return rook_nil();
}

static Value invoke_builtin_method(RookVM *vm, Value recv, ObjString *name, int argc, Value *args)
{
    if (IS_LIST(recv)) return list_method(vm, AS_LIST(recv), recv, name, argc, args);
    if (IS_STRING(recv)) return string_method(vm, AS_STRING(recv), name, argc, args);
    rook_raise(vm, "a %s has no method '%s'", rook_typename(recv), name->chars);
    return rook_nil();
}

static void default_writer(const char *data, size_t len, void *ud)
{
    (void)ud;
    fwrite(data, 1, len, stdout);
}

static Value nat_print(RookVM *vm, int argc, Value *argv)
{
    Buf b = { 0 };
    for (int i = 0; i < argc; i++) {
        if (i) buf_add(&b, " ", 1);
        write_value(&b, argv[i], 0, 0);
    }
    buf_add(&b, "\n", 1);
    vm->write(b.s, b.n, vm->write_ud);
    free(b.s);
    return rook_nil();
}

static Value nat_len(RookVM *vm, int argc, Value *argv)
{
    (void)argc;
    if (IS_STRING(argv[0])) return rook_num(AS_STRING(argv[0])->len);
    if (IS_LIST(argv[0])) return rook_num(AS_LIST(argv[0])->count);
    rook_raise(vm, "len() of a %s", rook_typename(argv[0]));
    return rook_nil();
}

static Value nat_str(RookVM *vm, int argc, Value *argv) { (void)argc; return to_string(vm, argv[0]); }

static Value nat_num(RookVM *vm, int argc, Value *argv)
{
    (void)vm; (void)argc;
    if (IS_NUM(argv[0])) return argv[0];
    if (!IS_STRING(argv[0])) return rook_nil();
    char *end;
    const char *s = AS_STRING(argv[0])->chars;
    double d = strtod(s, &end);
    if (end == s) return rook_nil();
    while (*end == ' ' || *end == '\n' || *end == '\t' || *end == '\r') end++;
    return *end ? rook_nil() : rook_num(d);
}

static Value nat_type(RookVM *vm, int argc, Value *argv)
{
    (void)argc;
    const char *t = rook_typename(argv[0]);
    return rook_string(vm, t, strlen(t));
}

static Value nat_clock(RookVM *vm, int argc, Value *argv)
{
    (void)vm; (void)argc; (void)argv;
    return rook_num(now_ms() / 1000.0);
}

static Value nat_sqrt(RookVM *vm, int argc, Value *argv) { (void)argc; return rook_num(sqrt(want_num(vm, argv[0], "sqrt() argument"))); }
static Value nat_floor(RookVM *vm, int argc, Value *argv) { (void)argc; return rook_num(floor(want_num(vm, argv[0], "floor() argument"))); }
static Value nat_abs(RookVM *vm, int argc, Value *argv) { (void)argc; return rook_num(fabs(want_num(vm, argv[0], "abs() argument"))); }

static Value nat_min(RookVM *vm, int argc, Value *argv)
{
    (void)argc;
    double a = want_num(vm, argv[0], "min() argument"), b = want_num(vm, argv[1], "min() argument");
    return rook_num(a < b ? a : b);
}

static Value nat_max(RookVM *vm, int argc, Value *argv)
{
    (void)argc;
    double a = want_num(vm, argv[0], "max() argument"), b = want_num(vm, argv[1], "max() argument");
    return rook_num(a > b ? a : b);
}

static Value nat_range(RookVM *vm, int argc, Value *argv)
{
    if (argc < 1 || argc > 2) rook_raise(vm, "range() takes 1 or 2 arguments, got %d", argc);
    double lo = argc == 2 ? want_num(vm, argv[0], "range() start") : 0;
    double hi = want_num(vm, argv[argc - 1], "range() end");
    ObjList *l = new_list(vm);
    for (double i = lo; i < hi; i++) list_push(vm, l, rook_num(i));
    return obj_val(l);
}

static Value nat_random(RookVM *vm, int argc, Value *argv)
{
    (void)vm; (void)argc; (void)argv;
    return rook_num((double)rand() / ((double)RAND_MAX + 1.0));
}

static Value nat_assert(RookVM *vm, int argc, Value *argv)
{
    if (argc < 1 || argc > 2) rook_raise(vm, "assert() takes 1 or 2 arguments, got %d", argc);
    if (!truthy(argv[0])) {
        if (argc == 2) {
            Value m = to_string(vm, argv[1]);
            rook_raise(vm, "assertion failed: %s", AS_STRING(m)->chars);
        }
        rook_raise(vm, "assertion failed");
    }
    return rook_nil();
}

static Value nat_error(RookVM *vm, int argc, Value *argv)
{
    (void)argc;
    Value m = to_string(vm, argv[0]);
    rook_raise(vm, "%s", AS_STRING(m)->chars);
    return rook_nil();
}

static Value nat_gc(RookVM *vm, int argc, Value *argv)
{
    (void)argc; (void)argv;
    vm->gc_pending = 1;
    return rook_num((double)vm->bytes);
}

void rook_define(RookVM *vm, const char *name, RookNative fn, int arity)
{
    ObjString *n = rook_intern(vm, name, (int)strlen(name));
    vm_pin(vm, (Obj *)n);
    ObjNative *nf = (ObjNative *)alloc_obj(vm, sizeof(ObjNative), O_NATIVE);
    nf->name = n;
    nf->fn = fn;
    nf->arity = arity;
    table_set(vm, &vm->globals->vars, n, obj_val(nf));
}

void rook_set_global(RookVM *vm, const char *name, RookValue value)
{
    ObjString *n = rook_intern(vm, name, (int)strlen(name));
    vm_pin(vm, (Obj *)n);
    table_set(vm, &vm->globals->vars, n, value);
}

RookValue rook_get_global(RookVM *vm, const char *name)
{
    ObjString *n = rook_intern(vm, name, (int)strlen(name));
    Value v;
    return table_get(&vm->globals->vars, n, &v) ? v : rook_nil();
}

void rook_set_writer(RookVM *vm, RookWriter writer, void *userdata)
{
    vm->write = writer ? writer : default_writer;
    vm->write_ud = userdata;
}

RookVM *rook_new(void)
{
    RookVM *vm = calloc(1, sizeof(RookVM));
    if (!vm) oom();
    vm->next_gc = 1u << 20;
    vm->write = default_writer;
#ifndef ROOK_NO_OS
    vm->gc_stress = getenv("ROOK_GC_STRESS") != NULL;
#endif

    vm->s_init = rook_intern(vm, "init", 4);
    vm->s_this = rook_intern(vm, "this", 4);
    vm->s_super = rook_intern(vm, "super", 5);
    vm_pin(vm, (Obj *)vm->s_init);
    vm_pin(vm, (Obj *)vm->s_this);
    vm_pin(vm, (Obj *)vm->s_super);
    vm->globals = new_env(vm, NULL);
    vm->env = vm->globals;

    rook_define(vm, "print", nat_print, -1);
    rook_define(vm, "len", nat_len, 1);
    rook_define(vm, "str", nat_str, 1);
    rook_define(vm, "num", nat_num, 1);
    rook_define(vm, "type", nat_type, 1);
    rook_define(vm, "clock", nat_clock, 0);
    rook_define(vm, "sqrt", nat_sqrt, 1);
    rook_define(vm, "floor", nat_floor, 1);
    rook_define(vm, "abs", nat_abs, 1);
    rook_define(vm, "min", nat_min, 2);
    rook_define(vm, "max", nat_max, 2);
    rook_define(vm, "range", nat_range, -1);
    rook_define(vm, "random", nat_random, 0);
    rook_define(vm, "assert", nat_assert, -1);
    rook_define(vm, "error", nat_error, 1);
    rook_define(vm, "gc", nat_gc, 0);
    return vm;
}

void rook_free(RookVM *vm)
{
    if (!vm) return;
    Obj *o = vm->objects;
    while (o) {
        Obj *next = o->next;
        free_obj(vm, o);
        o = next;
    }
    table_free(vm, &vm->strings);
    Arena *a = vm->arenas;
    while (a) {
        Arena *next = a->next;
        free(a);
        a = next;
    }
    free(vm->pinned);
    free(vm->gray);
    free(vm);
}

int rook_run(RookVM *vm, const char *source, const char *chunk_name)
{
    const char *chunk = chunk_name ? chunk_name : "<input>";
    char perr[512];
    Node *prog = rook_parse(vm, source, chunk, perr, sizeof perr);
    if (!prog) {
        snprintf(vm->errmsg, sizeof vm->errmsg, "%s", perr);
        return 1;
    }

    jmp_buf jb;
    jmp_buf *prev_err = vm->err;
    const char *prev_chunk = vm->chunk;
    ObjEnv *saved_env = vm->env;
    int saved_sp = vm->sp, saved_depth = vm->depth;

    vm->err = &jb;
    vm->chunk = chunk;
    if (setjmp(jb)) {
        vm->err = prev_err;
        vm->chunk = prev_chunk;
        vm->env = saved_env;
        vm->sp = saved_sp;
        vm->depth = saved_depth;
        vm->ret = rook_nil();
        return 1;
    }
    exec_list(vm, &prog->as.block.stmts);
    vm->err = prev_err;
    vm->chunk = prev_chunk;
    return 0;
}

int rook_call(RookVM *vm, RookValue fn, int argc, RookValue *argv, RookValue *out)
{
    int base = vm->sp;
    if (base + argc + 1 >= STACK_MAX) {
        snprintf(vm->errmsg, sizeof vm->errmsg, "value stack overflow");
        return 1;
    }

    if (vm->err) {
        push(vm, fn);
        for (int i = 0; i < argc; i++) push(vm, argv[i]);
        Value r = call_value(vm, vm->stack[base], argc, &vm->stack[base + 1]);
        vm->sp = base;
        if (out) *out = r;
        return 0;
    }

    jmp_buf jb;
    ObjEnv *saved_env = vm->env;
    int saved_depth = vm->depth;
    vm->err = &jb;
    if (setjmp(jb)) {
        vm->err = NULL;
        vm->env = saved_env;
        vm->sp = base;
        vm->depth = saved_depth;
        if (out) *out = rook_nil();
        return 1;
    }
    push(vm, fn);
    for (int i = 0; i < argc; i++) push(vm, argv[i]);
    safepoint(vm);
    Value r = call_value(vm, vm->stack[base], argc, &vm->stack[base + 1]);
    vm->sp = base;
    vm->err = NULL;
    if (out) *out = r;
    return 0;
}
