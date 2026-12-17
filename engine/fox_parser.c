/**
 * FoxVC Native Pure C Parser & Bytecode Compiler (fox_parser.c)
 * Single-pass recursive descent compiler emitting FoxVM bytecode directly into memory.
 */

#include "fox_core.h"

static int add_num_const(FoxCompilerContext* ctx, double val) {
    for (int i = 0; i < ctx->num_consts_len; i++) {
        if (ctx->num_consts[i] == val) return i;
    }
    if (ctx->num_consts_len < FOX_MAX_CONSTS) {
        ctx->num_consts[ctx->num_consts_len] = val;
        return ctx->num_consts_len++;
    }
    return 0;
}

static int add_str_const(FoxCompilerContext* ctx, const char* str) {
    for (int i = 0; i < ctx->str_consts_len; i++) {
        if (strcmp(ctx->str_consts[i], str) == 0) return i;
    }
    if (ctx->str_consts_len < FOX_MAX_CONSTS) {
        fox_copy_str(ctx->str_consts[ctx->str_consts_len], str, FOX_MAX_STR_LEN);
        return ctx->str_consts_len++;
    }
    return 0;
}

static int get_var_index(FoxCompilerContext* ctx, const char* name) {
    for (int i = 0; i < ctx->var_count; i++) {
        if (strcmp(ctx->var_names[i], name) == 0) return i;
    }
    if (ctx->var_count < FOX_MAX_VARS) {
        fox_copy_str(ctx->var_names[ctx->var_count], name, FOX_MAX_IDENT_LEN);
        return ctx->var_count++;
    }
    return 0;
}

static int find_function(FoxCompilerContext* ctx, const char* name) {
    for (int i = 0; i < ctx->func_count; i++) {
        if (strcmp(ctx->funcs[i].name, name) == 0) return i;
    }
    return -1;
}

static void emit_op(FoxCompilerContext* ctx, int byte) {
    if (ctx->inst_len < FOX_MAX_BYTECODE) {
        ctx->inst[ctx->inst_len++] = byte;
    }
}

static int alloc_reg(FoxCompilerContext* ctx) {
    if (ctx->next_reg < 0 || ctx->next_reg >= FOX_MAX_REGS) {
        ctx->next_reg = FOX_MAX_PARAMS;
    }
    int r = ctx->next_reg++;
    if (ctx->next_reg >= FOX_MAX_REGS) {
        ctx->next_reg = FOX_MAX_PARAMS;
    }
    ctx->reg_str_idx[r] = -1;
    ctx->reg_types[r] = FOX_TYPE_ANY;
    return r;
}

static const char* fox_type_name(FoxType t) {
    switch (t) {
        case FOX_TYPE_INT:  return "int";
        case FOX_TYPE_NUM:  return "num";
        case FOX_TYPE_STR:  return "str";
        case FOX_TYPE_BOOL: return "bool";
        case FOX_TYPE_LIST: return "list";
        case FOX_TYPE_PACK: return "pack";
        case FOX_TYPE_VOID: return "void";
        default:            return "any";
    }
}

static FoxType parse_type_token(FoxLexer* lex) {
    FoxType t = FOX_TYPE_ANY;
    if (lex->cur.type == TOK_KW_PACK) {
        t = FOX_TYPE_PACK;
        fox_lex_advance(lex);
        return t;
    }
    if (lex->cur.type == TOK_KW_BLANK) {
        t = FOX_TYPE_VOID;
        fox_lex_advance(lex);
        return t;
    }
    if (lex->cur.type == TOK_IDENT) {
        if (strcmp(lex->cur.text, "int") == 0) t = FOX_TYPE_INT;
        else if (strcmp(lex->cur.text, "num") == 0 || strcmp(lex->cur.text, "float") == 0) t = FOX_TYPE_NUM;
        else if (strcmp(lex->cur.text, "str") == 0) t = FOX_TYPE_STR;
        else if (strcmp(lex->cur.text, "bool") == 0) t = FOX_TYPE_BOOL;
        else if (strcmp(lex->cur.text, "list") == 0) t = FOX_TYPE_LIST;
        else if (strcmp(lex->cur.text, "void") == 0) t = FOX_TYPE_VOID;
        else if (strcmp(lex->cur.text, "any") == 0) t = FOX_TYPE_ANY;
        fox_lex_advance(lex);
    }
    return t;
}

static int fox_types_compatible(FoxType expected, FoxType actual) {
    if (expected == FOX_TYPE_ANY || actual == FOX_TYPE_ANY) return 1;
    if (expected == FOX_TYPE_NUM && actual == FOX_TYPE_INT) return 1;
    return expected == actual;
}

static void record_type_error(FoxCompilerContext* ctx, int line, const char* what, FoxType expected, FoxType actual) {
    if (ctx->has_type_error) return;
    ctx->has_type_error = 1;
    snprintf(ctx->type_err_msg, sizeof(ctx->type_err_msg),
             "Type Error (line %d): %s expected '%s', got '%s'",
             line, what, fox_type_name(expected), fox_type_name(actual));
}

void fox_compiler_init(FoxCompilerContext* ctx) {
    memset(ctx, 0, sizeof(FoxCompilerContext));
    for (int i = 0; i < FOX_MAX_REGS; i++) ctx->reg_str_idx[i] = -1;
    for (int i = 0; i < FOX_MAX_VARS; i++) ctx->var_str_idx[i] = -1;
}

/* Forward declarations */
static int parse_expression(FoxLexer* lex, FoxCompilerContext* ctx);
static void parse_statement(FoxLexer* lex, FoxCompilerContext* ctx);

static int is_compound_assign(FoxTokenType t) {
    return t == TOK_PLUS_EQ || t == TOK_MINUS_EQ || t == TOK_STAR_EQ || t == TOK_SLASH_EQ;
}

static int compound_op_code(FoxTokenType t) {
    if (t == TOK_PLUS_EQ) return OP_ADD;
    if (t == TOK_MINUS_EQ) return OP_SUB;
    if (t == TOK_STAR_EQ) return OP_MUL;
    return OP_DIV;
}

/* Parse key:val pack literal starting at '{' */
static int parse_pack_object(FoxLexer* lex, FoxCompilerContext* ctx) {
    int r = alloc_reg(ctx);
    if (lex->cur.type == TOK_LBRACE) fox_lex_advance(lex);

    int key_idxs[FOX_MAX_LITERAL_ELEM];
    int val_regs[FOX_MAX_LITERAL_ELEM];
    int count = 0;

    while (lex->cur.type != TOK_RBRACE && lex->cur.type != TOK_EOF) {
        while (lex->cur.type == TOK_NEWLINE || lex->cur.type == TOK_COMMA) {
            fox_lex_advance(lex);
        }
        if (lex->cur.type == TOK_RBRACE || lex->cur.type == TOK_EOF) break;

        if (lex->cur.type == TOK_IDENT || lex->cur.type == TOK_STRING) {
            int k_idx = add_str_const(ctx, lex->cur.text);
            fox_lex_advance(lex);
            if (lex->cur.type == TOK_COLON) fox_lex_advance(lex);
            while (lex->cur.type == TOK_NEWLINE) fox_lex_advance(lex);
            int v_r = parse_expression(lex, ctx);
            if (count < FOX_MAX_LITERAL_ELEM) {
                key_idxs[count] = k_idx;
                val_regs[count] = v_r;
                count++;
            }
            if (lex->cur.type == TOK_COMMA) fox_lex_advance(lex);
        } else {
            /* Guarantee forward progress on unexpected tokens inside {} */
            fox_lex_advance(lex);
        }
    }
    if (lex->cur.type == TOK_RBRACE) fox_lex_advance(lex);

    emit_op(ctx, OP_BUILD_PACK);
    emit_op(ctx, r);
    emit_op(ctx, count);
    for (int i = 0; i < count; i++) {
        emit_op(ctx, key_idxs[i]);
        emit_op(ctx, val_regs[i]);
    }
    ctx->reg_types[r] = FOX_TYPE_PACK;
    return r;
}

