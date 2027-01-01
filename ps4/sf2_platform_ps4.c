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
/* Guest address space: reserve [lo, hi), back on demand via direct memory,  */
/* release on unmap (plat_decommit), and cooperate with RADV placed maps.    */
/* ------------------------------------------------------------------------- */

#define DM_BLOCK_SIZE (2u * 1024u * 1024u) /* 2 MiB chunks keep direct mem lean */
#define MAX_GUEST_CHUNKS 8192              /* up to 16 GiB VA tracked O(1) */

enum {
    CHUNK_FREE = 0,
    CHUNK_DIRECT = 1,   /* owned by sf2_platform_ps4 (sceKernelAllocateDirectMemory) */
    CHUNK_EXTERNAL = 2, /* owned by RADV VK_EXT_map_memory_placed (never touch/free here) */
    CHUNK_ANON = 3,     /* fallback flexible mmap */
};

static pthread_mutex_t g_mem_mu = PTHREAD_MUTEX_INITIALIZER;
static uint64_t   g_guest_lo = 0;
static uint64_t   g_guest_hi = 0;
static size_t     g_dm_total = 0;
static uint8_t    g_chunk_state[MAX_GUEST_CHUNKS];
static off_t      g_chunk_phys[MAX_GUEST_CHUNKS];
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

static inline int64_t chunk_idx_locked(uint64_t addr) {
    if (addr < g_guest_lo || addr >= g_guest_hi) return -1;
    uint64_t idx = (addr - g_guest_lo) / DM_BLOCK_SIZE;
    return idx < MAX_GUEST_CHUNKS ? (int64_t)idx : -1;
}

static inline bool chunk_is_mapped_locked(uint64_t addr) {
    int64_t idx = chunk_idx_locked(addr);
    return idx >= 0 && g_chunk_state[idx] != CHUNK_FREE;
}

