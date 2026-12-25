/*
 * The 32-bit ARM launcher: runs the game, which is WebAssembly turned into C
 * by wasm2c, and calls the SDL2/GLES host in `games/watersort_r36s/csrc`.
 */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>

#include "ban_protos.h"
#include "game.h"
#include "wasm-rt-exceptions.h"
#include "wasm-rt-impl.h"
#include "wsr_protos.h"

struct w2c_env {
    w2c_game module;
};

static struct w2c_env game;
static int32_t trap_code;

/* A buffer in the module's memory. It may move when the module allocates, so
 * no shim may keep the pointer after returning. */
static void *guest(struct w2c_env *env, uint32_t offset, uint64_t size) {
    wasm_rt_memory_t *memory = w2c_game_memory(&env->module);
    if ((uint64_t)offset + size > memory->size) wasm_rt_trap(WASM_RT_TRAP_OOB);
    return memory->data + offset;
}

#include "imports.inc"

int main(void) {
    wasm_rt_init();
    wasm2c_game_instantiate(&game.module, &game);
    trap_code = (int32_t)wasm_rt_impl_try();
    if (trap_code != 0) {
        fprintf(stderr, "watersort: trap %d: %s\n", trap_code,
                wasm_rt_strerror((wasm_rt_trap_t)trap_code));
        return 1;
    }
    w2c_game_0x5F_wasm_call_ctors(&game.module);
    return (int)w2c_game_wsr_game_run(&game.module);
}