/* Parse [elem0, elem1, ...] list literal */
static int parse_list_literal(FoxLexer* lex, FoxCompilerContext* ctx) {
    int r = alloc_reg(ctx);
    if (lex->cur.type == TOK_LBRACKET || lex->cur.type == TOK_LPAREN) {
        fox_lex_advance(lex);
    }

    int elem_regs[FOX_MAX_LITERAL_ELEM];
    int elem_count = 0;

    while (lex->cur.type != TOK_RBRACKET && lex->cur.type != TOK_RPAREN &&
           lex->cur.type != TOK_RBRACE && lex->cur.type != TOK_EOF) {
        while (lex->cur.type == TOK_NEWLINE) fox_lex_advance(lex);
        if (lex->cur.type == TOK_RBRACKET || lex->cur.type == TOK_RPAREN ||
            lex->cur.type == TOK_RBRACE || lex->cur.type == TOK_EOF) {
            break;
        }

        int prev_pos = lex->pos;
        int val_r = parse_expression(lex, ctx);
        if (elem_count < FOX_MAX_LITERAL_ELEM) {
            elem_regs[elem_count++] = val_r;
        }
        if (lex->cur.type == TOK_COMMA) {
            fox_lex_advance(lex);
        } else if (lex->pos == prev_pos) {
            /* Guarantee forward progress on malformed tokens */
            fox_lex_advance(lex);
        }
        while (lex->cur.type == TOK_NEWLINE) fox_lex_advance(lex);
    }
    if (lex->cur.type == TOK_RBRACKET || lex->cur.type == TOK_RPAREN) {
        fox_lex_advance(lex);
    }

    int cap_c = add_num_const(ctx, (double)(elem_count > 0 ? elem_count : 16));
    emit_op(ctx, OP_PACK_NEW);
    emit_op(ctx, cap_c);
    emit_op(ctx, r);
    emit_op(ctx, elem_count);
    for (int i = 0; i < elem_count; i++) {
        emit_op(ctx, elem_regs[i]);
    }
    ctx->reg_types[r] = FOX_TYPE_LIST;
    return r;
}

/* Shared call argument parser: consumes '(' ... ')' and returns argc */
static int parse_call_args(FoxLexer* lex, FoxCompilerContext* ctx, int* arg_regs) {
    if (lex->cur.type == TOK_LPAREN) fox_lex_advance(lex);
    int argc = 0;
    while (lex->cur.type != TOK_RPAREN && lex->cur.type != TOK_EOF) {
        while (lex->cur.type == TOK_NEWLINE) fox_lex_advance(lex);
        if (lex->cur.type == TOK_RPAREN) break;
        int prev_pos = lex->pos;
        int ar = parse_expression(lex, ctx);
        if (argc < FOX_MAX_PARAMS) arg_regs[argc++] = ar;
        if (lex->cur.type == TOK_COMMA) fox_lex_advance(lex);
        else if (lex->pos == prev_pos) fox_lex_advance(lex);
        while (lex->cur.type == TOK_NEWLINE) fox_lex_advance(lex);
    }
    if (lex->cur.type == TOK_RPAREN) fox_lex_advance(lex);
    return argc;
}

/* Shared user-function / forward-call / native-bind call emitter */
static int emit_user_or_bind_call(FoxCompilerContext* ctx, const char* name, const int* arg_regs, int argc) {
    int r = alloc_reg(ctx);
    int fn_idx = find_function(ctx, name);
    if (fn_idx >= 0) {
        for (int i = 0; i < argc && i < ctx->funcs[fn_idx].param_count; i++) {
            FoxType exp_t = ctx->funcs[fn_idx].param_types[i];
            FoxType act_t = (arg_regs[i] >= 0 && arg_regs[i] < FOX_MAX_REGS) ? ctx->reg_types[arg_regs[i]] : FOX_TYPE_ANY;
            if (!fox_types_compatible(exp_t, act_t)) {
                char msg[96];
                snprintf(msg, sizeof(msg), "argument %d of '%s'", i + 1, name);
                record_type_error(ctx, 0, msg, exp_t, act_t);
            }
        }
        ctx->reg_types[r] = ctx->funcs[fn_idx].return_type;
        emit_op(ctx, OP_CALL);
        emit_op(ctx, ctx->funcs[fn_idx].addr);
        emit_op(ctx, argc);
        emit_op(ctx, r);
    } else {
        int op_pos = ctx->inst_len;
        int s_idx = add_str_const(ctx, name);
        emit_op(ctx, OP_BIND_CALL);
        int addr_pos = ctx->inst_len;
        emit_op(ctx, s_idx);
        emit_op(ctx, argc);
        emit_op(ctx, r);
        if (ctx->forward_call_count < FOX_MAX_FUNCS * 4) {
            int fc = ctx->forward_call_count++;
            ctx->forward_calls[fc].opcode_pos = op_pos;
            ctx->forward_calls[fc].addr_pos = addr_pos;
            fox_copy_str(ctx->forward_calls[fc].name, name, sizeof(ctx->forward_calls[fc].name));
        }
    }
    for (int i = 0; i < argc; i++) emit_op(ctx, arg_regs[i]);
    return r;
}

/* Postfix chaining: .member and [index] */
static int parse_postfix(FoxLexer* lex, FoxCompilerContext* ctx, int base_reg) {
    int cur_reg = base_reg;
    while (lex->cur.type == TOK_LBRACKET || lex->cur.type == TOK_DOT) {
        if (lex->cur.type == TOK_LBRACKET) {
            fox_lex_advance(lex);
            int idx_reg = parse_expression(lex, ctx);
            if (lex->cur.type == TOK_RBRACKET) fox_lex_advance(lex);
            int dst = alloc_reg(ctx);
            emit_op(ctx, OP_PACK_GET);
            emit_op(ctx, dst);
            emit_op(ctx, cur_reg);
            emit_op(ctx, idx_reg);
            cur_reg = dst;
        } else {
            fox_lex_advance(lex);
            if (lex->cur.type != TOK_IDENT && lex->cur.type != TOK_STRING) break;
            int key_idx = add_str_const(ctx, lex->cur.text);
            fox_lex_advance(lex);
            if (lex->cur.type == TOK_LPAREN) {
                int arg_regs[FOX_MAX_PARAMS];
                int argc = parse_call_args(lex, ctx, arg_regs);
                int dst = alloc_reg(ctx);
                emit_op(ctx, OP_BIND_CALL);
                emit_op(ctx, key_idx); emit_op(ctx, argc); emit_op(ctx, dst);
                for (int i = 0; i < argc; i++) emit_op(ctx, arg_regs[i]);
                cur_reg = dst;
            } else {
                int dst = alloc_reg(ctx);
                emit_op(ctx, OP_GET_MEMBER);
                emit_op(ctx, dst); emit_op(ctx, cur_reg); emit_op(ctx, key_idx);
                cur_reg = dst;
            }
        }
    }
    return cur_reg;
}

