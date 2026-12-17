/**
 * FoxVC Native Systems Core Header (fox_core.h)
 * Single Source of Truth for tokens, AST/compiler state, bytecode opcodes,
 * and limits shared across the C Lexer, Parser, Codegen, FoxVM, and WASM Bridge.
 */

#ifndef FOX_CORE_H
#define FOX_CORE_H

#ifndef _WIN32
#ifndef _POSIX_C_SOURCE
#define _POSIX_C_SOURCE 200809L
#endif
#ifndef _XOPEN_SOURCE
#define _XOPEN_SOURCE 700
#endif
#endif

#include <stdio.h>
#include <stdlib.h>
#include <stdint.h>
#include <stddef.h>
#include <errno.h>
#include <limits.h>
#include <string.h>
#include <ctype.h>
#include <math.h>
#include <time.h>
#include <stdarg.h>

#define FOXVC_VERSION_STRING "0.7.2"

/* Unified Memory and Buffer Dimensions (Shared by Compiler and VM) */
#define FOX_MAX_REGS         256
#define FOX_MAX_VARS         1024
#define FOX_MAX_CONSTS       2048
#define FOX_MAX_BYTECODE     65536
#define FOX_MAX_FUNCS        256
#define FOX_MAX_PARAMS       16
#define FOX_MAX_LITERAL_ELEM 64
#define FOX_MAX_CALL_STACK   16384
#define FOX_MAX_TRAPS        64
#define FOX_MAX_IDENT_LEN    64
#define FOX_MAX_STR_LEN      512
#define FOX_MAX_PARSE_DEPTH  128

static inline void fox_copy_str(char* dst, const char* src, size_t dst_size) {
    if (!dst || dst_size == 0) return;
    if (!src) {
        dst[0] = '\0';
        return;
    }
    size_t len = strlen(src);
    if (len >= dst_size) len = dst_size - 1;
    if (len > 0) memcpy(dst, src, len);
    dst[len] = '\0';
}

/* ============================================================================
 * Token Enumeration (25 Reserved Keywords + Operators + Literals)
 * ============================================================================ */
typedef enum {
    TOK_EOF = 0,
    TOK_NEWLINE,
    TOK_NUMBER,
    TOK_STRING,
    TOK_IDENT,

    /* 25 Canonical FoxVC Keywords */
    TOK_KW_LOCK,        /* lock */
    TOK_KW_SHIFT,       /* shift */
    TOK_KW_ACT,         /* act */
    TOK_KW_EMIT,        /* emit */
    TOK_KW_SAY,         /* say */
    TOK_KW_ASK,         /* ask */
    TOK_KW_PICK,        /* pick */
    TOK_KW_ALT,         /* alt */
    TOK_KW_OTHERWISE,   /* otherwise */
    TOK_KW_PULSE,       /* pulse */
    TOK_KW_CYCLE,       /* cycle */
    TOK_KW_SPIN,        /* spin */
    TOK_KW_HALT,        /* halt */
    TOK_KW_SKIP,        /* skip */
    TOK_KW_GUARD,       /* guard */
    TOK_KW_TRAP,        /* trap */
    TOK_KW_FUSE,        /* fuse */
    TOK_KW_PACK,        /* pack */
    TOK_KW_MOLD,        /* mold */
    TOK_KW_BLANK,       /* blank */
    TOK_KW_AYE,         /* aye (true) */
    TOK_KW_NAY,         /* nay (false) */
    TOK_KW_ALSO,        /* also (and) */
    TOK_KW_EITHER,      /* either (or) */
    TOK_KW_DENY,        /* deny (not) */

    /* Operators and Delimiters */
    TOK_EQUAL,          /* = */
    TOK_PLUS_EQ,        /* += */
    TOK_MINUS_EQ,       /* -= */
    TOK_STAR_EQ,        /* *= */
    TOK_SLASH_EQ,       /* /= */
    TOK_PLUS,           /* + */
    TOK_MINUS,          /* - */
    TOK_STAR,           /* * */
    TOK_SLASH,          /* / */
    TOK_PERCENT,        /* % */
    TOK_EQEQ,           /* == */
    TOK_NOTEQ,          /* != */
    TOK_LT,             /* < */
    TOK_LTEQ,           /* <= */
    TOK_GT,             /* > */
    TOK_GTEQ,           /* >= */
    TOK_ARROW,          /* -> */
    TOK_LPAREN,         /* ( */
    TOK_RPAREN,         /* ) */
    TOK_LBRACKET,       /* [ */
    TOK_RBRACKET,       /* ] */
    TOK_LBRACE,         /* { */
    TOK_RBRACE,         /* } */
    TOK_COMMA,          /* , */
    TOK_COLON,          /* : */
    TOK_DOT             /* . */
} FoxTokenType;

