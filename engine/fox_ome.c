/**
 * FoxVC On-Machine Execution (OME) Native x86_64 Machine-Code Emitter (fox_ome.c)
 * Register-pinned XMM JIT + compare-branch fusion executing via fox_ome_exec_x64.
 *   xmm0, xmm1   = scratch
 *   xmm2..xmm7   = FoxVC regs[0..5]
 *   xmm8..xmm15  = FoxVC vars[0..7]
 *   regs >= 6 and vars >= 8 spill cleanly to [rbx + r*8] / [r12 + v*8].
 */

#include "fox_core.h"

#if defined(FOX_ENABLE_OME) && defined(__x86_64__) && defined(__linux__)

#include <sys/mman.h>

#define OME_PINNED_REGS 6
#define OME_PINNED_VARS 8

typedef struct {
    double* regs;
    double* vars;
    const double* num_consts;
    const char** str_consts;
    int str_consts_len;
    void (*print_fn)(void* ctx, int kind, int idx);
} FoxOmeCtx;

extern double fox_ome_exec_x64(const void* code, FoxOmeCtx* ctx);

static void ome_print_helper(void* raw_ctx, int kind, int idx) {
    FoxOmeCtx* ctx = (FoxOmeCtx*)raw_ctx;
    if (!ctx) return;
    if (kind == 0) {
        if (ctx->regs && idx >= 0 && idx < FOX_MAX_REGS) {
            printf("%.15g\n", ctx->regs[idx]);
        }
    } else if (kind == 1) {
        if (ctx->str_consts && idx >= 0 && idx < ctx->str_consts_len) {
            printf("%s\n", ctx->str_consts[idx]);
        }
    } else if (kind == 2) {
        if (ctx->regs && idx >= 0 && idx < FOX_MAX_REGS) {
            printf("%.15g", ctx->regs[idx]);
        }
    } else if (kind == 3) {
        if (ctx->str_consts && idx >= 0 && idx < ctx->str_consts_len) {
            printf("%s", ctx->str_consts[idx]);
        }
    }
}

typedef struct {
    uint8_t* buf;
    size_t len;
    size_t cap;
    int oom;
} OmeBuf;

static void emit_u8(OmeBuf* b, uint8_t v) {
    if (b->len >= b->cap) { b->oom = 1; return; }
    b->buf[b->len++] = v;
}

static void emit_u32(OmeBuf* b, uint32_t v) {
    if (b->len + 4 > b->cap) { b->oom = 1; return; }
    memcpy(b->buf + b->len, &v, 4);
    b->len += 4;
}

static void emit_rex_opt(OmeBuf* b, int reg_hi, int rm_hi) {
    uint8_t rex = (uint8_t)(0x40 | (reg_hi ? 0x04 : 0) | (rm_hi ? 0x01 : 0));
    if (rex != 0x40) emit_u8(b, rex);
}

/* movapd dst_xmm, src_xmm */
static void emit_movapd_rr(OmeBuf* b, int dst, int src) {
    if (dst == src) return;
    emit_u8(b, 0x66);
    emit_rex_opt(b, dst >= 8, src >= 8);
    emit_u8(b, 0x0F);
    emit_u8(b, 0x28);
    emit_u8(b, (uint8_t)(0xC0 | ((dst & 7) << 3) | (src & 7)));
}

/* xorpd xmm, xmm */
static void emit_xorpd_rr(OmeBuf* b, int x) {
    emit_u8(b, 0x66);
    emit_rex_opt(b, x >= 8, x >= 8);
    emit_u8(b, 0x0F);
    emit_u8(b, 0x57);
    emit_u8(b, (uint8_t)(0xC0 | ((x & 7) << 3) | (x & 7)));
}

/* op_sec: 0x58=addsd, 0x5C=subsd, 0x59=mulsd, 0x2E=ucomisd */
static void emit_sse_rr(OmeBuf* b, uint8_t op_sec, int dst, int src) {
    emit_u8(b, (op_sec == 0x2E) ? 0x66 : 0xF2);
    emit_rex_opt(b, dst >= 8, src >= 8);
    emit_u8(b, 0x0F);
    emit_u8(b, op_sec);
    emit_u8(b, (uint8_t)(0xC0 | ((dst & 7) << 3) | (src & 7)));
}

