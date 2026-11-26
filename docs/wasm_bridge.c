/**
 * FoxVC WebAssembly Bridge (wasm_bridge.c)
 * Standalone client-side compiler and bytecode VM runner for FoxVC in WebAssembly.
 *
 * Uses the Single Source of Truth directly from ../engine/fox_core.h,
 * ../engine/fox_lexer.c, and ../engine/fox_parser.c so WASM and Native C
 * stay 100% opcode-synced with zero duplication.
 */

#include "../engine/fox_core.h"
#include "../engine/fox_lexer.c"
#include "../engine/fox_parser.c"

#ifdef __EMSCRIPTEN__
#include <emscripten.h>
#define EMSCRIPTEN_EXPORT EMSCRIPTEN_KEEPALIVE
#else
#define EMSCRIPTEN_EXPORT
#endif

/* ============================================================================
 * Output Capture Buffer
 * ============================================================================ */
#define MAX_OUT_BUF (512 * 1024)
static char g_out_buf[MAX_OUT_BUF];
static int g_out_pos = 0;

static void out_reset(void) {
    g_out_pos = 0;
    g_out_buf[0] = '\0';
}

static void out_append(const char* text, int add_newline) {
    if (!text) return;
    int len = (int)strlen(text);
    if (g_out_pos + len + 2 < MAX_OUT_BUF) {
        memcpy(g_out_buf + g_out_pos, text, (size_t)len);
        g_out_pos += len;
        if (add_newline) g_out_buf[g_out_pos++] = '\n';
        g_out_buf[g_out_pos] = '\0';
    }
}

static void out_puts(const char* text) {
    out_append(text, 1);
}

/* ============================================================================
 * FoxVM WASM Runtime (Synced to FoxOpcode in fox_core.h)
 * ============================================================================ */
#define WASM_MAX_PACKS 4096
#define WASM_ARENA_BYTES (8 * 1024 * 1024)
#define WASM_MAX_CALL_STACK 2048

typedef struct {
    double* data;
    int capacity;
    int size;
} WasmPack;

typedef struct {
    int field_count;
    int field_capacity;
    int* field_keys;
    double* field_vals;
} WasmObject;

typedef struct {
    int return_ip;
    int target_reg;
    double saved_regs[FOX_MAX_REGS];
} WasmFrame;

typedef struct {
    int catch_ip;
    int call_sp;
} WasmTrapFrame;

static WasmPack wasm_packs[WASM_MAX_PACKS];
static int wasm_pack_count = 0;
static WasmObject wasm_objects[WASM_MAX_PACKS];
static int wasm_object_count = 0;
static char g_wasm_arena[WASM_ARENA_BYTES];
static size_t g_wasm_arena_off = 0;
static WasmFrame wasm_call_stack[WASM_MAX_CALL_STACK];

void reset_memory_arena(void) {
    g_wasm_arena_off = 0;
    wasm_pack_count = 0;
    wasm_object_count = 0;
}

static void* wasm_alloc(size_t size) {
    size_t aligned = (size + 7) & ~((size_t)7);
    if (g_wasm_arena_off + aligned > WASM_ARENA_BYTES) return NULL;
    void* ptr = (void*)&g_wasm_arena[g_wasm_arena_off];
    g_wasm_arena_off += aligned;
    return ptr;
}

static int wasm_alloc_pack(int initial_cap) {
    if (wasm_pack_count >= WASM_MAX_PACKS) return -1;
    int cap = initial_cap > 0 ? initial_cap : 16;
    double* data = (double*)wasm_alloc((size_t)cap * sizeof(double));
    if (!data) return -1;
    int id = wasm_pack_count++;
    wasm_packs[id].capacity = cap;
    wasm_packs[id].size = cap;
    wasm_packs[id].data = data;
    memset(data, 0, (size_t)cap * sizeof(double));
    return id;
}

static int wasm_alloc_object(int count) {
    if (wasm_object_count >= WASM_MAX_PACKS) return -1;
    int cap = count > 16 ? count : 16;
    int oid = wasm_object_count++;
    wasm_objects[oid].field_capacity = cap;
    wasm_objects[oid].field_count = count;
    wasm_objects[oid].field_keys = (int*)wasm_alloc((size_t)cap * sizeof(int));
    wasm_objects[oid].field_vals = (double*)wasm_alloc((size_t)cap * sizeof(double));
    if (wasm_objects[oid].field_keys) memset(wasm_objects[oid].field_keys, 0, (size_t)cap * sizeof(int));
    if (wasm_objects[oid].field_vals) memset(wasm_objects[oid].field_vals, 0, (size_t)cap * sizeof(double));
    return oid;
}

