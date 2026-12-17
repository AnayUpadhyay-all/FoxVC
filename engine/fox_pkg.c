/**
 * FoxVC Multi-File Module Resolver (`fuse`) & `mit` Package Manager (fox_pkg.c)
 * Pure C implementation with zero external runtime dependencies.
 */

#include "fox_core.h"

#ifdef _WIN32
#include <direct.h>
#include <windows.h>
#define fox_mkdir(p) _mkdir(p)
#define fox_stat _stat
#define FOX_PATH_SEP '\\'
#else
#include <dirent.h>
#include <limits.h>
#include <sys/stat.h>
#include <unistd.h>
#define fox_mkdir(p) mkdir((p), 0755)
#define fox_stat stat
#define FOX_PATH_SEP '/'
#endif

#define FOX_MAX_MODULES 256
#define FOX_BUF_INIT 16384

typedef struct {
    char* data;
    size_t len;
    size_t cap;
} FoxStrBuf;

typedef struct {
    char visited[FOX_MAX_MODULES][1024];
    int visited_count;
    char visiting[FOX_MAX_MODULES][1024];
    int visiting_count;
} FoxModGraph;

static int buf_append(FoxStrBuf* b, const char* s, size_t n) {
    if (!b || (!s && n > 0)) return -1;
    if (n > SIZE_MAX - b->len - 1) return -1;
    if (b->len + n + 1 > b->cap) {
        size_t ncap = b->cap ? b->cap : FOX_BUF_INIT;
        size_t needed = b->len + n + 1;
        while (ncap < needed) {
            if (ncap > SIZE_MAX / 2) {
                ncap = needed;
                break;
            }
            ncap *= 2;
        }
        char* p = (char*)realloc(b->data, ncap);
        if (!p) return -1;
        b->data = p;
        b->cap = ncap;
    }
    if (n > 0) memcpy(b->data + b->len, s, n);
    b->len += n;
    b->data[b->len] = '\0';
    return 0;
}

static int is_safe_shell_arg(const char* s) {
    if (!s || !*s) return 0;
    for (const unsigned char* p = (const unsigned char*)s; *p; p++) {
        unsigned char c = *p;
        if (c < 32 || c == '"' || c == '\'' || c == '`' || c == '$' ||
            c == ';' || c == '|' || c == '&' || c == '>' || c == '<' ||
            c == '(' || c == ')' || c == '\n' || c == '\r') {
            return 0;
        }
    }
    return 1;
}

static int file_exists(const char* path) {
    struct fox_stat st;
    return fox_stat(path, &st) == 0 && S_ISREG(st.st_mode);
}

static int dir_exists(const char* path) {
    struct fox_stat st;
    return fox_stat(path, &st) == 0 && S_ISDIR(st.st_mode);
}

static char* pkg_read_file(const char* path) {
    if (!path || !*path) return NULL;
    FILE* f = fopen(path, "rb");
    if (!f) return NULL;
    if (fseek(f, 0, SEEK_END) != 0) { fclose(f); return NULL; }
    long sz = ftell(f);
    if (sz < 0 || (unsigned long)sz > 16UL * 1024UL * 1024UL) { fclose(f); return NULL; }
    fseek(f, 0, SEEK_SET);
    size_t alloc_sz = (size_t)sz + 1;
    char* buf = (char*)malloc(alloc_sz);
    if (!buf) { fclose(f); return NULL; }
    size_t rd = fread(buf, 1, (size_t)sz, f);
    buf[rd] = '\0';
    fclose(f);
    return buf;
}

static void get_dirname(const char* path, char* out, size_t out_sz) {
    fox_copy_str(out, path, out_sz);
    char* last_slash = strrchr(out, '/');
    char* last_bslash = strrchr(out, '\\');
    char* sep = last_slash > last_bslash ? last_slash : last_bslash;
    if (sep) *sep = '\0';
    else fox_copy_str(out, ".", out_sz);
}