/* movsd xmm_reg, [base_code + disp32] (0=rbx, 1=r12, 2=r13) */
static void emit_load_xmm_mem(OmeBuf* b, int xmm_reg, int base_code, int32_t disp) {
    emit_u8(b, 0xF2);
    emit_rex_opt(b, xmm_reg >= 8, base_code > 0);
    emit_u8(b, 0x0F);
    emit_u8(b, 0x10);
    uint8_t rm = (base_code == 0) ? 0x03 : ((base_code == 1) ? 0x04 : 0x05);
    emit_u8(b, (uint8_t)(0x80 | ((xmm_reg & 7) << 3) | rm));
    if (base_code == 1) emit_u8(b, 0x24);
    emit_u32(b, (uint32_t)disp);
}

/* movsd [base_code + disp32], xmm_reg (0=rbx, 1=r12) */
static void emit_store_xmm_mem(OmeBuf* b, int xmm_reg, int base_code, int32_t disp) {
    emit_u8(b, 0xF2);
    emit_rex_opt(b, xmm_reg >= 8, base_code > 0);
    emit_u8(b, 0x0F);
    emit_u8(b, 0x11);
    uint8_t rm = (base_code == 0) ? 0x03 : 0x04;
    emit_u8(b, (uint8_t)(0x80 | ((xmm_reg & 7) << 3) | rm));
    if (base_code == 1) emit_u8(b, 0x24);
    emit_u32(b, (uint32_t)disp);
}

/* op_sec xmm_dst, [rbx + r*8] */
static void emit_sse_rbx(OmeBuf* b, uint8_t op_sec, int xmm_dst, int r_idx) {
    emit_u8(b, (op_sec == 0x2E) ? 0x66 : 0xF2);
    emit_rex_opt(b, xmm_dst >= 8, 0);
    emit_u8(b, 0x0F);
    emit_u8(b, op_sec);
    emit_u8(b, (uint8_t)(0x83 | ((xmm_dst & 7) << 3)));
    emit_u32(b, (uint32_t)(r_idx * 8));
}

/* op_sec xmm_dst, [r13 + c*8] */
static void emit_sse_const(OmeBuf* b, uint8_t op_sec, int xmm_dst, int c_idx) {
    emit_u8(b, (op_sec == 0x2E) ? 0x66 : 0xF2);
    emit_rex_opt(b, xmm_dst >= 8, 1); /* r13 needs REX.B */
    emit_u8(b, 0x0F);
    emit_u8(b, op_sec);
    emit_u8(b, (uint8_t)(0x85 | ((xmm_dst & 7) << 3))); /* [r13 + disp32] */
    emit_u32(b, (uint32_t)(c_idx * 8));
}

static int reg_to_xmm(int r) {
    return (r >= 0 && r < OME_PINNED_REGS) ? (2 + r) : -1;
}

static int var_to_xmm(int v) {
    return (v >= 0 && v < OME_PINNED_VARS) ? (8 + v) : -1;
}

/* Load FoxVC reg `r` into `scratch` if spilled, or return its pinned XMM */
static int get_reg_in_xmm(OmeBuf* b, int r, int scratch) {
    int x = reg_to_xmm(r);
    if (x >= 0) return x;
    emit_load_xmm_mem(b, scratch, 0, r * 8);
    return scratch;
}

static void store_xmm_to_reg(OmeBuf* b, int src_xmm, int r) {
    int x = reg_to_xmm(r);
    if (x >= 0) emit_movapd_rr(b, x, src_xmm);
    else emit_store_xmm_mem(b, src_xmm, 0, r * 8);
}

typedef struct {
    size_t patch_off;
    int target_ip;
} OmeJumpFixup;

