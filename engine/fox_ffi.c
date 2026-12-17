/**
 * FoxVC Zero-Dependency C FFI Engine (fox_ffi.c)
 * Dynamic shared-library loader & ABI dispatcher via POSIX dlopen/dlsym.
 * Signature format: "<args>:<ret>" where each char is:
 *   d = double, f = float, i = int, l = long/size_t, s = const char*, p = void*, v = void (ret)
 */

#include "fox_core.h"

#ifdef FOX_ENABLE_FFI

#ifndef _WIN32
#include <dlfcn.h>
#ifdef FOX_ENABLE_CONCURRENCY
#include <pthread.h>
#endif

#define FOX_FFI_MAX_LIBS 64
#define FOX_FFI_MAX_SYMS 256
#define FOX_FFI_MAX_PTRS 1024
#define FOX_FFI_MAX_ARGS 6
#define FOX_FFI_MAX_BUF  (16U * 1024U * 1024U)

typedef struct {
    int used;
    void* handle;
} FoxFfiLib;

typedef struct {
    int used;
    void* fn_ptr;
    int argc;
    char arg_types[FOX_FFI_MAX_ARGS + 1];
    char ret_type;
} FoxFfiSym;

typedef struct {
    int used;
    int owned;
    size_t size;
    void* ptr;
} FoxFfiPtr;

static FoxFfiLib g_libs[FOX_FFI_MAX_LIBS];
static FoxFfiSym g_syms[FOX_FFI_MAX_SYMS];
static FoxFfiPtr g_ptrs[FOX_FFI_MAX_PTRS];

#ifdef FOX_ENABLE_CONCURRENCY
static pthread_mutex_t g_ffi_mu = PTHREAD_MUTEX_INITIALIZER;
#define FFI_LOCK()   pthread_mutex_lock(&g_ffi_mu)
#define FFI_UNLOCK() pthread_mutex_unlock(&g_ffi_mu)
#else
#define FFI_LOCK()   ((void)0)
#define FFI_UNLOCK() ((void)0)
#endif

static int is_valid_arg_type(char c) {
    return c == 'd' || c == 'f' || c == 'i' || c == 'l' || c == 's' || c == 'p';
}

static int is_valid_ret_type(char c) {
    return is_valid_arg_type(c) || c == 'v';
}

static int ptr_wrap(void* p, int owned, size_t size) {
    if (!p) return 0;
    FFI_LOCK();
    for (int i = 0; i < FOX_FFI_MAX_PTRS; i++) {
        if (!g_ptrs[i].used) {
            g_ptrs[i].used = 1;
            g_ptrs[i].owned = owned;
            g_ptrs[i].size = size;
            g_ptrs[i].ptr = p;
            FFI_UNLOCK();
            return i + 1;
        }
    }
    FFI_UNLOCK();
    return 0;
}

static void* ptr_unwrap(double handle) {
    int idx = (int)handle - 1;
    if (idx < 0 || idx >= FOX_FFI_MAX_PTRS) return NULL;
    FFI_LOCK();
    void* p = g_ptrs[idx].used ? g_ptrs[idx].ptr : NULL;
    FFI_UNLOCK();
    return p;
}

static double ffi_open(const char* path) {
    void* h = dlopen((path && path[0]) ? path : NULL, RTLD_LAZY);
    if (!h) return 0.0;
    FFI_LOCK();
    for (int i = 0; i < FOX_FFI_MAX_LIBS; i++) {
        if (!g_libs[i].used) {
            g_libs[i].used = 1;
            g_libs[i].handle = h;
            FFI_UNLOCK();
            return (double)(i + 1);
        }
    }
    FFI_UNLOCK();
    dlclose(h);
    return 0.0;
}

static double ffi_close(double lib_handle) {
    int idx = (int)lib_handle - 1;
    if (idx < 0 || idx >= FOX_FFI_MAX_LIBS) return 0.0;
    FFI_LOCK();
    if (!g_libs[idx].used) {
        FFI_UNLOCK();
        return 0.0;
    }
    void* h = g_libs[idx].handle;
    g_libs[idx].used = 0;
    g_libs[idx].handle = NULL;
    FFI_UNLOCK();
    if (h) dlclose(h);
    return 1.0;
}

