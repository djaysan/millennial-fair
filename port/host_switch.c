/*
 * host_switch.c: what nativeshvc asks of a system (host.h), on the Nintendo Switch: the screen in the hand and docked,
 * the controllers, touch, sound, threads and files. The shaders are inside the .nro (romfs:/); the saves, log.txt and the
 * game's data, which the first launch makes (setup_switch.c), are in the game's folder on the card.
 */
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <switch.h>

#include "app.h"
#include "host.h"

#define FOLDER "sdmc:/switch/" APP_ID
#define SAVES FOLDER "/save"

void rr_gl_leave(void);                 /* rr_gl.c */
extern volatile int rr_gl_rate;         /* the same: whether the pictures a second are shown */
bool setup_first(void);                 /* setup_switch.c */
bool update_offer(const char *program); /* update_switch.c, as the next three */
void update_check(void);
void update_check_end(void);
void page_close(void);

/* ---- time ---- */
uint64_t host_ticks_ns(void) { return armTicksToNs(armGetSystemTick()); }
void host_sleep_ms(uint32_t ms) { svcSleepThread((s64)ms * 1000000); }
void host_thread_interactive(void) {}

/* ---- threads ----
 * A program has three cores, and a thread stays on the one it is given. The game and the drawing have one each; the
 * window's events, the sound, the saves and the jobs share the first, the sound before the others. */
struct host_thread { Thread t; void (*fn)(void *); void *arg; int draws; };
struct host_mutex { Mutex m; };
struct host_cond { CondVar c; };

static void *made(size_t size)
{
    void *p = calloc(1, size);
    if (!p)
        exit(70);
    return p;
}

uint32_t host_cores(void) { return 3; }

static void thread_main(void *arg)
{
    host_thread *t = arg;
    t->fn(t->arg);
    if (t->draws)
        rr_gl_leave();
}

host_thread *host_thread_start(void (*fn)(void *), void *arg, const char *name)
{
    host_thread *t = made(sizeof *t);
    int core = 0, priority = 0x2D;
    Result r;
    t->fn = fn;
    t->arg = arg;
    t->draws = name && !strcmp(name, "nshvc render");
    if (name && !strcmp(name, "nshvc game"))
        core = 1, priority = 0x2C;
    else if (t->draws)
        core = 2, priority = 0x2C;
    else if (name && !strcmp(name, "nshvc audio"))
        priority = 0x2B;
    r = threadCreate(&t->t, thread_main, t, NULL, 0x200000, priority, core);
    if (R_FAILED(r))
        r = threadCreate(&t->t, thread_main, t, NULL, 0x200000, 0x2C, -2);
    if (R_FAILED(r) || R_FAILED(r = threadStart(&t->t))) {
        fprintf(stderr, "host: the thread %s could not be made (0x%x)\n", name ? name : "", (unsigned)r);
        exit(70);
    }
    return t;
}

void host_thread_join(host_thread *t)
{
    threadWaitForExit(&t->t);
    threadClose(&t->t);
    free(t);
}

host_mutex *host_mutex_new(void) { return made(sizeof(host_mutex)); }   /* zeros are an open one */
void host_mutex_lock(host_mutex *m) { mutexLock(&m->m); }
void host_mutex_unlock(host_mutex *m) { mutexUnlock(&m->m); }
host_cond *host_cond_new(void) { return made(sizeof(host_cond)); }
void host_cond_broadcast(host_cond *c) { condvarWakeAll(&c->c); }
void host_cond_wait(host_cond *c, host_mutex *m, uint64_t timeout_ns) { condvarWaitTimeout(&c->c, &m->m, timeout_ns); }

/* ---- files ---- */
int host_mkdir(const char *path) { return mkdir(path, 0777) == 0 || errno == EEXIST; }
const char *host_save_dir(void) { return SAVES; }
const char *host_resource_dir(void) { return "romfs:"; }
void host_set_save_in_game_folder(int on) { (void)on; }
int host_save_in_game_folder(void) { return 1; }

/* ---- the screen ----
 * The surface is as large as the docked picture, and in the hand its upper left 1280 x 720 are shown. */
