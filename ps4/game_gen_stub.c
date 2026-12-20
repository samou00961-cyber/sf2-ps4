/*
 * Placeholder game module table used ONLY when SF2_NO_GAME_GEN=1.
 * Allows compiling, linking, and packaging the entire PS4 runtime + Vulkan RADV
 * + SDL3 + glslang stack before supplying a Shadow Fight 2 Switch dump.
 */
#include <stdint.h>
#include "rt.h"

const uint64_t main_fn_count = 0;
const uint64_t main_fn_addrs[1] = {0};
const GuestFn  main_fn_ptrs[1]  = {0};
const uint8_t  main_nso_build_id[32] = {0};

const uint64_t sdk_fn_count = 0;
const uint64_t sdk_fn_addrs[1] = {0};
const GuestFn  sdk_fn_ptrs[1]  = {0};
const uint8_t  sdk_nso_build_id[32] = {0};

/* Exception-handler table lookups (provided by generated game code in --full mode) */
bool main_eh_lookup(uint64_t site, uint64_t type, uint64_t *pad, uint64_t *selector) {
    (void)site; (void)type; (void)pad; (void)selector;
    return false;
}
bool sdk_eh_lookup(uint64_t site, uint64_t type, uint64_t *pad, uint64_t *selector) {
    (void)site; (void)type; (void)pad; (void)selector;
    return false;
}

/* Horizon SDK wait helpers referenced directly by runtime/hle/os_event.c */
void f_70044c1da0(Cpu *c) { (void)c; }
void f_70044c1db0(Cpu *c) { (void)c; }
void f_70044c1dc0(Cpu *c) { (void)c; }
void f_70044c1dd0(Cpu *c) { (void)c; }