static void canonicalize_path(const char* path, char* out, size_t out_sz) {
#ifdef _WIN32
    if (!_fullpath(out, path, out_sz)) fox_copy_str(out, path, out_sz);
#else
    char tmp[PATH_MAX];
    if (realpath(path, tmp)) fox_copy_str(out, tmp, out_sz);
    else fox_copy_str(out, path, out_sz);
#endif
}

static int list_contains(char arr[][1024], int count, const char* target) {
    for (int i = 0; i < count; i++) {
        if (strcmp(arr[i], target) == 0) return 1;
    }
    return 0;
}

/* Try resolving `fuse "<spec>"` relative to base_dir or .fox_modules/ */
static int locate_module(const char* base_dir, const char* spec, char* out, size_t out_sz) {
    const char* candidates[6];
    char buf[6][2048];

    snprintf(buf[0], sizeof(buf[0]), "%s/%s", base_dir, spec);
    snprintf(buf[1], sizeof(buf[1]), "%s/%s.fox", base_dir, spec);
    snprintf(buf[2], sizeof(buf[2]), "%s/%s/main.fox", base_dir, spec);
    snprintf(buf[3], sizeof(buf[3]), ".fox_modules/%s/main.fox", spec);
    snprintf(buf[4], sizeof(buf[4]), ".fox_modules/%s/%s.fox", spec, spec);
    snprintf(buf[5], sizeof(buf[5]), ".fox_modules/%s.fox", spec);

    for (int i = 0; i < 6; i++) candidates[i] = buf[i];
    for (int i = 0; i < 6; i++) {
        if (file_exists(candidates[i])) {
            canonicalize_path(candidates[i], out, out_sz);
            return 0;
        }
    }
    return -1;
}

static int parse_fuse_line(const char* line, size_t line_len, char* spec_out, size_t spec_sz) {
    size_t i = 0;
    while (i < line_len && (line[i] == ' ' || line[i] == '\t')) i++;
    if (i + 4 > line_len || strncmp(line + i, "fuse", 4) != 0) return 0;
    i += 4;
    if (i >= line_len || (line[i] != ' ' && line[i] != '\t')) return 0;
    while (i < line_len && (line[i] == ' ' || line[i] == '\t')) i++;
    if (i >= line_len || (line[i] != '"' && line[i] != '\'')) return 0;
    char q = line[i++];
    size_t start = i;
    while (i < line_len && line[i] != q) i++;
    if (i >= line_len) return 0;
    size_t slen = i - start;
    if (slen == 0 || slen >= spec_sz) return 0;
    memcpy(spec_out, line + start, slen);
    spec_out[slen] = '\0';
    return 1;
}

static int resolve_recursive(const char* file_path, const char* source, FoxModGraph* g,
                             FoxStrBuf* out, char* err, size_t err_sz) {
    char canon[1024];
    canonicalize_path(file_path, canon, sizeof(canon));

    if (list_contains(g->visiting, g->visiting_count, canon)) {
        snprintf(err, err_sz, "Circular fuse import detected: '%s'", canon);
        return -1;
    }
    if (list_contains(g->visited, g->visited_count, canon)) return 0;
    if (g->visiting_count >= FOX_MAX_MODULES || g->visited_count >= FOX_MAX_MODULES) {
        snprintf(err, err_sz, "Exceeded maximum module limit (%d)", FOX_MAX_MODULES);
        return -1;
    }

    fox_copy_str(g->visiting[g->visiting_count++], canon, 1024);

    char base_dir[1024];
    get_dirname(canon, base_dir, sizeof(base_dir));

    FoxStrBuf self_body = {NULL, 0, 0};
    char* mod_src = NULL;
    int status = -1;
    if (!source || !g || !out) return -1;
    const char* p = source;
    while (*p) {
        const char* nl = strchr(p, '\n');
        size_t line_len = nl ? (size_t)(nl - p) : strlen(p);
        char spec[512];
        if (parse_fuse_line(p, line_len, spec, sizeof(spec))) {
            char mod_path[1024];
            if (locate_module(base_dir, spec, mod_path, sizeof(mod_path)) != 0) {
                snprintf(err, err_sz, "Module '%s' not found (try: mit install %s)", spec, spec);
                goto cleanup;
            }
            mod_src = pkg_read_file(mod_path);
            if (!mod_src) {
                snprintf(err, err_sz, "Could not read module '%s'", mod_path);
                goto cleanup;
            }
            int rc = resolve_recursive(mod_path, mod_src, g, out, err, err_sz);
            free(mod_src);
            mod_src = NULL;
            if (rc != 0) goto cleanup;
        } else {
            if (buf_append(&self_body, p, line_len) != 0 || buf_append(&self_body, "\n", 1) != 0) {
                snprintf(err, err_sz, "Out of memory resolving modules");
                goto cleanup;
            }
        }
        p = nl ? (nl + 1) : (p + line_len);
    }

    if (self_body.data && self_body.len > 0) {
        if (buf_append(out, self_body.data, self_body.len) != 0) {
            snprintf(err, err_sz, "Out of memory assembling modules");
            goto cleanup;
        }
    }

    fox_copy_str(g->visited[g->visited_count++], canon, 1024);
    status = 0;

cleanup:
    free(mod_src);
    free(self_body.data);
    if (g->visiting_count > 0) g->visiting_count--;
    return status;
}

