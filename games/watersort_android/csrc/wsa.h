/* Shared by the Android halves of the Water Sort host. */
#ifndef WSA_H
#define WSA_H

#include <stddef.h>
#include <stdint.h>
#include <android/native_window.h>

/* gpu.c */
uint32_t wsa_gpu_attach(uint64_t dev, ANativeWindow *window, uint32_t width, uint32_t height);
void wsa_gpu_detach(uint64_t dev);

/* audio.c */
void wsa_audio_play(uint64_t mixer);
void wsa_audio_pause(void);

#endif
