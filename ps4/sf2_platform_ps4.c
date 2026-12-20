/*
 * OrbisOS (PS4) host platform implementation for sf2recomp (runtime/platform.h).
 * Built on ps4-kit + PacBrew OpenOrbis libkernel.
 */
#include "platform.h"

#include <errno.h>
#include <fcntl.h>
#include <dirent.h>
#include <pthread.h>
#include <signal.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

#include <orbis/libkernel.h>
#include <orbis/Sysmodule.h>
#include <orbis/UserService.h>
#include <orbis/Pad.h>
#include <orbis/AudioOut.h>
#include <orbis/VideoOut.h>

#include "ps4_kit.h"
#include "ps4_kit_diag.h"

#define SF2_DATA_ROOT "/data/sf2"
#define SF2_EXE_PATH  "/data/sf2/sf2"
#define SF2_LOG_PATH  "/data/sf2/logs/shadow-fight-2.log"

#ifndef MAP_FIXED
#define MAP_FIXED 0x0010
#endif
#ifndef MAP_ANON
#define MAP_ANON 0x1000
#endif
#ifndef MAP_NORESERVE
#define MAP_NORESERVE 0
#endif

/* ------------------------------------------------------------------------- */
/* Guest address space: reserve [lo, hi) and back on demand via direct mem.  */
/* ------------------------------------------------------------------------- */

#define DM_BLOCK_SIZE (2u * 1024u * 1024u) /* 2 MiB chunks keep direct mem usage lean */
#define MAX_DM_BLOCKS 2048                 /* up to 4 GiB backed */
#define MAX_GUEST_CHUNKS 8192              /* up to 16 GiB VA tracked by O(1) bitmap (guest window is 12.5 GiB) */

typedef struct {
    uint64_t addr;
    size_t   len;
    off_t    phys;
    int      is_direct;
} GuestBlock;

static pthread_mutex_t g_mem_mu = PTHREAD_MUTEX_INITIALIZER;
static uint64_t   g_guest_lo = 0;
static uint64_t   g_guest_hi = 0;
static size_t     g_dm_total = 0;
static uint8_t    g_chunk_bm[(MAX_GUEST_CHUNKS + 7) / 8];
static GuestBlock g_blocks[MAX_DM_BLOCKS];
static int        g_num_blocks = 0;
static uint64_t   g_total_committed = 0;
static uint64_t   g_next_log_mb = 256;
static int        g_alloc_fail_logs = 0;

static int prot_to_sce(int prot) {
    if (prot == PLAT_PROT_NONE) return 0;
    if (prot == PLAT_PROT_READ) return ORBIS_KERNEL_PROT_CPU_READ;
    return ORBIS_KERNEL_PROT_CPU_READ | ORBIS_KERNEL_PROT_CPU_WRITE;
}

static int prot_to_mmap(int prot) {
    if (prot == PLAT_PROT_NONE) return PROT_NONE;
    if (prot == PLAT_PROT_READ) return PROT_READ;
    return PROT_READ | PROT_WRITE;
}

static bool chunk_is_mapped_locked(uint64_t addr) {
    if (addr < g_guest_lo || addr >= g_guest_hi) return false;
    uint64_t idx = (addr - g_guest_lo) / DM_BLOCK_SIZE;
    if (idx < MAX_GUEST_CHUNKS) {
        return (g_chunk_bm[idx >> 3] & (1u << (idx & 7))) != 0;
    }
    for (int i = 0; i < g_num_blocks; i++) {
        if (addr >= g_blocks[i].addr && addr < g_blocks[i].addr + g_blocks[i].len)
            return true;
    }
    return false;
}

static void mark_chunk_mapped_locked(uint64_t addr) {
    if (addr < g_guest_lo || addr >= g_guest_hi) return;
    uint64_t idx = (addr - g_guest_lo) / DM_BLOCK_SIZE;
    if (idx < MAX_GUEST_CHUNKS) {
        g_chunk_bm[idx >> 3] |= (uint8_t)(1u << (idx & 7));
    }
}

static void mark_range_mapped_locked(uint64_t addr, size_t len) {
    for (uint64_t a = addr; a < addr + len; a += DM_BLOCK_SIZE) {
        mark_chunk_mapped_locked(a);
    }
}