char* fox_resolve_modules(const char* entry_path, const char* source, char* err_buf, size_t err_buf_size) {
    if (!source) {
        if (err_buf && err_buf_size) snprintf(err_buf, err_buf_size, "Null source input");
        return NULL;
    }
    FoxModGraph* g = (FoxModGraph*)calloc(1, sizeof(FoxModGraph));
    if (!g) {
        if (err_buf && err_buf_size) snprintf(err_buf, err_buf_size, "Out of memory");
        return NULL;
    }
    FoxStrBuf out = {NULL, 0, 0};
    if (buf_append(&out, "", 0) != 0) {
        free(g);
        return NULL;
    }
    if (resolve_recursive(entry_path ? entry_path : "main.fox", source, g, &out, err_buf, err_buf_size) != 0) {
        free(out.data);
        free(g);
        return NULL;
    }
    free(g);
    return out.data;
}

/* ============================================================================
 * `mit` Package Manager (mit init / install / remove / list)
 * ============================================================================ */

static void pkg_base_name(const char* spec, char* out, size_t out_sz) {
    char tmp[512];
    fox_copy_str(tmp, spec, sizeof(tmp));
    char* at = strchr(tmp, '@');
    if (at) *at = '\0';

    size_t len = strlen(tmp);
    while (len > 1 && (tmp[len - 1] == '/' || tmp[len - 1] == '\\')) tmp[--len] = '\0';
    if (len > 4 && strcmp(tmp + len - 4, ".git") == 0) tmp[len - 4] = '\0';

    const char* slash = strrchr(tmp, '/');
    const char* bslash = strrchr(tmp, '\\');
    const char* base = slash > bslash ? slash + 1 : (bslash ? bslash + 1 : tmp);
    if (strncmp(base, "foxvc-", 6) == 0 && base[6] != '\0') base += 6;
    fox_copy_str(out, base, out_sz);
}

