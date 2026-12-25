/*
 * The R36S host's renderer, screen and buttons. The drawing is what
 * `watersort_kit.draw` does, with the same vertices and a GLES 3.0 version of
 * the shader in `shader.vert` and `shader.frag`.
 *
 * SDL2 owns the KMS/DRM screen and the OpenGL ES context, and the game uses
 * only the firmware's own SDL2 and Mali GLES libraries, so the same binary
 * runs on ArkOS, dArkOS, ROCKNIX and the newer 5.10 firmwares as well.
 *
 * WATERSORT_SHOT=out.ppm saves the screen after two seconds and quits.
 * WATERSORT_WINDOW=1 opens a window instead of taking the whole screen.
 */
#define _DEFAULT_SOURCE
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include <SDL2/SDL.h>
#include <GLES3/gl3.h>

#include "shader_gles.h"

#define STRIDE 96u
/* The same as watersort_kit.BACKDROP_SIZE. */
#define BACKDROP 384u
#define VERTEX_BYTES (2u * 1024u * 1024u)
#define QUIT_BIT 0x80000000u
/* Long enough for a screen to finish arriving. */
#define SHOT_MS 2000u

static SDL_Window *window;
static SDL_GLContext context;
static SDL_GameController *pad;
static uint32_t held, tapped;
static int quitting;

static GLuint program, vao, vbo, atlas_tex, backdrop_tex, framebuffer;
static GLint flip_uniform, height_uniform;
static uint32_t extent_width, extent_height;
static uint64_t first_draw;
static const char *shot_path;

static void log_gl(const char *what, GLuint object, int is_program) {
    GLint length = 0;
    if (is_program) glGetProgramiv(object, GL_INFO_LOG_LENGTH, &length);
    else glGetShaderiv(object, GL_INFO_LOG_LENGTH, &length);
    char *text = calloc((size_t)(length > 1 ? length : 2), 1);
    if (!text) return;
    if (is_program) glGetProgramInfoLog(object, length, NULL, text);
    else glGetShaderInfoLog(object, length, NULL, text);
    fprintf(stderr, "watersort: %s: %s\n", what, text);
    free(text);
}

static GLuint compile_shader(GLenum type, const char *source) {
    GLuint shader = glCreateShader(type);
    glShaderSource(shader, 1, &source, NULL);
    glCompileShader(shader);
    GLint ok = 0;
    glGetShaderiv(shader, GL_COMPILE_STATUS, &ok);
    if (!ok) {
        log_gl(type == GL_VERTEX_SHADER ? "vertex shader" : "fragment shader", shader, 0);
        glDeleteShader(shader);
        return 0;
    }
    return shader;
}

static int make_program(void) {
    GLuint vertex = compile_shader(GL_VERTEX_SHADER, VERTEX_SHADER);
    if (!vertex) return 0;
    GLuint fragment = compile_shader(GL_FRAGMENT_SHADER, FRAGMENT_SHADER);
    if (!fragment) {
        glDeleteShader(vertex);
        return 0;
    }
    program = glCreateProgram();
    glAttachShader(program, vertex);
    glAttachShader(program, fragment);
    static const char *const attributes[] = {
        "a_clip", "a_world", "a_local", "a_shape", "a_params",
        "a_color", "a_color2", "a_kind", "a_dim",
    };
    for (unsigned i = 0; i < sizeof attributes / sizeof *attributes; ++i) {
        glBindAttribLocation(program, (GLuint)i, attributes[i]);
    }
    glLinkProgram(program);
    glDeleteShader(vertex);
    glDeleteShader(fragment);
    GLint ok = 0;
    glGetProgramiv(program, GL_LINK_STATUS, &ok);
    if (!ok) {
        log_gl("shader link", program, 1);
        glDeleteProgram(program);
        program = 0;
        return 0;
    }
    flip_uniform = glGetUniformLocation(program, "u_flip");
    height_uniform = glGetUniformLocation(program, "u_height");
    glUseProgram(program);
    GLint atlas_uniform = glGetUniformLocation(program, "atlas");
    if (atlas_uniform >= 0) glUniform1i(atlas_uniform, 0);
    return 1;
}

