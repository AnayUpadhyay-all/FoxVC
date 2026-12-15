/**
 * FoxVC Direct C Code Generator (fox_codegen.c)
 * Translates FoxVC source code directly into standard ISO C99 code.
 * Emits all `act` functions at file scope (no GCC-only nested functions)
 * so output compiles cleanly on GCC, Clang, and MSVC (Windows).
 */

#include "fox_core.h"

typedef struct {
    char* buf;
    size_t size;
    size_t len;
    int indent;
} CCodeGenContext;

typedef struct {
    char name[FOX_MAX_IDENT_LEN];
    int is_string;
} CVarEntry;

typedef struct {
    CVarEntry vars[FOX_MAX_VARS];
    int count;
} CVarScope;

static void c_emit(CCodeGenContext* cg, const char* fmt, ...) {
    if (cg->len >= cg->size) return;
    va_list args;
    va_start(args, fmt);
    int written = vsnprintf(cg->buf + cg->len, cg->size - cg->len, fmt, args);
    va_end(args);
    if (written > 0) {
        if (cg->len + (size_t)written >= cg->size) {
            cg->len = cg->size - 1;
        } else {
            cg->len += (size_t)written;
        }
    }
}

static void c_indent(CCodeGenContext* cg) {
    for (int i = 0; i < cg->indent; i++) {
        c_emit(cg, "    ");
    }
}

static void c_emit_escaped_string(CCodeGenContext* cg, const char* str) {
    c_emit(cg, "\"");
    if (str) {
        for (const char* p = str; *p; p++) {
            switch (*p) {
                case '\\': c_emit(cg, "\\\\"); break;
                case '\"': c_emit(cg, "\\\""); break;
                case '\n': c_emit(cg, "\\n"); break;
                case '\r': c_emit(cg, "\\r"); break;
                case '\t': c_emit(cg, "\\t"); break;
                default:
                    if ((unsigned char)*p < 32 || (unsigned char)*p > 126) {
                        c_emit(cg, "\\x%02x", (unsigned char)*p);
                    } else {
                        c_emit(cg, "%c", *p);
                    }
                    break;
            }
        }
    }
    c_emit(cg, "\"");
}

static int scope_find(CVarScope* sc, const char* name) {
    for (int i = 0; i < sc->count; i++) {
        if (strcmp(sc->vars[i].name, name) == 0) return i;
    }
    return -1;
}

static void scope_add(CVarScope* sc, const char* name, int is_str) {
    int idx = scope_find(sc, name);
    if (idx >= 0) {
        sc->vars[idx].is_string = is_str;
        return;
    }
    if (sc->count < FOX_MAX_VARS) {
        fox_copy_str(sc->vars[sc->count].name, name, sizeof(sc->vars[sc->count].name));
        sc->vars[sc->count].is_string = is_str;
        sc->count++;
    }
}

static int is_next_str_tok(FoxLexer* lex) {
    int p = lex->pos;
    while (lex->src[p] == ' ' || lex->src[p] == '\t' || lex->src[p] == '\r') p++;
    return (lex->src[p] == '"' || lex->src[p] == '\'');
}