static double ffi_bind(double lib_handle, const char* sym_name, const char* sig) {
    if (!sym_name || !sym_name[0] || !sig) return 0.0;
    int lidx = (int)lib_handle - 1;
    if (lidx < 0 || lidx >= FOX_FFI_MAX_LIBS) return 0.0;

    FFI_LOCK();
    void* lib = g_libs[lidx].used ? g_libs[lidx].handle : NULL;
    FFI_UNLOCK();
    if (!lib) return 0.0;

    const char* colon = strchr(sig, ':');
    if (!colon || !colon[1] || colon[2] != '\0') return 0.0;
    size_t n_args = (size_t)(colon - sig);
    if (n_args > FOX_FFI_MAX_ARGS) return 0.0;
    char ret_t = colon[1];
    if (!is_valid_ret_type(ret_t)) return 0.0;

    for (size_t i = 0; i < n_args; i++) {
        if (!is_valid_arg_type(sig[i])) return 0.0;
    }

    dlerror();
    void* fn_ptr = dlsym(lib, sym_name);
    if (!fn_ptr) return 0.0;

    FFI_LOCK();
    for (int i = 0; i < FOX_FFI_MAX_SYMS; i++) {
        if (!g_syms[i].used) {
            g_syms[i].used = 1;
            g_syms[i].fn_ptr = fn_ptr;
            g_syms[i].argc = (int)n_args;
            if (n_args > 0) memcpy(g_syms[i].arg_types, sig, n_args);
            g_syms[i].arg_types[n_args] = '\0';
            g_syms[i].ret_type = ret_t;
            FFI_UNLOCK();
            return (double)(i + 1);
        }
    }
    FFI_UNLOCK();
    return 0.0;
}

static intptr_t arg_to_gp(char t, double num, const char* str) {
    if (t == 's') return (intptr_t)(str ? str : "");
    if (t == 'p') return (intptr_t)ptr_unwrap(num);
    if (t == 'i') return (intptr_t)(int)num;
    return (intptr_t)(long)num;
}

static double call_gp_0_to_4(void* fn_ptr, int argc, const intptr_t* gp, char ret_t) {
    if (ret_t == 'd') {
        switch (argc) {
            case 0: { double (*f)(void); memcpy(&f, &fn_ptr, sizeof(f)); return f(); }
            case 1: { double (*f)(intptr_t); memcpy(&f, &fn_ptr, sizeof(f)); return f(gp[0]); }
            case 2: { double (*f)(intptr_t, intptr_t); memcpy(&f, &fn_ptr, sizeof(f)); return f(gp[0], gp[1]); }
            case 3: { double (*f)(intptr_t, intptr_t, intptr_t); memcpy(&f, &fn_ptr, sizeof(f)); return f(gp[0], gp[1], gp[2]); }
            default: { double (*f)(intptr_t, intptr_t, intptr_t, intptr_t); memcpy(&f, &fn_ptr, sizeof(f)); return f(gp[0], gp[1], gp[2], gp[3]); }
        }
    }
    if (ret_t == 'i') {
        int r = 0;
        switch (argc) {
            case 0: { int (*f)(void); memcpy(&f, &fn_ptr, sizeof(f)); r = f(); break; }
            case 1: { int (*f)(intptr_t); memcpy(&f, &fn_ptr, sizeof(f)); r = f(gp[0]); break; }
            case 2: { int (*f)(intptr_t, intptr_t); memcpy(&f, &fn_ptr, sizeof(f)); r = f(gp[0], gp[1]); break; }
            case 3: { int (*f)(intptr_t, intptr_t, intptr_t); memcpy(&f, &fn_ptr, sizeof(f)); r = f(gp[0], gp[1], gp[2]); break; }
            default: { int (*f)(intptr_t, intptr_t, intptr_t, intptr_t); memcpy(&f, &fn_ptr, sizeof(f)); r = f(gp[0], gp[1], gp[2], gp[3]); break; }
        }
        return (double)r;
    }
    if (ret_t == 'l') {
        long r = 0;
        switch (argc) {
            case 0: { long (*f)(void); memcpy(&f, &fn_ptr, sizeof(f)); r = f(); break; }
            case 1: { long (*f)(intptr_t); memcpy(&f, &fn_ptr, sizeof(f)); r = f(gp[0]); break; }
            case 2: { long (*f)(intptr_t, intptr_t); memcpy(&f, &fn_ptr, sizeof(f)); r = f(gp[0], gp[1]); break; }
            case 3: { long (*f)(intptr_t, intptr_t, intptr_t); memcpy(&f, &fn_ptr, sizeof(f)); r = f(gp[0], gp[1], gp[2]); break; }
            default: { long (*f)(intptr_t, intptr_t, intptr_t, intptr_t); memcpy(&f, &fn_ptr, sizeof(f)); r = f(gp[0], gp[1], gp[2], gp[3]); break; }
        }
        return (double)r;
    }
    if (ret_t == 'p' || ret_t == 's') {
        void* r = NULL;
        switch (argc) {
            case 0: { void* (*f)(void); memcpy(&f, &fn_ptr, sizeof(f)); r = f(); break; }
            case 1: { void* (*f)(intptr_t); memcpy(&f, &fn_ptr, sizeof(f)); r = f(gp[0]); break; }
            case 2: { void* (*f)(intptr_t, intptr_t); memcpy(&f, &fn_ptr, sizeof(f)); r = f(gp[0], gp[1]); break; }
            case 3: { void* (*f)(intptr_t, intptr_t, intptr_t); memcpy(&f, &fn_ptr, sizeof(f)); r = f(gp[0], gp[1], gp[2]); break; }
            default: { void* (*f)(intptr_t, intptr_t, intptr_t, intptr_t); memcpy(&f, &fn_ptr, sizeof(f)); r = f(gp[0], gp[1], gp[2], gp[3]); break; }
        }
        return (double)ptr_wrap(r, 0, 0);
    }
    /* ret_t == 'v' */
    switch (argc) {
        case 0: { void (*f)(void); memcpy(&f, &fn_ptr, sizeof(f)); f(); break; }
        case 1: { void (*f)(intptr_t); memcpy(&f, &fn_ptr, sizeof(f)); f(gp[0]); break; }
        case 2: { void (*f)(intptr_t, intptr_t); memcpy(&f, &fn_ptr, sizeof(f)); f(gp[0], gp[1]); break; }
        case 3: { void (*f)(intptr_t, intptr_t, intptr_t); memcpy(&f, &fn_ptr, sizeof(f)); f(gp[0], gp[1], gp[2]); break; }
        default: { void (*f)(intptr_t, intptr_t, intptr_t, intptr_t); memcpy(&f, &fn_ptr, sizeof(f)); f(gp[0], gp[1], gp[2], gp[3]); break; }
    }
    return 0.0;
}