static bool map_one_chunk_locked(uint64_t base, size_t len) {
    if (g_num_blocks >= MAX_DM_BLOCKS) {
        if (g_alloc_fail_logs++ < 8)
            fprintf(stderr, "[ps4-mem] block table full at %d\n", g_num_blocks);
        return false;
    }
    if (!g_dm_total) g_dm_total = sceKernelGetDirectMemorySize();
    void *va = (void *)(uintptr_t)base;
    off_t phys = 0;
    int r = sceKernelAllocateDirectMemory(0, (off_t)g_dm_total, len, DM_BLOCK_SIZE,
                                          ORBIS_KERNEL_WB_ONION, &phys);
    if (r == 0) {
        int mr = sceKernelMapDirectMemory(&va, len,
                                          ORBIS_KERNEL_PROT_CPU_READ | ORBIS_KERNEL_PROT_CPU_WRITE,
                                          MAP_FIXED, phys, DM_BLOCK_SIZE);
        if (mr == 0 && (uint64_t)(uintptr_t)va == base) {
            memset(va, 0, len);
            g_blocks[g_num_blocks++] = (GuestBlock){base, len, phys, 1};
            mark_range_mapped_locked(base, len);
            g_total_committed += len;
            uint64_t mb = g_total_committed >> 20;
            if (mb >= g_next_log_mb) {
                fprintf(stderr, "[ps4-mem] direct committed: %llu MiB (total dmem=%llu MiB)\n",
                        (unsigned long long)mb, (unsigned long long)(g_dm_total >> 20));
                g_next_log_mb = mb + 256;
            }
            return true;
        }
        if (g_alloc_fail_logs++ < 8)
            fprintf(stderr, "[ps4-mem] sceKernelMapDirectMemory(0x%llx, 0x%zx) failed: 0x%x\n",
                    (unsigned long long)base, len, mr);
        sceKernelReleaseDirectMemory(phys, len);
    } else if (len > DM_BLOCK_SIZE) {
        /* Fragmented direct memory: caller will retry with smaller chunk size. */
        return false;
    } else if (g_alloc_fail_logs++ < 8) {
        fprintf(stderr, "[ps4-mem] sceKernelAllocateDirectMemory(0x%zx) failed: 0x%x (committed=%llu MiB / %llu MiB)\n",
                len, r, (unsigned long long)(g_total_committed >> 20), (unsigned long long)(g_dm_total >> 20));
    }

    if (len > DM_BLOCK_SIZE) return false;

    /* Fallback: flexible anonymous mmap */
    void *p = mmap(va, len, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANON | MAP_FIXED, -1, 0);
    if (p == va) {
        g_blocks[g_num_blocks++] = (GuestBlock){base, len, 0, 0};
        mark_range_mapped_locked(base, len);
        g_total_committed += len;
        return true;
    }
    if (g_alloc_fail_logs++ < 12)
        fprintf(stderr, "[ps4-mem] fallback mmap(0x%llx, 0x%zx) failed: %s\n",
                (unsigned long long)base, len, strerror(errno));
    return false;
}

static void unmap_all_blocks_locked(void) {
    for (int i = 0; i < g_num_blocks; i++) {
        sceKernelMunmap((void *)(uintptr_t)g_blocks[i].addr, g_blocks[i].len);
        if (g_blocks[i].is_direct) {
            sceKernelReleaseDirectMemory(g_blocks[i].phys, g_blocks[i].len);
        }
    }
    memset(g_chunk_bm, 0, sizeof g_chunk_bm);
    g_num_blocks = 0;
    g_total_committed = 0;
    g_next_log_mb = 256;
    g_alloc_fail_logs = 0;
}

