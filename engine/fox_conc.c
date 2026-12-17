/**
 * FoxVC True Concurrency & Message-Passing Channels (fox_conc.c)
 * Pure C OS-thread tasks (`spawn` / `await`) + bounded thread-safe channels.
 * Each spawned task runs in its own isolated thread-local FoxVM arena.
 */

#include "fox_core.h"

#ifdef FOX_ENABLE_CONCURRENCY

#ifndef _WIN32
#include <pthread.h>
#include <time.h>
#include <unistd.h>

#define FOX_MAX_TASKS 256
#define FOX_MAX_CHANS 128
#define FOX_CHAN_DEFAULT_CAP 256
#define FOX_CHAN_MAX_CAP 4096

typedef struct {
    int used;
    int done;
    int fn_addr;
    double args[FOX_MAX_PARAMS];
    int argc;
    double result;
    pthread_t thread;
    pthread_mutex_t mu;
    pthread_cond_t cv;
} FoxTask;

typedef struct {
    int used;
    int closed;
    int cap;
    int head;
    int tail;
    int count;
    double buf[FOX_CHAN_MAX_CAP];
    pthread_mutex_t mu;
    pthread_cond_t not_empty;
    pthread_cond_t not_full;
} FoxChannel;

static FoxTask g_tasks[FOX_MAX_TASKS];
static pthread_mutex_t g_tasks_mu = PTHREAD_MUTEX_INITIALIZER;

static FoxChannel g_chans[FOX_MAX_CHANS];
static pthread_mutex_t g_chans_mu = PTHREAD_MUTEX_INITIALIZER;

/* Active read-only program snapshot shared safely across worker threads */
static const int* g_prog_inst = NULL;
static int g_prog_inst_len = 0;
static const double* g_prog_nums = NULL;
static int g_prog_nums_len = 0;
static const char** g_prog_strs = NULL;
static int g_prog_strs_len = 0;
static const FoxFuncDef* g_prog_funcs = NULL;
static int g_prog_func_count = 0;

void fox_conc_set_program(const int* inst, int inst_len,
                          const double* num_consts, int num_consts_len,
                          const char** str_consts, int str_consts_len,
                          const FoxFuncDef* funcs, int func_count) {
    g_prog_inst = inst;
    g_prog_inst_len = inst_len;
    g_prog_nums = num_consts;
    g_prog_nums_len = num_consts_len;
    g_prog_strs = str_consts;
    g_prog_strs_len = str_consts_len;
    g_prog_funcs = funcs;
    g_prog_func_count = func_count;
}

static void* worker_entry(void* arg) {
    FoxTask* t = (FoxTask*)arg;
    fox_vm_init_thread();
    double res = 0.0;
    if (g_prog_inst && t->fn_addr >= 0 && t->fn_addr < g_prog_inst_len) {
        res = fox_vm_run_func((int*)g_prog_inst, g_prog_inst_len,
                              (double*)g_prog_nums, g_prog_nums_len,
                              g_prog_strs, g_prog_strs_len,
                              t->fn_addr, t->args, t->argc);
    }
    fox_vm_free_thread();

    pthread_mutex_lock(&t->mu);
    t->result = res;
    t->done = 1;
    pthread_cond_broadcast(&t->cv);
    pthread_mutex_unlock(&t->mu);
    return NULL;
}

static double conc_spawn(const double* args, int argc) {
    if (argc < 1 || !g_prog_funcs) return -1.0;
    int fn_idx = (int)args[0];
    if (fn_idx < 0 || fn_idx >= g_prog_func_count) return -1.0;

    pthread_mutex_lock(&g_tasks_mu);
    int tid = -1;
    for (int i = 0; i < FOX_MAX_TASKS; i++) {
        if (!g_tasks[i].used) {
            tid = i;
            memset(&g_tasks[i], 0, sizeof(FoxTask));
            g_tasks[i].used = 1;
            pthread_mutex_init(&g_tasks[i].mu, NULL);
            pthread_cond_init(&g_tasks[i].cv, NULL);
            break;
        }
    }
    pthread_mutex_unlock(&g_tasks_mu);
    if (tid < 0) return -1.0;

    FoxTask* t = &g_tasks[tid];
    t->fn_addr = g_prog_funcs[fn_idx].addr;
    t->argc = argc - 1;
    if (t->argc > FOX_MAX_PARAMS) t->argc = FOX_MAX_PARAMS;
    for (int i = 0; i < t->argc; i++) {
        t->args[i] = args[i + 1];
    }

    if (pthread_create(&t->thread, NULL, worker_entry, t) != 0) {
        pthread_mutex_lock(&g_tasks_mu);
        t->used = 0;
        pthread_mutex_unlock(&g_tasks_mu);
        return -1.0;
    }
    return (double)(tid + 1);
}

static double conc_await(double task_handle) {
    int tid = (int)task_handle - 1;
    if (tid < 0 || tid >= FOX_MAX_TASKS) return 0.0;
    FoxTask* t = &g_tasks[tid];
    if (!t->used) return 0.0;

    pthread_join(t->thread, NULL);
    double res = t->result;

    pthread_mutex_destroy(&t->mu);
    pthread_cond_destroy(&t->cv);
    pthread_mutex_lock(&g_tasks_mu);
    t->used = 0;
    pthread_mutex_unlock(&g_tasks_mu);
    return res;
}