int fox_vm_last_error(void) {
    return 0;
}

#define WVALID_REG(r) ((r) >= 0 && (r) < FOX_MAX_REGS)
#define WGET_REG(r) (WVALID_REG(r) ? regs[(r)] : 0.0)
#define WSET_REG(r, val) do { if (WVALID_REG(r)) regs[(r)] = (val); } while (0)

double run_bytecode(int* inst, int inst_len, double* num_consts, int num_consts_len, const char** str_consts, int str_consts_len) {
    reset_memory_arena();
    double regs[FOX_MAX_REGS] = {0.0};
    double vars[FOX_MAX_VARS] = {0.0};
    WasmTrapFrame trap_stack[FOX_MAX_TRAPS];
    int call_sp = 0;
    int trap_sp = 0;
    int ip = 0;
    int step_limit = 2000000;
    int steps = 0;

    while (ip < inst_len) {
        if (++steps > step_limit) {
            out_puts("Error: Execution step limit reached (potential infinite loop terminated).");
            return -1.0;
        }

        int op = inst[ip++];
        switch (op) {
            case OP_LOAD_CONST: {
                int r = inst[ip++]; int c = inst[ip++];
                WSET_REG(r, (num_consts && c >= 0 && c < num_consts_len) ? num_consts[c] : 0.0);
                break;
            }
            case OP_LOAD_VAR: {
                int d = inst[ip++]; int v = inst[ip++];
                WSET_REG(d, (v >= 0 && v < FOX_MAX_VARS) ? vars[v] : 0.0);
                break;
            }
            case OP_STORE_VAR: {
                int v = inst[ip++]; int s = inst[ip++];
                if (v >= 0 && v < FOX_MAX_VARS) vars[v] = WGET_REG(s);
                break;
            }
            case OP_ADD: { int d = inst[ip++]; int a = inst[ip++]; int b = inst[ip++]; WSET_REG(d, WGET_REG(a) + WGET_REG(b)); break; }
            case OP_SUB: { int d = inst[ip++]; int a = inst[ip++]; int b = inst[ip++]; WSET_REG(d, WGET_REG(a) - WGET_REG(b)); break; }
            case OP_MUL: { int d = inst[ip++]; int a = inst[ip++]; int b = inst[ip++]; WSET_REG(d, WGET_REG(a) * WGET_REG(b)); break; }
            case OP_DIV: {
                int d = inst[ip++]; int a = inst[ip++]; int b = inst[ip++];
                double denom = WGET_REG(b);
                if (denom == 0.0) {
                    if (trap_sp > 0) { trap_sp--; call_sp = trap_stack[trap_sp].call_sp; ip = trap_stack[trap_sp].catch_ip; }
                    else WSET_REG(d, 0.0);
                } else WSET_REG(d, WGET_REG(a) / denom);
                break;
            }
            case OP_MOD: {
                int d = inst[ip++]; int a = inst[ip++]; int b = inst[ip++];
                double denom = WGET_REG(b);
                if (denom == 0.0) {
                    if (trap_sp > 0) { trap_sp--; call_sp = trap_stack[trap_sp].call_sp; ip = trap_stack[trap_sp].catch_ip; }
                    else WSET_REG(d, 0.0);
                } else WSET_REG(d, fmod(WGET_REG(a), denom));
                break;
            }
            case OP_CMP_EQ: { int d = inst[ip++]; int a = inst[ip++]; int b = inst[ip++]; WSET_REG(d, (WGET_REG(a) == WGET_REG(b)) ? 1.0 : 0.0); break; }
            case OP_CMP_NE: { int d = inst[ip++]; int a = inst[ip++]; int b = inst[ip++]; WSET_REG(d, (WGET_REG(a) != WGET_REG(b)) ? 1.0 : 0.0); break; }
            case OP_CMP_LT: { int d = inst[ip++]; int a = inst[ip++]; int b = inst[ip++]; WSET_REG(d, (WGET_REG(a) < WGET_REG(b)) ? 1.0 : 0.0); break; }
            case OP_CMP_GT: { int d = inst[ip++]; int a = inst[ip++]; int b = inst[ip++]; WSET_REG(d, (WGET_REG(a) > WGET_REG(b)) ? 1.0 : 0.0); break; }
            case OP_CMP_LE: { int d = inst[ip++]; int a = inst[ip++]; int b = inst[ip++]; WSET_REG(d, (WGET_REG(a) <= WGET_REG(b)) ? 1.0 : 0.0); break; }
            case OP_CMP_GE: { int d = inst[ip++]; int a = inst[ip++]; int b = inst[ip++]; WSET_REG(d, (WGET_REG(a) >= WGET_REG(b)) ? 1.0 : 0.0); break; }
            case OP_JUMP: { ip = inst[ip]; break; }
            case OP_JUMP_IF_FALSE: {
                int cond = inst[ip++]; int target = inst[ip++];
                if (WGET_REG(cond) == 0.0) ip = target;
                break;
            }
            case OP_HALT: return WGET_REG(0);
            case OP_GET_TIME: {
                int d = inst[ip++];
                WSET_REG(d, (double)clock() / (double)CLOCKS_PER_SEC);
                break;
            }
            case OP_CALL: {
                int f_addr = inst[ip++]; int argc = inst[ip++]; int res_reg = inst[ip++];
                int is_tail_call = (call_sp > 0) &&
                                   (ip + argc + 1 < inst_len) &&
                                   (inst[ip + argc] == OP_RETURN) &&
                                   (inst[ip + argc + 1] == res_reg);
                if (!is_tail_call) {
                    if (call_sp >= WASM_MAX_CALL_STACK) {
                        out_puts("Error: Call stack overflow.");
                        return -1.0;
                    }
                    for (int i = 0; i < FOX_MAX_REGS; i++) wasm_call_stack[call_sp].saved_regs[i] = regs[i];
                    wasm_call_stack[call_sp].return_ip = ip + argc;
                    wasm_call_stack[call_sp].target_reg = res_reg;
                    call_sp++;
                }
                double temp[FOX_MAX_REGS];
                for (int i = 0; i < argc; i++) temp[i] = WGET_REG(inst[ip + i]);
                for (int i = 0; i < argc; i++) regs[i] = temp[i];
                ip = f_addr;
                break;
            }
            case OP_RETURN: {
                int v_reg = inst[ip++];
                double val = WGET_REG(v_reg);
                if (call_sp <= 0) return val;
                call_sp--;
                int ret_ip = wasm_call_stack[call_sp].return_ip;
                int tgt_reg = wasm_call_stack[call_sp].target_reg;
                for (int i = 0; i < FOX_MAX_REGS; i++) regs[i] = wasm_call_stack[call_sp].saved_regs[i];
                WSET_REG(tgt_reg, val);
                ip = ret_ip;
                break;
            }
            case OP_PRINT:
            case OP_PRINT_RAW: {
                int add_nl = (op == OP_PRINT);
                int is_str = inst[ip++]; int idx = inst[ip++];
                if (is_str) {
                    if (str_consts && idx >= 0 && idx < str_consts_len) out_append(str_consts[idx], add_nl);
                } else {
                    char num_buf[64];
                    snprintf(num_buf, sizeof(num_buf), "%g", WGET_REG(idx));
                    out_append(num_buf, add_nl);
                }
                break;
            }
            case OP_EMIT: { int s = inst[ip++]; return WGET_REG(s); }
            case OP_SIN:  { int d = inst[ip++]; int s = inst[ip++]; WSET_REG(d, sin(WGET_REG(s))); break; }
            case OP_COS:  { int d = inst[ip++]; int s = inst[ip++]; WSET_REG(d, cos(WGET_REG(s))); break; }
            case OP_SQRT: { int d = inst[ip++]; int s = inst[ip++]; double v = WGET_REG(s); WSET_REG(d, (v >= 0.0) ? sqrt(v) : 0.0); break; }
            case OP_RND:  { int d = inst[ip++]; WSET_REG(d, (double)rand() / (double)RAND_MAX); break; }
            case OP_ABS:  { int d = inst[ip++]; int s = inst[ip++]; WSET_REG(d, fabs(WGET_REG(s))); break; }
            case OP_FLOOR:{ int d = inst[ip++]; int s = inst[ip++]; WSET_REG(d, floor(WGET_REG(s))); break; }
            case OP_CEIL: { int d = inst[ip++]; int s = inst[ip++]; WSET_REG(d, ceil(WGET_REG(s))); break; }
            case OP_ROUND:{
                int d = inst[ip++]; int s = inst[ip++]; int p = inst[ip++];
                double sc = pow(10.0, (double)(int)WGET_REG(p));
                WSET_REG(d, (sc != 0.0) ? (round(WGET_REG(s) * sc) / sc) : round(WGET_REG(s)));
                break;
            }
            case OP_MIN:  { int d = inst[ip++]; int a = inst[ip++]; int b = inst[ip++]; WSET_REG(d, fmin(WGET_REG(a), WGET_REG(b))); break; }
            case OP_MAX:  { int d = inst[ip++]; int a = inst[ip++]; int b = inst[ip++]; WSET_REG(d, fmax(WGET_REG(a), WGET_REG(b))); break; }
            case OP_PACK_NEW: {
                int cap_idx = inst[ip++]; int dst = inst[ip++]; int count = inst[ip++];
                int cap = count > 0 ? count : 16;
                if (num_consts && cap_idx >= 0 && cap_idx < num_consts_len) {
                    int c = (int)num_consts[cap_idx];
                    if (c > cap) cap = c;
                }
                int pid = wasm_alloc_pack(cap);
                WSET_REG(dst, (double)pid);
                if (pid >= 0 && pid < wasm_pack_count) {
                    wasm_packs[pid].size = count;
                    for (int i = 0; i < count; i++) {
                        int r = inst[ip++];
                        if (i < wasm_packs[pid].capacity) wasm_packs[pid].data[i] = WGET_REG(r);
                    }
                } else ip += count;
                break;
            }
            case OP_PACK_GET: {
                int dst = inst[ip++]; int pid_r = inst[ip++]; int idx_r = inst[ip++];
                int pid = (int)WGET_REG(pid_r); int idx = (int)WGET_REG(idx_r);
                if (pid >= 0 && pid < wasm_pack_count) {
                    if (idx < 0) idx += wasm_packs[pid].size;
                    WSET_REG(dst, (idx >= 0 && idx < wasm_packs[pid].size) ? wasm_packs[pid].data[idx] : 0.0);
                } else WSET_REG(dst, 0.0);
                break;
            }
            case OP_PACK_SET: {
                int pid_r = inst[ip++]; int idx_r = inst[ip++]; int val_r = inst[ip++];
                int pid = (int)WGET_REG(pid_r); int idx = (int)WGET_REG(idx_r);
                if (pid >= 0 && pid < wasm_pack_count) {
                    if (idx < 0) idx += wasm_packs[pid].size;
                    if (idx >= 0 && idx < wasm_packs[pid].capacity) {
                        wasm_packs[pid].data[idx] = WGET_REG(val_r);
                        if (idx >= wasm_packs[pid].size) wasm_packs[pid].size = idx + 1;
                    }
                }
                break;
            }
            case OP_PACK_LEN: {
                int dst = inst[ip++]; int pid_r = inst[ip++];
                int pid = (int)WGET_REG(pid_r);
                WSET_REG(dst, (pid >= 0 && pid < wasm_pack_count) ? (double)wasm_packs[pid].size : 0.0);
                break;
            }
            case OP_BUILD_PACK: {
                int dst = inst[ip++]; int count = inst[ip++];
                int oid = wasm_alloc_object(count);
                if (oid >= 0) {
                    for (int f = 0; f < count; f++) {
                        int k = inst[ip++]; int vr = inst[ip++];
                        if (wasm_objects[oid].field_keys && wasm_objects[oid].field_vals) {
                            wasm_objects[oid].field_keys[f] = k;
                            wasm_objects[oid].field_vals[f] = WGET_REG(vr);
                        }
                    }
                    WSET_REG(dst, (double)oid);
                } else {
                    ip += count * 2;
                    WSET_REG(dst, 0.0);
                }
                break;
            }
            case OP_GET_MEMBER: {
                int dst = inst[ip++]; int obj_r = inst[ip++]; int key_idx = inst[ip++];
                int oid = (int)WGET_REG(obj_r);
                double val = 0.0;
                if (oid >= 0 && oid < wasm_object_count && wasm_objects[oid].field_keys) {
                    for (int f = 0; f < wasm_objects[oid].field_count; f++) {
                        if (wasm_objects[oid].field_keys[f] == key_idx) { val = wasm_objects[oid].field_vals[f]; break; }
                    }
                }
                WSET_REG(dst, val);
                break;
            }
            case OP_SET_MEMBER: {
                int obj_r = inst[ip++]; int key_idx = inst[ip++]; int val_r = inst[ip++];
                int oid = (int)WGET_REG(obj_r);
                if (oid >= 0 && oid < wasm_object_count && wasm_objects[oid].field_keys) {
                    int found = 0;
                    for (int f = 0; f < wasm_objects[oid].field_count; f++) {
                        if (wasm_objects[oid].field_keys[f] == key_idx) {
                            wasm_objects[oid].field_vals[f] = WGET_REG(val_r);
                            found = 1; break;
                        }
                    }
                    if (!found && wasm_objects[oid].field_count < wasm_objects[oid].field_capacity) {
                        int f = wasm_objects[oid].field_count++;
                        wasm_objects[oid].field_keys[f] = key_idx;
                        wasm_objects[oid].field_vals[f] = WGET_REG(val_r);
                    }
                }
                break;
            }
            case OP_BIND_CALL: {
                ip++; /* s_idx */
                int argc = inst[ip++]; int dst = inst[ip++];
                ip += argc;
                WSET_REG(dst, 0.0);
                break;
            }
            case OP_SETUP_TRAP: {
                int catch_ip = inst[ip++];
                if (trap_sp < FOX_MAX_TRAPS) {
                    trap_stack[trap_sp].catch_ip = catch_ip;
                    trap_stack[trap_sp].call_sp = call_sp;
                    trap_sp++;
                }
                break;
            }
            case OP_POP_TRAP: { if (trap_sp > 0) trap_sp--; break; }
            case OP_GUARD: {
                int cond_r = inst[ip++];
                if (!WGET_REG(cond_r)) {
                    if (trap_sp > 0) { trap_sp--; call_sp = trap_stack[trap_sp].call_sp; ip = trap_stack[trap_sp].catch_ip; }
                    else { out_puts("FoxVM Panic: Guard assertion failed!"); return -1.0; }
                }
                break;
            }
            case OP_ASK: { ip++; int dst = inst[ip++]; (void)dst; WSET_REG(dst, 0.0); break; }
            default: break;
        }
    }
    return WGET_REG(0);
}

