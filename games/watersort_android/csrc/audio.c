/*
 * The engine's mixer, built without its desktop outputs, played through AAudio.
 */
#ifdef __ANDROID__
/* Everything the mixer includes, before hiding __linux__ from it. */
#include <math.h>
#include <pthread.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <aaudio/AAudio.h>

#undef __linux__
#include "../../../engine/pkg/audio_native/csrc/audio_native_shim.c"
#include "wsa.h"
#ifdef WSA_TV
#include "ban_protos.h"
#endif

#define WSA_RATE 48000

static AAudioStream *wsa_stream;
static uint64_t wsa_mixer;
static volatile int wsa_lost;

static aaudio_data_callback_result_t wsa_fill(AAudioStream *stream, void *user, void *data, int32_t frames) {
    (void)stream;
    (void)user;
    float *out = data;
    size_t samples = (size_t)frames * 2u;
    memset(out, 0, samples * sizeof(float));
    ban_mix_block(wsa_mixer, WSA_RATE, out, samples);
    for (size_t i = 0; i < samples; ++i) {
        if (out[i] > 1.0f) out[i] = 1.0f;
        if (out[i] < -1.0f) out[i] = -1.0f;
    }
    return AAUDIO_CALLBACK_RESULT_CONTINUE;
}

/* The output device went away, for example when headphones were unplugged. */
static void wsa_failed(AAudioStream *stream, void *user, aaudio_result_t error) {
    (void)stream;
    (void)user;
    (void)error;
    wsa_lost = 1;
}

void wsa_audio_pause(void) {
    if (!wsa_stream) return;
    AAudioStream_requestStop(wsa_stream);
    AAudioStream_close(wsa_stream);
    wsa_stream = NULL;
}

/* Cheap to call every frame: opens the stream only when there is none. */
void wsa_audio_play(uint64_t mixer) {
    if (wsa_lost) {
        wsa_lost = 0;
        wsa_audio_pause();
    }
    if (wsa_stream || !mixer) return;
    wsa_mixer = mixer;

    AAudioStreamBuilder *builder = NULL;
    if (AAudio_createStreamBuilder(&builder) != AAUDIO_OK) return;
    AAudioStreamBuilder_setFormat(builder, AAUDIO_FORMAT_PCM_FLOAT);
    AAudioStreamBuilder_setChannelCount(builder, 2);
    AAudioStreamBuilder_setSampleRate(builder, WSA_RATE);
    AAudioStreamBuilder_setPerformanceMode(builder, AAUDIO_PERFORMANCE_MODE_LOW_LATENCY);
    AAudioStreamBuilder_setUsage(builder, AAUDIO_USAGE_GAME);
    AAudioStreamBuilder_setDataCallback(builder, wsa_fill, NULL);
    AAudioStreamBuilder_setErrorCallback(builder, wsa_failed, NULL);
    if (AAudioStreamBuilder_openStream(builder, &wsa_stream) != AAUDIO_OK) wsa_stream = NULL;
    AAudioStreamBuilder_delete(builder);
    if (wsa_stream) AAudioStream_requestStart(wsa_stream);
}
#endif
