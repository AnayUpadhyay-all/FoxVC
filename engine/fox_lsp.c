/**
 * FoxVC Pure C Language Server Protocol Daemon (`foxvc lsp`)
 * Implements JSON-RPC 2.0 over stdin/stdout (Content-Length framing):
 *   - Real-time diagnostics (type errors + module resolution)
 *   - Hover docs (25 keywords, concurrency/math built-ins, user `act` signatures)
 *   - Go-to-definition (`act` functions in current file)
 *   - Completion items
 */

#include "fox_core.h"

#define LSP_MAX_DOCS 32

typedef struct {
    int used;
    char uri[1024];
    char* text;
} LspDoc;

static LspDoc g_docs[LSP_MAX_DOCS];

static LspDoc* doc_find_or_alloc(const char* uri, int create) {
    for (int i = 0; i < LSP_MAX_DOCS; i++) {
        if (g_docs[i].used && strcmp(g_docs[i].uri, uri) == 0) return &g_docs[i];
    }
    if (!create) return NULL;
    for (int i = 0; i < LSP_MAX_DOCS; i++) {
        if (!g_docs[i].used) {
            g_docs[i].used = 1;
            fox_copy_str(g_docs[i].uri, uri, sizeof(g_docs[i].uri));
            g_docs[i].text = NULL;
            return &g_docs[i];
        }
    }
    return NULL;
}

static void lsp_send(const char* json) {
    size_t len = strlen(json);
    printf("Content-Length: %zu\r\n\r\n%s", len, json);
    fflush(stdout);
}

static void json_escape(const char* src, char* dst, size_t dst_sz) {
    size_t j = 0;
    for (size_t i = 0; src[i] && j + 6 < dst_sz; i++) {
        unsigned char c = (unsigned char)src[i];
        if (c == '"' || c == '\\') { dst[j++] = '\\'; dst[j++] = (char)c; }
        else if (c == '\n') { dst[j++] = '\\'; dst[j++] = 'n'; }
        else if (c == '\r') { dst[j++] = '\\'; dst[j++] = 'r'; }
        else if (c == '\t') { dst[j++] = '\\'; dst[j++] = 't'; }
        else if (c >= 32) dst[j++] = (char)c;
    }
    dst[j] = '\0';
}

/* Minimal JSON string field extractor: finds `"key": "value"` */
static int json_get_str(const char* json, const char* key, char* out, size_t out_sz) {
    char pat[128];
    snprintf(pat, sizeof(pat), "\"%s\"", key);
    const char* p = strstr(json, pat);
    if (!p) return 0;
    p += strlen(pat);
    while (*p == ' ' || *p == '\t' || *p == ':') p++;
    if (*p != '"') return 0;
    p++;
    size_t j = 0;
    while (*p && *p != '"' && j + 1 < out_sz) {
        if (*p == '\\' && p[1]) {
            p++;
            if (*p == 'n') out[j++] = '\n';
            else if (*p == 'r') out[j++] = '\r';
            else if (*p == 't') out[j++] = '\t';
            else out[j++] = *p;
        } else {
            out[j++] = *p;
        }
        p++;
    }
    out[j] = '\0';
    return 1;
}

/* Extract dynamic-length `"text": "..."` */
static char* json_get_large_str(const char* json, const char* key) {
    char pat[128];
    snprintf(pat, sizeof(pat), "\"%s\"", key);
    const char* p = strstr(json, pat);
    if (!p) return NULL;
    p += strlen(pat);
    while (*p == ' ' || *p == '\t' || *p == ':') p++;
    if (*p != '"') return NULL;
    p++;
    size_t cap = 4096, len = 0;
    char* out = (char*)malloc(cap);
    if (!out) return NULL;
    while (*p && *p != '"') {
        if (len + 4 >= cap) {
            cap *= 2;
            char* np = (char*)realloc(out, cap);
            if (!np) { free(out); return NULL; }
            out = np;
        }
        if (*p == '\\' && p[1]) {
            p++;
            if (*p == 'n') out[len++] = '\n';
            else if (*p == 'r') out[len++] = '\r';
            else if (*p == 't') out[len++] = '\t';
            else out[len++] = *p;
        } else {
            out[len++] = *p;
        }
        p++;
    }
    out[len] = '\0';
    return out;
}