bool plat_reserve_guest(uint64_t lo, uint64_t hi) {
    if (lo >= hi) return false;
    pthread_mutex_lock(&g_mem_mu);
    if (g_guest_lo == lo && g_guest_hi == hi) {
        pthread_mutex_unlock(&g_mem_mu);
        return true;
    }
    g_guest_lo = lo;
    g_guest_hi = hi;
    size_t size = (size_t)(hi - lo);

    void *va = (void *)(uintptr_t)lo;
    int r = sceKernelReserveVirtualRange(&va, size, 0, DM_BLOCK_SIZE);
    if (r != 0 || (uint64_t)(uintptr_t)va != lo) {
        fprintf(stderr, "[ps4-mem] sceKernelReserveVirtualRange(0x%llx, 0x%zx) = 0x%x (got %p)\n",
                (unsigned long long)lo, size, r, va);
        void *p = mmap((void *)(uintptr_t)lo, size, PROT_NONE,
                       MAP_PRIVATE | MAP_ANON | MAP_FIXED | MAP_NORESERVE, -1, 0);
        if (p != (void *)(uintptr_t)lo) {
            fprintf(stderr, "[ps4-mem] reserve fallback mmap failed: %s\n", strerror(errno));
            pthread_mutex_unlock(&g_mem_mu);
            return false;
        }
    }
    fprintf(stderr, "[ps4-mem] reserved guest VA [0x%llx, 0x%llx) (%llu MiB)\n",
            (unsigned long long)lo, (unsigned long long)hi, (unsigned long long)(size >> 20));
    pthread_mutex_unlock(&g_mem_mu);
    return true;
}

void plat_commit(uint64_t addr, uint64_t size) {
    if (!size) return;
    uint64_t lo = addr & ~((uint64_t)DM_BLOCK_SIZE - 1);
    uint64_t hi = (addr + size + DM_BLOCK_SIZE - 1) & ~((uint64_t)DM_BLOCK_SIZE - 1);
    pthread_mutex_lock(&g_mem_mu);
    if (g_guest_lo && lo < g_guest_lo) lo = g_guest_lo;
    if (g_guest_hi && hi > g_guest_hi) hi = g_guest_hi;
    uint64_t a = lo;
    const uint64_t max_bulk = 64u * 1024u * 1024u; /* 64 MiB bulk direct-memory blocks */
    while (a < hi) {
        if (chunk_is_mapped_locked(a)) {
            a += DM_BLOCK_SIZE;
            continue;
        }
        /* Find contiguous unmapped run up to max_bulk */
        uint64_t run = DM_BLOCK_SIZE;
        while (a + run < hi && run < max_bulk && !chunk_is_mapped_locked(a + run)) {
            run += DM_BLOCK_SIZE;
        }
        /* Try allocating the full run; halve down to DM_BLOCK_SIZE if fragmented */
        uint64_t try_len = run;
        bool ok = false;
        while (try_len >= DM_BLOCK_SIZE) {
            if (map_one_chunk_locked(a, (size_t)try_len)) {
                a += try_len;
                ok = true;
                break;
            }
            if (try_len == DM_BLOCK_SIZE) break;
            try_len = (try_len >> 1) & ~((uint64_t)DM_BLOCK_SIZE - 1);
            if (try_len < DM_BLOCK_SIZE) try_len = DM_BLOCK_SIZE;
        }
        if (!ok) {
            a += DM_BLOCK_SIZE;
        }
    }
    pthread_mutex_unlock(&g_mem_mu);
}

bool plat_reset_guest(uint64_t lo, uint64_t hi) {
    pthread_mutex_lock(&g_mem_mu);
    unmap_all_blocks_locked();
    void *va = (void *)(uintptr_t)lo;
    size_t size = (size_t)(hi - lo);
    int r = sceKernelReserveVirtualRange(&va, size, 0, DM_BLOCK_SIZE);
    if (r != 0 || (uint64_t)(uintptr_t)va != lo) {
        void *p = mmap((void *)(uintptr_t)lo, size, PROT_NONE,
                       MAP_PRIVATE | MAP_ANON | MAP_FIXED | MAP_NORESERVE, -1, 0);
        pthread_mutex_unlock(&g_mem_mu);
        return p == (void *)(uintptr_t)lo;
    }
    pthread_mutex_unlock(&g_mem_mu);
    return true;
}

int plat_written_pages(uint64_t addr, uint64_t size, uint64_t *pages, int max, uint64_t *page) {
    (void)addr; (void)size; (void)pages; (void)max;
    if (page) *page = 0x4000;
    return -1; /* No userfaultfd write tracking on OrbisOS */
}

int plat_protect(uint64_t addr, uint64_t size, int prot) {
    if (prot != PLAT_PROT_NONE && addr >= g_guest_lo && addr + size <= g_guest_hi) {
        plat_commit(addr, size);
    }
    uint64_t pg = 0x4000;
    uint64_t lo = addr & ~(pg - 1);
    uint64_t hi = (addr + size + pg - 1) & ~(pg - 1);
    int r = sceKernelMprotect((const void *)(uintptr_t)lo, (size_t)(hi - lo), prot_to_sce(prot));
    if (r == 0) return 0;
    return mprotect((void *)(uintptr_t)lo, (size_t)(hi - lo), prot_to_mmap(prot));
}