/* Primary expression parsing */
static int parse_primary(FoxLexer* lex, FoxCompilerContext* ctx) {
    /* Number */
    if (lex->cur.type == TOK_NUMBER) {
        int r = alloc_reg(ctx);
        int c = add_num_const(ctx, lex->cur.num_val);
        emit_op(ctx, OP_LOAD_CONST);
        emit_op(ctx, r);
        emit_op(ctx, c);
        ctx->reg_types[r] = strchr(lex->cur.text, '.') ? FOX_TYPE_NUM : FOX_TYPE_INT;
        fox_lex_advance(lex);
        return r;
    }

    /* String */
    if (lex->cur.type == TOK_STRING) {
        int r = alloc_reg(ctx);
        int s = add_str_const(ctx, lex->cur.text);
        emit_op(ctx, OP_LOAD_STR);
        emit_op(ctx, r);
        emit_op(ctx, s);
        ctx->reg_str_idx[r] = s;
        ctx->reg_types[r] = FOX_TYPE_STR;
        fox_lex_advance(lex);
        return r;
    }

    /* Booleans and blank */
    if (lex->cur.type == TOK_KW_AYE) {
        int r = alloc_reg(ctx);
        int c = add_num_const(ctx, 1.0);
        emit_op(ctx, OP_LOAD_CONST);
        emit_op(ctx, r);
        emit_op(ctx, c);
        ctx->reg_types[r] = FOX_TYPE_BOOL;
        fox_lex_advance(lex);
        return r;
    }
    if (lex->cur.type == TOK_KW_NAY || lex->cur.type == TOK_KW_BLANK) {
        FoxType bt = (lex->cur.type == TOK_KW_NAY) ? FOX_TYPE_BOOL : FOX_TYPE_ANY;
        int r = alloc_reg(ctx);
        int c = add_num_const(ctx, 0.0);
        emit_op(ctx, OP_LOAD_CONST);
        emit_op(ctx, r);
        emit_op(ctx, c);
        ctx->reg_types[r] = bt;
        fox_lex_advance(lex);
        return r;
    }

    /* User input: ask "Prompt: " */
    if (lex->cur.type == TOK_KW_ASK) {
        int r = alloc_reg(ctx);
        fox_lex_advance(lex);
        int p_idx = -1;
        if (lex->cur.type == TOK_STRING) {
            p_idx = add_str_const(ctx, lex->cur.text);
            fox_lex_advance(lex);
        } else {
            p_idx = add_str_const(ctx, "> ");
        }
        emit_op(ctx, OP_ASK);
        emit_op(ctx, r);
        emit_op(ctx, p_idx);
        return r;
    }

    /* Parenthesized expression */
    if (lex->cur.type == TOK_LPAREN) {
        fox_lex_advance(lex);
        int expr_r = parse_expression(lex, ctx);
        if (lex->cur.type == TOK_RPAREN) fox_lex_advance(lex);
        return parse_postfix(lex, ctx, expr_r);
    }

    /* Object literal: { k: v } */
    if (lex->cur.type == TOK_LBRACE) {
        int r = parse_pack_object(lex, ctx);
        return parse_postfix(lex, ctx, r);
    }

    /* Pack keyword: pack { k: v } or pack [1, 2] or pack(16) */
    if (lex->cur.type == TOK_KW_PACK) {
        fox_lex_advance(lex);
        if (lex->cur.type == TOK_LBRACE) {
            int r = parse_pack_object(lex, ctx);
            return parse_postfix(lex, ctx, r);
        }
        if (lex->cur.type == TOK_LBRACKET || lex->cur.type == TOK_LPAREN) {
            int r = parse_list_literal(lex, ctx);
            return parse_postfix(lex, ctx, r);
        }
        int r = alloc_reg(ctx);
        int cap_c = add_num_const(ctx, 16.0);
        emit_op(ctx, OP_PACK_NEW);
        emit_op(ctx, cap_c);
        emit_op(ctx, r);
        emit_op(ctx, 0);
        return r;
    }

    /* List literal: [1, 2, 3] */
    if (lex->cur.type == TOK_LBRACKET) {
        int r = parse_list_literal(lex, ctx);
        return parse_postfix(lex, ctx, r);
    }

    /* Identifiers, Function Calls, Built-ins, and Member/Index access */
    if (lex->cur.type == TOK_IDENT) {
        char name[FOX_MAX_IDENT_LEN];
        fox_copy_str(name, lex->cur.text, sizeof(name));
        fox_lex_advance(lex);

        /* Built-in constant pi */
        if (strcmp(name, "pi") == 0 && lex->cur.type != TOK_LPAREN) {
            int r = alloc_reg(ctx);
            int c = add_num_const(ctx, 3.14159265358979323846);
            emit_op(ctx, OP_LOAD_CONST);
            emit_op(ctx, r);
            emit_op(ctx, c);
            return r;
        }

        /* Function or built-in call */
        if (lex->cur.type == TOK_LPAREN) {
            int arg_regs[FOX_MAX_PARAMS];
            int argc = parse_call_args(lex, ctx, arg_regs);
            int r = alloc_reg(ctx);

            static const struct { const char* name; int op; } unary_builtins[] = {
                {"sin", OP_SIN}, {"cos", OP_COS}, {"sqrt", OP_SQRT},
                {"abs", OP_ABS}, {"floor", OP_FLOOR}, {"ceil", OP_CEIL}, {"len", OP_PACK_LEN}
            };
            for (size_t i = 0; i < sizeof(unary_builtins) / sizeof(unary_builtins[0]); i++) {
                if (strcmp(name, unary_builtins[i].name) == 0 && argc >= 1) {
                    emit_op(ctx, unary_builtins[i].op); emit_op(ctx, r); emit_op(ctx, arg_regs[0]);
                    return r;
                }
            }
            if (strcmp(name, "round") == 0 && argc >= 1) {
                int digits_r = (argc >= 2) ? arg_regs[1] : alloc_reg(ctx);
                if (argc < 2) {
                    int zc = add_num_const(ctx, 0.0);
                    emit_op(ctx, OP_LOAD_CONST); emit_op(ctx, digits_r); emit_op(ctx, zc);
                }
                emit_op(ctx, OP_ROUND); emit_op(ctx, r); emit_op(ctx, arg_regs[0]); emit_op(ctx, digits_r);
                return r;
            }
            if (strcmp(name, "min") == 0 && argc >= 2) {
                emit_op(ctx, OP_MIN); emit_op(ctx, r); emit_op(ctx, arg_regs[0]); emit_op(ctx, arg_regs[1]);
                return r;
            }
            if (strcmp(name, "max") == 0 && argc >= 2) {
                emit_op(ctx, OP_MAX); emit_op(ctx, r); emit_op(ctx, arg_regs[0]); emit_op(ctx, arg_regs[1]);
                return r;
            }
            if (strcmp(name, "rnd") == 0) { emit_op(ctx, OP_RND); emit_op(ctx, r); return r; }
            if (strcmp(name, "time") == 0) { emit_op(ctx, OP_GET_TIME); emit_op(ctx, r); return r; }

            return parse_postfix(lex, ctx, emit_user_or_bind_call(ctx, name, arg_regs, argc));
        }

        /* First-class function reference (for spawn(fn, arg...)) */
        {
            int fn_idx = find_function(ctx, name);
            if (fn_idx >= 0) {
                int r = alloc_reg(ctx);
                int c = add_num_const(ctx, (double)fn_idx);
                emit_op(ctx, OP_LOAD_CONST);
                emit_op(ctx, r);
                emit_op(ctx, c);
                ctx->reg_types[r] = FOX_TYPE_INT;
                return r;
            }
        }

        /* Variable read */
        int r = alloc_reg(ctx);
        int v = get_var_index(ctx, name);
        emit_op(ctx, OP_LOAD_VAR);
        emit_op(ctx, r);
        emit_op(ctx, v);
        if (v >= 0 && v < FOX_MAX_VARS) {
            ctx->reg_str_idx[r] = ctx->var_str_idx[v];
            ctx->reg_types[r] = ctx->var_types[v];
        }
        return parse_postfix(lex, ctx, r);
    }

    /* Fallback default 0 */
    int r = alloc_reg(ctx);
    int c = add_num_const(ctx, 0.0);
    emit_op(ctx, OP_LOAD_CONST);
    emit_op(ctx, r);
    emit_op(ctx, c);
    return r;
}