enum { SURFACE_W = 1920, SURFACE_H = 1080, POINTS_W = 1280, POINTS_H = 720 };

static bool docked(void) { return appletGetOperationMode() == AppletOperationMode_Console; }

int host_window_open(int width, int height, const char *title)
{
    (void)width;
    (void)height;
    (void)title;
    return R_SUCCEEDED(nwindowSetDimensions(nwindowGetDefault(), SURFACE_W, SURFACE_H));
}

void host_window_show(void) {}
void host_window_close(void) {}
int host_window_visible(void) { return 1; }
void *host_window_handle(void) { return nwindowGetDefault(); }
int host_windowed(void) { return 1; }
void host_window_pixels(int *w, int *h)
{
    bool d = docked();
    *w = d ? SURFACE_W : POINTS_W;
    *h = d ? SURFACE_H : POINTS_H;
}

/* the renderer's, before each picture: what of the surface is shown is set with it */
void *host_window_take(int *w, int *h)
{
    int ww, wh;
    host_window_pixels(&ww, &wh);
    nwindowSetCrop(nwindowGetDefault(), 0, 0, ww, wh);
    if (w)
        *w = ww;
    if (h)
        *h = wh;
    return nwindowGetDefault();
}

int host_switch_surface_height(void)
{
    u32 w = 0, h = 0;
    if (R_FAILED(nwindowGetDimensions(nwindowGetDefault(), &w, &h)) || !h)
        h = SURFACE_H;
    return (int)h;
}

void host_window_give(void *kept) { (void)kept; }
void host_window_watch(void (*changed)(void)) { (void)changed; }
void host_window_points(float *w, float *h) { *w = POINTS_W; *h = POINTS_H; }
void host_window_sizes(int *pw, int *ph, float *tw, float *th)
{
    host_window_pixels(pw, ph);
    host_window_points(tw, th);
}
float host_display_scale(void) { return docked() ? 1.5f : 1.0f; }
int host_full_screen_switch(void) { return 0; }
int host_window_full_screen(void) { return 1; }
void host_window_set_full_screen(int on) { (void)on; }
void host_safe_area(float *l, float *t, float *r, float *b) { *l = *t = *r = *b = 0; }

void host_message_box(const char *text, const char *caption)
{
    fprintf(stderr, "%s: %s\n", caption ? caption : "message", text ? text : "");
}

/* ---- events: fingers, and the program's end ---- */
static struct { u32 id; float x, y; bool on, seen; } fingers[10];

/* one change of the fingers since the last call; false: none is left to tell */
static bool finger_event(host_event *ev)
{
    HidTouchScreenState now = { 0 };
    int i, k, empty;
    hidGetTouchScreenStates(&now, 1);
    for (k = 0; k < 10; k++)
        fingers[k].seen = false;
    for (i = 0; i < now.count && i < 10; i++) {
        float x = (float)now.touches[i].x, y = (float)now.touches[i].y;
        empty = -1;
        for (k = 0; k < 10 && !(fingers[k].on && fingers[k].id == now.touches[i].finger_id); k++)
            if (!fingers[k].on && empty < 0)
                empty = k;
        if (k == 10 && empty < 0)
            continue;
        ev->type = HOST_EV_TOUCH;
        ev->id = (int)now.touches[i].finger_id;
        ev->x = x;
        ev->y = y;
        if (k == 10) {
            fingers[empty].on = true;
            fingers[empty].id = now.touches[i].finger_id;
            fingers[empty].x = x;
            fingers[empty].y = y;
            ev->phase = 0;
            return true;
        }
        fingers[k].seen = true;
        if (fingers[k].x != x || fingers[k].y != y) {
            fingers[k].x = x;
            fingers[k].y = y;
            ev->phase = 1;
            return true;
        }
    }
    for (k = 0; k < 10; k++)
        if (fingers[k].on && !fingers[k].seen) {
            fingers[k].on = false;
            ev->type = HOST_EV_TOUCH;
            ev->id = (int)fingers[k].id;
            ev->x = fingers[k].x;
            ev->y = fingers[k].y;
            ev->phase = 2;
            return true;
        }
    return false;
}