/* ------------------------------------------------------------------------- */
/* Time and threads                                                          */
/* ------------------------------------------------------------------------- */

uint64_t plat_now_ns(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (uint64_t)ts.tv_sec * 1000000000ull + (uint64_t)ts.tv_nsec;
}

uint64_t plat_thread_cpu_ns(void) {
    struct timespec ts;
    if (clock_gettime(CLOCK_THREAD_CPUTIME_ID, &ts) == 0)
        return (uint64_t)ts.tv_sec * 1000000000ull + (uint64_t)ts.tv_nsec;
    return plat_now_ns();
}

void plat_sleep_until_ns(uint64_t t) {
    for (;;) {
        uint64_t now = plat_now_ns();
        if (now >= t) return;
        uint64_t rem = t - now;
        if (rem > 200000ull) {
            struct timespec ts = {(time_t)((rem - 100000ull) / 1000000000ull),
                                  (long)((rem - 100000ull) % 1000000000ull)};
            nanosleep(&ts, NULL);
        } else {
            sceKernelUsleep(0);
        }
    }
}

void plat_thread_realtime(uint64_t period_ns) {
    (void)period_ns;
    scePthreadSetprio(scePthreadSelf(), 400);
}

int plat_thread_realtime_check(uint64_t period_ns) {
    (void)period_ns;
    return -1;
}

int plat_cpu_count(void) {
    return 6; /* PS4 grants 6 userland Jaguar cores to games */
}

void plat_thread_guest(int prio) {
    /* Switch prio: 0 (highest) .. 63 (lowest). PS4: 256 (highest) .. 767 (lowest). */
    int p = prio;
    if (p < 0) p = 0;
    if (p > 63) p = 63;
    int sce_prio = 360 + (p * 320) / 63;
    scePthreadSetprio(scePthreadSelf(), sce_prio);
}

/* ------------------------------------------------------------------------- */
/* Process, paths, diagnostics                                               */
/* ------------------------------------------------------------------------- */

static void mkdirs(const char *path) {
    char tmp[512];
    snprintf(tmp, sizeof tmp, "%s", path);
    for (char *p = tmp + 1; *p; p++) {
        if (*p == '/') {
            *p = 0;
            mkdir(tmp, 0777);
            *p = '/';
        }
    }
    mkdir(tmp, 0777);
}

static bool g_plat_inited = false;

void plat_init(void) {
    if (g_plat_inited) return;
    g_plat_inited = true;

    mkdirs(SF2_DATA_ROOT "/extracted");
    mkdirs(SF2_DATA_ROOT "/save");
    mkdirs(SF2_DATA_ROOT "/logs");
    mkdirs(SF2_DATA_ROOT "/cache");

    /* Keep stderr attached to GoldHEN klog (fd 2) with line buffering so logs survive crashes. */
    setvbuf(stderr, NULL, _IOLBF, 0);
    fprintf(stderr, "[ps4] sf2recomp native PS4 runtime starting\n");

    sceSysmoduleLoadModuleInternal(ORBIS_SYSMODULE_INTERNAL_USER_SERVICE);
    sceSysmoduleLoadModuleInternal(ORBIS_SYSMODULE_INTERNAL_PAD);
    sceSysmoduleLoadModuleInternal(ORBIS_SYSMODULE_INTERNAL_VIDEO_OUT);
    sceAudioOutInit();

    OrbisUserServiceInitializeParams up = { .priority = ORBIS_KERNEL_PRIO_FIFO_NORMAL };
    sceUserServiceInitialize(&up);
    scePadInit();

    /* Recompiler guest threads request large host stacks (256 MiB upstream):
       back them lazily from direct memory (2 MiB initial) instead of burning
       the Slim's ~141 MiB flexible memory pool. */
    ps4_kit_set_lazy_thread_stacks(8u << 20, 2u << 20);

    /* Default runtime config for PS4 OrbisOS (no dma-buf / no userfaultfd) */
    setenv("SF2RECOMP_DATA_ROOT", SF2_DATA_ROOT, 0);
    setenv("SF2RECOMP_WRITE_TRACKING", "0", 0);
    setenv("SF2RECOMP_VK_GUEST_HEAP", "staged", 0);
    setenv("SF2RECOMP_VK_MANAGED_HEAP", "0", 0);
}

