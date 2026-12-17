/**
 * FoxVC Standalone Native C CLI Toolchain (foxvc_cli.c)
 * Pure C command line interface with zero Python runtime dependency.
 *
 * Commands:
 *   foxvc <file.fox>                 Execute script directly in Native C VM
 *   foxvc run <file.fox>             Execute script directly in Native C VM
 *   foxvc -e "<code>"                Execute one-line expression in C VM
 *   foxvc build <file.fox> [-o out]  Transpile to ISO C99 and compile natively
 *   foxvc emit-c <file.fox>          Output generated C source code
 *   foxvc test [path]                Run native automated FoxVC test suites
 *   foxvc lint [path]                Static syntax and keyword safety check
 *   foxvc --version                  Display version information
 */

#include "fox_core.h"

#ifdef _WIN32
#include <windows.h>
#include <process.h>
#define fox_getpid _getpid
#else
#include <dirent.h>
#include <sys/stat.h>
#include <unistd.h>
#define fox_getpid getpid
#endif

static char* read_file_string(const char* filepath) {
    if (!filepath || !*filepath) return NULL;
    FILE* f = fopen(filepath, "rb");
    if (!f) return NULL;

    if (fseek(f, 0, SEEK_END) != 0) {
        fclose(f);
        return NULL;
    }
    long sz = ftell(f);
    if (sz < 0 || (unsigned long)sz > 64UL * 1024UL * 1024UL) {
        fclose(f);
        return NULL;
    }
    fseek(f, 0, SEEK_SET);

    char* buf = (char*)malloc((size_t)sz + 1);
    if (!buf) {
        fclose(f);
        return NULL;
    }

    size_t rd = fread(buf, 1, (size_t)sz, f);
    buf[rd] = '\0';
    fclose(f);
    return buf;
}

static int is_safe_cli_arg(const char* s) {
    if (!s || !*s) return 0;
    for (const unsigned char* p = (const unsigned char*)s; *p; p++) {
        unsigned char c = *p;
        if (c < 32 || c == '"' || c == '\'' || c == '`' || c == '$' ||
            c == ';' || c == '|' || c == '&' || c == '>' || c == '<') {
            return 0;
        }
    }
    return 1;
}

static int has_fox_extension(const char* name) {
    size_t len = strlen(name);
    if (len >= 4 && strcmp(name + len - 4, ".fox") == 0) return 1;
    if (len >= 4 && strcmp(name + len - 4, ".fvc") == 0) return 1;
    return 0;
}

static int cmd_exists(const char* cmd) {
    char check[256];
#ifdef _WIN32
    snprintf(check, sizeof(check), "where %s >nul 2>nul", cmd);
#else
    snprintf(check, sizeof(check), "command -v %s >/dev/null 2>&1", cmd);
#endif
    return system(check) == 0;
}

static int run_compiled_source(const char* source) {
    FoxCompilerContext ctx;
    char err[256] = {0};
    if (fox_compile_source(source, &ctx, err, sizeof(err)) != 0) {
        fprintf(stderr, "FoxVC Compile Error: %s\n", err);
        return 1;
    }

    const char* str_ptrs[FOX_MAX_CONSTS];
    for (int i = 0; i < ctx.str_consts_len; i++) str_ptrs[i] = ctx.str_consts[i];

#ifdef FOX_ENABLE_CONCURRENCY
    fox_conc_set_program(ctx.inst, ctx.inst_len, ctx.num_consts, ctx.num_consts_len,
                         str_ptrs, ctx.str_consts_len, ctx.funcs, ctx.func_count);
#endif
    run_bytecode(ctx.inst, ctx.inst_len, ctx.num_consts, ctx.num_consts_len, str_ptrs, ctx.str_consts_len);
    return fox_vm_last_error() ? 1 : 0;
}