/* Unary operators (-x, +x, !x, deny x) */
static int parse_unary(FoxLexer* lex, FoxCompilerContext* ctx) {
    if (lex->cur.type == TOK_MINUS) {
        fox_lex_advance(lex);
        int rhs = parse_unary(lex, ctx);
        int r = alloc_reg(ctx);
        int zero = alloc_reg(ctx);
        int c = add_num_const(ctx, 0.0);
        emit_op(ctx, OP_LOAD_CONST); emit_op(ctx, zero); emit_op(ctx, c);
        emit_op(ctx, OP_SUB); emit_op(ctx, r); emit_op(ctx, zero); emit_op(ctx, rhs);
        ctx->reg_types[r] = (rhs >= 0 && rhs < FOX_MAX_REGS) ? ctx->reg_types[rhs] : FOX_TYPE_NUM;
        return r;
    }
    if (lex->cur.type == TOK_PLUS) {
        fox_lex_advance(lex);
        return parse_unary(lex, ctx);
    }
    if (lex->cur.type == TOK_KW_DENY) {
        fox_lex_advance(lex);
        int rhs = parse_unary(lex, ctx);
        int r = alloc_reg(ctx);
        int zero = alloc_reg(ctx);
        int c = add_num_const(ctx, 0.0);
        emit_op(ctx, OP_LOAD_CONST); emit_op(ctx, zero); emit_op(ctx, c);
        emit_op(ctx, OP_CMP_EQ); emit_op(ctx, r); emit_op(ctx, rhs); emit_op(ctx, zero);
        ctx->reg_types[r] = FOX_TYPE_BOOL;
        return r;
    }
    return parse_primary(lex, ctx);
}

static int is_next_token_string(FoxLexer* lex) {
    int p = lex->pos;
    while (lex->src[p] == ' ' || lex->src[p] == '\t' || lex->src[p] == '\r') p++;
    return (lex->src[p] == '"' || lex->src[p] == '\'');
}

/* Precedence-climbing binary expression parser (either < also < ==/!= < </> <=/>= < +/- < * / %) */
static int binop_info(FoxTokenType t, int* out_op) {
    switch (t) {
        case TOK_KW_EITHER: *out_op = OP_ADD;    return 1;
        case TOK_KW_ALSO:   *out_op = OP_MUL;    return 2;
        case TOK_EQEQ:      *out_op = OP_CMP_EQ; return 3;
        case TOK_NOTEQ:     *out_op = OP_CMP_NE; return 3;
        case TOK_LT:        *out_op = OP_CMP_LT; return 4;
        case TOK_LTEQ:      *out_op = OP_CMP_LE; return 4;
        case TOK_GT:        *out_op = OP_CMP_GT; return 4;
        case TOK_GTEQ:      *out_op = OP_CMP_GE; return 4;
        case TOK_PLUS:      *out_op = OP_ADD;    return 5;
        case TOK_MINUS:     *out_op = OP_SUB;    return 5;
        case TOK_STAR:      *out_op = OP_MUL;    return 6;
        case TOK_SLASH:     *out_op = OP_DIV;    return 6;
        case TOK_PERCENT:   *out_op = OP_MOD;    return 6;
        default: return 0;
    }
}

static int parse_binary(FoxLexer* lex, FoxCompilerContext* ctx, int min_prec) {
    int left = parse_unary(lex, ctx);
    int op_code = 0;
    int prec;
    while ((prec = binop_info(lex->cur.type, &op_code)) >= min_prec) {
        if (lex->cur.type == TOK_PLUS &&
            ((left >= 0 && left < FOX_MAX_REGS && ctx->reg_str_idx[left] >= 0) ||
             is_next_token_string(lex))) {
            break;
        }
        FoxTokenType op_tok = lex->cur.type;
        fox_lex_advance(lex);
        int right = parse_binary(lex, ctx, prec + 1);
        int r = alloc_reg(ctx);
        emit_op(ctx, op_code); emit_op(ctx, r); emit_op(ctx, left); emit_op(ctx, right);
        FoxType lt = (left >= 0 && left < FOX_MAX_REGS) ? ctx->reg_types[left] : FOX_TYPE_ANY;
        FoxType rt = (right >= 0 && right < FOX_MAX_REGS) ? ctx->reg_types[right] : FOX_TYPE_ANY;
        if (op_tok == TOK_EQEQ || op_tok == TOK_NOTEQ || op_tok == TOK_LT || op_tok == TOK_LTEQ ||
            op_tok == TOK_GT || op_tok == TOK_GTEQ || op_tok == TOK_KW_ALSO || op_tok == TOK_KW_EITHER) {
            ctx->reg_types[r] = FOX_TYPE_BOOL;
        } else if (op_tok == TOK_SLASH || lt == FOX_TYPE_NUM || rt == FOX_TYPE_NUM) {
            ctx->reg_types[r] = FOX_TYPE_NUM;
        } else if (lt == FOX_TYPE_INT && rt == FOX_TYPE_INT) {
            ctx->reg_types[r] = FOX_TYPE_INT;
        }
        left = r;
    }
    return left;
}

static int parse_expression(FoxLexer* lex, FoxCompilerContext* ctx) {
    if (ctx->parse_depth >= FOX_MAX_PARSE_DEPTH) {
        if (!ctx->has_type_error) {
            ctx->has_type_error = 1;
            fox_copy_str(ctx->type_err_msg, "Maximum parser recursion depth exceeded", sizeof(ctx->type_err_msg));
        }
        return 0;
    }
    ctx->parse_depth++;
    int res = parse_binary(lex, ctx, 1);
    ctx->parse_depth--;
    return res;
}

/* Parse an indented block strictly nested deeper than header_col */
static void parse_indented_block(FoxLexer* lex, FoxCompilerContext* ctx, int header_col, int stop_on_alt_otherwise) {
    if (ctx->parse_depth >= FOX_MAX_PARSE_DEPTH) {
        if (!ctx->has_type_error) {
            ctx->has_type_error = 1;
            fox_copy_str(ctx->type_err_msg, "Maximum parser recursion depth exceeded", sizeof(ctx->type_err_msg));
        }
        return;
    }
    ctx->parse_depth++;
    while (lex->cur.type == TOK_NEWLINE) fox_lex_advance(lex);
    if (lex->cur.type == TOK_EOF || lex->cur.col <= header_col) {
        ctx->parse_depth--;
        return;
    }
    int body_indent = lex->cur.col;
    while (lex->cur.type != TOK_EOF && !ctx->has_type_error &&
           lex->cur.col >= body_indent && lex->cur.col > header_col) {
        if (stop_on_alt_otherwise &&
            (lex->cur.type == TOK_KW_OTHERWISE || lex->cur.type == TOK_KW_ALT)) {
            break;
        }
        int prev_pos = lex->pos;
        ctx->next_reg = 0;
        parse_statement(lex, ctx);
        while (lex->cur.type == TOK_NEWLINE) fox_lex_advance(lex);
        if (lex->pos == prev_pos && lex->cur.type != TOK_EOF) {
            fox_lex_advance(lex);
        }
    }
    ctx->parse_depth--;
}

