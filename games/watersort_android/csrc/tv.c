/*
 * The 32-bit TV build: runs the game, which is WebAssembly turned into C by
 * wasm2c, and supplies what the Blood runtime supplies in the native build.
 */
#include <jni.h>
#include <stdint.h>
#include <stdlib.h>
#include <android/log.h>

#include "bgn_protos.h"
#include "ban_protos.h"
#include "tv.h"
#include "wasm-rt-exceptions.h"
#include "wasm-rt-impl.h"
#include "wsa_protos.h"

struct w2c_env {
    w2c_tv module;
};

static struct w2c_env game;
static int32_t trap_code;

/* A buffer in the module's memory. It may move when the module allocates, so
 * no shim may keep the pointer after returning. */
static void *guest(struct w2c_env *env, uint32_t offset, uint64_t size) {
    wasm_rt_memory_t *memory = w2c_tv_memory(&env->module);
    if ((uint64_t)offset + size > memory->size) wasm_rt_trap(WASM_RT_TRAP_OOB);
    return memory->data + offset;
}

#include "imports.inc"

int32_t blood_thread_enter(void) { return 0; }
void blood_thread_leave(void) {}
int32_t blood_last_trap_code(void) { return trap_code; }
const char *blood_last_trap_msg(void) { return wasm_rt_strerror((wasm_rt_trap_t)trap_code); }

int32_t wsa_game_run(void) {
    wasm_rt_init();
    wasm2c_tv_instantiate(&game.module, &game);
    trap_code = (int32_t)wasm_rt_impl_try();
    if (trap_code != 0) return 1;
    w2c_tv_0x5F_wasm_call_ctors(&game.module);
    return (int32_t)w2c_tv_wsa_game_run(&game.module);
}

int32_t wsa_register(uint64_t vm);

JNIEXPORT jint JNI_OnLoad(JavaVM *vm, void *reserved) {
    (void)reserved;
    return wsa_register((uint64_t)(uintptr_t)vm);
}