typedef struct {
    FoxTokenType type;
    double num_val;
    char text[FOX_MAX_STR_LEN];
    int line;
    int col;
} FoxToken;

typedef struct {
    const char* src;
    int pos;
    int line;
    int col;
    FoxToken cur;
    FoxToken prev;
} FoxLexer;

/* ============================================================================
 * Authoritative Bytecode Opcode Table (Single Source of Truth)
 * Used directly by fox_parser.c, foxvm.c, and docs/wasm_bridge.c.
 * ============================================================================ */
#define FOX_OPCODE_LIST(X) \
    X(OP_LOAD_CONST,     1) \
    X(OP_LOAD_VAR,       2) \
    X(OP_STORE_VAR,      3) \
    X(OP_ADD,            4) \
    X(OP_SUB,            5) \
    X(OP_MUL,            6) \
    X(OP_DIV,            7) \
    X(OP_MOD,            8) \
    X(OP_CMP_EQ,         9) \
    X(OP_CMP_NE,        10) \
    X(OP_CMP_LT,        11) \
    X(OP_CMP_GT,        12) \
    X(OP_CMP_LE,        13) \
    X(OP_CMP_GE,        14) \
    X(OP_JUMP,          15) \
    X(OP_JUMP_IF_FALSE, 16) \
    X(OP_HALT,          17) \
    X(OP_GET_TIME,      18) \
    X(OP_CALL,          19) \
    X(OP_RETURN,        20) \
    X(OP_PRINT,         21) \
    X(OP_EMIT,          22) \
    X(OP_PRINT_RAW,     23) \
    X(OP_SIN,           24) \
    X(OP_COS,           25) \
    X(OP_SQRT,          26) \
    X(OP_RND,           27) \
    X(OP_PACK_NEW,      28) \
    X(OP_PACK_GET,      29) \
    X(OP_PACK_SET,      30) \
    X(OP_BIND_CALL,     31) \
    X(OP_SETUP_TRAP,    32) \
    X(OP_POP_TRAP,      33) \
    X(OP_PACK_LEN,      34) \
    X(OP_GUARD,         35) \
    X(OP_BUILD_PACK,    36) \
    X(OP_GET_MEMBER,    37) \
    X(OP_SET_MEMBER,    38) \
    X(OP_ASK,           39) \
    X(OP_ABS,           40) \
    X(OP_FLOOR,         41) \
    X(OP_CEIL,          42) \
    X(OP_ROUND,         43) \
    X(OP_MIN,           44) \
    X(OP_MAX,           45) \
    X(OP_LOAD_STR,      46)

typedef enum {
#define FOX_ENUM_ENTRY(name, val) name = val,
    FOX_OPCODE_LIST(FOX_ENUM_ENTRY)
#undef FOX_ENUM_ENTRY
} FoxOpcode;

/* ============================================================================
 * Compiler Context (Bytecode & Symbol Pool)
 * ============================================================================ */
typedef enum {
    FOX_TYPE_ANY = 0,
    FOX_TYPE_INT,
    FOX_TYPE_NUM,
    FOX_TYPE_STR,
    FOX_TYPE_BOOL,
    FOX_TYPE_LIST,
    FOX_TYPE_PACK,
    FOX_TYPE_VOID
} FoxType;

