// main.c - Simple platformer baraye Redmi A2+
// NativeActivity + OpenGL ES 2.0 + ToneGenerator via JNI
#include <android_native_app_glue.h>
#include <android/log.h>
#include <android/input.h>
#include <EGL/egl.h>
#include <GLES2/gl2.h>
#include <jni.h>
#include <math.h>
#include <string.h>
#include <time.h>

#define TAG "MarioC"
#define LOGI(...) __android_log_print(ANDROID_LOG_INFO, TAG, __VA_ARGS__)
#define LOGE(...) __android_log_print(ANDROID_LOG_ERROR, TAG, __VA_ARGS__)

#define PW 0.6f
#define PH 0.8f
#define GRAVITY -25.0f
#define JUMP_V 11.0f
#define MOVE_SPEED 7.0f
#define VIEW_W 16.0f
#define VIEW_H 9.0f

typedef struct { float x, y, w, h; } Rect;
static Rect platforms[16];
static int platform_count;

typedef struct { float x, y; int taken; } Coin;
static Coin coins[32];
static int coin_count;

static float px, py, pvx, pvy;
static int on_ground, facing;
static float ex, ey, evx;
static int enemy_alive;
static float cam_x;
static int score, state;
static int jump_was_pressed;

static int touch_left, touch_right, touch_jump;
static int screen_w, screen_h;

static EGLDisplay eg_display = EGL_NO_DISPLAY;
static EGLSurface eg_surface = EGL_NO_SURFACE;
static EGLContext eg_context = EGL_NO_CONTEXT;
static EGLConfig eg_config;

static GLuint program;
static GLint u_mvp, u_color, a_pos;
static const float mvp_mat[16] = {
    2.0f/VIEW_W, 0, 0, 0,
    0, 2.0f/VIEW_H, 0, 0,
    0, 0, -1, 0,
    -1, -1, 0, 1
};

static JavaVM* g_vm = NULL;
static jobject g_tg = NULL;
static jmethodID g_start_tone = NULL;

// ============ Sound ============
static void init_sound(struct android_app* app) {
    g_vm = app->activity->vm;
    JNIEnv* env;
    (*g_vm)->AttachCurrentThread(g_vm, &env, NULL);
    jclass cls = (*env)->FindClass(env, "android/media/ToneGenerator");
    if (!cls) { LOGE("no ToneGenerator"); (*g_vm)->DetachCurrentThread(g_vm); return; }
    jmethodID ctor = (*env)->GetMethodID(env, cls, "<init>", "(II)V");
    if (!ctor) { (*g_vm)->DetachCurrentThread(g_vm); return; }
    jobject tg = (*env)->NewObject(env, cls, ctor, 3, 80);
    if (tg) {
        g_tg = (*env)->NewGlobalRef(env, tg);
        g_start_tone = (*env)->GetMethodID(env, cls, "startTone", "(II)Z");
    }
    (*g_vm)->DetachCurrentThread(g_vm);
}

static void play_tone(int tone, int ms) {
    if (!g_tg || !g_vm || !g_start_tone) return;
    JNIEnv* env;
    (*g_vm)->AttachCurrentThread(g_vm, &env, NULL);
    (*env)->CallBooleanMethod(env, g_tg, g_start_tone, tone, ms);
    (*g_vm)->DetachCurrentThread(g_vm);
}

// ============ Level ============
static void add_platform(float x, float y, float w, float h) {
    if (platform_count < 16) platforms[platform_count++] = (Rect){x, y, w, h};
}
static void add_coin(float x, float y) {
    if (coin_count < 32) coins[coin_count++] = (Coin){x, y, 0};
}