static int make_resources(void) {
    if (!make_program()) return 0;

    glGenVertexArrays(1, &vao);
    glBindVertexArray(vao);
    glGenBuffers(1, &vbo);
    glBindBuffer(GL_ARRAY_BUFFER, vbo);
    glBufferData(GL_ARRAY_BUFFER, VERTEX_BYTES, NULL, GL_STREAM_DRAW);
    static const struct {
        GLint size;
        GLsizei offset;
    } layout[] = {
        {2, 0}, {2, 8}, {2, 16}, {4, 24}, {4, 40},
        {4, 56}, {4, 72}, {1, 88}, {1, 92},
    };
    for (unsigned i = 0; i < sizeof layout / sizeof *layout; ++i) {
        glEnableVertexAttribArray((GLuint)i);
        glVertexAttribPointer((GLuint)i, layout[i].size, GL_FLOAT, GL_FALSE, STRIDE,
                              (const void *)(uintptr_t)layout[i].offset);
    }

    glGenTextures(1, &atlas_tex);
    glGenTextures(1, &backdrop_tex);
    const GLuint textures[2] = {atlas_tex, backdrop_tex};
    for (unsigned i = 0; i < 2; ++i) {
        glBindTexture(GL_TEXTURE_2D, textures[i]);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_REPEAT);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_REPEAT);
    }
    glBindTexture(GL_TEXTURE_2D, backdrop_tex);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, BACKDROP, BACKDROP, 0, GL_RGBA, GL_UNSIGNED_BYTE, NULL);
    glBindTexture(GL_TEXTURE_2D, 0);

    glGenFramebuffers(1, &framebuffer);
    glBindFramebuffer(GL_FRAMEBUFFER, framebuffer);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, backdrop_tex, 0);
    if (glCheckFramebufferStatus(GL_FRAMEBUFFER) != GL_FRAMEBUFFER_COMPLETE) {
        fprintf(stderr, "watersort: backdrop framebuffer is incomplete\n");
        return 0;
    }
    glBindFramebuffer(GL_FRAMEBUFFER, 0);

    glDisable(GL_DEPTH_TEST);
    glDisable(GL_CULL_FACE);
    glDisable(GL_SCISSOR_TEST);
    glEnable(GL_BLEND);
    glBlendFuncSeparate(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA, GL_ONE, GL_ONE_MINUS_SRC_ALPHA);
    glClearColor(0.02f, 0.04f, 0.09f, 1.0f);
    return 1;
}

/* gptokeyb2's virtual pad hides the handheld's button layout differences. */
static int virtual_pad(SDL_GameController *controller) {
    const char *name = SDL_GameControllerName(controller);
    return name && strcmp(name, "Microsoft X-Box 360 pad") == 0;
}

static void open_pad(int index) {
    SDL_GameController *next = SDL_GameControllerOpen(index);
    if (!next) return;
    if (pad) {
        /* Prefer the virtual pad when both it and the real one are visible. */
        if (virtual_pad(pad) || !virtual_pad(next)) {
            SDL_GameControllerClose(next);
            return;
        }
        SDL_GameControllerClose(pad);
    }
    pad = next;
    const char *name = SDL_GameControllerName(pad);
    fprintf(stderr, "watersort: gamepad %s\n", name ? name : "unknown");
}

static void open_first_pad(void) {
    int count = SDL_NumJoysticks();
    for (int i = 0; i < count; ++i) {
        if (SDL_IsGameController(i)) open_pad(i);
    }
}

/* Time and files for the wasm2c build of the 32-bit host. */
uint64_t wsr_now(void) {
    struct timespec now;
    clock_gettime(CLOCK_MONOTONIC, &now);
    return (uint64_t)now.tv_sec * 1000000000u + (uint64_t)now.tv_nsec;
}