static int parse_int_strict(const char* s, int def_val, int min_val, int max_val) {
    if (!s) return def_val;
    while (*s == ' ' || *s == '\t') s++;
    if (*s == '\0') return def_val;
    errno = 0;
    char* end = NULL;
    long v = strtol(s, &end, 10);
    if (errno != 0 || end == s || v < (long)min_val || v > (long)max_val) {
        return def_val;
    }
    return (int)v;
}

static int json_get_int(const char* json, const char* key, int def_val) {
    char pat[128];
    snprintf(pat, sizeof(pat), "\"%s\"", key);
    const char* p = strstr(json, pat);
    if (!p) return def_val;
    p += strlen(pat);
    while (*p == ' ' || *p == '\t' || *p == ':') p++;
    if ((*p >= '0' && *p <= '9') || *p == '-') {
        return parse_int_strict(p, def_val, INT_MIN, INT_MAX);
    }
    return def_val;
}

static void word_at_pos(const char* text, int target_line, int target_col, char* out, size_t out_sz) {
    out[0] = '\0';
    if (!text) return;
    int line = 0;
    const char* p = text;
    while (*p && line < target_line) {
        if (*p == '\n') line++;
        p++;
    }
    const char* line_start = p;
    const char* line_end = strchr(line_start, '\n');
    size_t llen = line_end ? (size_t)(line_end - line_start) : strlen(line_start);
    if ((size_t)target_col > llen) return;

    size_t s = (size_t)target_col;
    while (s > 0 && (isalnum((unsigned char)line_start[s - 1]) || line_start[s - 1] == '_')) s--;
    size_t e = (size_t)target_col;
    while (e < llen && (isalnum((unsigned char)line_start[e]) || line_start[e] == '_')) e++;
    size_t wlen = e - s;
    if (wlen > 0 && wlen < out_sz) {
        memcpy(out, line_start + s, wlen);
        out[wlen] = '\0';
    }
}

static const char* lookup_doc(const char* word) {
    static const struct { const char* k; const char* doc; } docs[] = {
        {"act", "Declare a function: `act name(a: int, b: int) -> int`"},
        {"emit", "Return a value from `act` or export from a module: `emit val`"},
        {"pick", "Conditional branch: `pick cond`"},
        {"alt", "Else-if branch: `alt cond`"},
        {"otherwise", "Else / fallback branch for `pick` or `trap`"},
        {"cycle", "Counted loop: `cycle i in 10`"},
        {"spin", "While loop: `spin cond`"},
        {"pulse", "Continuous delta-time loop: `pulse dt`"},
        {"halt", "Break out of the innermost loop"},
        {"skip", "Continue to the next loop iteration"},
        {"say", "Print to stdout: `say \"hello\"`"},
        {"ask", "Read input from stdin: `name = ask \"Name: \"`"},
        {"guard", "Runtime assertion (triggers `trap` on failure): `guard x > 0`"},
        {"trap", "Try/catch block paired with `otherwise`"},
        {"fuse", "Import local file or `mit` package: `fuse \"math\"`"},
        {"pack", "Dictionary / map literal: `pack { key: val }`"},
        {"mold", "Struct/object blueprint: `mold Point { x: 0, y: 0 }`"},
        {"lock", "Immutable binding: `lock pi_val = 3.14`"},
        {"shift", "Mutable binding: `shift count = 0`"},
        {"blank", "Null / empty value"},
        {"aye", "Boolean `true`"},
        {"nay", "Boolean `false`"},
        {"also", "Logical AND (`a also b`)"},
        {"either", "Logical OR (`a either b`)"},
        {"deny", "Logical NOT (`deny flag`)"},
        {"spawn", "Spawn OS thread: `t = spawn(worker, arg1)`"},
        {"await", "Wait for spawned task result: `res = await(t)`"},
        {"join", "Wait for spawned task result (alias of `await`)"},
        {"chanNew", "Create thread-safe channel: `ch = chanNew(16)`"},
        {"chanSend", "Send value to channel (blocks if full): `chanSend(ch, val)`"},
        {"chanRecv", "Receive value from channel (blocks if empty): `v = chanRecv(ch)`"},
        {"chanClose", "Close channel and wake waiters: `chanClose(ch)`"},
        {"chanLen", "Current queued items in channel: `chanLen(ch)`"},
        {"sleepMs", "Sleep for milliseconds: `sleepMs(50)`"},
        {"len", "Length of list or pack: `len(items)`"},
        {"sqrt", "Square root: `sqrt(x)`"},
        {"time", "Monotonic timestamp in seconds: `time()`"},
        {NULL, NULL}
    };
    for (int i = 0; docs[i].k; i++) {
        if (strcmp(docs[i].k, word) == 0) return docs[i].doc;
    }
    return NULL;
}