static int run_test_file(const char* filepath) {
    char* source = read_file_string(filepath);
    if (!source) {
        fprintf(stderr, "Error: Could not open test file '%s'\n", filepath);
        return 1;
    }

    /* Append invocations for any zero-arg `act test_*()` functions found */
    FoxLexer lex;
    fox_lexer_init(&lex, source);
    char extra[4096] = {0};
    size_t extra_len = 0;

    while (lex.cur.type != TOK_EOF) {
        if (lex.cur.type == TOK_KW_ACT) {
            fox_lex_advance(&lex);
            if (lex.cur.type == TOK_IDENT && strncmp(lex.cur.text, "test_", 5) == 0) {
                char fn[FOX_MAX_IDENT_LEN];
                fox_copy_str(fn, lex.cur.text, sizeof(fn));
                fox_lex_advance(&lex);
                if (lex.cur.type == TOK_LPAREN) {
                    fox_lex_advance(&lex);
                    if (lex.cur.type == TOK_RPAREN && extra_len + 128 < sizeof(extra)) {
                        int n = snprintf(extra + extra_len, sizeof(extra) - extra_len,
                                         "\n%s()\n", fn);
                        if (n > 0) extra_len += (size_t)n;
                    }
                }
            }
        }
        fox_lex_advance(&lex);
    }

    size_t slen = strlen(source);
    if (slen > SIZE_MAX - extra_len - 2) {
        free(source);
        return 1;
    }
    size_t full_len = slen + extra_len + 2;
    char* combined = (char*)malloc(full_len);
    if (!combined) {
        free(source);
        source = NULL;
        return 1;
    }
    snprintf(combined, full_len, "%s%s", source, extra);

    printf("• Running test %s ... ", filepath);
    fflush(stdout);
    int rc = run_compiled_source(combined);
    if (rc == 0) {
        printf("PASSED\n");
    } else {
        printf("FAILED\n");
    }

    free(combined);
    combined = NULL;
    free(source);
    source = NULL;
    return rc;
}

static int lint_single_file(const char* filepath) {
    char* source = read_file_string(filepath);
    if (!source) {
        fprintf(stderr, "Error: Could not open '%s'\n", filepath);
        return 1;
    }

    int issues = 0;
    int parens = 0, brackets = 0, braces = 0;
    int line = 1;
    for (size_t i = 0; source[i]; i++) {
        char c = source[i];
        if (c == '\n') {
            line++;
        } else if (c == '#' || (c == '/' && source[i + 1] == '/')) {
            while (source[i] && source[i] != '\n') i++;
            if (source[i] == '\n') line++;
        } else if (c == '"' || c == '\'') {
            char q = c;
            int start_line = line;
            i++;
            while (source[i] && source[i] != q) {
                if (source[i] == '\\' && source[i + 1]) i++;
                else if (source[i] == '\n') line++;
                i++;
            }
            if (source[i] != q) {
                fprintf(stderr, "%s:%d: error: Unterminated string literal\n", filepath, start_line);
                issues++;
                break;
            }
        } else if (c == '(') parens++;
        else if (c == ')') parens--;
        else if (c == '[') brackets++;
        else if (c == ']') brackets--;
        else if (c == '{') braces++;
        else if (c == '}') braces--;
    }

    if (parens != 0) {
        fprintf(stderr, "%s: warning: Unbalanced parentheses (%+d)\n", filepath, parens);
        issues++;
    }
    if (brackets != 0) {
        fprintf(stderr, "%s: warning: Unbalanced brackets (%+d)\n", filepath, brackets);
        issues++;
    }
    if (braces != 0) {
        fprintf(stderr, "%s: warning: Unbalanced braces (%+d)\n", filepath, braces);
        issues++;
    }

    /* Check legacy aliases in standalone code */
    FoxLexer lex;
    fox_lexer_init(&lex, source);
    while (lex.cur.type != TOK_EOF) {
        if (lex.cur.type == TOK_IDENT &&
            (strcmp(lex.cur.text, "and") == 0 || strcmp(lex.cur.text, "or") == 0)) {
            if (lex.prev.type != TOK_DOT) {
                fprintf(stderr, "%s:%d:%d: warning: Use FoxVC keyword '%s' instead of '%s'\n",
                        filepath, lex.cur.line, lex.cur.col,
                        strcmp(lex.cur.text, "and") == 0 ? "also" : "either",
                        lex.cur.text);
            }
        }
        fox_lex_advance(&lex);
    }

    free(source);
    return issues > 0 ? 1 : 0;
}