int fox_ome_try_run(const int* inst, int inst_len,
                    const double* num_consts, int num_consts_len,
                    const char** str_consts, int str_consts_len,
                    double* out_result) {
    if (!inst || inst_len <= 0 || inst_len > FOX_MAX_BYTECODE || !out_result) return -1;

    uint8_t* is_jump_target = (uint8_t*)calloc((size_t)inst_len, 1);
    if (!is_jump_target) return -1;

    /* Pass 1: Verify all opcodes & indices and mark jump targets */
    int ip = 0;
    while (ip < inst_len) {
        int op = inst[ip++];
        switch (op) {
            case OP_LOAD_CONST: {
                if (ip + 2 > inst_len) { free(is_jump_target); return -1; }
                int r = inst[ip++], c = inst[ip++];
                if (r < 0 || r >= FOX_MAX_REGS || c < 0 || c >= num_consts_len) { free(is_jump_target); return -1; }
                break;
            }
            case OP_LOAD_STR: {
                if (ip + 2 > inst_len) { free(is_jump_target); return -1; }
                int r = inst[ip++]; ip++;
                if (r < 0 || r >= FOX_MAX_REGS) { free(is_jump_target); return -1; }
                break;
            }
            case OP_LOAD_VAR: {
                if (ip + 2 > inst_len) { free(is_jump_target); return -1; }
                int d = inst[ip++], v = inst[ip++];
                if (d < 0 || d >= FOX_MAX_REGS || v < 0 || v >= FOX_MAX_VARS) { free(is_jump_target); return -1; }
                break;
            }
            case OP_STORE_VAR: {
                if (ip + 2 > inst_len) { free(is_jump_target); return -1; }
                int v = inst[ip++], s = inst[ip++];
                if (v < 0 || v >= FOX_MAX_VARS || s < 0 || s >= FOX_MAX_REGS) { free(is_jump_target); return -1; }
                break;
            }
            case OP_ADD: case OP_SUB: case OP_MUL:
            case OP_CMP_EQ: case OP_CMP_NE: case OP_CMP_LT:
            case OP_CMP_GT: case OP_CMP_LE: case OP_CMP_GE: {
                if (ip + 3 > inst_len) { free(is_jump_target); return -1; }
                int d = inst[ip++], a = inst[ip++], b = inst[ip++];
                if (d < 0 || d >= FOX_MAX_REGS || a < 0 || a >= FOX_MAX_REGS || b < 0 || b >= FOX_MAX_REGS) {
                    free(is_jump_target);
                    return -1;
                }
                break;
            }
            case OP_JUMP: {
                if (ip + 1 > inst_len) { free(is_jump_target); return -1; }
                int tgt = inst[ip++];
                if (tgt < 0 || tgt >= inst_len) { free(is_jump_target); return -1; }
                is_jump_target[tgt] = 1;
                break;
            }
            case OP_JUMP_IF_FALSE: {
                if (ip + 2 > inst_len) { free(is_jump_target); return -1; }
                int c = inst[ip++], tgt = inst[ip++];
                if (c < 0 || c >= FOX_MAX_REGS || tgt < 0 || tgt >= inst_len) { free(is_jump_target); return -1; }
                is_jump_target[tgt] = 1;
                break;
            }
            case OP_PRINT: {
                if (ip + 2 > inst_len) { free(is_jump_target); return -1; }
                ip += 2;
                break;
            }
            case OP_EMIT: {
                if (ip + 1 > inst_len) { free(is_jump_target); return -1; }
                int r = inst[ip++];
                if (r < 0 || r >= FOX_MAX_REGS) { free(is_jump_target); return -1; }
                break;
            }
            case OP_HALT:
                break;
            default:
                free(is_jump_target);
                return -1;
        }
    }

    size_t code_cap = (size_t)inst_len * 64 + 512;
    if (code_cap < 4096) code_cap = 4096;
    uint8_t* code = (uint8_t*)mmap(NULL, code_cap, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    if (code == MAP_FAILED) {
        free(is_jump_target);
        return -1;
    }

    int* ip_to_off = (int*)malloc((size_t)inst_len * sizeof(int));
    OmeJumpFixup* fixups = (OmeJumpFixup*)malloc((size_t)inst_len * sizeof(OmeJumpFixup));
    if (!ip_to_off || !fixups) {
        free(is_jump_target);
        free(ip_to_off);
        free(fixups);
        munmap(code, code_cap);
        return -1;
    }
    for (int i = 0; i < inst_len; i++) ip_to_off[i] = -1;
    int fixup_count = 0;

    OmeBuf b = { code, 0, code_cap, 0 };

    /* Zero-initialize pinned regs (xmm2..xmm7) and pinned vars (xmm8..xmm15) */
    for (int x = 2; x <= 15; x++) emit_xorpd_rr(&b, x);

    ip = 0;
    while (ip < inst_len && !b.oom) {
        ip_to_off[ip] = (int)b.len;
        int op = inst[ip++];
        switch (op) {
            case OP_LOAD_CONST: {
                int r = inst[ip++], c = inst[ip++];
                int dx = reg_to_xmm(r);
                if (dx >= 0) {
                    emit_load_xmm_mem(&b, dx, 2, c * 8);
                } else {
                    emit_load_xmm_mem(&b, 0, 2, c * 8);
                    emit_store_xmm_mem(&b, 0, 0, r * 8);
                }
                break;
            }
            case OP_LOAD_STR: {
                int r = inst[ip++]; ip++;
                int dx = reg_to_xmm(r);
                if (dx >= 0) {
                    emit_xorpd_rr(&b, dx);
                } else {
                    emit_xorpd_rr(&b, 0);
                    emit_store_xmm_mem(&b, 0, 0, r * 8);
                }
                break;
            }
            case OP_LOAD_VAR: {
                int d = inst[ip++], v = inst[ip++];
                int vx = var_to_xmm(v);
                /* Peephole 1: LOAD_VAR d,v; LOAD_CONST r2,c; ADD/SUB/MUL dst,d,r2; STORE_VAR v,dst -> op xmm_v, [r13+c*8] */
                if (vx >= 0 && ip + 10 <= inst_len &&
                    !is_jump_target[ip] && !is_jump_target[ip + 3] && !is_jump_target[ip + 7] &&
                    inst[ip] == OP_LOAD_CONST && inst[ip + 3] != OP_CMP_LT &&
                    (inst[ip + 3] == OP_ADD || inst[ip + 3] == OP_SUB || inst[ip + 3] == OP_MUL) &&
                    inst[ip + 4] == inst[ip + 7 + 2] && inst[ip + 5] == d && inst[ip + 6] == inst[ip + 1] &&
                    inst[ip + 7] == OP_STORE_VAR && inst[ip + 8] == v) {
                    int c = inst[ip + 2];
                    int op2 = inst[ip + 3];
                    uint8_t sec = (op2 == OP_ADD) ? 0x58 : ((op2 == OP_SUB) ? 0x5C : 0x59);
                    emit_sse_const(&b, sec, vx, c);
                    ip += 10;
                    break;
                }
                /* Peephole 2: LOAD_VAR d,v; LOAD_CONST r2,c; CMP_* dst,d,r2; JUMP_IF_FALSE dst,tgt -> ucomisd xmm_v, [r13+c*8]; jcc tgt */
                if (vx >= 0 && ip + 10 <= inst_len &&
                    !is_jump_target[ip] && !is_jump_target[ip + 3] && !is_jump_target[ip + 7] &&
                    inst[ip] == OP_LOAD_CONST &&
                    inst[ip + 3] >= OP_CMP_EQ && inst[ip + 3] <= OP_CMP_GE &&
                    inst[ip + 5] == d && inst[ip + 6] == inst[ip + 1] &&
                    inst[ip + 7] == OP_JUMP_IF_FALSE && inst[ip + 8] == inst[ip + 4]) {
                    int c = inst[ip + 2];
                    int cmp_op = inst[ip + 3];
                    int tgt = inst[ip + 9];
                    emit_sse_const(&b, 0x2E, vx, c);
                    uint8_t inv_jcc = 0x85;
                    if (cmp_op == OP_CMP_NE) inv_jcc = 0x84;
                    else if (cmp_op == OP_CMP_LT) inv_jcc = 0x83;
                    else if (cmp_op == OP_CMP_LE) inv_jcc = 0x87;
                    else if (cmp_op == OP_CMP_GT) inv_jcc = 0x86;
                    else if (cmp_op == OP_CMP_GE) inv_jcc = 0x82;
                    emit_u8(&b, 0x0F); emit_u8(&b, inv_jcc);
                    fixups[fixup_count].patch_off = b.len;
                    fixups[fixup_count].target_ip = tgt;
                    fixup_count++;
                    emit_u32(&b, 0);
                    ip += 10;
                    break;
                }
                int dx = reg_to_xmm(d);
                if (dx >= 0 && vx >= 0) {
                    emit_movapd_rr(&b, dx, vx);
                } else if (dx >= 0) {
                    emit_load_xmm_mem(&b, dx, 1, v * 8);
                } else if (vx >= 0) {
                    emit_store_xmm_mem(&b, vx, 0, d * 8);
                } else {
                    emit_load_xmm_mem(&b, 0, 1, v * 8);
                    emit_store_xmm_mem(&b, 0, 0, d * 8);
                }
                break;
            }
            case OP_STORE_VAR: {
                int v = inst[ip++], s = inst[ip++];
                int vx = var_to_xmm(v);
                int sx = reg_to_xmm(s);
                if (vx >= 0 && sx >= 0) {
                    emit_movapd_rr(&b, vx, sx);
                } else if (vx >= 0) {
                    emit_load_xmm_mem(&b, vx, 0, s * 8);
                } else if (sx >= 0) {
                    emit_store_xmm_mem(&b, sx, 1, v * 8);
                } else {
                    emit_load_xmm_mem(&b, 0, 0, s * 8);
                    emit_store_xmm_mem(&b, 0, 1, v * 8);
                }
                break;
            }
            case OP_ADD: case OP_SUB: case OP_MUL: {
                int d = inst[ip++], a = inst[ip++], rhs = inst[ip++];
                uint8_t sec = (op == OP_ADD) ? 0x58 : ((op == OP_SUB) ? 0x5C : 0x59);
                int dx = reg_to_xmm(d);
                int ax = get_reg_in_xmm(&b, a, 0);
                int rx = reg_to_xmm(rhs);

                if (dx >= 0 && dx == ax) {
                    if (rx >= 0) emit_sse_rr(&b, sec, dx, rx);
                    else emit_sse_rbx(&b, sec, dx, rhs);
                } else if (dx >= 0 && dx != rx) {
                    emit_movapd_rr(&b, dx, ax);
                    if (rx >= 0) emit_sse_rr(&b, sec, dx, rx);
                    else emit_sse_rbx(&b, sec, dx, rhs);
                } else {
                    emit_movapd_rr(&b, 0, ax);
                    if (rx >= 0) emit_sse_rr(&b, sec, 0, rx);
                    else emit_sse_rbx(&b, sec, 0, rhs);
                    store_xmm_to_reg(&b, 0, d);
                }
                break;
            }
            case OP_CMP_EQ: case OP_CMP_NE: case OP_CMP_LT:
            case OP_CMP_GT: case OP_CMP_LE: case OP_CMP_GE: {
                int d = inst[ip++], a = inst[ip++], rhs = inst[ip++];
                int ax = get_reg_in_xmm(&b, a, 0);
                int rx = reg_to_xmm(rhs);
                if (rx >= 0) emit_sse_rr(&b, 0x2E, ax, rx);
                else emit_sse_rbx(&b, 0x2E, ax, rhs);

                /* Fuse OP_CMP_* + OP_JUMP_IF_FALSE when safe */
                if (ip + 3 <= inst_len && !is_jump_target[ip] &&
                    inst[ip] == OP_JUMP_IF_FALSE && inst[ip + 1] == d) {
                    ip_to_off[ip] = (int)b.len;
                    int tgt = inst[ip + 2];
                    ip += 3;
                    uint8_t inv_jcc = 0x85; /* jne */
                    if (op == OP_CMP_NE) inv_jcc = 0x84; /* je */
                    else if (op == OP_CMP_LT) inv_jcc = 0x83; /* jae */
                    else if (op == OP_CMP_LE) inv_jcc = 0x87; /* ja */
                    else if (op == OP_CMP_GT) inv_jcc = 0x86; /* jbe */
                    else if (op == OP_CMP_GE) inv_jcc = 0x82; /* jb */
                    emit_u8(&b, 0x0F); emit_u8(&b, inv_jcc);
                    fixups[fixup_count].patch_off = b.len;
                    fixups[fixup_count].target_ip = tgt;
                    fixup_count++;
                    emit_u32(&b, 0);
                } else {
                    uint8_t cc = 0x94;
                    if (op == OP_CMP_NE) cc = 0x95;
                    else if (op == OP_CMP_LT) cc = 0x92;
                    else if (op == OP_CMP_GT) cc = 0x97;
                    else if (op == OP_CMP_LE) cc = 0x96;
                    else if (op == OP_CMP_GE) cc = 0x93;
                    int dx = reg_to_xmm(d);
                    int out_x = (dx >= 0) ? dx : 0;
                    emit_u8(&b, 0x0F); emit_u8(&b, cc); emit_u8(&b, 0xC0);
                    emit_u8(&b, 0x0F); emit_u8(&b, 0xB6); emit_u8(&b, 0xC0);
                    emit_u8(&b, 0xF2); emit_u8(&b, 0x0F); emit_u8(&b, 0x2A); emit_u8(&b, 0xC0);
                    if (out_x != 0) emit_movapd_rr(&b, out_x, 0);
                    else emit_store_xmm_mem(&b, 0, 0, d * 8);
                }
                break;
            }
            case OP_JUMP: {
                int tgt = inst[ip++];
                emit_u8(&b, 0xE9);
                fixups[fixup_count].patch_off = b.len;
                fixups[fixup_count].target_ip = tgt;
                fixup_count++;
                emit_u32(&b, 0);
                break;
            }
            case OP_JUMP_IF_FALSE: {
                int c = inst[ip++], tgt = inst[ip++];
                int cx = get_reg_in_xmm(&b, c, 0);
                emit_xorpd_rr(&b, 1);
                emit_sse_rr(&b, 0x2E, cx, 1);
                emit_u8(&b, 0x0F); emit_u8(&b, 0x84);
                fixups[fixup_count].patch_off = b.len;
                fixups[fixup_count].target_ip = tgt;
                fixup_count++;
                emit_u32(&b, 0);
                break;
            }
            case OP_PRINT: {
                int kind = inst[ip++], idx = inst[ip++];
                /* Flush pinned regs/vars to memory before C call, then reload */
                for (int r = 0; r < OME_PINNED_REGS; r++) emit_store_xmm_mem(&b, 2 + r, 0, r * 8);
                for (int v = 0; v < OME_PINNED_VARS; v++) emit_store_xmm_mem(&b, 8 + v, 1, v * 8);
                emit_u8(&b, 0x4C); emit_u8(&b, 0x89); emit_u8(&b, 0xF7);
                emit_u8(&b, 0xBE); emit_u32(&b, (uint32_t)kind);
                emit_u8(&b, 0xBA); emit_u32(&b, (uint32_t)idx);
                emit_u8(&b, 0x49); emit_u8(&b, 0x8B); emit_u8(&b, 0x46); emit_u8(&b, (uint8_t)offsetof(FoxOmeCtx, print_fn));
                emit_u8(&b, 0xFF); emit_u8(&b, 0xD0);
                for (int r = 0; r < OME_PINNED_REGS; r++) emit_load_xmm_mem(&b, 2 + r, 0, r * 8);
                for (int v = 0; v < OME_PINNED_VARS; v++) emit_load_xmm_mem(&b, 8 + v, 1, v * 8);
                break;
            }
            case OP_EMIT: {
                int r = inst[ip++];
                int rx = get_reg_in_xmm(&b, r, 0);
                emit_movapd_rr(&b, 0, rx);
                emit_u8(&b, 0xC3);
                break;
            }
            case OP_HALT: {
                emit_xorpd_rr(&b, 0);
                emit_u8(&b, 0xC3);
                break;
            }
            default:
                b.oom = 1;
                break;
        }
    }

    free(is_jump_target);

    if (b.oom) {
        free(ip_to_off);
        free(fixups);
        munmap(code, code_cap);
        return -1;
    }

    for (int i = 0; i < fixup_count; i++) {
        int tgt_off = ip_to_off[fixups[i].target_ip];
        if (tgt_off < 0) {
            free(ip_to_off);
            free(fixups);
            munmap(code, code_cap);
            return -1;
        }
        int32_t rel = (int32_t)(tgt_off - (int)(fixups[i].patch_off + 4));
        memcpy(code + fixups[i].patch_off, &rel, 4);
    }

    free(ip_to_off);
    free(fixups);

    if (mprotect(code, code_cap, PROT_READ | PROT_EXEC) != 0) {
        munmap(code, code_cap);
        return -1;
    }

    double* regs = (double*)calloc(FOX_MAX_REGS, sizeof(double));
    double* vars = (double*)calloc(FOX_MAX_VARS, sizeof(double));
    if (!regs || !vars) {
        free(regs);
        free(vars);
        munmap(code, code_cap);
        return -1;
    }

    FoxOmeCtx ctx;
    ctx.regs = regs;
    ctx.vars = vars;
    ctx.num_consts = num_consts;
    ctx.str_consts = str_consts;
    ctx.str_consts_len = str_consts_len;
    ctx.print_fn = ome_print_helper;

    *out_result = fox_ome_exec_x64(code, &ctx);

    free(regs);
    free(vars);
    munmap(code, code_cap);
    return 0;
}

#else
int fox_ome_try_run(const int* inst, int inst_len,
                    const double* num_consts, int num_consts_len,
                    const char** str_consts, int str_consts_len,
                    double* out_result) {
    (void)inst; (void)inst_len; (void)num_consts; (void)num_consts_len;
    (void)str_consts; (void)str_consts_len; (void)out_result;
    return -1;
}
#endif
