/**
 * FoxVC Adversarial & Edge-Case C Test Suite (tests/adversarial_test.c)
 * Compiled and executed under ASan + UBSan (-fsanitize=address,undefined).
 */

#include "fox_core.h"
#include <assert.h>

static void test_happy_paths(void) {
    FoxCompilerContext* ctx = (FoxCompilerContext*)malloc(sizeof(FoxCompilerContext));
    assert(ctx != NULL);
    char err[256] = {0};

    const char* prog = "keep x = 40 + 2\nkeep y = x * 2\n";
    int rc = fox_compile_source(prog, ctx, err, sizeof(err));
    assert(rc == 0);
    assert(ctx->inst_len > 0);

    const char* str_ptrs[FOX_MAX_CONSTS];
    for (int i = 0; i < ctx->str_consts_len; i++) {
        str_ptrs[i] = ctx->str_consts[i];
    }
    double vm_res = run_bytecode(ctx->inst, ctx->inst_len,
                                 ctx->num_consts, ctx->num_consts_len,
                                 str_ptrs, ctx->str_consts_len);
    assert(fox_vm_last_error() == 0);
    (void)vm_res;

    char c_buf[8192];
    rc = fox_transpile_to_c("say \"hello\"\n", c_buf, sizeof(c_buf), err, sizeof(err));
    assert(rc == 0);
    assert(strstr(c_buf, "int main") != NULL);

    char* resolved = fox_resolve_modules("tests/hello.fox", "keep a = 1\n", err, sizeof(err));
    assert(resolved != NULL);
    assert(strstr(resolved, "keep a = 1") != NULL);
    free(resolved);
    free(ctx);
}

static void test_null_and_empty_inputs(void) {
    FoxLexer lex;
    fox_lexer_init(&lex, NULL);
    assert(lex.cur.type == TOK_EOF);
    fox_lexer_init(&lex, "");
    assert(lex.cur.type == TOK_EOF);

    FoxCompilerContext* ctx = (FoxCompilerContext*)malloc(sizeof(FoxCompilerContext));
    assert(ctx != NULL);
    char err[128] = {0};

    assert(fox_compile_source(NULL, ctx, err, sizeof(err)) == -1);
    assert(fox_compile_source("", ctx, err, sizeof(err)) == -1);
    assert(fox_compile_source("say 1", NULL, err, sizeof(err)) == -1);

    char out[64];
    assert(fox_transpile_to_c(NULL, out, sizeof(out), err, sizeof(err)) == -1);
    assert(fox_transpile_to_c("", out, sizeof(out), err, sizeof(err)) == 0);
    assert(fox_transpile_to_c("say 1", NULL, sizeof(out), err, sizeof(err)) == -1);
    assert(fox_transpile_to_c("say 1", out, 0, err, sizeof(err)) == -1);

    assert(fox_resolve_modules(NULL, NULL, err, sizeof(err)) == NULL);

    char small[8] = "abcdefg";
    fox_copy_str(NULL, "abc", 8);
    fox_copy_str(small, NULL, sizeof(small));
    assert(small[0] == '\0');
    fox_copy_str(small, "1234567890", sizeof(small));
    assert(strcmp(small, "1234567") == 0);
    fox_copy_str(small, "xyz", 0);

    double conc_out = -1.0;
    assert(fox_conc_dispatch(NULL, NULL, 0, &conc_out) == 0);
    assert(fox_conc_dispatch("spawn", NULL, 0, NULL) == 0);
    assert(fox_conc_dispatch("await", NULL, 0, &conc_out) == 0);
    double bad_handle = 99999.0;
    assert(fox_conc_dispatch("chanRecv", &bad_handle, 1, &conc_out) == 1);
    assert(conc_out == 0.0);

    free(ctx);
}

