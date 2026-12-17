#include "fox_core.h"

#ifdef FOX_ENABLE_RAYLIB
#include <raylib.h>
#endif

#define INITIAL_PACK_CAPACITY 4096
#define MAX_PACK_CAPACITY 65536

// Tiered Chained Memory Arena configuration
#define PRIMARY_ARENA_SIZE   (8 * 1024 * 1024)   // Tier 1: 8 MB static BSS arena (1 CPU cycle bump)
#define STANDBY_ARENA_SIZE   (8 * 1024 * 1024)   // Tier 2: 8 MB pre-warmed standby BSS arena (0 cost until touched)
#define CHUNK_ARENA_SIZE     (8 * 1024 * 1024)   // Tier 3: 8 MB dynamic chained chunks
#define MAX_ARENA_CEILING    (64 * 1024 * 1024)  // Tier 4: 64 MB runaway loop memory safety ceiling

#if defined(__GNUC__) || defined(__clang__)
#define FOX_LIKELY(x)   __builtin_expect(!!(x), 1)
#define FOX_UNLIKELY(x) __builtin_expect(!!(x), 0)
#else
#define FOX_LIKELY(x)   (x)
#define FOX_UNLIKELY(x) (x)
#endif

typedef struct {
    double* data;
    int capacity;
    int size;
} FoxPack;

typedef struct {
    int return_ip;
    int target_reg;
    double saved_regs[FOX_MAX_REGS];
} FoxFrame;

typedef struct {
    int catch_ip;
    int call_sp;
} FoxTrapFrame;

typedef struct {
    int mold_id;
    int field_count;
    int field_capacity;
    int* field_keys;
    double* field_vals;
} FoxObject;

#if defined(__STDC_VERSION__) && __STDC_VERSION__ >= 201112L
#define FOX_TLS _Thread_local
#elif defined(__GNUC__) || defined(__clang__)
#define FOX_TLS __thread
#else
#define FOX_TLS
#endif

// Dynamic Pack and Object Tables (Starting with static fast-path buffers on main thread)
static FoxPack heap_packs_static[INITIAL_PACK_CAPACITY];
static FOX_TLS FoxPack* heap_packs = heap_packs_static;
static FOX_TLS int pack_capacity = INITIAL_PACK_CAPACITY;
static FOX_TLS int pack_count = 0;

static FoxObject heap_objects_static[INITIAL_PACK_CAPACITY];
static FOX_TLS FoxObject* heap_objects = heap_objects_static;
static FOX_TLS int object_capacity = INITIAL_PACK_CAPACITY;
static FOX_TLS int object_count = 0;

// Tiered Arena Blocks
typedef struct ArenaBlock {
    char* data;
    size_t capacity;
    size_t offset;
    int is_dynamic;
    struct ArenaBlock* next;
} ArenaBlock;

static char g_primary_arena[PRIMARY_ARENA_SIZE];
static char g_standby_arena[STANDBY_ARENA_SIZE];

static ArenaBlock g_primary_block = { g_primary_arena, PRIMARY_ARENA_SIZE, 0, 0, NULL };
static ArenaBlock g_standby_block = { g_standby_arena, STANDBY_ARENA_SIZE, 0, 0, NULL };

static FOX_TLS ArenaBlock* g_current_block = &g_primary_block;
static FOX_TLS ArenaBlock* g_dynamic_chain = NULL;
static FOX_TLS size_t g_total_arena_allocated = 0;
static FOX_TLS int g_standby_used = 0;
static FOX_TLS int g_vm_last_error = 0;
static FOX_TLS int g_is_worker_thread = 0;

int fox_vm_last_error(void) {
    return g_vm_last_error;
}

static void reset_pack_tables(void) {
    if (g_is_worker_thread) {
        if (heap_packs && heap_packs != heap_packs_static) free(heap_packs);
        heap_packs = (FoxPack*)calloc(INITIAL_PACK_CAPACITY, sizeof(FoxPack));
        pack_capacity = INITIAL_PACK_CAPACITY;
        pack_count = 0;

        if (heap_objects && heap_objects != heap_objects_static) free(heap_objects);
        heap_objects = (FoxObject*)calloc(INITIAL_PACK_CAPACITY, sizeof(FoxObject));
        object_capacity = INITIAL_PACK_CAPACITY;
        object_count = 0;
        return;
    }

    if (heap_packs != heap_packs_static) {
        free(heap_packs);
        heap_packs = heap_packs_static;
        pack_capacity = INITIAL_PACK_CAPACITY;
    }
    pack_count = 0;

    if (heap_objects != heap_objects_static) {
        free(heap_objects);
        heap_objects = heap_objects_static;
        object_capacity = INITIAL_PACK_CAPACITY;
    }
    object_count = 0;
}