static void publish_diagnostics(const char* uri, const char* text) {
    char esc_uri[2048];
    json_escape(uri, esc_uri, sizeof(esc_uri));
    if (!text || !*text) {
        char msg[2560];
        snprintf(msg, sizeof(msg),
                 "{\"jsonrpc\":\"2.0\",\"method\":\"textDocument/publishDiagnostics\",\"params\":{\"uri\":\"%s\",\"diagnostics\":[]}}",
                 esc_uri);
        lsp_send(msg);
        return;
    }

    /* Resolve file path from file:// URI for `fuse` imports if possible */
    const char* path = (strncmp(uri, "file://", 7) == 0) ? uri + 7 : "main.fox";
    char err[256] = {0};
    char* resolved = fox_resolve_modules(path, text, err, sizeof(err));
    FoxCompilerContext* ctx = NULL;
    int rc = -1;

    if (!resolved) goto cleanup;
    ctx = (FoxCompilerContext*)malloc(sizeof(FoxCompilerContext));
    if (!ctx) {
        snprintf(err, sizeof(err), "Out of memory");
        goto cleanup;
    }
    rc = fox_compile_source(resolved, ctx, err, sizeof(err));

cleanup:
    free(ctx);
    ctx = NULL;
    free(resolved);
    resolved = NULL;

    if (rc == 0) {
        char msg[2560];
        snprintf(msg, sizeof(msg),
                 "{\"jsonrpc\":\"2.0\",\"method\":\"textDocument/publishDiagnostics\",\"params\":{\"uri\":\"%s\",\"diagnostics\":[]}}",
                 esc_uri);
        lsp_send(msg);
    } else {
        int err_line = 0;
        const char* lp = strstr(err, "line ");
        if (lp) {
            int l = parse_int_strict(lp + 5, 0, 1, 1000000);
            if (l > 0) err_line = l - 1;
        }
        char esc_err[512];
        json_escape(err[0] ? err : "Syntax/Type error", esc_err, sizeof(esc_err));
        char msg[3200];
        snprintf(msg, sizeof(msg),
                 "{\"jsonrpc\":\"2.0\",\"method\":\"textDocument/publishDiagnostics\",\"params\":{\"uri\":\"%s\","
                 "\"diagnostics\":[{\"range\":{\"start\":{\"line\":%d,\"character\":0},\"end\":{\"line\":%d,\"character\":80}},"
                 "\"severity\":1,\"source\":\"foxvc\",\"message\":\"%s\"}]}}",
                 esc_uri, err_line, err_line, esc_err);
        lsp_send(msg);
    }
}