static int upsert_pack_dep(const char* pkg, const char* ver) {
    char* existing = pkg_read_file("fox.pack");
    FoxStrBuf out = {NULL, 0, 0};
    int in_deps = 0, replaced = 0, has_deps = 0;

    if (!existing) {
        char init_buf[512];
        snprintf(init_buf, sizeof(init_buf),
                 "name = \"app\"\nversion = \"0.1.0\"\nentry = \"main.fox\"\n\n[deps]\n%s = \"%s\"\n",
                 pkg, ver);
        FILE* f = fopen("fox.pack", "w");
        if (!f) return -1;
        fputs(init_buf, f);
        fclose(f);
        return 0;
    }

    const char* p = existing;
    while (*p) {
        const char* nl = strchr(p, '\n');
        size_t len = nl ? (size_t)(nl - p) : strlen(p);
        char line[512];
        size_t cp = len < sizeof(line) - 1 ? len : sizeof(line) - 1;
        memcpy(line, p, cp);
        line[cp] = '\0';

        if (line[0] == '[') {
            if (in_deps && !replaced) {
                char dep_line[256];
                snprintf(dep_line, sizeof(dep_line), "%s = \"%s\"\n", pkg, ver);
                buf_append(&out, dep_line, strlen(dep_line));
                replaced = 1;
            }
            in_deps = (strncmp(line, "[deps]", 6) == 0);
            if (in_deps) has_deps = 1;
        } else if (in_deps) {
            size_t klen = strlen(pkg);
            if (strncmp(line, pkg, klen) == 0 && (line[klen] == ' ' || line[klen] == '=')) {
                char dep_line[256];
                snprintf(dep_line, sizeof(dep_line), "%s = \"%s\"\n", pkg, ver);
                buf_append(&out, dep_line, strlen(dep_line));
                replaced = 1;
                p = nl ? (nl + 1) : (p + len);
                continue;
            }
        }
        buf_append(&out, line, strlen(line));
        buf_append(&out, "\n", 1);
        p = nl ? (nl + 1) : (p + len);
    }

    if (!has_deps) {
        buf_append(&out, "\n[deps]\n", 8);
    }
    if (!replaced) {
        char dep_line[256];
        snprintf(dep_line, sizeof(dep_line), "%s = \"%s\"\n", pkg, ver);
        buf_append(&out, dep_line, strlen(dep_line));
    }

    FILE* f = fopen("fox.pack", "w");
    if (f) {
        if (out.data) fputs(out.data, f);
        fclose(f);
    }
    free(out.data);
    free(existing);
    return f ? 0 : -1;
}

static int remove_pack_dep(const char* pkg) {
    char* existing = pkg_read_file("fox.pack");
    if (!existing) return 0;
    FoxStrBuf out = {NULL, 0, 0};
    int in_deps = 0;
    const char* p = existing;
    while (*p) {
        const char* nl = strchr(p, '\n');
        size_t len = nl ? (size_t)(nl - p) : strlen(p);
        char line[512];
        size_t cp = len < sizeof(line) - 1 ? len : sizeof(line) - 1;
        memcpy(line, p, cp);
        line[cp] = '\0';

        if (line[0] == '[') in_deps = (strncmp(line, "[deps]", 6) == 0);
        else if (in_deps) {
            size_t klen = strlen(pkg);
            if (strncmp(line, pkg, klen) == 0 && (line[klen] == ' ' || line[klen] == '=')) {
                p = nl ? (nl + 1) : (p + len);
                continue;
            }
        }
        buf_append(&out, line, strlen(line));
        buf_append(&out, "\n", 1);
        p = nl ? (nl + 1) : (p + len);
    }
    FILE* f = fopen("fox.pack", "w");
    if (f) {
        if (out.data) fputs(out.data, f);
        fclose(f);
    }
    free(out.data);
    free(existing);
    return 0;
}

static int copy_dir_recursive(const char* src, const char* dst) {
    if (!is_safe_shell_arg(src) || !is_safe_shell_arg(dst)) return -1;
    fox_mkdir(dst);
    char cmd[2048];
#ifdef _WIN32
    snprintf(cmd, sizeof(cmd), "xcopy /E /I /Y /Q \"%s\" \"%s\" >nul", src, dst);
#else
    snprintf(cmd, sizeof(cmd), "cp -R \"%s\"/. \"%s\"/", src, dst);
#endif
    return system(cmd);
}