static int host_path(char *path, size_t size, const uint8_t *name, size_t len) {
    if (len == 0 || len >= size || memchr(name, '/', len)) return 0;
    memcpy(path, name, len);
    path[len] = 0;
    return 1;
}

uint64_t wsr_file_size(const uint8_t *name, size_t len) {
    char path[64];
    FILE *file;
    long size;
    if (!host_path(path, sizeof path, name, len)) return 0u;
    file = fopen(path, "rb");
    if (!file) return 0u;
    if (fseek(file, 0, SEEK_END) != 0) {
        fclose(file);
        return 0u;
    }
    size = ftell(file);
    fclose(file);
    return size > 0 ? (uint64_t)size : 0u;
}

uint64_t wsr_read(const uint8_t *name, size_t len, uint8_t *out, size_t out_len) {
    char path[64];
    FILE *file;
    size_t got;
    if (!host_path(path, sizeof path, name, len)) return 0u;
    file = fopen(path, "rb");
    if (!file) return 0u;
    got = fread(out, 1, out_len, file);
    fclose(file);
    return (uint64_t)got;
}

/* Replaces the file in one step, so that a crash leaves the old one. */
uint32_t wsr_write(const uint8_t *name, size_t len, const uint8_t *data, size_t data_len) {
    char path[64], next[72];
    FILE *file;
    int whole;
    if (!host_path(path, sizeof path, name, len)) return 0u;
    snprintf(next, sizeof next, "%s.tmp", path);
    file = fopen(next, "wb");
    if (!file) return 0u;
    whole = fwrite(data, 1, data_len, file) == data_len;
    if (fclose(file) != 0 || !whole) return 0u;
    return rename(next, path) == 0 ? 1u : 0u;
}

void wsr_log(const uint8_t *text, size_t len) {
    fprintf(stderr, "%.*s\n", (int)len, (const char *)text);
}

uint32_t wsr_open(void) {
    shot_path = getenv("WATERSORT_SHOT");
    SDL_SetHint(SDL_HINT_JOYSTICK_ALLOW_BACKGROUND_EVENTS, "1");
    if (SDL_Init(SDL_INIT_VIDEO | SDL_INIT_GAMECONTROLLER) != 0) {
        fprintf(stderr, "watersort: SDL: %s\n", SDL_GetError());
        return 0;
    }
    SDL_GameControllerEventState(SDL_ENABLE);
    open_first_pad();

    SDL_GL_SetAttribute(SDL_GL_CONTEXT_PROFILE_MASK, SDL_GL_CONTEXT_PROFILE_ES);
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_MAJOR_VERSION, 3);
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_MINOR_VERSION, 0);
    SDL_GL_SetAttribute(SDL_GL_RED_SIZE, 8);
    SDL_GL_SetAttribute(SDL_GL_GREEN_SIZE, 8);
    SDL_GL_SetAttribute(SDL_GL_BLUE_SIZE, 8);
    SDL_GL_SetAttribute(SDL_GL_ALPHA_SIZE, 8);
    SDL_GL_SetAttribute(SDL_GL_DOUBLEBUFFER, 1);

    int windowed = getenv("WATERSORT_WINDOW") != NULL;
    Uint32 flags = SDL_WINDOW_OPENGL | (windowed ? 0 : SDL_WINDOW_FULLSCREEN_DESKTOP);
    window = SDL_CreateWindow("Water Sort", SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED,
                              640, 480, flags);
    if (!window && !windowed) {
        window = SDL_CreateWindow("Water Sort", SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED,
                                  640, 480, SDL_WINDOW_OPENGL | SDL_WINDOW_FULLSCREEN);
    }
    if (!window) {
        fprintf(stderr, "watersort: no window: %s\n", SDL_GetError());
        return 0;
    }
    context = SDL_GL_CreateContext(window);
    if (!context) {
        fprintf(stderr, "watersort: no GLES context: %s\n", SDL_GetError());
        return 0;
    }
    SDL_GL_MakeCurrent(window, context);
    SDL_GL_SetSwapInterval(1);
    SDL_ShowCursor(SDL_DISABLE);

    int w = 0, h = 0;
    SDL_GL_GetDrawableSize(window, &w, &h);
    if (w <= 0 || h <= 0) {
        fprintf(stderr, "watersort: no screen size\n");
        return 0;
    }
    extent_width = (uint32_t)w;
    extent_height = (uint32_t)h;
    fprintf(stderr, "watersort: %s on %s, screen %ux%u\n",
            (const char *)glGetString(GL_VERSION), (const char *)glGetString(GL_RENDERER),
            extent_width, extent_height);
    if (!make_resources()) return 0;
    glViewport(0, 0, w, h);
    return 1;
}