static int find_act_def_line(const char* text, const char* name, char* sig_out, size_t sig_sz) {
    if (!text || !*name) return -1;
    int line = 0;
    const char* p = text;
    size_t nlen = strlen(name);
    while (*p) {
        const char* nl = strchr(p, '\n');
        size_t len = nl ? (size_t)(nl - p) : strlen(p);
        const char* s = p;
        size_t rem = len;
        while (rem > 0 && (*s == ' ' || *s == '\t')) { s++; rem--; }
        if (rem > 4 && strncmp(s, "act", 3) == 0 && (s[3] == ' ' || s[3] == '\t')) {
            s += 4; rem -= 4;
            while (rem > 0 && (*s == ' ' || *s == '\t')) { s++; rem--; }
            if (rem >= nlen && strncmp(s, name, nlen) == 0 &&
                (rem == nlen || s[nlen] == '(' || s[nlen] == ' ')) {
                if (sig_out && sig_sz > 0) {
                    size_t cp = len < sig_sz - 1 ? len : sig_sz - 1;
                    memcpy(sig_out, p, cp);
                    sig_out[cp] = '\0';
                }
                return line;
            }
        }
        line++;
        p = nl ? (nl + 1) : (p + len);
    }
    return -1;
}

int fox_lsp_main(int argc, char** argv) {
    (void)argc; (void)argv;
    char header[512];
    while (fgets(header, sizeof(header), stdin)) {
        size_t content_len = 0;
        do {
            if (strncmp(header, "Content-Length:", 15) == 0) {
                int parsed_len = parse_int_strict(header + 15, 0, 1, 4 * 1024 * 1024);
                content_len = (parsed_len > 0) ? (size_t)parsed_len : 0;
            }
            if (strcmp(header, "\r\n") == 0 || strcmp(header, "\n") == 0) break;
        } while (fgets(header, sizeof(header), stdin));

        if (content_len == 0 || content_len > 4 * 1024 * 1024) continue;
        char* body = (char*)malloc(content_len + 1);
        if (!body) break;
        size_t rd = fread(body, 1, content_len, stdin);
        if (rd != content_len) {
            free(body);
            body = NULL;
            break;
        }
        body[rd] = '\0';

        char method[128] = {0};
        json_get_str(body, "method", method, sizeof(method));
        int id = json_get_int(body, "id", -1);

        if (strcmp(method, "initialize") == 0) {
            char resp[1024];
            snprintf(resp, sizeof(resp),
                     "{\"jsonrpc\":\"2.0\",\"id\":%d,\"result\":{\"capabilities\":{"
                     "\"textDocumentSync\":1,"
                     "\"hoverProvider\":true,"
                     "\"definitionProvider\":true,"
                     "\"completionProvider\":{\"triggerCharacters\":[\".\",\" \"]}"
                     "},\"serverInfo\":{\"name\":\"foxvc-lsp\",\"version\":\"%s\"}}}",
                     id, FOXVC_VERSION_STRING);
            lsp_send(resp);
        } else if (strcmp(method, "shutdown") == 0) {
            char resp[128];
            snprintf(resp, sizeof(resp), "{\"jsonrpc\":\"2.0\",\"id\":%d,\"result\":null}", id);
            lsp_send(resp);
        } else if (strcmp(method, "exit") == 0) {
            free(body);
            break;
        } else if (strcmp(method, "textDocument/didOpen") == 0 || strcmp(method, "textDocument/didChange") == 0) {
            char uri[1024] = {0};
            if (json_get_str(body, "uri", uri, sizeof(uri))) {
                char* txt = json_get_large_str(body, "text");
                if (txt) {
                    LspDoc* d = doc_find_or_alloc(uri, 1);
                    if (d) {
                        free(d->text);
                        d->text = txt;
                        publish_diagnostics(uri, d->text);
                    } else {
                        free(txt);
                    }
                }
            }
        } else if (strcmp(method, "textDocument/hover") == 0 && id >= 0) {
            char uri[1024] = {0}, word[128] = {0};
            json_get_str(body, "uri", uri, sizeof(uri));
            int line = json_get_int(body, "line", 0);
            int ch = json_get_int(body, "character", 0);
            LspDoc* d = doc_find_or_alloc(uri, 0);
            if (d && d->text) word_at_pos(d->text, line, ch, word, sizeof(word));
            const char* doc = lookup_doc(word);
            char sig[256] = {0};
            if (!doc && d && d->text && find_act_def_line(d->text, word, sig, sizeof(sig)) >= 0) {
                doc = sig;
            }
            if (doc) {
                char esc[512];
                json_escape(doc, esc, sizeof(esc));
                char resp[1024];
                snprintf(resp, sizeof(resp),
                         "{\"jsonrpc\":\"2.0\",\"id\":%d,\"result\":{\"contents\":{\"kind\":\"markdown\",\"value\":\"**FoxVC**: %s\"}}}",
                         id, esc);
                lsp_send(resp);
            } else {
                char resp[128];
                snprintf(resp, sizeof(resp), "{\"jsonrpc\":\"2.0\",\"id\":%d,\"result\":null}", id);
                lsp_send(resp);
            }
        } else if (strcmp(method, "textDocument/definition") == 0 && id >= 0) {
            char uri[1024] = {0}, word[128] = {0};
            json_get_str(body, "uri", uri, sizeof(uri));
            int line = json_get_int(body, "line", 0);
            int ch = json_get_int(body, "character", 0);
            LspDoc* d = doc_find_or_alloc(uri, 0);
            int def_line = -1;
            if (d && d->text) {
                word_at_pos(d->text, line, ch, word, sizeof(word));
                def_line = find_act_def_line(d->text, word, NULL, 0);
            }
            if (def_line >= 0) {
                char esc_uri[2048];
                json_escape(uri, esc_uri, sizeof(esc_uri));
                char resp[2560];
                snprintf(resp, sizeof(resp),
                         "{\"jsonrpc\":\"2.0\",\"id\":%d,\"result\":{\"uri\":\"%s\",\"range\":{\"start\":{\"line\":%d,\"character\":0},\"end\":{\"line\":%d,\"character\":80}}}}",
                         id, esc_uri, def_line, def_line);
                lsp_send(resp);
            } else {
                char resp[128];
                snprintf(resp, sizeof(resp), "{\"jsonrpc\":\"2.0\",\"id\":%d,\"result\":null}", id);
                lsp_send(resp);
            }
        } else if (strcmp(method, "textDocument/completion") == 0 && id >= 0) {
            char resp[2048];
            snprintf(resp, sizeof(resp),
                     "{\"jsonrpc\":\"2.0\",\"id\":%d,\"result\":["
                     "{\"label\":\"act\",\"kind\":14},{\"label\":\"emit\",\"kind\":14},"
                     "{\"label\":\"pick\",\"kind\":14},{\"label\":\"alt\",\"kind\":14},"
                     "{\"label\":\"otherwise\",\"kind\":14},{\"label\":\"cycle\",\"kind\":14},"
                     "{\"label\":\"spin\",\"kind\":14},{\"label\":\"fuse\",\"kind\":14},"
                     "{\"label\":\"pack\",\"kind\":14},{\"label\":\"guard\",\"kind\":14},"
                     "{\"label\":\"trap\",\"kind\":14},{\"label\":\"say\",\"kind\":3},"
                     "{\"label\":\"spawn\",\"kind\":3},{\"label\":\"await\",\"kind\":3},"
                     "{\"label\":\"chanNew\",\"kind\":3},{\"label\":\"chanSend\",\"kind\":3},"
                     "{\"label\":\"chanRecv\",\"kind\":3},{\"label\":\"chanClose\",\"kind\":3}"
                     "]}", id);
            lsp_send(resp);
        } else if (id >= 0) {
            char resp[128];
            snprintf(resp, sizeof(resp), "{\"jsonrpc\":\"2.0\",\"id\":%d,\"result\":null}", id);
            lsp_send(resp);
        }

        free(body);
    }
    for (int i = 0; i < LSP_MAX_DOCS; i++) free(g_docs[i].text);
    return 0;
}