static void init_level(void) {
    platform_count = 0; coin_count = 0;
    add_platform(0, 0, 40, 1);
    add_platform(5, 2.5f, 2, 0.3f);
    add_platform(9, 4.0f, 2, 0.3f);
    add_platform(14, 2.5f, 3, 0.3f);
    add_platform(20, 3.5f, 3, 0.3f);
    add_platform(26, 2.5f, 2, 0.3f);
    add_platform(30, 4.0f, 3, 0.3f);
    add_platform(35, 2.0f, 4, 0.3f);
    for (int i = 0; i < 5; i++) add_coin(6.0f + i*0.5f, 3.2f);
    for (int i = 0; i < 3; i++) add_coin(10.0f + i*0.5f, 4.7f);
    for (int i = 0; i < 4; i++) add_coin(15.0f + i*0.5f, 3.2f);
    for (int i = 0; i < 4; i++) add_coin(21.0f + i*0.5f, 4.2f);
    for (int i = 0; i < 3; i++) add_coin(31.0f + i*0.5f, 4.7f);
    px = 1.0f; py = 1.5f; pvx = 0; pvy = 0;
    on_ground = 0; facing = 1; jump_was_pressed = 0;
    ex = 15.0f; ey = 1.0f; evx = -1.5f; enemy_alive = 1;
    cam_x = 0; score = 0; state = 0;
}

static int aabb(float ax, float ay, float aw, float ah,
                float bx, float by, float bw, float bh) {
    return ax < bx+bw && ax+aw > bx && ay < by+bh && ay+ah > by;
}

// ============ Update ============
static void update(float dt) {
    if (state != 0) return;

    pvx = 0;
    if (touch_left) { pvx = -MOVE_SPEED; facing = -1; }
    if (touch_right) { pvx = MOVE_SPEED; facing = 1; }

    // jump: need release before next jump
    if (touch_jump) {
        if (on_ground && !jump_was_pressed) {
            pvy = JUMP_V; on_ground = 0;
            play_tone(24, 50);
        }
        jump_was_pressed = 1;
    } else {
        jump_was_pressed = 0;
    }

    px += pvx * dt;
    for (int i = 0; i < platform_count; i++) {
        Rect p = platforms[i];
        if (aabb(px, py, PW, PH, p.x, p.y, p.w, p.h)) {
            if (pvx > 0) px = p.x - PW;
            else if (pvx < 0) px = p.x + p.w;
            pvx = 0;
        }
    }

    pvy += GRAVITY * dt;
    py += pvy * dt;
    on_ground = 0;
    for (int i = 0; i < platform_count; i++) {
        Rect p = platforms[i];
        if (aabb(px, py, PW, PH, p.x, p.y, p.w, p.h)) {
            if (pvy <= 0) { py = p.y + p.h; pvy = 0; on_ground = 1; }
            else { py = p.y - PH; pvy = 0; }
        }
    }

    ex += evx * dt;
    if (ex < 12.0f || ex > 18.0f) evx = -evx;

    if (enemy_alive && aabb(px, py, PW, PH, ex, ey, 0.5f, 0.5f)) {
        if (pvy < 0 && py > ey + 0.3f) {
            enemy_alive = 0; pvy = JUMP_V * 0.7f;
            score += 100; play_tone(25, 100);
        } else {
            state = 1; play_tone(68, 300);
        }
    }

    for (int i = 0; i < coin_count; i++) {
        if (!coins[i].taken &&
            aabb(px, py, PW, PH, coins[i].x, coins[i].y, 0.3f, 0.3f)) {
            coins[i].taken = 1; score += 10;
            play_tone(10, 60);
        }
    }

    if (px > 37.5f) { state = 2; play_tone(10, 500); }
    if (py < -2.0f) { state = 1; play_tone(68, 300); }

    float target = px - VIEW_W * 0.4f;
    if (target < 0) target = 0;
    if (target > 40.0f - VIEW_W) target = 40.0f - VIEW_W;
    cam_x = target;
}

// ============ GL ============
static GLuint compile_shader(GLenum type, const char* src) {
    GLuint s = glCreateShader(type);
    glShaderSource(s, 1, &src, NULL);
    glCompileShader(s);
    GLint ok; glGetShaderiv(s, GL_COMPILE_STATUS, &ok);
    if (!ok) {
        char log[256]; glGetShaderInfoLog(s, 256, NULL, log);
        LOGE("shader: %s", log);
    }
    return s;
}