/* Transpile single expression from FoxLexer into standard C syntax */
static void transpile_expr(FoxLexer* lex, CCodeGenContext* cg, int stop_on_str_plus) {
    int paren_depth = 0;

    while (lex->cur.type != TOK_NEWLINE && lex->cur.type != TOK_EOF) {
        if (lex->cur.type == TOK_NUMBER) {
            c_emit(cg, "%.15g", lex->cur.num_val);
            fox_lex_advance(lex);
        } else if (lex->cur.type == TOK_STRING) {
            c_emit_escaped_string(cg, lex->cur.text);
            fox_lex_advance(lex);
        } else if (lex->cur.type == TOK_KW_AYE) {
            c_emit(cg, "1.0");
            fox_lex_advance(lex);
        } else if (lex->cur.type == TOK_KW_NAY || lex->cur.type == TOK_KW_BLANK) {
            c_emit(cg, "0.0");
            fox_lex_advance(lex);
        } else if (lex->cur.type == TOK_IDENT) {
            if (strcmp(lex->cur.text, "pi") == 0) {
                c_emit(cg, "3.14159265358979323846");
            } else if (strcmp(lex->cur.text, "abs") == 0) {
                c_emit(cg, "fabs");
            } else if (strcmp(lex->cur.text, "rnd") == 0) {
                c_emit(cg, "fox_rnd");
            } else if (strcmp(lex->cur.text, "time") == 0) {
                c_emit(cg, "fox_time");
            } else if (strcmp(lex->cur.text, "min") == 0) {
                c_emit(cg, "fmin");
            } else if (strcmp(lex->cur.text, "max") == 0) {
                c_emit(cg, "fmax");
            } else if (strcmp(lex->cur.text, "round") == 0) {
                c_emit(cg, "fox_round");
            } else {
                c_emit(cg, "%s", lex->cur.text);
            }
            fox_lex_advance(lex);
        } else if (lex->cur.type == TOK_KW_ALSO) {
            c_emit(cg, " && ");
            fox_lex_advance(lex);
        } else if (lex->cur.type == TOK_KW_EITHER) {
            c_emit(cg, " || ");
            fox_lex_advance(lex);
        } else if (lex->cur.type == TOK_KW_DENY) {
            c_emit(cg, "!");
            fox_lex_advance(lex);
        } else if (lex->cur.type == TOK_LPAREN) {
            c_emit(cg, "(");
            paren_depth++;
            fox_lex_advance(lex);
        } else if (lex->cur.type == TOK_RPAREN) {
            if (paren_depth == 0) break;
            c_emit(cg, ")");
            paren_depth--;
            fox_lex_advance(lex);
        } else if (lex->cur.type == TOK_LBRACKET) {
            c_emit(cg, "[");
            fox_lex_advance(lex);
        } else if (lex->cur.type == TOK_RBRACKET) {
            c_emit(cg, "]");
            fox_lex_advance(lex);
        } else if (lex->cur.type == TOK_PLUS) {
            if (stop_on_str_plus && paren_depth == 0 && is_next_str_tok(lex)) {
                break;
            }
            c_emit(cg, " + ");
            fox_lex_advance(lex);
        } else if (lex->cur.type == TOK_MINUS) {
            c_emit(cg, " - ");
            fox_lex_advance(lex);
        } else if (lex->cur.type == TOK_STAR) {
            c_emit(cg, " * ");
            fox_lex_advance(lex);
        } else if (lex->cur.type == TOK_SLASH) {
            c_emit(cg, " / ");
            fox_lex_advance(lex);
        } else if (lex->cur.type == TOK_PERCENT) {
            c_emit(cg, " %% ");
            fox_lex_advance(lex);
        } else if (lex->cur.type == TOK_EQEQ) {
            c_emit(cg, " == ");
            fox_lex_advance(lex);
        } else if (lex->cur.type == TOK_NOTEQ) {
            c_emit(cg, " != ");
            fox_lex_advance(lex);
        } else if (lex->cur.type == TOK_LT) {
            c_emit(cg, " < ");
            fox_lex_advance(lex);
        } else if (lex->cur.type == TOK_LTEQ) {
            c_emit(cg, " <= ");
            fox_lex_advance(lex);
        } else if (lex->cur.type == TOK_GT) {
            c_emit(cg, " > ");
            fox_lex_advance(lex);
        } else if (lex->cur.type == TOK_GTEQ) {
            c_emit(cg, " >= ");
            fox_lex_advance(lex);
        } else if (lex->cur.type == TOK_COMMA) {
            c_emit(cg, ", ");
            fox_lex_advance(lex);
        } else {
            break;
        }
    }
}

static void transpile_statement(FoxLexer* lex, CCodeGenContext* cg, CVarScope* scope);

static void transpile_block(FoxLexer* lex, CCodeGenContext* cg, CVarScope* scope, int header_col, int stop_alt_oth) {
    while (lex->cur.type == TOK_NEWLINE) fox_lex_advance(lex);
    if (lex->cur.type == TOK_EOF || lex->cur.col <= header_col) return;
    int body_indent = lex->cur.col;
    while (lex->cur.type != TOK_EOF && lex->cur.col >= body_indent && lex->cur.col > header_col) {
        if (stop_alt_oth && (lex->cur.type == TOK_KW_ALT || lex->cur.type == TOK_KW_OTHERWISE)) {
            break;
        }
        int prev_pos = lex->pos;
        transpile_statement(lex, cg, scope);
        while (lex->cur.type == TOK_NEWLINE) fox_lex_advance(lex);
        if (lex->pos == prev_pos && lex->cur.type != TOK_EOF) {
            fox_lex_advance(lex);
        }
    }
}