static double conc_chan_new(int cap) {
    if (cap <= 0) cap = FOX_CHAN_DEFAULT_CAP;
    if (cap > FOX_CHAN_MAX_CAP) cap = FOX_CHAN_MAX_CAP;

    pthread_mutex_lock(&g_chans_mu);
    int cid = -1;
    for (int i = 0; i < FOX_MAX_CHANS; i++) {
        if (!g_chans[i].used) {
            cid = i;
            memset(&g_chans[i], 0, sizeof(FoxChannel));
            g_chans[i].used = 1;
            g_chans[i].cap = cap;
            pthread_mutex_init(&g_chans[i].mu, NULL);
            pthread_cond_init(&g_chans[i].not_empty, NULL);
            pthread_cond_init(&g_chans[i].not_full, NULL);
            break;
        }
    }
    pthread_mutex_unlock(&g_chans_mu);
    return (cid >= 0) ? (double)(cid + 1) : -1.0;
}

static double conc_chan_send(double handle, double val) {
    int cid = (int)handle - 1;
    if (cid < 0 || cid >= FOX_MAX_CHANS || !g_chans[cid].used) return 0.0;
    FoxChannel* c = &g_chans[cid];

    pthread_mutex_lock(&c->mu);
    while (c->count == c->cap && !c->closed) {
        pthread_cond_wait(&c->not_full, &c->mu);
    }
    if (c->closed) {
        pthread_mutex_unlock(&c->mu);
        return 0.0;
    }
    c->buf[c->tail] = val;
    c->tail = (c->tail + 1) % c->cap;
    c->count++;
    pthread_cond_signal(&c->not_empty);
    pthread_mutex_unlock(&c->mu);
    return 1.0;
}

static double conc_chan_recv(double handle) {
    int cid = (int)handle - 1;
    if (cid < 0 || cid >= FOX_MAX_CHANS || !g_chans[cid].used) return 0.0;
    FoxChannel* c = &g_chans[cid];

    pthread_mutex_lock(&c->mu);
    while (c->count == 0 && !c->closed) {
        pthread_cond_wait(&c->not_empty, &c->mu);
    }
    if (c->count == 0 && c->closed) {
        pthread_mutex_unlock(&c->mu);
        return 0.0;
    }
    double val = c->buf[c->head];
    c->head = (c->head + 1) % c->cap;
    c->count--;
    pthread_cond_signal(&c->not_full);
    pthread_mutex_unlock(&c->mu);
    return val;
}

static double conc_chan_close(double handle) {
    int cid = (int)handle - 1;
    if (cid < 0 || cid >= FOX_MAX_CHANS || !g_chans[cid].used) return 0.0;
    FoxChannel* c = &g_chans[cid];

    pthread_mutex_lock(&c->mu);
    c->closed = 1;
    pthread_cond_broadcast(&c->not_empty);
    pthread_cond_broadcast(&c->not_full);
    pthread_mutex_unlock(&c->mu);
    return 1.0;
}

static double conc_chan_len(double handle) {
    int cid = (int)handle - 1;
    if (cid < 0 || cid >= FOX_MAX_CHANS || !g_chans[cid].used) return 0.0;
    FoxChannel* c = &g_chans[cid];
    pthread_mutex_lock(&c->mu);
    int n = c->count;
    pthread_mutex_unlock(&c->mu);
    return (double)n;
}

static double conc_sleep_ms(double ms) {
    if (ms <= 0.0) return 1.0;
    struct timespec ts;
    ts.tv_sec = (time_t)(ms / 1000.0);
    ts.tv_nsec = (long)(fmod(ms, 1000.0) * 1e6);
    nanosleep(&ts, NULL);
    return 1.0;
}

int fox_conc_dispatch(const char* name, const double* args, int argc, double* out_val) {
    if (!name || !out_val) return 0;
    if (strcmp(name, "spawn") == 0) {
        *out_val = conc_spawn(args, argc);
        return 1;
    }
    if ((strcmp(name, "await") == 0 || strcmp(name, "join") == 0) && argc >= 1) {
        *out_val = conc_await(args[0]);
        return 1;
    }
    if (strcmp(name, "chanNew") == 0) {
        int cap = (argc >= 1) ? (int)args[0] : FOX_CHAN_DEFAULT_CAP;
        *out_val = conc_chan_new(cap);
        return 1;
    }
    if (strcmp(name, "chanSend") == 0 && argc >= 2) {
        *out_val = conc_chan_send(args[0], args[1]);
        return 1;
    }
    if (strcmp(name, "chanRecv") == 0 && argc >= 1) {
        *out_val = conc_chan_recv(args[0]);
        return 1;
    }
    if (strcmp(name, "chanClose") == 0 && argc >= 1) {
        *out_val = conc_chan_close(args[0]);
        return 1;
    }
    if (strcmp(name, "chanLen") == 0 && argc >= 1) {
        *out_val = conc_chan_len(args[0]);
        return 1;
    }
    if (strcmp(name, "sleepMs") == 0 && argc >= 1) {
        *out_val = conc_sleep_ms(args[0]);
        return 1;
    }
    return 0;
}

#else
/* Windows fallback stubs if compiled without pthreads */
void fox_conc_set_program(const int* inst, int inst_len, const double* num_consts, int num_consts_len, const char** str_consts, int str_consts_len, const FoxFuncDef* funcs, int func_count) {
    (void)inst; (void)inst_len; (void)num_consts; (void)num_consts_len;
    (void)str_consts; (void)str_consts_len; (void)funcs; (void)func_count;
}
int fox_conc_dispatch(const char* name, const double* args, int argc, double* out_val) {
    if (!name || !out_val) return 0;
    (void)name; (void)args; (void)argc; (void)out_val;
    return 0;
}
#endif
#endif /* FOX_ENABLE_CONCURRENCY */
