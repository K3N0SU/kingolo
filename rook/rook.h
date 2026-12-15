#ifndef ROOK_H
#define ROOK_H

#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

#define ROOK_VERSION "0.4.0"

typedef struct RookVM RookVM;
typedef struct RookObj RookObj;

typedef enum { ROOK_NIL = 0, ROOK_BOOL, ROOK_NUM, ROOK_OBJ } RookType;

typedef struct {
    RookType type;
    union {
        int boolean;
        double number;
        RookObj *obj;
    } as;
} RookValue;

typedef RookValue (*RookNative)(RookVM *vm, int argc, RookValue *argv);
typedef void (*RookWriter)(const char *data, size_t len, void *userdata);

RookVM *rook_new(void);
void rook_free(RookVM *vm);

int rook_run(RookVM *vm, const char *source, const char *chunk_name);
const char *rook_error(const RookVM *vm);

void rook_define(RookVM *vm, const char *name, RookNative fn, int arity);
void rook_set_global(RookVM *vm, const char *name, RookValue value);
RookValue rook_get_global(RookVM *vm, const char *name);

int rook_call(RookVM *vm, RookValue fn, int argc, RookValue *argv, RookValue *out);

void rook_set_writer(RookVM *vm, RookWriter writer, void *userdata);

void rook_raise(RookVM *vm, const char *fmt, ...);

RookValue rook_string(RookVM *vm, const char *chars, size_t len);
const char *rook_cstring(RookValue v);
const char *rook_typename(RookValue v);

static inline RookValue rook_nil(void) { RookValue v; v.type = ROOK_NIL; v.as.number = 0; return v; }
static inline RookValue rook_bool(int b) { RookValue v; v.type = ROOK_BOOL; v.as.number = 0; v.as.boolean = b != 0; return v; }
static inline RookValue rook_num(double d) { RookValue v; v.type = ROOK_NUM; v.as.number = d; return v; }

typedef struct {
    size_t bytes_live;
    size_t collections;
    double last_pause_ms;
    double max_pause_ms;
} RookGCStats;
RookGCStats rook_gc_stats(const RookVM *vm);

#ifdef __cplusplus
}
#endif
#endif