void reset_memory_arena(void) {
    ArenaBlock* curr = g_dynamic_chain;
    while (curr) {
        ArenaBlock* next = curr->next;
        if (curr->data) {
            free(curr->data);
        }
        free(curr);
        curr = next;
    }
    g_dynamic_chain = NULL;

    if (g_is_worker_thread) {
        ArenaBlock* wb = (ArenaBlock*)malloc(sizeof(ArenaBlock));
        if (wb) {
            wb->capacity = 256 * 1024;
            wb->data = (char*)malloc(wb->capacity);
            wb->offset = 0;
            wb->is_dynamic = 1;
            wb->next = NULL;
            g_dynamic_chain = wb;
            g_current_block = wb;
        }
        g_standby_used = 1;
    } else {
        g_primary_block.offset = 0;
        g_standby_block.offset = 0;
        g_current_block = &g_primary_block;
        g_standby_used = 0;
    }
    g_total_arena_allocated = 0;

    reset_pack_tables();
}

static FoxFrame call_stack_main[FOX_MAX_CALL_STACK];
static FoxTrapFrame trap_stack_main[FOX_MAX_TRAPS];
static FOX_TLS FoxFrame* call_stack = call_stack_main;
static FOX_TLS FoxTrapFrame* trap_stack = trap_stack_main;
static FOX_TLS int call_stack_cap = FOX_MAX_CALL_STACK;

void fox_vm_init_thread(void) {
    g_is_worker_thread = 1;
    heap_packs = NULL;
    heap_objects = NULL;
    g_dynamic_chain = NULL;
    g_current_block = NULL;
    g_vm_last_error = 0;
    call_stack_cap = 512;
    call_stack = (FoxFrame*)calloc((size_t)call_stack_cap, sizeof(FoxFrame));
    trap_stack = (FoxTrapFrame*)calloc(FOX_MAX_TRAPS, sizeof(FoxTrapFrame));
    if (!call_stack || !trap_stack) {
        fox_vm_free_thread();
        g_vm_last_error = 1;
        return;
    }
    reset_memory_arena();
}

void fox_vm_free_thread(void) {
    if (!g_is_worker_thread) return;
    ArenaBlock* curr = g_dynamic_chain;
    while (curr) {
        ArenaBlock* next = curr->next;
        if (curr->data) free(curr->data);
        free(curr);
        curr = next;
    }
    g_dynamic_chain = NULL;
    g_current_block = NULL;
    if (heap_packs && heap_packs != heap_packs_static) free(heap_packs);
    if (heap_objects && heap_objects != heap_objects_static) free(heap_objects);
    if (call_stack && call_stack != call_stack_main) free(call_stack);
    if (trap_stack && trap_stack != trap_stack_main) free(trap_stack);
    heap_packs = NULL;
    heap_objects = NULL;
    call_stack = call_stack_main;
    trap_stack = trap_stack_main;
    call_stack_cap = FOX_MAX_CALL_STACK;
    g_is_worker_thread = 0;
}

static void* arena_alloc_slow(size_t aligned_size) {
    if (!g_standby_used) {
        g_standby_used = 1;
        g_current_block = &g_standby_block;
        if (FOX_LIKELY(g_current_block->offset + aligned_size <= g_current_block->capacity)) {
            void* ptr = (void*)(g_current_block->data + g_current_block->offset);
            g_current_block->offset += aligned_size;
            g_total_arena_allocated += aligned_size;
            return ptr;
        }
    }

    if (FOX_UNLIKELY(g_total_arena_allocated + aligned_size > MAX_ARENA_CEILING)) {
        fprintf(stderr, "[FoxVC Safety Trap]: Memory ceiling reached (64 MB). Runaway loop protected.\n");
        return NULL;
    }

    size_t chunk_cap = CHUNK_ARENA_SIZE;
    if (aligned_size > chunk_cap) {
        chunk_cap = aligned_size;
    }
    if (g_total_arena_allocated + chunk_cap > MAX_ARENA_CEILING) {
        chunk_cap = MAX_ARENA_CEILING - g_total_arena_allocated;
        if (aligned_size > chunk_cap) {
            fprintf(stderr, "[FoxVC Safety Trap]: Memory ceiling reached (64 MB). Runaway loop protected.\n");
            return NULL;
        }
    }

    ArenaBlock* new_block = (ArenaBlock*)malloc(sizeof(ArenaBlock));
    if (!new_block) return NULL;
    new_block->data = (char*)malloc(chunk_cap);
    if (!new_block->data) {
        free(new_block);
        return NULL;
    }

    new_block->capacity = chunk_cap;
    new_block->offset = aligned_size;
    new_block->is_dynamic = 1;
    new_block->next = g_dynamic_chain;
    g_dynamic_chain = new_block;
    g_current_block = new_block;
    g_total_arena_allocated += aligned_size;

    return (void*)new_block->data;
}

static inline void* arena_alloc(size_t size) {
    size_t aligned_size = (size + 7) & ~((size_t)7);

    if (FOX_LIKELY(g_current_block->offset + aligned_size <= g_current_block->capacity)) {
        void* ptr = (void*)(g_current_block->data + g_current_block->offset);
        g_current_block->offset += aligned_size;
        g_total_arena_allocated += aligned_size;
        return ptr;
    }

    return arena_alloc_slow(aligned_size);
}