static int install_one_package(const char* raw_spec) {
    char spec[512], ver[64] = "latest";
    fox_copy_str(spec, raw_spec, sizeof(spec));
    char* at = strchr(spec, '@');
    if (at) {
        *at = '\0';
        fox_copy_str(ver, at + 1, sizeof(ver));
    }

    char name[128];
    pkg_base_name(spec, name, sizeof(name));
    if (!*name || !is_safe_shell_arg(name) || !is_safe_shell_arg(ver) || !is_safe_shell_arg(spec)) {
        fprintf(stderr, "Error: Invalid package name or version '%s'\n", raw_spec);
        return 1;
    }

    fox_mkdir(".fox_modules");
    char dest[512];
    snprintf(dest, sizeof(dest), ".fox_modules/%s", name);

    /* 1. Local directory path */
    if (dir_exists(spec)) {
        if (copy_dir_recursive(spec, dest) != 0) {
            fprintf(stderr, "Error: Failed to copy local package '%s'\n", spec);
            return 1;
        }
        upsert_pack_dep(name, ver);
        printf("✓ Installed %s (%s) from %s -> %s\n", name, ver, spec, dest);
        return 0;
    }

    /* 2. Local registry ($FOXVC_REGISTRY/<name> or ~/.foxvc/registry/<name>) */
    const char* reg = getenv("FOXVC_REGISTRY");
    char home_reg[512] = {0};
    if (!reg || !*reg) {
        const char* home = getenv("HOME");
        if (home && *home) {
            snprintf(home_reg, sizeof(home_reg), "%s/.foxvc/registry", home);
            reg = home_reg;
        }
    }
    if (reg && *reg) {
        char reg_pkg[768];
        snprintf(reg_pkg, sizeof(reg_pkg), "%s/%s", reg, name);
        if (dir_exists(reg_pkg)) {
            if (copy_dir_recursive(reg_pkg, dest) != 0) {
                fprintf(stderr, "Error: Failed to copy registry package '%s'\n", reg_pkg);
                return 1;
            }
            upsert_pack_dep(name, ver);
            printf("✓ Installed %s (%s) from registry -> %s\n", name, ver, dest);
            return 0;
        }
    }

    /* 3. Git repository (URL, user/repo, or AnayUpadhyay-all/foxvc-<name>) */
    char url[768];
    if (strncmp(spec, "http://", 7) == 0 || strncmp(spec, "https://", 8) == 0 || strncmp(spec, "git@", 4) == 0) {
        fox_copy_str(url, spec, sizeof(url));
    } else if (strchr(spec, '/')) {
        snprintf(url, sizeof(url), "https://github.com/%s.git", spec);
    } else {
        snprintf(url, sizeof(url), "https://github.com/AnayUpadhyay-all/foxvc-%s.git", spec);
    }

    char cmd[1536];
    if (dir_exists(dest)) {
#ifdef _WIN32
        snprintf(cmd, sizeof(cmd), "rmdir /S /Q \"%s\"", dest);
#else
        snprintf(cmd, sizeof(cmd), "rm -rf \"%s\"", dest);
#endif
        if (system(cmd) != 0) return 1;
    }

    if (strcmp(ver, "latest") != 0) {
        snprintf(cmd, sizeof(cmd), "git clone --depth 1 --branch \"%s\" \"%s\" \"%s\"", ver, url, dest);
    } else {
        snprintf(cmd, sizeof(cmd), "git clone --depth 1 \"%s\" \"%s\"", url, dest);
    }

    printf("📦 mit installing %s from %s ...\n", name, url);
    if (system(cmd) != 0) {
        fprintf(stderr, "Error: Failed to install '%s' (not in local path, registry, or %s)\n", raw_spec, url);
        return 1;
    }
    upsert_pack_dep(name, ver);
    printf("✓ Installed %s (%s) -> %s\n", name, ver, dest);
    return 0;
}

static void print_mit_help(void) {
    printf("🦊 mit — FoxVC Package Manager (v%s)\n", FOXVC_VERSION_STRING);
    printf("Usage:\n");
    printf("  mit init                     Create fox.pack in current directory\n");
    printf("  mit install <pkg[@ver]>      Install package from registry, path, or GitHub\n");
    printf("  mit install                  Install all dependencies listed in fox.pack\n");
    printf("  mit remove <pkg>             Remove installed package\n");
    printf("  mit list                     List installed packages in .fox_modules/\n");
}