static void init_gl(void) {
    const char* vs =
        "attribute vec2 a_pos;\n"
        "uniform mat4 u_mvp;\n"
        "void main() { gl_Position = u_mvp * vec4(a_pos,0.0,1.0); }\n";
    const char* fs =
        "precision mediump float;\n"
        "uniform vec4 u_color;\n"
        "void main() { gl_FragColor = u_color; }\n";
    GLuint v = compile_shader(GL_VERTEX_SHADER, vs);
    GLuint f = compile_shader(GL_FRAGMENT_SHADER, fs);
    program = glCreateProgram();
    glAttachShader(program, v);
    glAttachShader(program, f);
    glLinkProgram(program);
    glUseProgram(program);
    a_pos = glGetAttribLocation(program, "a_pos");
    u_mvp = glGetUniformLocation(program, "u_mvp");
    u_color = glGetUniformLocation(program, "u_color");
    glUniformMatrix4fv(u_mvp, 1, GL_FALSE, mvp_mat);
}

static void draw_rect(float x, float y, float w, float h,
                      float r, float g, float b, float a) {
    float v[8] = { x, y, x+w, y, x, y+h, x+w, y+h };
    glVertexAttribPointer(a_pos, 2, GL_FLOAT, GL_FALSE, 0, v);
    glEnableVertexAttribArray(a_pos);
    glUniform4f(u_color, r, g, b, a);
    glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
}

static void render(void) {
    glViewport(0, 0, screen_w, screen_h);
    glClearColor(0.5f, 0.75f, 1.0f, 1.0f);
    glClear(GL_COLOR_BUFFER_BIT);
    glEnable(GL_BLEND);
    glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);

    for (int i = 0; i < platform_count; i++) {
        Rect p = platforms[i];
        if (p.x + p.w < cam_x || p.x > cam_x + VIEW_W) continue;
        draw_rect(p.x - cam_x, p.y, p.w, p.h, 0.55f, 0.35f, 0.15f, 1.0f);
    }

    for (int i = 0; i < coin_count; i++) {
        if (coins[i].taken) continue;
        if (coins[i].x < cam_x || coins[i].x > cam_x + VIEW_W) continue;
        draw_rect(coins[i].x - cam_x, coins[i].y, 0.3f, 0.3f, 1.0f, 0.9f, 0.0f, 1.0f);
    }

    if (enemy_alive) {
        draw_rect(ex - cam_x, ey, 0.5f, 0.5f, 0.2f, 0.75f, 0.2f, 1.0f);
        draw_rect(ex - cam_x + 0.05f, ey + 0.2f, 0.1f, 0.1f, 0, 0, 0, 1);
        draw_rect(ex - cam_x + 0.35f, ey + 0.2f, 0.1f, 0.1f, 0, 0, 0, 1);
    }

    // player: red top, blue bottom, white eye
    draw_rect(px - cam_x, py + PH*0.3f, PW, PH*0.7f, 0.95f, 0.15f, 0.15f, 1.0f);
    draw_rect(px - cam_x, py, PW, PH*0.3f, 0.1f, 0.2f, 0.7f, 1.0f);
    draw_rect(px - cam_x + (facing > 0 ? 0.3f : 0.1f),
              py + PH*0.65f, 0.2f, 0.15f, 1, 1, 1, 1);

    // goal
    draw_rect(38.5f - cam_x, 1.0f, 0.1f, 3.0f, 0.6f, 0.6f, 0.6f, 1.0f);
    draw_rect(38.5f - cam_x, 3.5f, 1.0f, 0.5f, 1.0f, 0.5f, 0.0f, 1.0f);

    // overlays
    if (state == 1) {
        draw_rect(0, 0, VIEW_W, VIEW_H, 1, 0, 0, 0.35f);
        draw_rect(5, 4, 6, 1, 0, 0, 0, 0.6f);
    } else if (state == 2) {
        draw_rect(0, 0, VIEW_W, VIEW_H, 0, 1, 0, 0.35f);
        draw_rect(5, 4, 6, 1, 0, 0.5f, 0, 0.6f);
    }

    eglSwapBuffers(eg_display, eg_surface);
}