static double ffi_call(double sym_handle, const double* args, const char** strs, int argc) {
    int sidx = (int)sym_handle - 1;
    if (sidx < 0 || sidx >= FOX_FFI_MAX_SYMS) return 0.0;

    FFI_LOCK();
    FoxFfiSym sym = g_syms[sidx];
    FFI_UNLOCK();
    if (!sym.used || !sym.fn_ptr) return 0.0;
    if (argc < sym.argc) return 0.0;

    /* Fast path for homogeneous double args (0..4) */
    int all_double = 1;
    for (int i = 0; i < sym.argc; i++) {
        if (sym.arg_types[i] != 'd') { all_double = 0; break; }
    }
    if (all_double && sym.argc > 0 && sym.argc <= 4 && sym.ret_type == 'd') {
        switch (sym.argc) {
            case 1: { double (*f)(double); memcpy(&f, &sym.fn_ptr, sizeof(f)); return f(args[0]); }
            case 2: { double (*f)(double, double); memcpy(&f, &sym.fn_ptr, sizeof(f)); return f(args[0], args[1]); }
            case 3: { double (*f)(double, double, double); memcpy(&f, &sym.fn_ptr, sizeof(f)); return f(args[0], args[1], args[2]); }
            case 4: { double (*f)(double, double, double, double); memcpy(&f, &sym.fn_ptr, sizeof(f)); return f(args[0], args[1], args[2], args[3]); }
        }
    }
    if (sym.argc == 1 && sym.arg_types[0] == 'f' && sym.ret_type == 'f') {
        float (*f)(float);
        memcpy(&f, &sym.fn_ptr, sizeof(f));
        return (double)f((float)args[0]);
    }

    /* General GP path (i, l, s, p) for 0..4 args */
    int any_fp = 0;
    intptr_t gp[FOX_FFI_MAX_ARGS] = {0};
    for (int i = 0; i < sym.argc && i < FOX_FFI_MAX_ARGS; i++) {
        char t = sym.arg_types[i];
        if (t == 'd' || t == 'f') { any_fp = 1; break; }
        gp[i] = arg_to_gp(t, args[i], strs ? strs[i] : NULL);
    }
    if (!any_fp && sym.argc <= 4) {
        return call_gp_0_to_4(sym.fn_ptr, sym.argc, gp, sym.ret_type);
    }

    /* Mixed 2-arg (GP, double) or (double, GP) common SDK callbacks */
    if (sym.argc == 2 && sym.ret_type == 'd') {
        if ((sym.arg_types[0] == 'p' || sym.arg_types[0] == 'i' || sym.arg_types[0] == 's') && sym.arg_types[1] == 'd') {
            double (*f)(intptr_t, double);
            memcpy(&f, &sym.fn_ptr, sizeof(f));
            return f(arg_to_gp(sym.arg_types[0], args[0], strs ? strs[0] : NULL), args[1]);
        }
    }
    return 0.0;
}