int allocate_pack(int initial_cap) {
    if (pack_count >= pack_capacity) {
        if (pack_capacity >= MAX_PACK_CAPACITY) {
            fprintf(stderr, "[FoxVC Safety Trap]: Pack table capacity limit reached (%d packs).\n", MAX_PACK_CAPACITY);
            return -1;
        }
        int new_cap = pack_capacity * 2;
        if (new_cap > MAX_PACK_CAPACITY) new_cap = MAX_PACK_CAPACITY;
        if (new_cap <= 0 || (size_t)new_cap > SIZE_MAX / sizeof(FoxPack)) return -1;

        FoxPack* new_packs;
        if (heap_packs == heap_packs_static) {
            new_packs = (FoxPack*)malloc((size_t)new_cap * sizeof(FoxPack));
            if (!new_packs) return -1;
            memcpy(new_packs, heap_packs_static, (size_t)pack_count * sizeof(FoxPack));
        } else {
            new_packs = (FoxPack*)realloc(heap_packs, (size_t)new_cap * sizeof(FoxPack));
            if (!new_packs) return -1;
        }
        heap_packs = new_packs;
        pack_capacity = new_cap;
    }
    if (initial_cap < 0 || (size_t)initial_cap > (MAX_ARENA_CEILING / sizeof(double))) return -1;
    int cap = initial_cap > 0 ? initial_cap : 16;
    double* data = (double*)arena_alloc((size_t)cap * sizeof(double));
    if (!data) return -1;

    int id = pack_count++;
    heap_packs[id].capacity = cap;
    heap_packs[id].size = cap;
    heap_packs[id].data = data;
    memset(heap_packs[id].data, 0, (size_t)cap * sizeof(double));
    return id;
}

static int allocate_object(int count) {
    if (count < 0 || (size_t)count > (MAX_ARENA_CEILING / (sizeof(int) + sizeof(double)))) return -1;
    if (object_count >= object_capacity) {
        if (object_capacity >= MAX_PACK_CAPACITY) {
            fprintf(stderr, "[FoxVC Safety Trap]: Object table capacity limit reached (%d objects).\n", MAX_PACK_CAPACITY);
            return -1;
        }
        int new_cap = object_capacity * 2;
        if (new_cap > MAX_PACK_CAPACITY) new_cap = MAX_PACK_CAPACITY;
        if (new_cap <= 0 || (size_t)new_cap > SIZE_MAX / sizeof(FoxObject)) return -1;

        FoxObject* new_objs;
        if (heap_objects == heap_objects_static) {
            new_objs = (FoxObject*)malloc((size_t)new_cap * sizeof(FoxObject));
            if (!new_objs) return -1;
            memcpy(new_objs, heap_objects_static, (size_t)object_count * sizeof(FoxObject));
        } else {
            new_objs = (FoxObject*)realloc(heap_objects, (size_t)new_cap * sizeof(FoxObject));
            if (!new_objs) return -1;
        }
        heap_objects = new_objs;
        object_capacity = new_cap;
    }
    int oid = object_count++;
    int cap = count > 16 ? count : 16;
    heap_objects[oid].mold_id = 0;
    heap_objects[oid].field_capacity = cap;
    heap_objects[oid].field_count = count;
    heap_objects[oid].field_keys = (int*)arena_alloc((size_t)cap * sizeof(int));
    heap_objects[oid].field_vals = (double*)arena_alloc((size_t)cap * sizeof(double));
    if (heap_objects[oid].field_keys) memset(heap_objects[oid].field_keys, 0, (size_t)cap * sizeof(int));
    if (heap_objects[oid].field_vals) memset(heap_objects[oid].field_vals, 0, (size_t)cap * sizeof(double));
    return oid;
}

#ifdef FOX_ENABLE_RAYLIB
static Color get_color_from_code(int col) {
    switch (col) {
        case 1: return ORANGE;
        case 2: return GREEN;
        case 3: return RED;
        case 4: return BLUE;
        case 5: return YELLOW;
        case 6: return PURPLE;
        case 7: return BLACK;
        case 8: return WHITE;
        default: return RAYWHITE;
    }
}
#endif