// ============ EGL ============
static int init_egl(struct android_app* app) {
    if (!app->window) return -1;

    if (eg_display == EGL_NO_DISPLAY) {
        eg_display = eglGetDisplay(EGL_DEFAULT_DISPLAY);
        if (!eglInitialize(eg_display, NULL, NULL)) return -1;
    }

    if (eg_context == EGL_NO_CONTEXT) {
        const EGLint attribs[] = {
            EGL_RENDERABLE_TYPE, EGL_OPENGL_ES2_BIT,
            EGL_SURFACE_TYPE, EGL_WINDOW_BIT,
            EGL_RED_SIZE, 8, EGL_GREEN_SIZE, 8, EGL_BLUE_SIZE, 8,
            EGL_NONE
        };
        EGLint ncfg;
        eglChooseConfig(eg_display, attribs, &eg_config, 1, &ncfg);
        EGLint ctx_a[] = { EGL_CONTEXT_CLIENT_VERSION, 2, EGL_NONE };
        eg_context = eglCreateContext(eg_display, eg_config, EGL_NO_CONTEXT, ctx_a);
    }

    if (eg_surface == EGL_NO_SURFACE) {
        eg_surface = eglCreateWindowSurface(eg_display, eg_config, app->window, NULL);
    }

    eglMakeCurrent(eg_display, eg_surface, eg_surface, eg_context);
    eglQuerySurface(eg_display, eg_surface, EGL_WIDTH, &screen_w);
    eglQuerySurface(eg_display, eg_surface, EGL_HEIGHT, &screen_h);
    if (screen_w <= 0) screen_w = 1920;
    if (screen_h <= 0) screen_h = 1080;

    if (program == 0) init_gl();
    else glUseProgram(program);

    return 0;
}

static void term_egl(void) {
    if (eg_surface != EGL_NO_SURFACE) {
        eglDestroySurface(eg_display, eg_surface);
        eg_surface = EGL_NO_SURFACE;
    }
}

// ============ Input ============
static int32_t handle_input(struct android_app* app, AInputEvent* event) {
    if (AInputEvent_getType(event) != AINPUT_EVENT_TYPE_MOTION) return 0;

    int32_t action = AMotionEvent_getAction(event);
    int32_t atype = action & AMOTION_EVENT_ACTION_MASK;
    int32_t ptr_idx = (action >> AMOTION_EVENT_ACTION_POINTER_INDEX_SHIFT) & 0xFF;

    int is_up = (atype == AMOTION_EVENT_ACTION_UP ||
                 atype == AMOTION_EVENT_ACTION_POINTER_UP);

    touch_left = touch_right = touch_jump = 0;
    if (atype == AMOTION_EVENT_ACTION_CANCEL) return 1;

    int count = AMotionEvent_getPointerCount(event);
    for (int i = 0; i < count; i++) {
        if (is_up && i == ptr_idx) continue;
        float x = AMotionEvent_getX(event, i);
        float y = AMotionEvent_getY(event, i);
        float xp = x / screen_w;
        float yp = y / screen_h;
        if (yp > 0.55f) {
            if (xp < 0.33f) touch_left = 1;
            else if (xp > 0.67f) touch_right = 1;
            else touch_jump = 1;
        } else {
            touch_jump = 1;
        }
    }

    if (state != 0 && (touch_left || touch_right || touch_jump)) {
        init_level();
    }
    return 1;
}

// ============ App loop ============
static void handle_cmd(struct android_app* app, int32_t cmd) {
    switch (cmd) {
        case APP_CMD_INIT_WINDOW: init_egl(app); break;
        case APP_CMD_TERM_WINDOW: term_egl(); break;
        default: break;
    }
}

void android_main(struct android_app* app) {
    app->onAppCmd = handle_cmd;
    app->onInputEvent = handle_input;
    init_level();
    init_sound(app);

    struct timespec ts_prev, ts_now;
    clock_gettime(CLOCK_MONOTONIC, &ts_prev);

    while (1) {
        int events;
        struct android_poll_source* source;
        while (ALooper_pollAll(0, NULL, &events, (void**)&source) >= 0) {
            if (source) source->process(app, source);
            if (app->destroyRequested) return;
        }

        clock_gettime(CLOCK_MONOTONIC, &ts_now);
        float dt = (ts_now.tv_sec - ts_prev.tv_sec) +
                   (ts_now.tv_nsec - ts_prev.tv_nsec) / 1e9f;
        ts_prev = ts_now;
        if (dt > 0.05f) dt = 0.05f;

        update(dt);
        if (eg_surface != EGL_NO_SURFACE) render();
    }
}