void plat_system_info(PlatSysInfo *si) {
    if (!si) return;
    memset(si, 0, sizeof *si);
    snprintf(si->os, sizeof si->os, "OrbisOS (PS4 Homebrew, ps4-kit)");
    snprintf(si->cpu, sizeof si->cpu, "AMD Jaguar x86-64 (btver2)");
    si->cores = 6;
    si->threads = 6;
    si->ram = (uint64_t)sceKernelGetDirectMemorySize();
    si->package = "PKG";
}

bool plat_exe_path(char *buf, size_t size) {
    if (!buf || size < sizeof SF2_EXE_PATH) return false;
    memcpy(buf, SF2_EXE_PATH, sizeof SF2_EXE_PATH);
    return true;
}

bool plat_probe_read(uint64_t addr, void *out, size_t size) {
    if (!addr || !out || !size) return false;
    OrbisKernelVirtualQueryInfo info;
    memset(&info, 0, sizeof info);
    if (sceKernelVirtualQuery((const void *)(uintptr_t)addr, 0, &info, sizeof info) != 0)
        return false;
    if (!(info.unk04 & ORBIS_KERNEL_PROT_CPU_READ)) return false;
    uint64_t start = (uint64_t)(uintptr_t)info.unk01;
    uint64_t end = (uint64_t)(uintptr_t)info.unk02;
    if (addr < start || addr >= end || size > end - addr) return false;
    memcpy(out, (const void *)(uintptr_t)addr, size);
    return true;
}

int plat_host_thread_id(void) {
    return (int)(uintptr_t)scePthreadSelf();
}

bool plat_host_thread_alive(int tid) {
    return tid != 0;
}

void plat_exec(char *const argv[]) {
    (void)argv;
    fprintf(stderr, "[ps4] plat_exec unsupported on OrbisOS\n");
}

void plat_terminate(void) {
    fflush(stderr);
    _exit(0);
}

PlatProc plat_spawn(const char *const argv[], const char *log_path, bool append_log) {
    (void)argv; (void)log_path; (void)append_log;
    return 0;
}

int plat_proc_wait(PlatProc p, bool block) {
    (void)p; (void)block;
    return -1;
}

void plat_proc_kill(PlatProc p) {
    (void)p;
}

static bool rm_rf_impl(const char *path) {
    struct stat st;
    if (lstat(path, &st) != 0) return false;
    if (!S_ISDIR(st.st_mode)) return unlink(path) == 0;
    DIR *d = opendir(path);
    if (!d) return false;
    struct dirent *ent;
    while ((ent = readdir(d)) != NULL) {
        if (!strcmp(ent->d_name, ".") || !strcmp(ent->d_name, "..")) continue;
        char child[1024];
        snprintf(child, sizeof child, "%s/%s", path, ent->d_name);
        rm_rf_impl(child);
    }
    closedir(d);
    return rmdir(path) == 0;
}

bool plat_remove_tree(const char *dir) {
    return dir && rm_rf_impl(dir);
}

bool plat_onedrive_synced(const char *dir) {
    (void)dir;
    return false;
}

const char *plat_symbol(uint64_t pc, uint64_t *offset) {
    (void)pc;
    if (offset) *offset = 0;
    return NULL;
}

bool plat_module_name(uint64_t pc, char *out, size_t n) {
    (void)pc;
    if (out && n) out[0] = 0;
    return false;
}

void plat_print_backtrace(void) {
    fprintf(stderr, "[ps4] backtrace delegated to ps4-kit crashlog\n");
}

bool plat_bt_other_thread_tid(int host_tid, const char *prefix) {
    (void)host_tid; (void)prefix;
    return false;
}

void plat_fatal_notice(void) {
    fprintf(stderr, "[ps4] FATAL — see " SF2_LOG_PATH "\n");
    fflush(stderr);
}

void plat_notice(const char *text) {
    fprintf(stderr, "[ps4] notice: %s\n", text ? text : "");
}

void plat_crash_handler_install(void) {
    /* Installed globally by ps4-kit runtime */
}