static bool map_one_run_locked(uint64_t base, size_t len) {
    int64_t idx0 = chunk_idx_locked(base);
    size_t nchunks = len / DM_BLOCK_SIZE;
    if (idx0 < 0 || (uint64_t)idx0 + nchunks > MAX_GUEST_CHUNKS) return false;
    if (!g_dm_total) g_dm_total = sceKernelGetDirectMemorySize();

    void *va = (void *)(uintptr_t)base;
    off_t phys = 0;
    int r = sceKernelAllocateDirectMemory(0, (off_t)g_dm_total, len, DM_BLOCK_SIZE,
                                          ORBIS_KERNEL_WB_ONION, &phys);
    /* Fragmented direct memory can still hold a page-aligned final block. */
    if (r != 0 && len == DM_BLOCK_SIZE)
        r = sceKernelAllocateDirectMemory(0, (off_t)g_dm_total, len, 0x4000,
                                          ORBIS_KERNEL_WB_ONION, &phys);
    if (r == 0) {
        int mr = sceKernelMapDirectMemory(&va, len,
                                          ORBIS_KERNEL_PROT_CPU_READ | ORBIS_KERNEL_PROT_CPU_WRITE,
                                          MAP_FIXED, phys, (phys % DM_BLOCK_SIZE) ? 0x4000 : DM_BLOCK_SIZE);
        if (mr == 0 && (uint64_t)(uintptr_t)va == base) {
            memset(va, 0, len);
            for (size_t i = 0; i < nchunks; i++) {
                g_chunk_state[idx0 + (int64_t)i] = CHUNK_DIRECT;
                g_chunk_phys[idx0 + (int64_t)i] = phys + (off_t)(i * DM_BLOCK_SIZE);
            }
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
        return false;
    } else if (g_alloc_fail_logs++ < 8) {
        fprintf(stderr, "[ps4-mem] sceKernelAllocateDirectMemory(0x%zx) failed: 0x%x (committed=%llu MiB / %llu MiB)\n",
                len, r, (unsigned long long)(g_total_committed >> 20), (unsigned long long)(g_dm_total >> 20));
    }

    if (len > DM_BLOCK_SIZE) return false;

    /* Fallback: flexible anonymous mmap */
    va = (void *)(uintptr_t)base;
    void *p = mmap(va, len, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANON | MAP_FIXED, -1, 0);
    if (p == va) {
        g_chunk_state[idx0] = CHUNK_ANON;
        g_chunk_phys[idx0] = 0;
        g_total_committed += len;
        return true;
    }
    if (g_alloc_fail_logs++ < 12)
        fprintf(stderr, "[ps4-mem] fallback mmap(0x%llx, 0x%zx) failed: %s\n",
                (unsigned long long)base, len, strerror(errno));
    return false;
}

static void unmap_range_blocks_locked(uint64_t lo, uint64_t hi) {
    if (g_guest_lo && lo < g_guest_lo) lo = g_guest_lo;
    if (g_guest_hi && hi > g_guest_hi) hi = g_guest_hi;
    uint64_t a0 = lo & ~((uint64_t)DM_BLOCK_SIZE - 1);
    uint64_t a1 = (hi + DM_BLOCK_SIZE - 1) & ~((uint64_t)DM_BLOCK_SIZE - 1);
    for (uint64_t a = a0; a < a1; a += DM_BLOCK_SIZE) {
        int64_t i = chunk_idx_locked(a);
        if (i < 0) continue;
        if (g_chunk_state[i] == CHUNK_DIRECT || g_chunk_state[i] == CHUNK_ANON) {
            sceKernelMunmap((void *)(uintptr_t)a, DM_BLOCK_SIZE);
            if (g_chunk_state[i] == CHUNK_DIRECT) {
                sceKernelReleaseDirectMemory(g_chunk_phys[i], DM_BLOCK_SIZE);
            }
            if (g_total_committed >= DM_BLOCK_SIZE) g_total_committed -= DM_BLOCK_SIZE;
        }
        g_chunk_state[i] = CHUNK_FREE;
        g_chunk_phys[i] = 0;
    }
    if (lo <= g_guest_lo && hi >= g_guest_hi) {
        g_total_committed = 0;
        g_next_log_mb = 256;
        g_alloc_fail_logs = 0;
    }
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

void plat_mark_external_mapped(uint64_t addr, uint64_t size) {
    if (!size) return;
    uint64_t lo = addr & ~((uint64_t)DM_BLOCK_SIZE - 1);
    uint64_t hi = (addr + size + DM_BLOCK_SIZE - 1) & ~((uint64_t)DM_BLOCK_SIZE - 1);
    pthread_mutex_lock(&g_mem_mu);
    if (g_guest_lo && lo < g_guest_lo) lo = g_guest_lo;
    if (g_guest_hi && hi > g_guest_hi) hi = g_guest_hi;
    for (uint64_t a = lo; a < hi; a += DM_BLOCK_SIZE) {
        int64_t idx = chunk_idx_locked(a);
        if (idx >= 0) {
            if (g_chunk_state[idx] == CHUNK_DIRECT) {
                sceKernelReleaseDirectMemory(g_chunk_phys[idx], DM_BLOCK_SIZE);
                if (g_total_committed >= DM_BLOCK_SIZE) g_total_committed -= DM_BLOCK_SIZE;
            }
            g_chunk_state[idx] = CHUNK_EXTERNAL;
            g_chunk_phys[idx] = 0;
        }
    }
    pthread_mutex_unlock(&g_mem_mu);
}

void plat_decommit(uint64_t addr, uint64_t size) {
    if (!size) return;
    /* Only release 2 MiB chunks strictly inside [addr, addr + size) so adjacent
       allocations sharing a boundary chunk are never unmapped. */
    uint64_t lo = (addr + DM_BLOCK_SIZE - 1) & ~((uint64_t)DM_BLOCK_SIZE - 1);
    uint64_t hi = (addr + size) & ~((uint64_t)DM_BLOCK_SIZE - 1);
    if (lo >= hi) return;
    pthread_mutex_lock(&g_mem_mu);
    if (g_guest_lo && lo < g_guest_lo) lo = g_guest_lo;
    if (g_guest_hi && hi > g_guest_hi) hi = g_guest_hi;
    for (uint64_t a = lo; a < hi; a += DM_BLOCK_SIZE) {
        int64_t idx = chunk_idx_locked(a);
        if (idx < 0) continue;
        uint8_t st = g_chunk_state[idx];
        if (st != CHUNK_DIRECT && st != CHUNK_ANON) continue;
        void *va = (void *)(uintptr_t)a;
        sceKernelMunmap(va, DM_BLOCK_SIZE);
        if (st == CHUNK_DIRECT) {
            sceKernelReleaseDirectMemory(g_chunk_phys[idx], DM_BLOCK_SIZE);
        }
        /* Re-reserve the VA hole so the guest window stays protected & contiguous. */
        void *rva = va;
        sceKernelReserveVirtualRange(&rva, DM_BLOCK_SIZE, 0, DM_BLOCK_SIZE);
        g_chunk_state[idx] = CHUNK_FREE;
        g_chunk_phys[idx] = 0;
        if (g_total_committed >= DM_BLOCK_SIZE) g_total_committed -= DM_BLOCK_SIZE;
    }
    pthread_mutex_unlock(&g_mem_mu);
}

bool sf2_ps4_try_commit(uint64_t addr, uint64_t size) {
    if (!size) return true;
    pthread_mutex_lock(&g_mem_mu);
    if (addr < g_guest_lo || addr >= g_guest_hi || size > g_guest_hi - addr) {
        pthread_mutex_unlock(&g_mem_mu);
        ps4_boot_tracef("sf2/mem: invalid range %llx + %llx",
                        (unsigned long long)addr, (unsigned long long)size);
        return false;
    }
    uint64_t lo = addr & ~((uint64_t)DM_BLOCK_SIZE - 1);
    uint64_t hi = (addr + size + DM_BLOCK_SIZE - 1) & ~((uint64_t)DM_BLOCK_SIZE - 1);
    uint64_t a = lo;
    const uint64_t max_bulk = 64u * 1024u * 1024u;
    while (a < hi) {
        if (chunk_is_mapped_locked(a)) {
            a += DM_BLOCK_SIZE;
            continue;
        }
        uint64_t run = DM_BLOCK_SIZE;
        while (a + run < hi && run < max_bulk && !chunk_is_mapped_locked(a + run)) {
            run += DM_BLOCK_SIZE;
        }
        uint64_t try_len = run;
        bool ok = false;
        while (try_len >= DM_BLOCK_SIZE) {
            if (map_one_run_locked(a, (size_t)try_len)) {
                a += try_len;
                ok = true;
                break;
            }
            if (try_len == DM_BLOCK_SIZE) break;
            try_len = (try_len >> 1) & ~((uint64_t)DM_BLOCK_SIZE - 1);
            if (try_len < DM_BLOCK_SIZE) try_len = DM_BLOCK_SIZE;
        }
        if (!ok) {
            uint64_t mb = g_total_committed >> 20;
            pthread_mutex_unlock(&g_mem_mu);
            ps4_boot_tracef("sf2/mem: commit failed at %llx (%llu MiB committed)",
                            (unsigned long long)a, (unsigned long long)mb);
            return false;
        }
    }
    pthread_mutex_unlock(&g_mem_mu);
    return true;
}

void plat_commit(uint64_t addr, uint64_t size) {
    /* Callers without a result channel require a fully backed range. */
    if (!sf2_ps4_try_commit(addr, size)) plat_terminate();
}

bool plat_reset_guest(uint64_t lo, uint64_t hi) {
    pthread_mutex_lock(&g_mem_mu);
    unmap_range_blocks_locked(lo, hi);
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

void plat_write_tracking_off(const char *why) {
    (void)why;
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
    scePthreadSetprio(scePthreadSelf(), 340);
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

void plat_thread_perf_core(int role) {
    if (role == PLAT_PERF_VSYNC) {
        scePthreadSetprio(scePthreadSelf(), 320);
    } else if (role == PLAT_PERF_GAME) {
        scePthreadSetprio(scePthreadSelf(), 350);
    } else if (role == PLAT_PERF_RENDER) {
        scePthreadSetprio(scePthreadSelf(), 360);
    }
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
            chmod(tmp, 0777);
            *p = '/';
        }
    }
    mkdir(tmp, 0777);
    chmod(tmp, 0777);
}

static bool rm_rf_impl(const char *path);

static bool sf2_dir_probe_rw(const char *dir) {
    char probe[1024];
    if (snprintf(probe, sizeof probe, "%s/_sf2_rw_probe.tmp", dir) >= (int)sizeof probe)
        return false;
    int fd = open(probe, O_WRONLY | O_CREAT | O_TRUNC, 0666);
    if (fd < 0) {
        int e = errno;
        struct stat st;
        memset(&st, 0, sizeof st);
        stat(dir, &st);
        fprintf(stderr, "[ps4-fs] probe create failed in %s: errno=%d (%s) dir_uid=%u mode=0%o proc_uid=%u\n",
                dir, e, strerror(e), (unsigned)st.st_uid, (unsigned)(st.st_mode & 07777),
                (unsigned)getuid());
        return false;
    }
    const char one = '1';
    ssize_t w = write(fd, &one, 1);
    int we = errno;
    close(fd);
    if (w != 1) {
        unlink(probe);
        fprintf(stderr, "[ps4-fs] probe write failed in %s: errno=%d (%s)\n", dir, we, strerror(we));
        return false;
    }
    if (unlink(probe) != 0) {
        int e = errno;
        fprintf(stderr, "[ps4-fs] probe unlink failed in %s: errno=%d (%s)\n", dir, e, strerror(e));
        return false;
    }
    return true;
}

static bool sf2_tree_is_writable(const char *dir, unsigned depth) {
    if (depth > 32) return false;
    if (!sf2_dir_probe_rw(dir)) return false;
    DIR *d = opendir(dir);
    if (!d) return false;
    struct dirent *ent;
    bool ok = true;
    while ((ent = readdir(d)) != NULL) {
        if (!strcmp(ent->d_name, ".") || !strcmp(ent->d_name, "..") ||
            !strcmp(ent->d_name, "_sf2_rw_probe.tmp"))
            continue;
        char child[1024];
        if (snprintf(child, sizeof child, "%s/%s", dir, ent->d_name) >= (int)sizeof child) {
            ok = false;
            break;
        }
        struct stat st;
        if (lstat(child, &st) != 0) {
            ok = false;
            break;
        }
        if (S_ISDIR(st.st_mode)) {
            if (!sf2_tree_is_writable(child, depth + 1)) {
                ok = false;
                break;
            }
        } else if (S_ISREG(st.st_mode)) {
            int fd = open(child, O_RDWR);
            if (fd < 0) {
                int e = errno;
                fprintf(stderr, "[ps4-fs] file not writable: %s (errno=%d %s, uid=%u mode=0%o proc_uid=%u)\n",
                        child, e, strerror(e), (unsigned)st.st_uid, (unsigned)(st.st_mode & 07777),
                        (unsigned)getuid());
                ok = false;
                break;
            }
            close(fd);
        }
    }
    closedir(d);
    return ok;
}

static void sf2_chmod_tree(const char *dir, unsigned depth) {
    if (depth > 32) return;
    chmod(dir, 0777);
    DIR *d = opendir(dir);
    if (!d) return;
    struct dirent *ent;
    while ((ent = readdir(d)) != NULL) {
        if (!strcmp(ent->d_name, ".") || !strcmp(ent->d_name, "..")) continue;
        char child[1024];
        if (snprintf(child, sizeof child, "%s/%s", dir, ent->d_name) >= (int)sizeof child) continue;
        struct stat st;
        if (lstat(child, &st) != 0) continue;
        if (S_ISDIR(st.st_mode)) sf2_chmod_tree(child, depth + 1);
        else if (S_ISREG(st.st_mode)) chmod(child, 0666);
    }
    closedir(d);
}

static bool sf2_copy_file_verified(const char *src, const char *dst) {
    int in = open(src, O_RDONLY);
    if (in < 0) return false;
    off_t expected = lseek(in, 0, SEEK_END);
    if (expected < 0 || lseek(in, 0, SEEK_SET) != 0) {
        close(in);
        return false;
    }
    int out = open(dst, O_WRONLY | O_CREAT | O_TRUNC, 0666);
    if (out < 0) {
        close(in);
        return false;
    }
    char buf[65536];
    off_t total = 0;
    bool ok = true;
    for (;;) {
        ssize_t n = read(in, buf, sizeof buf);
        if (n < 0 && errno == EINTR) continue;
        if (n < 0) { ok = false; break; }
        if (n == 0) break;
        for (ssize_t done = 0; done < n;) {
            ssize_t w = write(out, buf + done, (size_t)(n - done));
            if (w < 0 && errno == EINTR) continue;
            if (w <= 0) { ok = false; break; }
            done += w;
        }
        if (!ok) break;
        total += n;
    }
    if (ok && total != expected) ok = false;
    if (ok && fsync(out) != 0) ok = false;
    if (close(out) != 0) ok = false;
    close(in);
    if (!ok) {
        unlink(dst);
        return false;
    }
    chmod(dst, 0666);
    return true;
}

static bool sf2_copy_tree(const char *src, const char *dst, unsigned depth) {
    if (depth > 32) return false;
    if (mkdir(dst, 0777) != 0 && errno != EEXIST) return false;
    chmod(dst, 0777);
    DIR *d = opendir(src);
    if (!d) return false;
    struct dirent *ent;
    bool ok = true;
    while ((ent = readdir(d)) != NULL) {
        if (!strcmp(ent->d_name, ".") || !strcmp(ent->d_name, "..") ||
            !strcmp(ent->d_name, "_sf2_rw_probe.tmp"))
            continue;
        char sc[1024], dc[1024];
        if (snprintf(sc, sizeof sc, "%s/%s", src, ent->d_name) >= (int)sizeof sc ||
            snprintf(dc, sizeof dc, "%s/%s", dst, ent->d_name) >= (int)sizeof dc) {
            ok = false;
            break;
        }
        struct stat st;
        if (lstat(sc, &st) != 0) { ok = false; break; }
        if (S_ISDIR(st.st_mode)) {
            if (!sf2_copy_tree(sc, dc, depth + 1)) { ok = false; break; }
        } else if (S_ISREG(st.st_mode)) {
            if (!sf2_copy_file_verified(sc, dc)) { ok = false; break; }
        }
    }
    closedir(d);
    return ok;
}

static bool sf2_ensure_writable_tree(const char *parent_dir, const char *name) {
    char target[1024], staging[1024], backup[1024];
    if (snprintf(target, sizeof target, "%s/%s", parent_dir, name) >= (int)sizeof target ||
        snprintf(staging, sizeof staging, "%s/%s.migrating", parent_dir, name) >= (int)sizeof staging)
        return false;

    struct stat st;
    if (stat(target, &st) != 0) return errno == ENOENT;
    if (!S_ISDIR(st.st_mode)) return true;

    if (sf2_tree_is_writable(target, 0)) {
        sf2_chmod_tree(target, 0);
        return true;
    }

    fprintf(stderr, "[ps4-fs] %s is not writable by current uid=%u; migrating to writable copy\n",
            target, (unsigned)getuid());
    rm_rf_impl(staging);
    if (!sf2_copy_tree(target, staging, 0) || !sf2_tree_is_writable(staging, 0)) {
        fprintf(stderr, "[ps4-fs] failed to stage writable copy at %s (errno=%d %s)\n",
                staging, errno, strerror(errno));
        rm_rf_impl(staging);
        return false;
    }

    bool have_backup = false;
    for (unsigned idx = 0; idx < 100; ++idx) {
        int n = idx == 0
            ? snprintf(backup, sizeof backup, "%s/%s.uid_bak", parent_dir, name)
            : snprintf(backup, sizeof backup, "%s/%s.uid_bak.%u", parent_dir, name, idx);
        if (n < 0 || n >= (int)sizeof backup) break;
        struct stat bst;
        if (lstat(backup, &bst) != 0 && errno == ENOENT) {
            have_backup = true;
            break;
        }
    }
    if (!have_backup) {
        rm_rf_impl(staging);
        return false;
    }

    if (rename(target, backup) != 0) {
        int e = errno;
        fprintf(stderr, "[ps4-fs] rename(%s -> %s) failed: errno=%d (%s)\n",
                target, backup, e, strerror(e));
        rm_rf_impl(staging);
        return false;
    }
    if (rename(staging, target) != 0) {
        int e = errno;
        fprintf(stderr, "[ps4-fs] rename(%s -> %s) failed: errno=%d (%s); rolling back\n",
                staging, target, e, strerror(e));
        rename(backup, target);
        rm_rf_impl(staging);
        return false;
    }

    fprintf(stderr, "[ps4-fs] migrated %s cleanly (previous tree kept at %s)\n", target, backup);
    ps4_boot_tracef("sf2/fs: migrated %s (uid=%u)", target, (unsigned)getuid());
    return true;
}

static void sf2_prepare_writable_dirs(const char *data_root) {
    char save_parent[1024], cache_parent[1024];
    char fb_root[1024], fb_save0[1024], fb_stage[1024], orig_save0[1024];
    if (snprintf(save_parent, sizeof save_parent, "%s/save", data_root) >= (int)sizeof save_parent ||
        snprintf(cache_parent, sizeof cache_parent, "%s/cache", data_root) >= (int)sizeof cache_parent ||
        snprintf(fb_root, sizeof fb_root, "%s/save_rw", data_root) >= (int)sizeof fb_root ||
        snprintf(fb_save0, sizeof fb_save0, "%s/save_rw/save_0", data_root) >= (int)sizeof fb_save0 ||
        snprintf(fb_stage, sizeof fb_stage, "%s/save_rw/save_0.migrating", data_root) >= (int)sizeof fb_stage ||
        snprintf(orig_save0, sizeof orig_save0, "%s/save/save_0", data_root) >= (int)sizeof orig_save0)
        return;

    struct stat st;
    if (stat(fb_save0, &st) == 0 && S_ISDIR(st.st_mode) &&
        sf2_ensure_writable_tree(fb_root, "save_0")) {
        setenv("SF2RECOMP_SAVE_DIR", fb_root, 1);
        fprintf(stderr, "[ps4-fs] using existing fallback save root: %s\n", fb_root);
        ps4_boot_tracef("sf2/fs: fallback save root %s", fb_root);
    } else if (!sf2_ensure_writable_tree(save_parent, "save_0")) {
        /* Kernel refused in-place rename of an older UID-owned save_0 directory.
           Preserve the player's save in a fresh writable save root under data_root. */
        mkdirs(fb_root);
        rm_rf_impl(fb_stage);
        if (sf2_copy_tree(orig_save0, fb_stage, 0) &&
            sf2_tree_is_writable(fb_stage, 0) &&
            rename(fb_stage, fb_save0) == 0) {
            fprintf(stderr, "[ps4-fs] seeded fallback save dir %s\n", fb_save0);
        } else {
            rm_rf_impl(fb_stage);
        }
        if (sf2_ensure_writable_tree(fb_root, "save_0")) {
            setenv("SF2RECOMP_SAVE_DIR", fb_root, 1);
            fprintf(stderr, "[ps4-fs] using fallback save root: %s\n", fb_root);
            ps4_boot_tracef("sf2/fs: fallback save root %s", fb_root);
        }
    }
    /* Keep SPIR-V disk cache writable across UID/PAID transitions too. */
    sf2_ensure_writable_tree(cache_parent, "spirv");
}

static bool g_plat_inited = false;

extern uint64_t sf2_boot_flips(void);

/* Sample sustained stalls during startup only. */
static void *sf2_boot_monitor(void *unused) {
    (void)unused;
    ps4_watch_thread("sf2 boot monitor");
    uint64_t last = 0;
    unsigned idle = 0, samples = 0;
    for (unsigned i = 0; i < 240 && samples < 2; ++i) {
        sceKernelUsleep(500000);
        uint64_t frames = sf2_boot_flips();
        if (frames >= 600) break;
        if (frames != last) {
            last = frames;
            idle = 0;
        } else if (++idle == 16 || idle == 48) {
            char reason[96];
            snprintf(reason, sizeof reason, "sf2: stalled at frame %llu for %u s",
                     (unsigned long long)frames, idle / 2);
            ps4_boot_tracef("%s", reason);
            ps4_dump_thread_stacks(SF2_DATA_ROOT "/logs/startup-stacks.log", reason);
            ++samples;
        }
    }
    return NULL;
}

void plat_init(void) {
    if (g_plat_inited) return;
    g_plat_inited = true;

    mkdirs(SF2_DATA_ROOT "/extracted");
    mkdirs(SF2_DATA_ROOT "/save");
    mkdirs(SF2_DATA_ROOT "/logs");
    mkdirs(SF2_DATA_ROOT "/cache");
    mkdirs(SF2_DATA_ROOT "/cache/mesa");

    int log_fd = open(SF2_LOG_PATH, O_WRONLY | O_CREAT | O_TRUNC, 0666);
    if (log_fd >= 0) {
        chmod(SF2_LOG_PATH, 0666);
        if (log_fd != STDERR_FILENO) {
            if (dup2(log_fd, STDERR_FILENO) < 0) ps4_boot_tracef("sf2: log redirect failed");
            close(log_fd);
        }
    } else ps4_boot_tracef("sf2: log open failed");
    setvbuf(stderr, NULL, _IOLBF, 0);
    fprintf(stderr, "[ps4] sf2recomp native PS4 runtime starting (60fps optimized build, uid=%u euid=%u gid=%u)\n",
            (unsigned)getuid(), (unsigned)geteuid(), (unsigned)getgid());
    sf2_prepare_writable_dirs(SF2_DATA_ROOT);

    sceSysmoduleLoadModuleInternal(ORBIS_SYSMODULE_INTERNAL_USER_SERVICE);
    sceSysmoduleLoadModuleInternal(ORBIS_SYSMODULE_INTERNAL_PAD);
    sceSysmoduleLoadModuleInternal(ORBIS_SYSMODULE_INTERNAL_VIDEO_OUT);
    sceAudioOutInit();

    OrbisUserServiceInitializeParams up = { .priority = ORBIS_KERNEL_PRIO_FIFO_NORMAL };
    sceUserServiceInitialize(&up);
    scePadInit();

    /* Back guest thread stacks lazily from direct memory (2 MiB initial) so we
       never exhaust PS4's small flexible memory pool. */
    ps4_kit_set_lazy_thread_stacks(8u << 20, 2u << 20);

    /* PS4 performance & memory defaults:
       - MESA_SHADER_CACHE_DIR persists compiled RADV GCN ISA pipelines on disk.
       - SF2RECOMP_PS4_HEAP_MB=2304 matches RADV's 2560 MiB Onion GTT heap so
         VK_EXT_map_memory_placed backs HEAP_BASE zero-copy with full Unity boot
         headroom (auto-falls back cleanly to staged heap if unavailable).
       - SF2RECOMP_CHUNK_PASSES=0 cuts 5-6 vkQueueSubmit2/frame down to 1/list.
       - Keep fence waits synchronous because Orbis has no page write tracking. */
    size_t dm_total = sceKernelGetDirectMemorySize();
    ps4_boot_tracef("sf2: dmem_total=%llu MiB, heap_cap=2304 MiB",
                    (unsigned long long)(dm_total >> 20));
    setenv("SF2RECOMP_DATA_ROOT", SF2_DATA_ROOT, 0);
    setenv("MESA_SHADER_CACHE_DIR", SF2_DATA_ROOT "/cache/mesa", 0);
    setenv("SF2RECOMP_WRITE_TRACKING", "0", 0);
    setenv("SF2RECOMP_PS4_HEAP_MB", "2304", 0);
    setenv("SF2RECOMP_VK_MANAGED_HEAP", "1", 0);
    setenv("SF2RECOMP_CHUNK_PASSES", "0", 0);
    setenv("SF2RECOMP_GPU_OVERLAP", "0", 0);
    /* Avoid queueing boot work to unchecked translator/compiler threads. */
    setenv("SF2RECOMP_SYNC_SHADERS", "1", 1);
    ps4_boot_tracef("sf2: sync shaders, startup monitor v2");
    pthread_t monitor;
    if (pthread_create(&monitor, NULL, sf2_boot_monitor, NULL) == 0)
        pthread_detach(monitor);
    else ps4_boot_tracef("sf2: startup monitor unavailable");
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