int host_poll_event(host_event *ev, uint32_t wait_ms)
{
    static bool closed;
    memset(ev, 0, sizeof *ev);
    if (!closed && !appletMainLoop()) {
        closed = true;
        ev->type = HOST_EV_CLOSE;
        return 1;
    }
    if (finger_event(ev))
        return 1;
    host_sleep_ms(wait_ms > 8 ? 8 : wait_ms);
    return 0;
}

void host_text_input(int on) { (void)on; }
void host_knock(float strength) { (void)strength; }
void host_display_light(host_light *l) { *l = (host_light){ 0, 1.0f, 1.0f }; }
double host_display_hz(void) { return 60.0; }
int host_keyboard_attached(void) { return 0; }

/* ---- controllers: the first player's, in the hand or apart ---- */
static PadState pad;

int host_pad_read(int index, host_pad *p)
{
    /* by their place, but for A and B: the game's own choice is that the lower button confirms, as on an Xbox controller, and
       here A does, as on the Super NES. Minus and Plus both open the pause screen, and ZL is the game's Select: the map */
    static const struct { u64 from; int to; } map[] = {
        { HidNpadButton_A, 0 }, { HidNpadButton_B, 1 }, { HidNpadButton_Y, 2 }, { HidNpadButton_X, 3 }, { HidNpadButton_L, 4 },
        { HidNpadButton_R, 5 }, { HidNpadButton_Minus, 7 }, { HidNpadButton_Plus, 7 }, { HidNpadButton_StickL, 8 },
        { HidNpadButton_StickR, 9 }, { HidNpadButton_ZL, 6 }, { HidNpadButton_ZR, 11 }, { HidNpadButton_Up, 12 },
        { HidNpadButton_Right, 13 }, { HidNpadButton_Down, 14 }, { HidNpadButton_Left, 15 }
    };
    const u64 both_sticks = HidNpadButton_StickL | HidNpadButton_StickR;
    HidAnalogStickState l, r;
    u64 held;
    size_t k;
    memset(p, 0, sizeof *p);
    if (index != 0)
        return 0;
    padUpdate(&pad);
    if (!padIsConnected(&pad))
        return 0;
    held = padGetButtons(&pad);
    if ((held & both_sticks) == both_sticks && (padGetButtonsDown(&pad) & both_sticks))
        rr_gl_rate = !rr_gl_rate;
    for (k = 0; k < sizeof map / sizeof map[0]; k++)
        if (held & map[k].from)
            p->buttons |= 1u << map[k].to;
    l = padGetStickPos(&pad, 0);
    r = padGetStickPos(&pad, 1);
    p->x = (float)l.x / JOYSTICK_MAX;
    p->y = (float)-l.y / JOYSTICK_MAX;
    p->rx = (float)r.x / JOYSTICK_MAX;
    p->ry = (float)-r.y / JOYSTICK_MAX;
    p->rt = held & HidNpadButton_ZR ? 1.0f : 0.0f;
    p->id = 1;
    p->style = HOST_PAD_NINTENDO;
    snprintf(p->name, sizeof p->name, "Nintendo Switch");
    strcpy(p->label[0], "A");
    strcpy(p->label[1], "B");
    strcpy(p->label[6], "ZL");
    return 1;
}

/* ---- sound: 48,000 Hz, 16 bits, four stretches of 10 ms ---- */
enum { STRETCHES = 4, STRETCH_FRAMES = 480, STRETCH_ROOM = 0x1000 };
static host_audio_fn audio_fn;
static void *audio_user;
static host_thread *audio_thread;
static volatile bool audio_ends;
static AudioOutBuffer stretches[STRETCHES];

static void stretch_send(AudioOutBuffer *b)
{
    static float mixed[STRETCH_FRAMES * 2];
    s16 *out = b->buffer;
    int k;
    audio_fn(mixed, STRETCH_FRAMES, audio_user);
    for (k = 0; k < STRETCH_FRAMES * 2; k++) {
        float v = mixed[k] * 32767.0f;
        out[k] = (s16)(v > 32767.0f ? 32767.0f : v < -32768.0f ? -32768.0f : v);
    }
    audoutAppendAudioOutBuffer(b);
}