static int walk_path(const char* path, int (*fn)(const char*), int* count) {
    int failures = 0;
#ifdef _WIN32
    DWORD attr = GetFileAttributesA(path);
    if (attr != INVALID_FILE_ATTRIBUTES && (attr & FILE_ATTRIBUTE_DIRECTORY)) {
        char pattern[512];
        snprintf(pattern, sizeof(pattern), "%s\\*", path);
        WIN32_FIND_DATAA fd;
        HANDLE h = FindFirstFileA(pattern, &fd);
        if (h != INVALID_HANDLE_VALUE) {
            do {
                if (strcmp(fd.cFileName, ".") == 0 || strcmp(fd.cFileName, "..") == 0) continue;
                char full[512];
                snprintf(full, sizeof(full), "%s\\%s", path, fd.cFileName);
                if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) {
                    failures += walk_path(full, fn, count);
                } else if (has_fox_extension(fd.cFileName)) {
                    (*count)++;
                    if (fn(full) != 0) failures++;
                }
            } while (FindNextFileA(h, &fd));
            FindClose(h);
        }
    } else {
        (*count)++;
        if (fn(path) != 0) failures++;
    }
#else
    struct stat st;
    if (stat(path, &st) == 0 && S_ISDIR(st.st_mode)) {
        DIR* dir = opendir(path);
        if (dir) {
            struct dirent* ent;
            while ((ent = readdir(dir)) != NULL) {
                if (strcmp(ent->d_name, ".") == 0 || strcmp(ent->d_name, "..") == 0) continue;
                char full[1024];
                snprintf(full, sizeof(full), "%s/%s", path, ent->d_name);
                struct stat cst;
                if (stat(full, &cst) == 0 && S_ISDIR(cst.st_mode)) {
                    failures += walk_path(full, fn, count);
                } else if (has_fox_extension(ent->d_name)) {
                    (*count)++;
                    if (fn(full) != 0) failures++;
                }
            }
            closedir(dir);
        }
    } else {
        (*count)++;
        if (fn(path) != 0) failures++;
    }
#endif
    return failures;
}

static void print_banner(void) {
    printf("🦊 FoxVC Native C Toolchain (v%s)\n", FOXVC_VERSION_STRING);
}

static void print_help(const char* prog) {
    print_banner();
    printf("Usage:\n");
    printf("  %s <script.fox>                  Execute script directly in C VM\n", prog);
    printf("  %s run <script.fox>              Execute script directly in C VM\n", prog);
    printf("  %s -e \"<code>\"                   Execute one-line FoxVC code\n", prog);
    printf("  %s build <script.fox> [-o <out>] Transpile to C99 and compile natively\n", prog);
    printf("  %s emit-c <script.fox>           Display generated native C99 source\n", prog);
    printf("  %s test [file_or_dir]            Run automated FoxVC test suites\n", prog);
    printf("  %s lint [file_or_dir]            Run static syntax & safety checks\n", prog);
    printf("  %s lsp                           Start Language Server Protocol daemon\n", prog);
    printf("  %s mit <init|install|remove|list> Package manager (or run `mit`)\n", prog);
    printf("  %s --version                     Show version and runtime info\n", prog);
}

static int is_mit_prog(const char* argv0) {
    const char* s1 = strrchr(argv0, '/');
    const char* s2 = strrchr(argv0, '\\');
    const char* base = s1 > s2 ? s1 + 1 : (s2 ? s2 + 1 : argv0);
    return strcmp(base, "mit") == 0 || strcmp(base, "mit.exe") == 0;
}