static double dispatch_native(const char* name, double* args, const char** strs, int argc) {
    if (strcmp(name, "clamp") == 0 && argc >= 3) {
        double v = args[0], lo = args[1], hi = args[2];
        return (v < lo) ? lo : ((v > hi) ? hi : v);
    }
    if (strcmp(name, "lerp") == 0 && argc >= 3) {
        return args[0] + (args[1] - args[0]) * args[2];
    }
    if (strcmp(name, "random") == 0) {
        if (argc >= 2) {
            double lo = args[0], hi = args[1];
            return lo + ((double)rand() / (double)RAND_MAX) * (hi - lo);
        }
        return (double)rand() / (double)RAND_MAX;
    }
    if (strcmp(name, "randomInt") == 0 && argc >= 2) {
        int lo = (int)args[0], hi = (int)args[1];
        if (hi <= lo) return (double)lo;
        return (double)(lo + (rand() % (hi - lo + 1)));
    }
#ifdef FOX_ENABLE_CONCURRENCY
    {
        double conc_res = 0.0;
        if (fox_conc_dispatch(name, args, argc, &conc_res)) {
            return conc_res;
        }
    }
#endif
#ifdef FOX_ENABLE_FFI
    {
        double ffi_res = 0.0;
        if (fox_ffi_dispatch(name, args, strs, argc, &ffi_res)) {
            return ffi_res;
        }
    }
#else
    (void)strs;
#endif
#ifdef FOX_ENABLE_RAYLIB
    if (strcmp(name, "win_open") == 0 || strcmp(name, "openWindow") == 0) {
        int w = (argc > 0) ? (int)args[0] : 800;
        int h = (argc > 1) ? (int)args[1] : 600;
        InitWindow(w, h, "FoxVC Game [Native FFI]");
        SetTargetFPS(60);
        return 1.0;
    } else if (strcmp(name, "win_running") == 0) {
        return WindowShouldClose() ? 0.0 : 1.0;
    } else if (strcmp(name, "windowClosed") == 0) {
        return WindowShouldClose() ? 1.0 : 0.0;
    } else if (strcmp(name, "closeWindow") == 0) {
        if (IsWindowReady()) CloseWindow();
        return 1.0;
    } else if (strcmp(name, "frame_start") == 0 || strcmp(name, "startFrame") == 0) {
        BeginDrawing();
        ClearBackground((Color){15, 18, 25, 255});
        return 1.0;
    } else if (strcmp(name, "frame_end") == 0 || strcmp(name, "endFrame") == 0) {
        EndDrawing();
        return 1.0;
    } else if (strcmp(name, "draw_rect") == 0 || strcmp(name, "drawBox") == 0) {
        int x = (int)args[0]; int y = (int)args[1];
        int w = (int)args[2]; int h = (int)args[3];
        int col = (argc > 4) ? (int)args[4] : 1;
        DrawRectangle(x, y, w, h, get_color_from_code(col));
        return 1.0;
    } else if (strcmp(name, "draw_circle") == 0 || strcmp(name, "drawCircle") == 0) {
        int cx = (int)args[0]; int cy = (int)args[1];
        float radius = (float)args[2];
        int col = (argc > 3) ? (int)args[3] : 1;
        DrawCircle(cx, cy, radius, get_color_from_code(col));
        return 1.0;
    } else if (strcmp(name, "draw_line") == 0 || strcmp(name, "drawLine") == 0) {
        int x1 = (int)args[0]; int y1 = (int)args[1];
        int x2 = (int)args[2]; int y2 = (int)args[3];
        int col = (argc > 4) ? (int)args[4] : 1;
        DrawLine(x1, y1, x2, y2, get_color_from_code(col));
        return 1.0;
    } else if (strcmp(name, "key_down") == 0 || strcmp(name, "isKeyDown") == 0) {
        int key = (int)args[0];
        return IsKeyDown(key) ? 1.0 : 0.0;
    } else if (strcmp(name, "key_pressed") == 0 || strcmp(name, "isKeyPressed") == 0) {
        int key = (int)args[0];
        return IsKeyPressed(key) ? 1.0 : 0.0;
    } else if (strcmp(name, "mouse_x") == 0 || strcmp(name, "mouseX") == 0) {
        return (double)GetMouseX();
    } else if (strcmp(name, "mouse_y") == 0 || strcmp(name, "mouseY") == 0) {
        return (double)GetMouseY();
    } else if (strcmp(name, "mouse_down") == 0 || strcmp(name, "mouseDown") == 0) {
        int btn = (argc > 0) ? (int)args[0] : 0;
        return IsMouseButtonDown(btn) ? 1.0 : 0.0;
    } else if (strcmp(name, "mouse_pressed") == 0) {
        int btn = (argc > 0) ? (int)args[0] : 0;
        return IsMouseButtonPressed(btn) ? 1.0 : 0.0;
    } else if (strcmp(name, "get_fps") == 0) {
        return (double)GetFPS();
    } else if (strcmp(name, "set_fps") == 0 || strcmp(name, "setFPS") == 0) {
        SetTargetFPS((int)args[0]);
        return 1.0;
    }
#else
    if (strcmp(name, "windowClosed") == 0) {
        return 1.0;
    }
    (void)args;
    (void)argc;
#endif
    return 0.0;
}

#define VALID_REG(r) ((r) >= 0 && (r) < FOX_MAX_REGS)
#define GET_REG(r) (VALID_REG(r) ? regs[(r)] : 0.0)
#define SET_REG(r, val) do { if (VALID_REG(r)) regs[(r)] = (val); } while (0)

/* call_stack & trap_stack moved to top for thread init */