static void transpile_statement(FoxLexer* lex, CCodeGenContext* cg, CVarScope* scope) {
    while (lex->cur.type == TOK_NEWLINE) fox_lex_advance(lex);
    if (lex->cur.type == TOK_EOF) return;

    /* say expr (+ concatenation) */
    if (lex->cur.type == TOK_KW_SAY) {
        fox_lex_advance(lex);
        if (lex->cur.type == TOK_NEWLINE || lex->cur.type == TOK_EOF) {
            c_indent(cg);
            c_emit(cg, "printf(\"\\n\");\n");
            return;
        }
        while (lex->cur.type != TOK_NEWLINE && lex->cur.type != TOK_EOF) {
            c_indent(cg);
            if (lex->cur.type == TOK_STRING) {
                c_emit(cg, "printf(\"%%s\", ");
                c_emit_escaped_string(cg, lex->cur.text);
                c_emit(cg, ");\n");
                fox_lex_advance(lex);
                if (lex->cur.type == TOK_PLUS) {
                    fox_lex_advance(lex);
                    continue;
                }
                break;
            } else if (lex->cur.type == TOK_IDENT && scope_find(scope, lex->cur.text) >= 0 &&
                       scope->vars[scope_find(scope, lex->cur.text)].is_string) {
                c_emit(cg, "printf(\"%%s\", %s);\n", lex->cur.text);
                fox_lex_advance(lex);
                if (lex->cur.type == TOK_PLUS) {
                    fox_lex_advance(lex);
                    continue;
                }
                break;
            } else {
                c_emit(cg, "printf(\"%%g\", (double)(");
                transpile_expr(lex, cg, 1);
                c_emit(cg, "));\n");
                if (lex->cur.type == TOK_PLUS) {
                    fox_lex_advance(lex);
                    continue;
                }
                break;
            }
        }
        c_indent(cg);
        c_emit(cg, "printf(\"\\n\");\n");
        return;
    }

    /* lock x = expr, shift x = expr */
    if (lex->cur.type == TOK_KW_LOCK || lex->cur.type == TOK_KW_SHIFT) {
        fox_lex_advance(lex);
        if (lex->cur.type == TOK_IDENT) {
            char var_name[FOX_MAX_IDENT_LEN];
            fox_copy_str(var_name, lex->cur.text, sizeof(var_name));
            fox_lex_advance(lex);
            if (lex->cur.type == TOK_COLON) {
            fox_lex_advance(lex);
            if (lex->cur.type == TOK_IDENT || lex->cur.type == TOK_KW_PACK || lex->cur.type == TOK_KW_BLANK) {
                fox_lex_advance(lex);
            }
        }

        if (lex->cur.type == TOK_EQUAL) {
                fox_lex_advance(lex);
                c_indent(cg);
                int already = scope_find(scope, var_name) >= 0;
                if (lex->cur.type == TOK_STRING) {
                    scope_add(scope, var_name, 1);
                    c_emit(cg, "%s%s = ", already ? "" : "const char* ", var_name);
                    c_emit_escaped_string(cg, lex->cur.text);
                    c_emit(cg, ";\n");
                    fox_lex_advance(lex);
                } else {
                    scope_add(scope, var_name, 0);
                    c_emit(cg, "%s%s = (double)(", already ? "" : "double ", var_name);
                    transpile_expr(lex, cg, 0);
                    c_emit(cg, ");\n");
                }
            }
        }
        return;
    }

    /* Variable assignment / standalone call */
    if (lex->cur.type == TOK_IDENT) {
        char var_name[FOX_MAX_IDENT_LEN];
        fox_copy_str(var_name, lex->cur.text, sizeof(var_name));
        fox_lex_advance(lex);

        if (lex->cur.type == TOK_COLON) {
            fox_lex_advance(lex);
            if (lex->cur.type == TOK_IDENT || lex->cur.type == TOK_KW_PACK || lex->cur.type == TOK_KW_BLANK) {
                fox_lex_advance(lex);
            }
        }

        if (lex->cur.type == TOK_EQUAL) {
            fox_lex_advance(lex);
            c_indent(cg);
            int already = scope_find(scope, var_name) >= 0;
            if (lex->cur.type == TOK_STRING) {
                scope_add(scope, var_name, 1);
                c_emit(cg, "%s%s = ", already ? "" : "const char* ", var_name);
                c_emit_escaped_string(cg, lex->cur.text);
                c_emit(cg, ";\n");
                fox_lex_advance(lex);
            } else {
                scope_add(scope, var_name, 0);
                c_emit(cg, "%s%s = (double)(", already ? "" : "double ", var_name);
                transpile_expr(lex, cg, 0);
                c_emit(cg, ");\n");
            }
            return;
        }
        if (lex->cur.type == TOK_PLUS_EQ || lex->cur.type == TOK_MINUS_EQ ||
            lex->cur.type == TOK_STAR_EQ || lex->cur.type == TOK_SLASH_EQ) {
            const char* op_str = fox_token_name(lex->cur.type);
            fox_lex_advance(lex);
            c_indent(cg);
            c_emit(cg, "%s %s (double)(", var_name, op_str);
            transpile_expr(lex, cg, 0);
            c_emit(cg, ");\n");
            return;
        }
        if (lex->cur.type == TOK_LPAREN) {
            c_indent(cg);
            c_emit(cg, "%s", var_name);
            transpile_expr(lex, cg, 0);
            c_emit(cg, ";\n");
            return;
        }
        return;
    }

    /* spin cond */
    if (lex->cur.type == TOK_KW_SPIN) {
        int header_col = lex->cur.col;
        fox_lex_advance(lex);
        c_indent(cg);
        c_emit(cg, "while (");
        transpile_expr(lex, cg, 0);
        c_emit(cg, ") {\n");
        cg->indent++;
        transpile_block(lex, cg, scope, header_col, 0);
        cg->indent--;
        c_indent(cg);
        c_emit(cg, "}\n");
        return;
    }

    /* cycle var in limit */
    if (lex->cur.type == TOK_KW_CYCLE) {
        int header_col = lex->cur.col;
        fox_lex_advance(lex);
        char loop_var[FOX_MAX_IDENT_LEN];
        if (lex->cur.type == TOK_IDENT) {
            fox_copy_str(loop_var, lex->cur.text, sizeof(loop_var));
            fox_lex_advance(lex);
        } else {
            fox_copy_str(loop_var, "__fox_i", sizeof(loop_var));
        }
        if (lex->cur.type == TOK_IDENT && strcmp(lex->cur.text, "in") == 0) {
            fox_lex_advance(lex);
        }
        c_indent(cg);
        c_emit(cg, "for (double %s = 0; %s < (double)(", loop_var, loop_var);
        transpile_expr(lex, cg, 0);
        c_emit(cg, "); %s += 1.0) {\n", loop_var);
        scope_add(scope, loop_var, 0);
        cg->indent++;
        transpile_block(lex, cg, scope, header_col, 0);
        cg->indent--;
        c_indent(cg);
        c_emit(cg, "}\n");
        return;
    }

    /* pick / alt / otherwise */
    if (lex->cur.type == TOK_KW_PICK) {
        int header_col = lex->cur.col;
        fox_lex_advance(lex);
        c_indent(cg);
        c_emit(cg, "if (");
        transpile_expr(lex, cg, 0);
        c_emit(cg, ") {\n");
        cg->indent++;
        transpile_block(lex, cg, scope, header_col, 1);
        cg->indent--;
        c_indent(cg);
        c_emit(cg, "}");

        while (lex->cur.type == TOK_NEWLINE) fox_lex_advance(lex);
        while (lex->cur.type == TOK_KW_ALT && lex->cur.col >= header_col) {
            int alt_col = lex->cur.col;
            fox_lex_advance(lex);
            c_emit(cg, " else if (");
            transpile_expr(lex, cg, 0);
            c_emit(cg, ") {\n");
            cg->indent++;
            transpile_block(lex, cg, scope, alt_col, 1);
            cg->indent--;
            c_indent(cg);
            c_emit(cg, "}");
            while (lex->cur.type == TOK_NEWLINE) fox_lex_advance(lex);
        }
        if (lex->cur.type == TOK_KW_OTHERWISE && lex->cur.col >= header_col) {
            int oth_col = lex->cur.col;
            fox_lex_advance(lex);
            c_emit(cg, " else {\n");
            cg->indent++;
            transpile_block(lex, cg, scope, oth_col, 0);
            cg->indent--;
            c_indent(cg);
            c_emit(cg, "}");
        }
        c_emit(cg, "\n");
        return;
    }

    if (lex->cur.type == TOK_KW_HALT) {
        fox_lex_advance(lex);
        c_indent(cg);
        c_emit(cg, "break;\n");
        return;
    }

    if (lex->cur.type == TOK_KW_SKIP) {
        fox_lex_advance(lex);
        c_indent(cg);
        c_emit(cg, "continue;\n");
        return;
    }

    if (lex->cur.type == TOK_KW_GUARD) {
        fox_lex_advance(lex);
        c_indent(cg);
        c_emit(cg, "if (!(");
        transpile_expr(lex, cg, 0);
        c_emit(cg, ")) { fprintf(stderr, \"FoxVC Panic: Guard assertion failed!\\n\"); exit(1); }\n");
        return;
    }

    if (lex->cur.type == TOK_KW_EMIT) {
        fox_lex_advance(lex);
        c_indent(cg);
        c_emit(cg, "return (double)(");
        transpile_expr(lex, cg, 0);
        c_emit(cg, ");\n");
        return;
    }

    fox_lex_advance(lex);
}