int main(int argc, char** argv) {
    if (argc >= 1 && is_mit_prog(argv[0])) {
        return fox_mit_main(argc, argv);
    }

    if (argc < 2) {
        print_help(argv[0]);
        return 1;
    }

    if (strcmp(argv[1], "mit") == 0) {
        return fox_mit_main(argc - 1, argv + 1);
    }

    if (strcmp(argv[1], "lsp") == 0) {
        return fox_lsp_main(argc - 1, argv + 1);
    }

    if (strcmp(argv[1], "-v") == 0 || strcmp(argv[1], "--version") == 0) {
        printf("FoxVC Native C Engine %s (Pure C Toolchain, Zero Python)\n", FOXVC_VERSION_STRING);
        return 0;
    }

    if (strcmp(argv[1], "-h") == 0 || strcmp(argv[1], "--help") == 0) {
        print_help(argv[0]);
        return 0;
    }

    if (strcmp(argv[1], "-e") == 0) {
        if (argc < 3) {
            fprintf(stderr, "Error: Expected code string after -e\n");
            return 1;
        }
        return run_compiled_source(argv[2]);
    }

    if (strcmp(argv[1], "test") == 0) {
        const char* target = (argc >= 3) ? argv[2] : "tests";
        int total = 0;
        int fails = walk_path(target, run_test_file, &total);
        printf("FoxVC Test Summary: %d/%d passed\n", total - fails, total);
        return fails > 0 ? 1 : 0;
    }

    if (strcmp(argv[1], "lint") == 0) {
        const char* target = (argc >= 3) ? argv[2] : ".";
        int total = 0;
        int fails = walk_path(target, lint_single_file, &total);
        printf("FoxVC Lint Summary: checked %d file(s), %d issue(s)\n", total, fails);
        return fails > 0 ? 1 : 0;
    }

    if (strcmp(argv[1], "emit-c") == 0) {
        if (argc < 3) {
            fprintf(stderr, "Error: Usage: %s emit-c <script.fox>\n", argv[0]);
            return 1;
        }
        char* raw_source = read_file_string(argv[2]);
        if (!raw_source) {
            fprintf(stderr, "Error: Could not read file '%s'\n", argv[2]);
            return 1;
        }
        char mod_err[256] = {0};
        char* source = fox_resolve_modules(argv[2], raw_source, mod_err, sizeof(mod_err));
        free(raw_source);
        if (!source) {
            fprintf(stderr, "Module error: %s\n", mod_err);
            return 1;
        }
        size_t c_buf_size = 512 * 1024;
        char* c_buf = (char*)malloc(c_buf_size);
        char err[256] = {0};
        int rc = 1;
        if (c_buf && fox_transpile_to_c(source, c_buf, c_buf_size, err, sizeof(err)) == 0) {
            printf("%s", c_buf);
            rc = 0;
        } else {
            fprintf(stderr, "Transpilation error: %s\n", err);
        }
        free(c_buf);
        free(source);
        return rc;
    }

    if (strcmp(argv[1], "build") == 0) {
        if (argc < 3) {
            fprintf(stderr, "Error: Usage: %s build <script.fox> [-o <output_binary>]\n", argv[0]);
            return 1;
        }
        const char* src_file = argv[2];
#ifdef _WIN32
        char out_buf[512] = "a.exe";
#else
        char out_buf[512] = "a.out";
#endif
        for (int i = 3; i < argc; i++) {
            if (strcmp(argv[i], "-o") == 0 && i + 1 < argc) {
                fox_copy_str(out_buf, argv[i + 1], sizeof(out_buf));
                break;
            }
        }
#ifdef _WIN32
        size_t olen = strlen(out_buf);
        if (olen < 4 || strcmp(out_buf + olen - 4, ".exe") != 0) {
            if (olen + 4 < sizeof(out_buf)) {
                memcpy(out_buf + olen, ".exe", 5);
            }
        }
#endif
        if (!is_safe_cli_arg(out_buf)) {
            fprintf(stderr, "Error: Unsafe output binary path '%s'\n", out_buf);
            return 1;
        }

        char* raw_source = read_file_string(src_file);
        if (!raw_source) {
            fprintf(stderr, "Error: Could not read file '%s'\n", src_file);
            return 1;
        }
        char mod_err[256] = {0};
        char* source = fox_resolve_modules(src_file, raw_source, mod_err, sizeof(mod_err));
        free(raw_source);
        if (!source) {
            fprintf(stderr, "Module error: %s\n", mod_err);
            return 1;
        }

        size_t c_buf_size = 512 * 1024;
        char* c_buf = (char*)malloc(c_buf_size);
        char err[256] = {0};
        if (!c_buf || fox_transpile_to_c(source, c_buf, c_buf_size, err, sizeof(err)) != 0) {
            fprintf(stderr, "Transpilation error: %s\n", err);
            free(c_buf);
            free(source);
            return 1;
        }

        const char* tmp_dir = getenv("TMPDIR");
        if (!tmp_dir) tmp_dir = getenv("TEMP");
        if (!tmp_dir) tmp_dir = getenv("TMP");
#ifdef _WIN32
        if (!tmp_dir) tmp_dir = ".";
#else
        if (!tmp_dir) tmp_dir = "/tmp";
#endif
        char tmp_c_file[512];
        snprintf(tmp_c_file, sizeof(tmp_c_file), "%s/foxvc_build_%d.c", tmp_dir, (int)fox_getpid());

        FILE* tf = fopen(tmp_c_file, "w");
        if (!tf) {
            fprintf(stderr, "Error: Failed to write temp C file '%s'\n", tmp_c_file);
            free(c_buf);
            free(source);
            return 1;
        }
        fputs(c_buf, tf);
        fclose(tf);

        const char* cc = getenv("CC");
        if (!cc || !*cc) {
            if (cmd_exists("gcc")) cc = "gcc";
            else if (cmd_exists("clang")) cc = "clang";
#ifdef _WIN32
            else if (cmd_exists("cl")) cc = "cl";
#endif
            else cc = "gcc";
        }

        char compile_cmd[1536];
        if (strcmp(cc, "cl") == 0) {
            snprintf(compile_cmd, sizeof(compile_cmd), "cl /nologo /O2 \"%s\" /Fe:\"%s\"", tmp_c_file, out_buf);
        } else {
            snprintf(compile_cmd, sizeof(compile_cmd), "%s -O3 \"%s\" -o \"%s\" -lm", cc, tmp_c_file, out_buf);
        }
        printf("⚡ Compiling native machine binary: %s\n", compile_cmd);
        int res = system(compile_cmd);
        remove(tmp_c_file);

        if (res == 0) {
            printf("✓ Standalone native executable created: %s\n", out_buf);
        } else {
            fprintf(stderr, "Native C compilation failed with code %d\n", res);
        }

        free(c_buf);
        free(source);
        return res;
    }

    const char* filepath = argv[1];
    if (strcmp(argv[1], "run") == 0) {
        if (argc < 3) {
            fprintf(stderr, "Error: Expected script path after 'run'\n");
            return 1;
        }
        filepath = argv[2];
    }

    char* raw_source = read_file_string(filepath);
    if (!raw_source) {
        fprintf(stderr, "Error: Could not open source file '%s'\n", filepath);
        return 1;
    }

    char mod_err[256] = {0};
    char* source = fox_resolve_modules(filepath, raw_source, mod_err, sizeof(mod_err));
    free(raw_source);
    if (!source) {
        fprintf(stderr, "Module error: %s\n", mod_err);
        return 1;
    }

    int rc = run_compiled_source(source);
    free(source);
    return rc;
}