int fox_mit_main(int argc, char** argv) {
    if (argc < 2 || strcmp(argv[1], "-h") == 0 || strcmp(argv[1], "--help") == 0) {
        print_mit_help();
        return argc < 2 ? 1 : 0;
    }

    if (strcmp(argv[1], "init") == 0) {
        if (file_exists("fox.pack")) {
            printf("fox.pack already exists.\n");
            return 0;
        }
        FILE* f = fopen("fox.pack", "w");
        if (!f) {
            fprintf(stderr, "Error: Could not create fox.pack\n");
            return 1;
        }
        fputs("name = \"app\"\nversion = \"0.1.0\"\nentry = \"main.fox\"\n\n[deps]\n", f);
        fclose(f);
        printf("✓ Created fox.pack\n");
        return 0;
    }

    if (strcmp(argv[1], "install") == 0 || strcmp(argv[1], "i") == 0) {
        if (argc >= 3) {
            int rc = 0;
            for (int i = 2; i < argc; i++) {
                if (install_one_package(argv[i]) != 0) rc = 1;
            }
            return rc;
        }
        char* pack = pkg_read_file("fox.pack");
        if (!pack) {
            fprintf(stderr, "Error: No package specified and no fox.pack found.\n");
            return 1;
        }
        int in_deps = 0, rc = 0;
        const char* p = pack;
        while (*p) {
            const char* nl = strchr(p, '\n');
            size_t len = nl ? (size_t)(nl - p) : strlen(p);
            char line[512];
            size_t cp = len < sizeof(line) - 1 ? len : sizeof(line) - 1;
            memcpy(line, p, cp);
            line[cp] = '\0';
            if (line[0] == '[') in_deps = (strncmp(line, "[deps]", 6) == 0);
            else if (in_deps && line[0] != '\0' && line[0] != '#') {
                char* eq = strchr(line, '=');
                if (eq) {
                    *eq = '\0';
                    char* k = line;
                    while (*k == ' ' || *k == '\t') k++;
                    char* ke = k + strlen(k);
                    while (ke > k && (ke[-1] == ' ' || ke[-1] == '\t')) *--ke = '\0';
                    if (*k && install_one_package(k) != 0) rc = 1;
                }
            }
            p = nl ? (nl + 1) : (p + len);
        }
        free(pack);
        return rc;
    }

    if (strcmp(argv[1], "remove") == 0 || strcmp(argv[1], "rm") == 0) {
        if (argc < 3 || !is_safe_shell_arg(argv[2])) {
            fprintf(stderr, "Error: Usage: mit remove <pkg>\n");
            return 1;
        }
        char dest[512];
        snprintf(dest, sizeof(dest), ".fox_modules/%s", argv[2]);
        if (dir_exists(dest)) {
            char cmd[768];
#ifdef _WIN32
            snprintf(cmd, sizeof(cmd), "rmdir /S /Q \"%s\"", dest);
#else
            snprintf(cmd, sizeof(cmd), "rm -rf \"%s\"", dest);
#endif
            if (system(cmd) != 0) return 1;
        }
        remove_pack_dep(argv[2]);
        printf("✓ Removed %s\n", argv[2]);
        return 0;
    }

    if (strcmp(argv[1], "list") == 0 || strcmp(argv[1], "ls") == 0) {
        if (!dir_exists(".fox_modules")) {
            printf("No packages installed (.fox_modules/ not found).\n");
            return 0;
        }
#ifndef _WIN32
        DIR* d = opendir(".fox_modules");
        if (d) {
            struct dirent* ent;
            while ((ent = readdir(d)) != NULL) {
                if (ent->d_name[0] != '.') printf("  • %s\n", ent->d_name);
            }
            closedir(d);
        }
#endif
        return 0;
    }

    fprintf(stderr, "Unknown mit command '%s'\n", argv[1]);
    print_mit_help();
    return 1;
}