typedef struct {
    char name[FOX_MAX_IDENT_LEN];
    int addr;
    int param_count;
    char params[FOX_MAX_PARAMS][FOX_MAX_IDENT_LEN];
    FoxType param_types[FOX_MAX_PARAMS];
    FoxType return_type;
} FoxFuncDef;

typedef struct {
    int opcode_pos;
    int addr_pos;
    char name[FOX_MAX_IDENT_LEN];
} FoxForwardCall;

typedef struct {
    int inst[FOX_MAX_BYTECODE];
    int inst_len;

    double num_consts[FOX_MAX_CONSTS];
    int num_consts_len;

    char str_consts[FOX_MAX_CONSTS][FOX_MAX_STR_LEN];
    int str_consts_len;

    char var_names[FOX_MAX_VARS][FOX_MAX_IDENT_LEN];
    int var_count;

    FoxFuncDef funcs[FOX_MAX_FUNCS];
    int func_count;

    FoxForwardCall forward_calls[FOX_MAX_FUNCS * 4];
    int forward_call_count;

    int next_reg;
    int reg_str_idx[FOX_MAX_REGS];
    int var_str_idx[FOX_MAX_VARS];
    FoxType reg_types[FOX_MAX_REGS];
    FoxType var_types[FOX_MAX_VARS];
    FoxType current_fn_ret_type;
    int has_type_error;
    char type_err_msg[256];

    /* Loop control backpatch stacks */
    int loop_break_targets[64][32];
    int loop_break_count[64];
    int loop_continue_targets[64][32];
    int loop_continue_count[64];
    int loop_continue_addr[64];
    int loop_depth;
    int in_func;
    int parse_depth;
} FoxCompilerContext;

/* ============================================================================
 * Public Core Function Signatures
 * ============================================================================ */

/* Lexer */
void fox_lexer_init(FoxLexer* lex, const char* source);
void fox_lex_advance(FoxLexer* lex);
const char* fox_token_name(FoxTokenType type);

/* Parser & Bytecode Generator */
void fox_compiler_init(FoxCompilerContext* ctx);
int  fox_compile_source(const char* source, FoxCompilerContext* ctx, char* err_buf, size_t err_buf_size);

/* VM Runner */
double run_bytecode(int* inst, int inst_len, double* num_consts, int num_consts_len, const char** str_consts, int str_consts_len);
double fox_vm_run_func(int* inst, int inst_len, double* num_consts, int num_consts_len, const char** str_consts, int str_consts_len, int entry_ip, const double* args, int argc);
void   fox_vm_init_thread(void);
void   fox_vm_free_thread(void);
void   reset_memory_arena(void);
int    fox_vm_last_error(void);

/* Concurrency & Channels (fox_conc.c) */
void   fox_conc_set_program(const int* inst, int inst_len, const double* num_consts, int num_consts_len, const char** str_consts, int str_consts_len, const FoxFuncDef* funcs, int func_count);
int    fox_conc_dispatch(const char* name, const double* args, int argc, double* out_val);

/* Zero-Dependency C FFI (fox_ffi.c) */
int    fox_ffi_dispatch(const char* name, const double* args, const char** strs, int argc, double* out_val);

/* On-Machine Execution / Native x86_64 OME (fox_ome.c + fox_ome_x64.S) */
int    fox_ome_try_run(const int* inst, int inst_len, const double* num_consts, int num_consts_len, const char** str_consts, int str_consts_len, double* out_result);

/* Direct C Transpiler / Codegen */
int  fox_transpile_to_c(const char* source, char* out_c_buf, size_t max_out_len, char* err_buf, size_t err_buf_size);

/* Multi-File Module Resolver (fuse) & `mit` Package Manager */
char* fox_resolve_modules(const char* entry_path, const char* source, char* err_buf, size_t err_buf_size);
int   fox_mit_main(int argc, char** argv);

/* Language Server Protocol (fox_lsp.c) */
int   fox_lsp_main(int argc, char** argv);

#endif /* FOX_CORE_H */