/* ============================================================================
 * Exported WebAssembly Entrypoint
 * ============================================================================ */
EMSCRIPTEN_EXPORT
const char* run_foxvc(const char* source_code) {
    out_reset();
    if (!source_code || !*source_code) {
        out_puts("(Empty program)");
        return g_out_buf;
    }

    FoxCompilerContext* ctx = (FoxCompilerContext*)malloc(sizeof(FoxCompilerContext));
    if (!ctx) {
        out_puts("Error: Out of memory.");
        return g_out_buf;
    }

    char err[256] = {0};
    if (fox_compile_source(source_code, ctx, err, sizeof(err)) != 0) {
        out_puts(err);
        free(ctx);
        return g_out_buf;
    }

    const char* str_ptrs[FOX_MAX_CONSTS];
    for (int i = 0; i < ctx->str_consts_len; i++) str_ptrs[i] = ctx->str_consts[i];

    run_bytecode(ctx->inst, ctx->inst_len, ctx->num_consts, ctx->num_consts_len, str_ptrs, ctx->str_consts_len);
    free(ctx);

    if (g_out_pos == 0) {
        out_puts("(Program completed cleanly with no output)");
    }
    return g_out_buf;
}

#ifndef __EMSCRIPTEN__
int main(void) {
    const char* test_code =
        "lock message = \"Hello from FoxVC WebAssembly Engine!\"\n"
        "say message\n"
        "act fibonacci(n, a, b)\n"
        "    pick n <= 0\n"
        "        emit a\n"
        "    emit fibonacci(n - 1, b, a + b)\n"
        "lock res = fibonacci(10, 0, 1)\n"
        "say \"Fib(10) = \" + res\n";

    printf("--- Running FoxVC WASM Bridge Test ---\n");
    const char* output = run_foxvc(test_code);
    printf("%s", output);
    printf("--- Test Finished ---\n");
    return 0;
}
#endif