uint32_t wsr_width(void) { return extent_width; }
uint32_t wsr_height(void) { return extent_height; }

/* Uploads the font atlas, RGBA8, once. */
uint32_t wsr_atlas(const uint8_t *pixels, size_t bytes, uint32_t width, uint32_t height) {
    if (bytes != (size_t)width * height * 4u) return 0;
    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, atlas_tex);
    glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, (GLsizei)width, (GLsizei)height, 0,
                 GL_RGBA, GL_UNSIGNED_BYTE, pixels);
    return 1;
}

static int shot_due(void) {
    return shot_path && !quitting && SDL_GetTicks() - (uint32_t)first_draw >= SHOT_MS;
}

static void write_shot(void) {
    uint32_t w = extent_width, h = extent_height;
    uint8_t *pixels = malloc((size_t)w * h * 4u);
    if (!pixels) return;
    glPixelStorei(GL_PACK_ALIGNMENT, 1);
    glReadPixels(0, 0, (GLsizei)w, (GLsizei)h, GL_RGBA, GL_UNSIGNED_BYTE, pixels);
    FILE *file = fopen(shot_path, "wb");
    if (!file) {
        fprintf(stderr, "watersort: cannot write %s\n", shot_path);
        free(pixels);
        return;
    }
    fprintf(file, "P6\n%u %u\n255\n", w, h);
    for (uint32_t y = h; y-- > 0;) {
        const uint8_t *row = pixels + (size_t)y * w * 4u;
        for (uint32_t x = 0; x < w; ++x) {
            uint8_t rgb[3] = {row[x * 4], row[x * 4 + 1], row[x * 4 + 2]};
            fwrite(rgb, 1, 3, file);
        }
    }
    fclose(file);
    free(pixels);
}

/* Draws what `watersort_kit.encode` wrote: the backdrop into a small texture
 * first, then that stretched over the screen with the UI on top. */
uint32_t wsr_draw(const uint8_t *data, size_t bytes, uint32_t count) {
    if (count < 12 || bytes > VERTEX_BYTES || bytes < (size_t)count * STRIDE) {
        fprintf(stderr, "watersort: cannot draw %u vertices\n", count);
        return 0;
    }
    if (!first_draw) first_draw = SDL_GetTicks();

    glBindVertexArray(vao);
    glBindBuffer(GL_ARRAY_BUFFER, vbo);
    glBufferData(GL_ARRAY_BUFFER, (GLsizeiptr)bytes, data, GL_STREAM_DRAW);
    glUseProgram(program);
    glActiveTexture(GL_TEXTURE0);

    /* Paint the backdrop at 384x384. Flipping the backdrop pass puts v=0 at
     * the world's top edge, which is what the copy quad's UVs expect. */
    glBindFramebuffer(GL_FRAMEBUFFER, framebuffer);
    glViewport(0, 0, BACKDROP, BACKDROP);
    glBindTexture(GL_TEXTURE_2D, atlas_tex);
    glUniform1f(flip_uniform, 1.0f);
    glUniform1f(height_uniform, (float)BACKDROP);
    glDrawArrays(GL_TRIANGLES, 0, 6);

    /* Stretch the backdrop over the screen, then draw the primitives. */
    glBindFramebuffer(GL_FRAMEBUFFER, 0);
    glViewport(0, 0, (GLsizei)extent_width, (GLsizei)extent_height);
    glClear(GL_COLOR_BUFFER_BIT);
    glUniform1f(flip_uniform, 0.0f);
    glUniform1f(height_uniform, (float)extent_height);
    glBindTexture(GL_TEXTURE_2D, backdrop_tex);
    glDrawArrays(GL_TRIANGLES, 6, 6);
    glBindTexture(GL_TEXTURE_2D, atlas_tex);
    if (count > 12) glDrawArrays(GL_TRIANGLES, 12, (GLsizei)(count - 12));

    if (shot_due()) {
        glFinish();
        write_shot();
        quitting = 1;
    }
    SDL_GL_SwapWindow(window);
    return 1;
}