/* Statement Parser */
static void parse_statement(FoxLexer* lex, FoxCompilerContext* ctx) {
    while (lex->cur.type == TOK_NEWLINE) fox_lex_advance(lex);
    if (lex->cur.type == TOK_EOF) return;

    /* say expr */
    if (lex->cur.type == TOK_KW_SAY) {
        fox_lex_advance(lex);
        if (lex->cur.type == TOK_NEWLINE || lex->cur.type == TOK_EOF) {
            int s = add_str_const(ctx, "");
            emit_op(ctx, OP_PRINT);
            emit_op(ctx, 1);
            emit_op(ctx, s);
            return;
        }
        while (lex->cur.type != TOK_NEWLINE && lex->cur.type != TOK_EOF) {
            if (lex->cur.type == TOK_STRING) {
                int s = add_str_const(ctx, lex->cur.text);
                fox_lex_advance(lex);
                if (lex->cur.type == TOK_PLUS) {
                    fox_lex_advance(lex);
                    emit_op(ctx, OP_PRINT_RAW);
                    emit_op(ctx, 1);
                    emit_op(ctx, s);
                    continue;
                } else {
                    emit_op(ctx, OP_PRINT);
                    emit_op(ctx, 1);
                    emit_op(ctx, s);
                    break;
                }
            } else {
                int r = parse_expression(lex, ctx);
                int is_str = (r >= 0 && r < FOX_MAX_REGS && ctx->reg_str_idx[r] >= 0) ? 1 : 0;
                int arg = is_str ? ctx->reg_str_idx[r] : r;
                if (lex->cur.type == TOK_PLUS) {
                    fox_lex_advance(lex);
                    emit_op(ctx, OP_PRINT_RAW);
                    emit_op(ctx, is_str);
                    emit_op(ctx, arg);
                    continue;
                } else {
                    emit_op(ctx, OP_PRINT);
                    emit_op(ctx, is_str);
                    emit_op(ctx, arg);
                    break;
                }
            }
        }
        return;
    }

    /* guard assertion */
    if (lex->cur.type == TOK_KW_GUARD) {
        fox_lex_advance(lex);
        int cond_r = parse_expression(lex, ctx);
        emit_op(ctx, OP_GUARD);
        emit_op(ctx, cond_r);
        return;
    }

    /* fuse module import (gracefully skip import directive in standalone C) */
    if (lex->cur.type == TOK_KW_FUSE) {
        fox_lex_advance(lex);
        while (lex->cur.type != TOK_NEWLINE && lex->cur.type != TOK_EOF) {
            fox_lex_advance(lex);
        }
        return;
    }

    /* mold Blueprint { ... } */
    if (lex->cur.type == TOK_KW_MOLD) {
        int header_col = lex->cur.col;
        fox_lex_advance(lex);
        while (lex->cur.type != TOK_NEWLINE && lex->cur.type != TOK_LBRACE && lex->cur.type != TOK_EOF) {
            fox_lex_advance(lex);
        }
        if (lex->cur.type == TOK_LBRACE) {
            fox_lex_advance(lex);
            while (lex->cur.type != TOK_RBRACE && lex->cur.type != TOK_EOF) {
                fox_lex_advance(lex);
            }
            if (lex->cur.type == TOK_RBRACE) fox_lex_advance(lex);
        } else {
            while (lex->cur.type == TOK_NEWLINE) fox_lex_advance(lex);
            while (lex->cur.type != TOK_EOF && lex->cur.col > header_col) {
                fox_lex_advance(lex);
            }
        }
        return;
    }

    /* trap ... otherwise ... */
    if (lex->cur.type == TOK_KW_TRAP) {
        int header_col = lex->cur.col;
        fox_lex_advance(lex);
        int setup_ip = ctx->inst_len;
        emit_op(ctx, OP_SETUP_TRAP);
        emit_op(ctx, 0); /* catch_ip placeholder */

        parse_indented_block(lex, ctx, header_col, 1);
        emit_op(ctx, OP_POP_TRAP);

        int end_jump_ip = ctx->inst_len;
        emit_op(ctx, OP_JUMP);
        emit_op(ctx, 0); /* end_ip placeholder */

        ctx->inst[setup_ip + 1] = ctx->inst_len; /* catch_ip */

        while (lex->cur.type == TOK_NEWLINE) fox_lex_advance(lex);
        if (lex->cur.type == TOK_KW_OTHERWISE) {
            int oth_col = lex->cur.col;
            fox_lex_advance(lex);
            parse_indented_block(lex, ctx, oth_col, 0);
        }

        ctx->inst[end_jump_ip + 1] = ctx->inst_len;
        return;
    }

    /* Variable declaration: lock x = expr, shift x = expr */
    if (lex->cur.type == TOK_KW_LOCK || lex->cur.type == TOK_KW_SHIFT) {
        fox_lex_advance(lex);
        if (lex->cur.type == TOK_IDENT) {
            char name[FOX_MAX_IDENT_LEN];
            fox_copy_str(name, lex->cur.text, sizeof(name));
            fox_lex_advance(lex);
            if (lex->cur.type == TOK_EQUAL) {
                fox_lex_advance(lex);
                int r = parse_expression(lex, ctx);
                int v = get_var_index(ctx, name);
                if (v >= 0 && v < FOX_MAX_VARS && r >= 0 && r < FOX_MAX_REGS) {
                    ctx->var_str_idx[v] = ctx->reg_str_idx[r];
                }
                emit_op(ctx, OP_STORE_VAR);
                emit_op(ctx, v);
                emit_op(ctx, r);
            }
        }
        return;
    }

    /* Function definition: act name(p1, p2) ... emit expr */
    if (lex->cur.type == TOK_KW_ACT) {
        int header_col = lex->cur.col;
        fox_lex_advance(lex);
        if (lex->cur.type == TOK_IDENT) {
            char fname[FOX_MAX_IDENT_LEN];
            fox_copy_str(fname, lex->cur.text, sizeof(fname));
            fox_lex_advance(lex);

            int jump_over_ip = ctx->inst_len;
            emit_op(ctx, OP_JUMP);
            emit_op(ctx, 0); /* placeholder */

            int fn_addr = ctx->inst_len;
            int fn_idx = -1;
            if (ctx->func_count < FOX_MAX_FUNCS) {
                fn_idx = ctx->func_count++;
                fox_copy_str(ctx->funcs[fn_idx].name, fname, FOX_MAX_IDENT_LEN);
                ctx->funcs[fn_idx].addr = fn_addr;
                ctx->funcs[fn_idx].param_count = 0;
            }

            /* Parameters (with optional `: Type`) */
            if (lex->cur.type == TOK_LPAREN) {
                fox_lex_advance(lex);
                while (lex->cur.type == TOK_IDENT && fn_idx >= 0 && ctx->funcs[fn_idx].param_count < FOX_MAX_PARAMS) {
                    int p = ctx->funcs[fn_idx].param_count++;
                    fox_copy_str(ctx->funcs[fn_idx].params[p], lex->cur.text, FOX_MAX_IDENT_LEN);
                    ctx->funcs[fn_idx].param_types[p] = FOX_TYPE_ANY;
                    fox_lex_advance(lex);
                    if (lex->cur.type == TOK_COLON) {
                        fox_lex_advance(lex);
                        ctx->funcs[fn_idx].param_types[p] = parse_type_token(lex);
                    }
                    if (lex->cur.type == TOK_COMMA) fox_lex_advance(lex);
                }
                if (lex->cur.type == TOK_RPAREN) fox_lex_advance(lex);
            }

            /* Optional return type annotation: `-> Type` or `: Type` */
            FoxType ret_t = FOX_TYPE_ANY;
            if (lex->cur.type == TOK_ARROW || lex->cur.type == TOK_COLON) {
                fox_lex_advance(lex);
                ret_t = parse_type_token(lex);
            }
            if (fn_idx >= 0) ctx->funcs[fn_idx].return_type = ret_t;

            /* Bind parameters to function arguments */
            if (fn_idx >= 0) {
                for (int i = 0; i < ctx->funcs[fn_idx].param_count; i++) {
                    int v = get_var_index(ctx, ctx->funcs[fn_idx].params[i]);
                    if (v >= 0 && v < FOX_MAX_VARS) {
                        ctx->var_str_idx[v] = -1;
                        ctx->var_types[v] = ctx->funcs[fn_idx].param_types[i];
                    }
                    emit_op(ctx, OP_STORE_VAR);
                    emit_op(ctx, v);
                    emit_op(ctx, i);
                }
            }

            /* Function body */
            FoxType prev_ret = ctx->current_fn_ret_type;
            ctx->current_fn_ret_type = ret_t;
            ctx->in_func++;
            parse_indented_block(lex, ctx, header_col, 0);

            /* Fallback default return 0 if no explicit emit hit at end */
            int r = alloc_reg(ctx);
            int c = add_num_const(ctx, 0.0);
            emit_op(ctx, OP_LOAD_CONST); emit_op(ctx, r); emit_op(ctx, c);
            emit_op(ctx, OP_RETURN); emit_op(ctx, r);

            ctx->in_func--;
            ctx->current_fn_ret_type = prev_ret;

            /* Backpatch jump over function body */
            ctx->inst[jump_over_ip + 1] = ctx->inst_len;
        }
        return;
    }

    /* emit expr (top level emit or function return) */
    if (lex->cur.type == TOK_KW_EMIT) {
        fox_lex_advance(lex);
        int r = 0;
        if (lex->cur.type != TOK_NEWLINE && lex->cur.type != TOK_EOF) {
            r = parse_expression(lex, ctx);
        } else {
            r = alloc_reg(ctx);
            int c = add_num_const(ctx, 0.0);
            emit_op(ctx, OP_LOAD_CONST); emit_op(ctx, r); emit_op(ctx, c);
        }
        if (ctx->in_func > 0) {
            FoxType act_t = (r >= 0 && r < FOX_MAX_REGS) ? ctx->reg_types[r] : FOX_TYPE_ANY;
            if (ctx->current_fn_ret_type != FOX_TYPE_ANY && ctx->current_fn_ret_type != FOX_TYPE_VOID &&
                !fox_types_compatible(ctx->current_fn_ret_type, act_t)) {
                record_type_error(ctx, lex->cur.line, "return value", ctx->current_fn_ret_type, act_t);
            }
            emit_op(ctx, OP_RETURN);
            emit_op(ctx, r);
        } else {
            emit_op(ctx, OP_EMIT);
            emit_op(ctx, r);
        }
        return;
    }

    /* Branching: pick cond ... alt cond ... otherwise ... */
    if (lex->cur.type == TOK_KW_PICK) {
        int header_col = lex->cur.col;
        fox_lex_advance(lex);
        int cond_r = parse_expression(lex, ctx);
        int jump_false_ip = ctx->inst_len;
        emit_op(ctx, OP_JUMP_IF_FALSE);
        emit_op(ctx, cond_r);
        emit_op(ctx, 0); /* placeholder */

        int end_jumps[32];
        int end_jump_count = 0;

        parse_indented_block(lex, ctx, header_col, 1);

        emit_op(ctx, OP_JUMP);
        if (end_jump_count < 32) end_jumps[end_jump_count++] = ctx->inst_len;
        emit_op(ctx, 0); /* placeholder */

        ctx->inst[jump_false_ip + 2] = ctx->inst_len;

        /* Parse zero or more 'alt' branches at the same or inner indent */
        while (lex->cur.type == TOK_NEWLINE) fox_lex_advance(lex);
        while (lex->cur.type == TOK_KW_ALT && lex->cur.col >= header_col) {
            int alt_col = lex->cur.col;
            fox_lex_advance(lex);
            int alt_cond = parse_expression(lex, ctx);
            int alt_false_ip = ctx->inst_len;
            emit_op(ctx, OP_JUMP_IF_FALSE);
            emit_op(ctx, alt_cond);
            emit_op(ctx, 0); /* placeholder */

            parse_indented_block(lex, ctx, alt_col, 1);

            emit_op(ctx, OP_JUMP);
            if (end_jump_count < 32) end_jumps[end_jump_count++] = ctx->inst_len;
            emit_op(ctx, 0); /* placeholder */

            ctx->inst[alt_false_ip + 2] = ctx->inst_len;
            while (lex->cur.type == TOK_NEWLINE) fox_lex_advance(lex);
        }

        /* Parse optional 'otherwise' branch */
        if (lex->cur.type == TOK_KW_OTHERWISE && lex->cur.col >= header_col) {
            int oth_col = lex->cur.col;
            fox_lex_advance(lex);
            parse_indented_block(lex, ctx, oth_col, 0);
        }

        int exit_ip = ctx->inst_len;
        for (int j = 0; j < end_jump_count; j++) {
            ctx->inst[end_jumps[j]] = exit_ip;
        }
        return;
    }

    /* Counted loop: cycle var in limit_expr */
    if (lex->cur.type == TOK_KW_CYCLE) {
        int header_col = lex->cur.col;
        fox_lex_advance(lex);
        char loop_var[FOX_MAX_IDENT_LEN];
        if (lex->cur.type == TOK_IDENT) {
            fox_copy_str(loop_var, lex->cur.text, sizeof(loop_var));
            fox_lex_advance(lex);
        } else {
            fox_copy_str(loop_var, "__cycle_i", sizeof(loop_var));
        }
        if (lex->cur.type == TOK_IDENT && strcmp(lex->cur.text, "in") == 0) {
            fox_lex_advance(lex);
        }
        int limit_r = parse_expression(lex, ctx);

        int depth = ctx->loop_depth < 64 ? ctx->loop_depth++ : 63;
        char lim_name[FOX_MAX_IDENT_LEN];
        snprintf(lim_name, sizeof(lim_name), "__cycle_lim_%d", depth);
        int v_idx = get_var_index(ctx, loop_var);
        int lim_idx = get_var_index(ctx, lim_name);

        emit_op(ctx, OP_STORE_VAR); emit_op(ctx, lim_idx); emit_op(ctx, limit_r);
        int z_r = alloc_reg(ctx);
        int z_c = add_num_const(ctx, 0.0);
        emit_op(ctx, OP_LOAD_CONST); emit_op(ctx, z_r); emit_op(ctx, z_c);
        emit_op(ctx, OP_STORE_VAR); emit_op(ctx, v_idx); emit_op(ctx, z_r);

        int loop_start = ctx->inst_len;
        int cur_v_r = alloc_reg(ctx);
        int cur_lim_r = alloc_reg(ctx);
        int cmp_r = alloc_reg(ctx);
        emit_op(ctx, OP_LOAD_VAR); emit_op(ctx, cur_v_r); emit_op(ctx, v_idx);
        emit_op(ctx, OP_LOAD_VAR); emit_op(ctx, cur_lim_r); emit_op(ctx, lim_idx);
        emit_op(ctx, OP_CMP_LT); emit_op(ctx, cmp_r); emit_op(ctx, cur_v_r); emit_op(ctx, cur_lim_r);

        int jump_false_ip = ctx->inst_len;
        emit_op(ctx, OP_JUMP_IF_FALSE); emit_op(ctx, cmp_r); emit_op(ctx, 0);

        ctx->loop_continue_addr[depth] = loop_start;
        ctx->loop_break_count[depth] = 0;
        ctx->loop_continue_count[depth] = 0;

        parse_indented_block(lex, ctx, header_col, 0);

        int incr_ip = ctx->inst_len;
        int iv_r = alloc_reg(ctx);
        int one_r = alloc_reg(ctx);
        int next_r = alloc_reg(ctx);
        int one_c = add_num_const(ctx, 1.0);
        emit_op(ctx, OP_LOAD_VAR); emit_op(ctx, iv_r); emit_op(ctx, v_idx);
        emit_op(ctx, OP_LOAD_CONST); emit_op(ctx, one_r); emit_op(ctx, one_c);
        emit_op(ctx, OP_ADD); emit_op(ctx, next_r); emit_op(ctx, iv_r); emit_op(ctx, one_r);
        emit_op(ctx, OP_STORE_VAR); emit_op(ctx, v_idx); emit_op(ctx, next_r);
        emit_op(ctx, OP_JUMP); emit_op(ctx, loop_start);

        int loop_exit = ctx->inst_len;
        ctx->inst[jump_false_ip + 2] = loop_exit;

        for (int b = 0; b < ctx->loop_break_count[depth]; b++) {
            ctx->inst[ctx->loop_break_targets[depth][b]] = loop_exit;
        }
        for (int s = 0; s < ctx->loop_continue_count[depth]; s++) {
            ctx->inst[ctx->loop_continue_targets[depth][s]] = incr_ip;
        }
        if (ctx->loop_depth > 0) ctx->loop_depth--;
        return;
    }

    /* Pulse loop: pulse dt ... */
    if (lex->cur.type == TOK_KW_PULSE) {
        int header_col = lex->cur.col;
        fox_lex_advance(lex);
        char dt_var[FOX_MAX_IDENT_LEN];
        if (lex->cur.type == TOK_IDENT) {
            fox_copy_str(dt_var, lex->cur.text, sizeof(dt_var));
            fox_lex_advance(lex);
        } else {
            fox_copy_str(dt_var, "dt", sizeof(dt_var));
        }
        int dt_idx = get_var_index(ctx, dt_var);
        int loop_start = ctx->inst_len;
        int dt_r = alloc_reg(ctx);
        int dt_c = add_num_const(ctx, 0.016);
        emit_op(ctx, OP_LOAD_CONST); emit_op(ctx, dt_r); emit_op(ctx, dt_c);
        emit_op(ctx, OP_STORE_VAR); emit_op(ctx, dt_idx); emit_op(ctx, dt_r);

        int depth = ctx->loop_depth < 64 ? ctx->loop_depth++ : 63;
        ctx->loop_continue_addr[depth] = loop_start;
        ctx->loop_break_count[depth] = 0;
        ctx->loop_continue_count[depth] = 0;

        parse_indented_block(lex, ctx, header_col, 0);

        emit_op(ctx, OP_JUMP);
        emit_op(ctx, loop_start);

        int loop_exit = ctx->inst_len;
        for (int b = 0; b < ctx->loop_break_count[depth]; b++) {
            ctx->inst[ctx->loop_break_targets[depth][b]] = loop_exit;
        }
        for (int s = 0; s < ctx->loop_continue_count[depth]; s++) {
            ctx->inst[ctx->loop_continue_targets[depth][s]] = loop_start;
        }
        if (ctx->loop_depth > 0) ctx->loop_depth--;
        return;
    }

    /* While loop: spin cond ... */
    if (lex->cur.type == TOK_KW_SPIN) {
        int header_col = lex->cur.col;
        fox_lex_advance(lex);
        int loop_start = ctx->inst_len;
        int cond_r = parse_expression(lex, ctx);

        int jump_false_ip = ctx->inst_len;
        emit_op(ctx, OP_JUMP_IF_FALSE);
        emit_op(ctx, cond_r);
        emit_op(ctx, 0); /* placeholder */

        int depth = ctx->loop_depth < 64 ? ctx->loop_depth++ : 63;
        ctx->loop_continue_addr[depth] = loop_start;
        ctx->loop_break_count[depth] = 0;
        ctx->loop_continue_count[depth] = 0;

        parse_indented_block(lex, ctx, header_col, 0);

        /* Loop back */
        emit_op(ctx, OP_JUMP);
        emit_op(ctx, loop_start);

        int loop_exit = ctx->inst_len;
        ctx->inst[jump_false_ip + 2] = loop_exit;

        /* Backpatch any breaks/halts and skips */
        for (int b = 0; b < ctx->loop_break_count[depth]; b++) {
            ctx->inst[ctx->loop_break_targets[depth][b]] = loop_exit;
        }
        for (int s = 0; s < ctx->loop_continue_count[depth]; s++) {
            ctx->inst[ctx->loop_continue_targets[depth][s]] = loop_start;
        }
        if (ctx->loop_depth > 0) ctx->loop_depth--;
        return;
    }

    /* halt (break) */
    if (lex->cur.type == TOK_KW_HALT) {
        fox_lex_advance(lex);
        if (ctx->loop_depth > 0) {
            int depth = ctx->loop_depth - 1;
            if (ctx->loop_break_count[depth] < 32) {
                int count = ctx->loop_break_count[depth]++;
                emit_op(ctx, OP_JUMP);
                ctx->loop_break_targets[depth][count] = ctx->inst_len;
                emit_op(ctx, 0); /* placeholder to be patched */
            }
        } else {
            emit_op(ctx, OP_HALT);
        }
        return;
    }

    /* skip (continue) */
    if (lex->cur.type == TOK_KW_SKIP) {
        fox_lex_advance(lex);
        if (ctx->loop_depth > 0) {
            int depth = ctx->loop_depth - 1;
            if (ctx->loop_continue_count[depth] < 32) {
                int count = ctx->loop_continue_count[depth]++;
                emit_op(ctx, OP_JUMP);
                ctx->loop_continue_targets[depth][count] = ctx->inst_len;
                emit_op(ctx, ctx->loop_continue_addr[depth]);
            }
        }
        return;
    }

    /* Assignments, optional `: Type` annotation, member/array writes, and standalone calls */
    if (lex->cur.type == TOK_IDENT) {
        char name[FOX_MAX_IDENT_LEN];
        int stmt_line = lex->cur.line;
        fox_copy_str(name, lex->cur.text, sizeof(name));
        fox_lex_advance(lex);

        FoxType annot_type = FOX_TYPE_ANY;
        int has_annot = 0;
        if (lex->cur.type == TOK_COLON) {
            fox_lex_advance(lex);
            annot_type = parse_type_token(lex);
            has_annot = 1;
        }

        /* Direct variable assignment / compound assignment */
        if (lex->cur.type == TOK_EQUAL || is_compound_assign(lex->cur.type)) {
            FoxTokenType assign_op = lex->cur.type;
            fox_lex_advance(lex);
            int rhs_r = parse_expression(lex, ctx);
            int v = get_var_index(ctx, name);
            if (has_annot && v >= 0 && v < FOX_MAX_VARS) {
                ctx->var_types[v] = annot_type;
            }
            FoxType expected_t = (v >= 0 && v < FOX_MAX_VARS) ? ctx->var_types[v] : FOX_TYPE_ANY;
            FoxType actual_t = (rhs_r >= 0 && rhs_r < FOX_MAX_REGS) ? ctx->reg_types[rhs_r] : FOX_TYPE_ANY;
            if (assign_op == TOK_EQUAL && !fox_types_compatible(expected_t, actual_t)) {
                char msg[96];
                snprintf(msg, sizeof(msg), "variable '%s'", name);
                record_type_error(ctx, stmt_line, msg, expected_t, actual_t);
            }
            if (assign_op == TOK_EQUAL) {
                if (v >= 0 && v < FOX_MAX_VARS && rhs_r >= 0 && rhs_r < FOX_MAX_REGS) {
                    ctx->var_str_idx[v] = ctx->reg_str_idx[rhs_r];
                }
                emit_op(ctx, OP_STORE_VAR);
                emit_op(ctx, v);
                emit_op(ctx, rhs_r);
            } else {
                int cur_r = alloc_reg(ctx);
                int out_r = alloc_reg(ctx);
                emit_op(ctx, OP_LOAD_VAR); emit_op(ctx, cur_r); emit_op(ctx, v);
                emit_op(ctx, compound_op_code(assign_op));
                emit_op(ctx, out_r); emit_op(ctx, cur_r); emit_op(ctx, rhs_r);
                if (v >= 0 && v < FOX_MAX_VARS) ctx->var_str_idx[v] = -1;
                emit_op(ctx, OP_STORE_VAR); emit_op(ctx, v); emit_op(ctx, out_r);
            }
            return;
        }

        /* Array index write: name[idx] = expr */
        if (lex->cur.type == TOK_LBRACKET) {
            fox_lex_advance(lex);
            int idx_r = parse_expression(lex, ctx);
            if (lex->cur.type == TOK_RBRACKET) fox_lex_advance(lex);
            int v = get_var_index(ctx, name);
            int v_reg = alloc_reg(ctx);
            emit_op(ctx, OP_LOAD_VAR); emit_op(ctx, v_reg); emit_op(ctx, v);

            if (lex->cur.type == TOK_EQUAL || is_compound_assign(lex->cur.type)) {
                FoxTokenType assign_op = lex->cur.type;
                fox_lex_advance(lex);
                int val_r = parse_expression(lex, ctx);
                if (assign_op != TOK_EQUAL) {
                    int cur_r = alloc_reg(ctx);
                    int out_r = alloc_reg(ctx);
                    emit_op(ctx, OP_PACK_GET); emit_op(ctx, cur_r); emit_op(ctx, v_reg); emit_op(ctx, idx_r);
                    emit_op(ctx, compound_op_code(assign_op));
                    emit_op(ctx, out_r); emit_op(ctx, cur_r); emit_op(ctx, val_r);
                    val_r = out_r;
                }
                emit_op(ctx, OP_PACK_SET);
                emit_op(ctx, v_reg); emit_op(ctx, idx_r); emit_op(ctx, val_r);
                return;
            }
            return;
        }

        /* Member write or method call: name.member = expr or name.method(...) */
        if (lex->cur.type == TOK_DOT) {
            fox_lex_advance(lex);
            if (lex->cur.type == TOK_IDENT || lex->cur.type == TOK_STRING) {
                int key_idx = add_str_const(ctx, lex->cur.text);
                fox_lex_advance(lex);
                int v = get_var_index(ctx, name);
                int obj_reg = alloc_reg(ctx);
                emit_op(ctx, OP_LOAD_VAR); emit_op(ctx, obj_reg); emit_op(ctx, v);

                if (lex->cur.type == TOK_EQUAL || is_compound_assign(lex->cur.type)) {
                    FoxTokenType assign_op = lex->cur.type;
                    fox_lex_advance(lex);
                    int val_r = parse_expression(lex, ctx);
                    if (assign_op != TOK_EQUAL) {
                        int cur_r = alloc_reg(ctx);
                        int out_r = alloc_reg(ctx);
                        emit_op(ctx, OP_GET_MEMBER); emit_op(ctx, cur_r); emit_op(ctx, obj_reg); emit_op(ctx, key_idx);
                        emit_op(ctx, compound_op_code(assign_op));
                        emit_op(ctx, out_r); emit_op(ctx, cur_r); emit_op(ctx, val_r);
                        val_r = out_r;
                    }
                    emit_op(ctx, OP_SET_MEMBER);
                    emit_op(ctx, obj_reg); emit_op(ctx, key_idx); emit_op(ctx, val_r);
                    return;
                }
                if (lex->cur.type == TOK_LPAREN) {
                    int arg_regs[FOX_MAX_PARAMS];
                    int argc = parse_call_args(lex, ctx, arg_regs);
                    int dst = alloc_reg(ctx);
                    emit_op(ctx, OP_BIND_CALL);
                    emit_op(ctx, key_idx); emit_op(ctx, argc); emit_op(ctx, dst);
                    for (int i = 0; i < argc; i++) emit_op(ctx, arg_regs[i]);
                    return;
                }
            }
            return;
        }

        /* Standalone function call statement: fname(arg0, arg1, ...) */
        if (lex->cur.type == TOK_LPAREN) {
            int arg_regs[FOX_MAX_PARAMS];
            int argc = parse_call_args(lex, ctx, arg_regs);
            emit_user_or_bind_call(ctx, name, arg_regs, argc);
            return;
        }
    }

    /* Skip token if unhandled */
    fox_lex_advance(lex);
}