static double ffi_buf(double size_d) {
    if (size_d <= 0.0 || size_d > (double)FOX_FFI_MAX_BUF) return 0.0;
    size_t sz = (size_t)size_d;
    void* p = calloc(1, sz);
    if (!p) return 0.0;
    int slot = ptr_wrap(p, 1, sz);
    if (slot == 0) {
        free(p);
        return 0.0;
    }
    return (double)slot;
}

static double ffi_free(double ptr_handle) {
    int idx = (int)ptr_handle - 1;
    if (idx < 0 || idx >= FOX_FFI_MAX_PTRS) return 0.0;
    FFI_LOCK();
    if (!g_ptrs[idx].used) {
        FFI_UNLOCK();
        return 0.0;
    }
    void* p = g_ptrs[idx].ptr;
    int owned = g_ptrs[idx].owned;
    g_ptrs[idx].used = 0;
    g_ptrs[idx].owned = 0;
    g_ptrs[idx].size = 0;
    g_ptrs[idx].ptr = NULL;
    FFI_UNLOCK();
    if (owned && p) free(p);
    return 1.0;
}

static double ffi_str_set(double ptr_handle, const char* s) {
    int idx = (int)ptr_handle - 1;
    if (idx < 0 || idx >= FOX_FFI_MAX_PTRS || !s) return 0.0;
    FFI_LOCK();
    if (!g_ptrs[idx].used || !g_ptrs[idx].owned || !g_ptrs[idx].ptr || g_ptrs[idx].size == 0) {
        FFI_UNLOCK();
        return 0.0;
    }
    size_t len = strlen(s);
    if (len >= g_ptrs[idx].size) len = g_ptrs[idx].size - 1;
    if (len > 0) memcpy(g_ptrs[idx].ptr, s, len);
    ((char*)g_ptrs[idx].ptr)[len] = '\0';
    FFI_UNLOCK();
    return (double)len;
}

static double ffi_str_print(double ptr_handle) {
    const char* s = (const char*)ptr_unwrap(ptr_handle);
    if (!s) return 0.0;
    printf("%s\n", s);
    return 1.0;
}

int fox_ffi_dispatch(const char* name, const double* args, const char** strs, int argc, double* out_val) {
    if (!name || !out_val) return 0;
    if (strcmp(name, "cOpen") == 0) {
        const char* p = (argc >= 1 && strs) ? strs[0] : "";
        *out_val = ffi_open(p);
        return 1;
    }
    if (strcmp(name, "cClose") == 0 && argc >= 1 && args) {
        *out_val = ffi_close(args[0]);
        return 1;
    }
    if (strcmp(name, "cBind") == 0 && argc >= 3 && args && strs) {
        *out_val = ffi_bind(args[0], strs[1], strs[2]);
        return 1;
    }
    if (strcmp(name, "cCall") == 0 && argc >= 1 && args) {
        *out_val = ffi_call(args[0], args + 1, strs ? (strs + 1) : NULL, argc - 1);
        return 1;
    }
    if (strcmp(name, "cBuf") == 0 && argc >= 1 && args) {
        *out_val = ffi_buf(args[0]);
        return 1;
    }
    if (strcmp(name, "cFree") == 0 && argc >= 1 && args) {
        *out_val = ffi_free(args[0]);
        return 1;
    }
    if (strcmp(name, "cStrSet") == 0 && argc >= 2 && args && strs) {
        *out_val = ffi_str_set(args[0], strs[1]);
        return 1;
    }
    if (strcmp(name, "cStrPrint") == 0 && argc >= 1 && args) {
        *out_val = ffi_str_print(args[0]);
        return 1;
    }
    return 0;
}

#else
int fox_ffi_dispatch(const char* name, const double* args, const char** strs, int argc, double* out_val) {
    (void)name; (void)args; (void)strs; (void)argc; (void)out_val;
    return 0;
}
#endif
#endif /* FOX_ENABLE_FFI */