/* By position, so the log shows which way round a handheld's labels are. */
static void log_button(uint8_t button) {
    static const char *const names[] = {"south",  "east",     "west",      "north",         "select",
                                        "guide",  "start",    "left stick", "right stick",  "left shoulder",
                                        "right shoulder", "up", "down", "left", "right"};
    if (button < sizeof names / sizeof *names) fprintf(stderr, "watersort: button %s\n", names[button]);
}

/*
 * Returns a bit for each SDL_GameControllerButton that is down or was tapped
 * since the last call, with the top bit set when the game should close. Writes
 * the left stick to `axes`.
 */
uint32_t wsr_poll(float *axes, size_t len) {
    SDL_Event event;
    while (SDL_PollEvent(&event)) {
        switch (event.type) {
        case SDL_QUIT:
            quitting = 1;
            break;
        case SDL_CONTROLLERDEVICEADDED:
            open_pad(event.cdevice.which);
            break;
        case SDL_CONTROLLERDEVICEREMOVED:
            if (pad && SDL_JoystickInstanceID(SDL_GameControllerGetJoystick(pad)) == event.cdevice.which) {
                SDL_GameControllerClose(pad);
                pad = NULL;
                held = tapped = 0;
            }
            break;
        case SDL_CONTROLLERBUTTONDOWN:
            if (event.cbutton.button < 31) {
                held |= 1u << event.cbutton.button;
                tapped |= 1u << event.cbutton.button;
                log_button((uint8_t)event.cbutton.button);
            }
            break;
        case SDL_CONTROLLERBUTTONUP:
            if (event.cbutton.button < 31) held &= ~(1u << event.cbutton.button);
            break;
        default:
            break;
        }
    }
    if (len >= 2) {
        axes[0] = pad ? SDL_GameControllerGetAxis(pad, SDL_CONTROLLER_AXIS_LEFTX) / 32767.0f : 0.0f;
        axes[1] = pad ? SDL_GameControllerGetAxis(pad, SDL_CONTROLLER_AXIS_LEFTY) / 32767.0f : 0.0f;
    }
    uint32_t buttons = held | tapped;
    tapped = 0;
    return buttons | (quitting ? QUIT_BIT : 0u);
}

void wsr_close(void) {
    if (program) glDeleteProgram(program);
    if (vao) glDeleteVertexArrays(1, &vao);
    if (vbo) glDeleteBuffers(1, &vbo);
    if (atlas_tex) glDeleteTextures(1, &atlas_tex);
    if (backdrop_tex) glDeleteTextures(1, &backdrop_tex);
    if (framebuffer) glDeleteFramebuffers(1, &framebuffer);
    if (context) SDL_GL_DeleteContext(context);
    if (pad) SDL_GameControllerClose(pad);
    if (window) SDL_DestroyWindow(window);
    SDL_Quit();
}