static void audio_main(void *arg)
{
    int k;
    (void)arg;
    for (k = 0; k < STRETCHES; k++)
        stretch_send(&stretches[k]);
    while (!audio_ends) {
        AudioOutBuffer *done = NULL;
        u32 n = 0;
        if (R_SUCCEEDED(audoutWaitPlayFinish(&done, &n, 100000000)) && n && done)
            stretch_send(done);
    }
}

int host_audio_open(int rate, host_audio_fn fn, void *user)
{
    int k;
    if (R_FAILED(audoutInitialize()))
        return 0;
    if ((u32)rate != audoutGetSampleRate() || R_FAILED(audoutStartAudioOut())) {
        fprintf(stderr, "host: no sound at %d a second (the device has %u)\n", rate, audoutGetSampleRate());
        audoutExit();
        return 0;
    }
    for (k = 0; k < STRETCHES; k++) {
        stretches[k].buffer = aligned_alloc(0x1000, STRETCH_ROOM);
        if (!stretches[k].buffer)
            exit(70);
        stretches[k].buffer_size = STRETCH_ROOM;
        stretches[k].data_size = STRETCH_FRAMES * 4;
    }
    audio_fn = fn;
    audio_user = user;
    audio_thread = host_thread_start(audio_main, NULL, "nshvc audio");
    return 1;
}

void host_audio_close(void)
{
    if (!audio_thread)
        return;
    audio_ends = true;
    host_thread_join(audio_thread);
    audio_thread = NULL;
    audoutStopAudioOut();
    audoutExit();
}

void host_audio_hold(int on) { (void)on; }

/* ---- the local network: the game has no use for it ---- */
int host_udp_open(uint16_t port) { (void)port; return -1; }
void host_udp_close(int s) { (void)s; }
int host_udp_send(int s, uint32_t ip, uint16_t port, const void *data, int size)
{
    (void)s; (void)ip; (void)port; (void)data; (void)size;
    return 0;
}
int host_udp_receive(int s, uint32_t *ip, uint16_t *port, void *data, int room)
{
    (void)s; (void)ip; (void)port; (void)data; (void)room;
    return -1;
}
int host_net_ifs(host_net_if *ifs, int most) { (void)ifs; (void)most; return 0; }

/* ---- the program ---- */

/* each line is added and the file closed, so that it can be fetched while the game runs */
static int log_write(void *unused, const char *text, size_t n)
{
    FILE *f = fopen(FOLDER "/log.txt", "a");
    (void)unused;
    if (f) {
        fwrite(text, 1, n, f);
        fclose(f);
    }
    return (int)n;
}

void host_set_app_name(const char *dir, const char *title) { (void)dir; (void)title; }

void host_init(int argc, char **argv)
{
    const char *program = argc > 0 && argv[0] && !strncmp(argv[0], "sdmc:/", 6) && strstr(argv[0], ".nro") ? argv[0]
                                                                                                          : FOLDER "/" APP_ID ".nro";
    bool plays;
    host_mkdir("sdmc:/switch");
    host_mkdir(FOLDER);
    host_mkdir(SAVES);
    remove(FOLDER "/log.txt");
    {
        /* threads made later are given the same stderr */
        FILE *log = funopen(NULL, NULL, log_write, NULL, NULL);
        if (log) {
            setvbuf(log, NULL, _IOLBF, 1024);
            stderr = log;
        }
    }
    padConfigureInput(1, HidNpadStyleSet_NpadStandard);
    padInitializeDefault(&pad);
    hidInitializeTouchScreen();
    fprintf(stderr, "host: " APP_VERSION ", %s, %s\n", docked() ? "docked" : "in the hand",
            appletGetAppletType() == AppletType_Application ? "full memory" : "applet memory");
    /* before the program's own files are open: an update takes the place of the program */
    plays = update_offer(program) && setup_first();
    page_close();
    if (!plays)
        exit(0);
    if (R_FAILED(romfsInit()))
        fprintf(stderr, "host: no shaders inside the program\n");
    update_check();
}

void host_shutdown(void)
{
    update_check_end();
    romfsExit();
}