int fox_compile_source(const char* source, FoxCompilerContext* ctx, char* err_buf, size_t err_buf_size) {
    if (!ctx) {
        if (err_buf && err_buf_size > 0) snprintf(err_buf, err_buf_size, "Null compiler context");
        return -1;
    }
    if (!source || !*source) {
        if (err_buf && err_buf_size > 0) snprintf(err_buf, err_buf_size, "Empty source input");
        return -1;
    }

    fox_compiler_init(ctx);

    FoxLexer lex;
    fox_lexer_init(&lex, source);

    while (lex.cur.type != TOK_EOF && !ctx->has_type_error) {
        int prev_pos = lex.pos;
        ctx->next_reg = 0;
        parse_statement(&lex, ctx);
        while (lex.cur.type == TOK_NEWLINE) fox_lex_advance(&lex);
        if (lex.pos == prev_pos && lex.cur.type != TOK_EOF) {
            fox_lex_advance(&lex);
        }
    }

    /* Backpatch forward function calls */
    for (int i = 0; i < ctx->forward_call_count; i++) {
        int fn_idx = find_function(ctx, ctx->forward_calls[i].name);
        if (fn_idx >= 0) {
            ctx->inst[ctx->forward_calls[i].opcode_pos] = OP_CALL;
            ctx->inst[ctx->forward_calls[i].addr_pos] = ctx->funcs[fn_idx].addr;
        }
    }

    /* Append HALT instruction */
    emit_op(ctx, OP_HALT);
    if (ctx->has_type_error) {
        if (err_buf && err_buf_size > 0) snprintf(err_buf, err_buf_size, "%s", ctx->type_err_msg);
        return -1;
    }
    return 0;
}