static void test_deep_nesting_limits(void) {
    FoxCompilerContext* ctx = (FoxCompilerContext*)malloc(sizeof(FoxCompilerContext));
    assert(ctx != NULL);
    char err[256] = {0};

    /* 300 nested parentheses: must fail cleanly without stack overflow */
    char parens[700];
    size_t pos = 0;
    memcpy(parens + pos, "say ", 4);
    pos += 4;
    for (int i = 0; i < 300; i++) parens[pos++] = '(';
    parens[pos++] = '1';
    for (int i = 0; i < 300; i++) parens[pos++] = ')';
    parens[pos++] = '\n';
    parens[pos] = '\0';

    int rc = fox_compile_source(parens, ctx, err, sizeof(err));
    assert(rc == -1);
    assert(strstr(err, "recursion") != NULL);

    /* 200 nested indented whenever blocks */
    size_t blk_cap = 200 * 220;
    char* blocks = (char*)malloc(blk_cap);
    assert(blocks != NULL);
    size_t bpos = 0;
    for (int i = 0; i < 200; i++) {
        for (int s = 0; s < i; s++) blocks[bpos++] = ' ';
        memcpy(blocks + bpos, "pick 1\n", 7);
        bpos += 7;
    }
    for (int s = 0; s < 200; s++) blocks[bpos++] = ' ';
    memcpy(blocks + bpos, "say 1\n", 6);
    bpos += 6;
    blocks[bpos] = '\0';

    rc = fox_compile_source(blocks, ctx, err, sizeof(err));
    assert(rc == -1);
    assert(strstr(err, "recursion") != NULL);

    free(blocks);
    free(ctx);
}

static void test_corrupted_and_oversized_inputs(void) {
    FoxCompilerContext* ctx = (FoxCompilerContext*)malloc(sizeof(FoxCompilerContext));
    assert(ctx != NULL);
    char err[256] = {0};

    /* Unterminated string & garbage tokens */
    fox_compile_source("keep s = \"unterminated\n@@@ ### $$$", ctx, err, sizeof(err));

    /* Oversized identifier (>1000 chars) */
    char big_ident[1200];
    memcpy(big_ident, "keep ", 5);
    memset(big_ident + 5, 'a', 1050);
    memcpy(big_ident + 1055, " = 5\n", 6);
    fox_compile_source(big_ident, ctx, err, sizeof(err));

    /* Missing fused module must return NULL and populate err */
    char* mod = fox_resolve_modules("tests/run_tests.sh", "fuse \"nonexistent_module_12345.fox\"\n", err, sizeof(err));
    assert(mod == NULL);
    assert(err[0] != '\0');

    /* Truncated / empty bytecode */
    assert(run_bytecode(NULL, 0, NULL, 0, NULL, 0) == 0.0);
    int bad_bc[2] = { OP_JUMP, 999999 };
    run_bytecode(bad_bc, 2, NULL, 0, NULL, 0);

    /* Worker thread call stack limit (512) must trap cleanly instead of overflowing */
    const char* rec_src =
        "act boom(n)\n"
        "  emit 1 + boom(n + 1)\n"
        "shift r = boom(1)\n";
    int rc = fox_compile_source(rec_src, ctx, err, sizeof(err));
    assert(rc == 0);
    assert(ctx->func_count >= 1);

    const char* str_ptrs[FOX_MAX_CONSTS];
    for (int i = 0; i < ctx->str_consts_len; i++) str_ptrs[i] = ctx->str_consts[i];

    fox_vm_init_thread();
    double arg = 1.0;
    double res = fox_vm_run_func(ctx->inst, ctx->inst_len,
                                 ctx->num_consts, ctx->num_consts_len,
                                 str_ptrs, ctx->str_consts_len,
                                 ctx->funcs[0].addr, &arg, 1);
    assert(fox_vm_last_error() != 0);
    (void)res;
    fox_vm_free_thread();

    /* Tiny transpiler output buffer */
    char tiny[16];
    fox_transpile_to_c("keep a = 1\nsay a\n", tiny, sizeof(tiny), err, sizeof(err));

    free(ctx);
}

int main(void) {
    test_happy_paths();
    test_null_and_empty_inputs();
    test_deep_nesting_limits();
    test_corrupted_and_oversized_inputs();
    printf("✓ All C adversarial & edge-case tests passed under ASan+UBSan!\n");
    return 0;
}