static double run_bytecode_internal(int* inst, int inst_len, double* num_consts, int num_consts_len, const char** str_consts, int str_consts_len, int entry_ip, const double* init_args, int init_argc) {
    reset_memory_arena();
    g_vm_last_error = 0;

    double regs[FOX_MAX_REGS] = {0.0};
    double vars[FOX_MAX_VARS] = {0.0};
    int reg_str[FOX_MAX_REGS];
    int var_str[FOX_MAX_VARS];
    for (int i = 0; i < FOX_MAX_REGS; i++) reg_str[i] = -1;
    for (int i = 0; i < FOX_MAX_VARS; i++) var_str[i] = -1;
    int call_sp = 0;
    int trap_sp = 0;
    int ip = entry_ip;

    if (entry_ip > 0) {
        for (int i = 0; i < init_argc && i < FOX_MAX_PARAMS; i++) {
            regs[i] = init_args[i];
        }
        call_stack[0].return_ip = inst_len;
        call_stack[0].target_reg = 0;
        call_sp = 1;
    }

    while (ip < inst_len) {
        int op = inst[ip++];
        switch (op) {
            case OP_LOAD_CONST: {
                int r = inst[ip++]; int c = inst[ip++];
                if (num_consts && c >= 0 && c < num_consts_len) {
                    SET_REG(r, num_consts[c]);
                } else {
                    SET_REG(r, 0.0);
                }
                if (VALID_REG(r)) reg_str[r] = -1;
                break;
            }
            case OP_LOAD_STR: {
                int r = inst[ip++]; int s = inst[ip++];
                SET_REG(r, 0.0);
                if (VALID_REG(r)) reg_str[r] = s;
                break;
            }
            case OP_LOAD_VAR: {
                int d = inst[ip++]; int v = inst[ip++];
                SET_REG(d, (v >= 0 && v < FOX_MAX_VARS) ? vars[v] : 0.0);
                if (VALID_REG(d)) reg_str[d] = (v >= 0 && v < FOX_MAX_VARS) ? var_str[v] : -1;
                break;
            }
            case OP_STORE_VAR: {
                int v = inst[ip++]; int s = inst[ip++];
                if (v >= 0 && v < FOX_MAX_VARS) {
                    vars[v] = GET_REG(s);
                    var_str[v] = VALID_REG(s) ? reg_str[s] : -1;
                }
                break;
            }
            case OP_ADD: {
                int d = inst[ip++]; int a = inst[ip++]; int b = inst[ip++];
                SET_REG(d, GET_REG(a) + GET_REG(b));
                break;
            }
            case OP_SUB: {
                int d = inst[ip++]; int a = inst[ip++]; int b = inst[ip++];
                SET_REG(d, GET_REG(a) - GET_REG(b));
                break;
            }
            case OP_MUL: {
                int d = inst[ip++]; int a = inst[ip++]; int b = inst[ip++];
                SET_REG(d, GET_REG(a) * GET_REG(b));
                break;
            }
            case OP_DIV: {
                int d = inst[ip++]; int a = inst[ip++]; int b = inst[ip++];
                double denom = GET_REG(b);
                if (denom == 0.0) {
                    if (trap_sp > 0) {
                        trap_sp--;
                        call_sp = trap_stack[trap_sp].call_sp;
                        ip = trap_stack[trap_sp].catch_ip;
                    } else {
                        SET_REG(d, 0.0);
                    }
                } else {
                    SET_REG(d, GET_REG(a) / denom);
                }
                break;
            }
            case OP_MOD: {
                int d = inst[ip++]; int a = inst[ip++]; int b = inst[ip++];
                double denom = GET_REG(b);
                if (denom == 0.0) {
                    if (trap_sp > 0) {
                        trap_sp--;
                        call_sp = trap_stack[trap_sp].call_sp;
                        ip = trap_stack[trap_sp].catch_ip;
                    } else {
                        SET_REG(d, 0.0);
                    }
                } else {
                    SET_REG(d, fmod(GET_REG(a), denom));
                }
                break;
            }
            case OP_CMP_EQ: {
                int d = inst[ip++]; int a = inst[ip++]; int b = inst[ip++];
                SET_REG(d, (GET_REG(a) == GET_REG(b)) ? 1.0 : 0.0);
                break;
            }
            case OP_CMP_NE: {
                int d = inst[ip++]; int a = inst[ip++]; int b = inst[ip++];
                SET_REG(d, (GET_REG(a) != GET_REG(b)) ? 1.0 : 0.0);
                break;
            }
            case OP_CMP_LT: {
                int d = inst[ip++]; int a = inst[ip++]; int b = inst[ip++];
                SET_REG(d, (GET_REG(a) < GET_REG(b)) ? 1.0 : 0.0);
                break;
            }
            case OP_CMP_GT: {
                int d = inst[ip++]; int a = inst[ip++]; int b = inst[ip++];
                SET_REG(d, (GET_REG(a) > GET_REG(b)) ? 1.0 : 0.0);
                break;
            }
            case OP_CMP_LE: {
                int d = inst[ip++]; int a = inst[ip++]; int b = inst[ip++];
                SET_REG(d, (GET_REG(a) <= GET_REG(b)) ? 1.0 : 0.0);
                break;
            }
            case OP_CMP_GE: {
                int d = inst[ip++]; int a = inst[ip++]; int b = inst[ip++];
                SET_REG(d, (GET_REG(a) >= GET_REG(b)) ? 1.0 : 0.0);
                break;
            }
            case OP_JUMP: {
                int target = (ip < inst_len) ? inst[ip] : -1;
                if (target >= 0 && target < inst_len) {
                    ip = target;
                } else {
                    g_vm_last_error = 1;
                    reset_memory_arena();
                    return -1.0;
                }
                break;
            }
            case OP_JUMP_IF_FALSE: {
                int cond_reg = inst[ip++];
                int target = inst[ip++];
                if (GET_REG(cond_reg) == 0.0) {
                    if (target >= 0 && target < inst_len) {
                        ip = target;
                    } else {
                        g_vm_last_error = 1;
                        reset_memory_arena();
                        return -1.0;
                    }
                }
                break;
            }
            case OP_HALT: {
#ifdef FOX_ENABLE_RAYLIB
                if (IsWindowReady()) CloseWindow();
#endif
                {
                    double ret = regs[0];
                    reset_memory_arena();
                    return ret;
                }
            }
            case OP_GET_TIME: {
                int d = inst[ip++];
                struct timespec ts;
                clock_gettime(CLOCK_MONOTONIC, &ts);
                SET_REG(d, (double)ts.tv_sec + ((double)ts.tv_nsec / 1e9));
                break;
            }
            case OP_CALL: {
                int f_addr = inst[ip++];
                int argc = inst[ip++];
                int res_reg = inst[ip++];

                if (argc < 0 || argc > FOX_MAX_REGS || f_addr < 0 || f_addr >= inst_len) {
                    g_vm_last_error = 1;
                    reset_memory_arena();
                    return -999.0;
                }

                // Tail-Call Optimization (TCO) using single-source OP_RETURN
                int is_tail_call = (call_sp > 0) &&
                                   (ip + argc + 1 < inst_len) &&
                                   (inst[ip + argc] == OP_RETURN) &&
                                   (inst[ip + argc + 1] == res_reg);

                if (!is_tail_call) {
                    if (!call_stack || call_sp >= call_stack_cap) {
                        g_vm_last_error = 1;
                        reset_memory_arena();
                        return -999.0;
                    }
                    for (int i = 0; i < FOX_MAX_REGS; i++) call_stack[call_sp].saved_regs[i] = regs[i];
                    call_stack[call_sp].return_ip = ip + argc;
                    call_stack[call_sp].target_reg = res_reg;
                    call_sp++;
                }

                double temp[FOX_MAX_REGS];
                for (int i = 0; i < argc; i++) {
                    int r = (ip + i < inst_len) ? inst[ip + i] : 0;
                    temp[i] = GET_REG(r);
                }
                for (int i = 0; i < argc; i++) regs[i] = temp[i];
                ip = f_addr;
                break;
            }
            case OP_RETURN: {
                int v_reg = inst[ip++];
                double val = GET_REG(v_reg);
                if (call_sp <= 0) {
                    reset_memory_arena();
                    return val;
                }
                call_sp--;
                int ret_ip = call_stack[call_sp].return_ip;
                int tgt_reg = call_stack[call_sp].target_reg;
                for (int i = 0; i < FOX_MAX_REGS; i++) regs[i] = call_stack[call_sp].saved_regs[i];
                SET_REG(tgt_reg, val);
                if (ret_ip >= 0 && ret_ip < inst_len) {
                    ip = ret_ip;
                } else {
                    reset_memory_arena();
                    return val;
                }
                break;
            }
            case OP_PRINT: {
                int is_str = inst[ip++];
                int idx = inst[ip++];
                if (is_str) {
                    if (str_consts && idx >= 0 && idx < str_consts_len) printf("%s\n", str_consts[idx]);
                } else {
                    printf("%g\n", GET_REG(idx));
                }
                fflush(stdout);
                break;
            }
            case OP_EMIT: {
                int s = inst[ip++];
#ifdef FOX_ENABLE_RAYLIB
                if (IsWindowReady()) CloseWindow();
#endif
                {
                    double ret = GET_REG(s);
                    reset_memory_arena();
                    return ret;
                }
            }
            case OP_PRINT_RAW: {
                int is_str = inst[ip++];
                int idx = inst[ip++];
                if (is_str) {
                    if (str_consts && idx >= 0 && idx < str_consts_len) printf("%s", str_consts[idx]);
                } else {
                    printf("%g", GET_REG(idx));
                }
                fflush(stdout);
                break;
            }
            case OP_SIN: {
                int d = inst[ip++]; int s = inst[ip++];
                SET_REG(d, sin(GET_REG(s)));
                break;
            }
            case OP_COS: {
                int d = inst[ip++]; int s = inst[ip++];
                SET_REG(d, cos(GET_REG(s)));
                break;
            }
            case OP_SQRT: {
                int d = inst[ip++]; int s = inst[ip++];
                double sv = GET_REG(s);
                SET_REG(d, (sv >= 0.0) ? sqrt(sv) : 0.0);
                break;
            }
            case OP_RND: {
                int d = inst[ip++];
                SET_REG(d, (double)rand() / (double)RAND_MAX);
                break;
            }
            case OP_PACK_NEW: {
                int cap_idx = inst[ip++];
                int dst = inst[ip++];
                int count = inst[ip++];
                int cap = count > 0 ? count : 16;
                if (num_consts && cap_idx >= 0 && cap_idx < num_consts_len) {
                    int c = (int)num_consts[cap_idx];
                    if (c > cap) cap = c;
                }
                int pid = allocate_pack(cap);
                SET_REG(dst, (double)pid);
                if (pid >= 0 && pid < pack_count) {
                    heap_packs[pid].size = count;
                    for (int i = 0; i < count; i++) {
                        int r = inst[ip++];
                        if (i < heap_packs[pid].capacity) {
                            heap_packs[pid].data[i] = GET_REG(r);
                        }
                    }
                } else {
                    ip += count;
                }
                break;
            }
            case OP_PACK_GET: {
                int dst = inst[ip++]; int pid_reg = inst[ip++]; int idx_reg = inst[ip++];
                int pid = (int)GET_REG(pid_reg); int idx = (int)GET_REG(idx_reg);
                if (pid >= 0 && pid < pack_count) {
                    if (idx < 0) idx += heap_packs[pid].size;
                    if (idx >= 0 && idx < heap_packs[pid].size) {
                        SET_REG(dst, heap_packs[pid].data[idx]);
                    } else {
                        SET_REG(dst, 0.0);
                    }
                } else {
                    SET_REG(dst, 0.0);
                }
                break;
            }
            case OP_PACK_SET: {
                int pid_reg = inst[ip++]; int idx_reg = inst[ip++]; int val_reg = inst[ip++];
                int pid = (int)GET_REG(pid_reg); int idx = (int)GET_REG(idx_reg);
                if (pid >= 0 && pid < pack_count) {
                    if (idx < 0) idx += heap_packs[pid].size;
                    if (idx >= 0 && idx < heap_packs[pid].capacity) {
                        heap_packs[pid].data[idx] = GET_REG(val_reg);
                        if (idx >= heap_packs[pid].size) {
                            heap_packs[pid].size = idx + 1;
                        }
                    }
                }
                break;
            }
            case OP_BIND_CALL: {
                int s_idx = inst[ip++];
                int argc = inst[ip++];
                int dst = inst[ip++];
                const char* fn_name = (str_consts && s_idx >= 0 && s_idx < str_consts_len) ? str_consts[s_idx] : "";
                if (argc < 0) argc = 0;
                if (argc > FOX_MAX_REGS) argc = FOX_MAX_REGS;
                double call_args[FOX_MAX_REGS];
                const char* call_strs[FOX_MAX_REGS];
                for (int i = 0; i < argc; i++) {
                    int r = (ip < inst_len) ? inst[ip++] : 0;
                    call_args[i] = GET_REG(r);
                    call_strs[i] = (VALID_REG(r) && str_consts && reg_str[r] >= 0 && reg_str[r] < str_consts_len)
                                   ? str_consts[reg_str[r]]
                                   : NULL;
                }
                if (VALID_REG(dst)) reg_str[dst] = -1;
                SET_REG(dst, dispatch_native(fn_name, call_args, call_strs, argc));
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
            case OP_POP_TRAP: {
                if (trap_sp > 0) trap_sp--;
                break;
            }
            case OP_PACK_LEN: {
                int dst = inst[ip++];
                int pid_reg = inst[ip++];
                int pid = (int)GET_REG(pid_reg);
                if (pid >= 0 && pid < pack_count) {
                    SET_REG(dst, (double)heap_packs[pid].size);
                } else {
                    SET_REG(dst, 0.0);
                }
                break;
            }
            case OP_GUARD: {
                int cond_reg = inst[ip++];
                if (!GET_REG(cond_reg)) {
                    if (trap_sp > 0) {
                        trap_sp--;
                        call_sp = trap_stack[trap_sp].call_sp;
                        ip = trap_stack[trap_sp].catch_ip;
                    } else {
                        fprintf(stderr, "FoxVM Panic: Guard assertion failed!\n");
                        g_vm_last_error = 1;
                        reset_memory_arena();
                        return -1.0;
                    }
                }
                break;
            }
            case OP_BUILD_PACK: {
                int dst = inst[ip++];
                int count = inst[ip++];
                int oid = allocate_object(count);
                if (oid >= 0) {
                    for (int f = 0; f < count; f++) {
                        int k = inst[ip++];
                        int vr = inst[ip++];
                        if (heap_objects[oid].field_keys && heap_objects[oid].field_vals) {
                            heap_objects[oid].field_keys[f] = k;
                            heap_objects[oid].field_vals[f] = GET_REG(vr);
                        }
                    }
                    SET_REG(dst, (double)oid);
                } else {
                    ip += count * 2;
                    SET_REG(dst, 0.0);
                }
                break;
            }
            case OP_GET_MEMBER: {
                int dst = inst[ip++];
                int obj_reg = inst[ip++];
                int key_idx = inst[ip++];
                int oid = (int)GET_REG(obj_reg);
                double val = 0.0;
                if (oid >= 0 && oid < object_count && heap_objects[oid].field_keys && heap_objects[oid].field_vals) {
                    for (int f = 0; f < heap_objects[oid].field_count; f++) {
                        if (heap_objects[oid].field_keys[f] == key_idx) {
                            val = heap_objects[oid].field_vals[f];
                            break;
                        }
                    }
                }
                SET_REG(dst, val);
                break;
            }
            case OP_SET_MEMBER: {
                int obj_reg = inst[ip++];
                int key_idx = inst[ip++];
                int val_reg = inst[ip++];
                int oid = (int)GET_REG(obj_reg);
                if (oid >= 0 && oid < object_count) {
                    int found = 0;
                    if (heap_objects[oid].field_keys && heap_objects[oid].field_vals) {
                        for (int f = 0; f < heap_objects[oid].field_count; f++) {
                            if (heap_objects[oid].field_keys[f] == key_idx) {
                                heap_objects[oid].field_vals[f] = GET_REG(val_reg);
                                found = 1;
                                break;
                            }
                        }
                    }
                    if (!found) {
                        if (heap_objects[oid].field_count < heap_objects[oid].field_capacity) {
                            int f = heap_objects[oid].field_count++;
                            if (heap_objects[oid].field_keys) heap_objects[oid].field_keys[f] = key_idx;
                            if (heap_objects[oid].field_vals) heap_objects[oid].field_vals[f] = GET_REG(val_reg);
                        } else {
                            int old_cap = heap_objects[oid].field_capacity;
                            int new_cap = old_cap < 16 ? 16 : old_cap * 2;
                            int* new_k = (int*)arena_alloc((size_t)new_cap * sizeof(int));
                            double* new_v = (double*)arena_alloc((size_t)new_cap * sizeof(double));
                            if (new_k && new_v) {
                                if (heap_objects[oid].field_keys && old_cap > 0) memcpy(new_k, heap_objects[oid].field_keys, (size_t)old_cap * sizeof(int));
                                if (heap_objects[oid].field_vals && old_cap > 0) memcpy(new_v, heap_objects[oid].field_vals, (size_t)old_cap * sizeof(double));
                                heap_objects[oid].field_keys = new_k;
                                heap_objects[oid].field_vals = new_v;
                                heap_objects[oid].field_capacity = new_cap;
                                int f = heap_objects[oid].field_count++;
                                heap_objects[oid].field_keys[f] = key_idx;
                                heap_objects[oid].field_vals[f] = GET_REG(val_reg);
                            }
                        }
                    }
                }
                break;
            }
            case OP_ASK: {
                int dst = inst[ip++];
                int p_idx = inst[ip++];
                if (str_consts && p_idx >= 0 && p_idx < str_consts_len) {
                    printf("%s", str_consts[p_idx]);
                    fflush(stdout);
                }
                char input_buf[256] = {0};
                if (fgets(input_buf, sizeof(input_buf), stdin)) {
                    int len = (int)strlen(input_buf);
                    while (len > 0 && (input_buf[len - 1] == '\n' || input_buf[len - 1] == '\r')) {
                        input_buf[--len] = '\0';
                    }
                    double val = strtod(input_buf, NULL);
                    SET_REG(dst, val);
                } else {
                    SET_REG(dst, 0.0);
                }
                break;
            }
            case OP_ABS: {
                int d = inst[ip++]; int s = inst[ip++];
                SET_REG(d, fabs(GET_REG(s)));
                break;
            }
            case OP_FLOOR: {
                int d = inst[ip++]; int s = inst[ip++];
                SET_REG(d, floor(GET_REG(s)));
                break;
            }
            case OP_CEIL: {
                int d = inst[ip++]; int s = inst[ip++];
                SET_REG(d, ceil(GET_REG(s)));
                break;
            }
            case OP_ROUND: {
                int d = inst[ip++]; int s = inst[ip++]; int p = inst[ip++];
                double val = GET_REG(s);
                int digits = (int)GET_REG(p);
                double scale = pow(10.0, (double)digits);
                SET_REG(d, (scale != 0.0) ? (round(val * scale) / scale) : round(val));
                break;
            }
            case OP_MIN: {
                int d = inst[ip++]; int a = inst[ip++]; int b = inst[ip++];
                double va = GET_REG(a), vb = GET_REG(b);
                SET_REG(d, (va < vb) ? va : vb);
                break;
            }
            case OP_MAX: {
                int d = inst[ip++]; int a = inst[ip++]; int b = inst[ip++];
                double va = GET_REG(a), vb = GET_REG(b);
                SET_REG(d, (va > vb) ? va : vb);
                break;
            }
            default:
                break;
        }
    }
#ifdef FOX_ENABLE_RAYLIB
    if (IsWindowReady()) CloseWindow();
#endif
    {
        double ret = regs[0];
        reset_memory_arena();
        return ret;
    }
}

double run_bytecode(int* inst, int inst_len, double* num_consts, int num_consts_len, const char** str_consts, int str_consts_len) {
#ifdef FOX_ENABLE_OME
    double ome_res = 0.0;
    if (fox_ome_try_run(inst, inst_len, num_consts, num_consts_len, str_consts, str_consts_len, &ome_res) == 0) {
        g_vm_last_error = 0;
        return ome_res;
    }
#endif
    return run_bytecode_internal(inst, inst_len, num_consts, num_consts_len, str_consts, str_consts_len, 0, NULL, 0);
}

double fox_vm_run_func(int* inst, int inst_len, double* num_consts, int num_consts_len, const char** str_consts, int str_consts_len, int entry_ip, const double* args, int argc) {
    return run_bytecode_internal(inst, inst_len, num_consts, num_consts_len, str_consts, str_consts_len, entry_ip, args, argc);
}