int fox_transpile_to_c(const char* source, char* out_c_buf, size_t max_out_len, char* err_buf, size_t err_buf_size) {
    if (!source || !out_c_buf || max_out_len == 0) {
        if (err_buf && err_buf_size > 0) snprintf(err_buf, err_buf_size, "Invalid transpile parameters");
        return -1;
    }

    size_t sub_sz = max_out_len / 3;
    char* proto_buf = (char*)calloc(1, sub_sz);
    char* func_buf  = (char*)calloc(1, sub_sz);
    char* main_buf  = (char*)calloc(1, sub_sz);
    if (!proto_buf || !func_buf || !main_buf) {
        free(proto_buf); free(func_buf); free(main_buf);
        if (err_buf && err_buf_size > 0) snprintf(err_buf, err_buf_size, "Out of memory");
        return -1;
    }

    CCodeGenContext proto_cg = { proto_buf, sub_sz, 0, 0 };
    CCodeGenContext func_cg  = { func_buf,  sub_sz, 0, 0 };
    CCodeGenContext main_cg  = { main_buf,  sub_sz, 0, 1 };

    CVarScope main_scope;
    memset(&main_scope, 0, sizeof(main_scope));

    FoxLexer lex;
    fox_lexer_init(&lex, source);

    while (lex.cur.type != TOK_EOF) {
        while (lex.cur.type == TOK_NEWLINE) fox_lex_advance(&lex);
        if (lex.cur.type == TOK_EOF) break;

        if (lex.cur.type == TOK_KW_ACT) {
            int header_col = lex.cur.col;
            fox_lex_advance(&lex);
            if (lex.cur.type == TOK_IDENT) {
                char fname[FOX_MAX_IDENT_LEN];
                fox_copy_str(fname, lex.cur.text, sizeof(fname));
                fox_lex_advance(&lex);

                CVarScope fn_scope;
                memset(&fn_scope, 0, sizeof(fn_scope));

                char sig[512];
                size_t sp = 0;
                sp += (size_t)snprintf(sig + sp, sizeof(sig) - sp, "static double %s(", fname);
                int pcount = 0;
                if (lex.cur.type == TOK_LPAREN) {
                    fox_lex_advance(&lex);
                    while (lex.cur.type == TOK_IDENT) {
                        if (pcount > 0 && sp < sizeof(sig) - 4) {
                            sp += (size_t)snprintf(sig + sp, sizeof(sig) - sp, ", ");
                        }
                        if (sp < sizeof(sig) - 16) {
                            sp += (size_t)snprintf(sig + sp, sizeof(sig) - sp, "double %s", lex.cur.text);
                        }
                        scope_add(&fn_scope, lex.cur.text, 0);
                        pcount++;
                        fox_lex_advance(&lex);
                        if (lex.cur.type == TOK_COLON) {
                            fox_lex_advance(&lex);
                            if (lex.cur.type == TOK_IDENT || lex.cur.type == TOK_KW_PACK || lex.cur.type == TOK_KW_BLANK) {
                                fox_lex_advance(&lex);
                            }
                        }
                        if (lex.cur.type == TOK_COMMA) fox_lex_advance(&lex);
                    }
                    if (lex.cur.type == TOK_RPAREN) fox_lex_advance(&lex);
                }
                if (lex.cur.type == TOK_ARROW || lex.cur.type == TOK_COLON) {
                    fox_lex_advance(&lex);
                    if (lex.cur.type == TOK_IDENT || lex.cur.type == TOK_KW_PACK || lex.cur.type == TOK_KW_BLANK) {
                        fox_lex_advance(&lex);
                    }
                }
                if (pcount == 0 && sp < sizeof(sig) - 6) {
                    snprintf(sig + sp, sizeof(sig) - sp, "void)");
                } else if (sp < sizeof(sig) - 2) {
                    snprintf(sig + sp, sizeof(sig) - sp, ")");
                }

                c_emit(&proto_cg, "%s;\n", sig);
                c_emit(&func_cg, "%s {\n", sig);
                func_cg.indent = 1;
                transpile_block(&lex, &func_cg, &fn_scope, header_col, 0);
                c_emit(&func_cg, "    return 0.0;\n}\n\n");
                func_cg.indent = 0;
            }
        } else {
            int prev_pos = lex.pos;
            transpile_statement(&lex, &main_cg, &main_scope);
            while (lex.cur.type == TOK_NEWLINE) fox_lex_advance(&lex);
            if (lex.pos == prev_pos && lex.cur.type != TOK_EOF) fox_lex_advance(&lex);
        }
    }

    CCodeGenContext out_cg = { out_c_buf, max_out_len, 0, 0 };
    c_emit(&out_cg, "/* ============================================================================\n");
    c_emit(&out_cg, " * Standalone Native ISO C99 Executable generated by FoxVC (fox_codegen)\n");
    c_emit(&out_cg, " * ============================================================================ */\n");
    c_emit(&out_cg, "#include <stdio.h>\n#include <stdlib.h>\n#include <math.h>\n#include <time.h>\n#include <string.h>\n\n");
    c_emit(&out_cg, "static double fox_rnd(void) { return (double)rand() / (double)RAND_MAX; }\n");
    c_emit(&out_cg, "static double fox_round(double v, int digits) {\n");
    c_emit(&out_cg, "    double s = pow(10.0, (double)digits);\n");
    c_emit(&out_cg, "    return (s != 0.0) ? (round(v * s) / s) : round(v);\n");
    c_emit(&out_cg, "}\n");
    c_emit(&out_cg, "static double fox_time(void) {\n");
    c_emit(&out_cg, "#ifdef _WIN32\n    return (double)clock() / (double)CLOCKS_PER_SEC;\n");
    c_emit(&out_cg, "#else\n    struct timespec ts; clock_gettime(CLOCK_MONOTONIC, &ts);\n");
    c_emit(&out_cg, "    return (double)ts.tv_sec + ((double)ts.tv_nsec / 1e9);\n#endif\n}\n\n");

    if (proto_cg.len > 0) c_emit(&out_cg, "%s\n", proto_buf);
    if (func_cg.len > 0) c_emit(&out_cg, "%s", func_buf);

    c_emit(&out_cg, "int main(void) {\n");
    c_emit(&out_cg, "    srand((unsigned int)time(NULL));\n");
    if (main_cg.len > 0) c_emit(&out_cg, "%s", main_buf);
    c_emit(&out_cg, "    return 0;\n}\n");

    free(proto_buf);
    free(func_buf);
    free(main_buf);
    return 0;
}
