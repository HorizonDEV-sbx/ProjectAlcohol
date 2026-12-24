#include "menu.h"
#include "audio.h"
#include "quick.h"
#include "core/client.h"
#include "video.h"
#include "../plugin/femme.h"
#include <math.h>
#include <psp2/rtc.h>
#include <psp2/io/stat.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <vita2d.h>

#define DATA "ux0:data/DGRS00001/"
#define ART "app0:menu/"
#define WHITE RGBA8(255, 255, 255, 255)
#define SOFT RGBA8(205, 191, 214, 255)
#define PINK RGBA8(232, 51, 107, 255)
#define LIGHT RGBA8(255, 92, 143, 255)
#define T(id) dgr_text(s->language, DGR_T_##id)
#define COUNT(a) ((int)(sizeof(a) / sizeof *(a)))

static vita2d_texture *back, *title;
static vita2d_font *font;
static vita2d_pgf *spare; /* the system's font, if ours is missing */
static uint8_t *song;
static char song_name[64];

static void write_at(int x, int y, unsigned colour, int size, const char *text) {
    if (font) vita2d_font_draw_text(font, x, y, colour, (unsigned)size, text);
    else if (spare) vita2d_pgf_draw_text(spare, x, y, colour, size / 20.0f, text);
}
static int width_of(int size, const char *text) {
    return font ? vita2d_font_text_width(font, (unsigned)size, text) : spare ? vita2d_pgf_text_width(spare, size / 20.0f, text) : 0;
}

static void check(dgr_settings *s) {
    s->music = !!s->music; s->find = !!s->find; s->stats = !!s->stats; s->femme = !!s->femme; s->quick = !!s->quick;
    s->volume = s->volume < 1 ? 1 : s->volume > 10 ? 10 : s->volume;
}
void settings_load(dgr_settings *s) {
    *s = (dgr_settings){0, 1, 7, 0, 0, 1, 1};
    FILE *f = fopen(DATA "settings.txt", "r");
    if (!f) return;
    char name[16], value[16];
    while (fscanf(f, "%15s %15s", name, value) == 2) {
        int v = atoi(value);
        if (!strcmp(name, "language")) s->language = dgr_language(value);
        if (!strcmp(name, "music")) s->music = v;
        if (!strcmp(name, "volume")) s->volume = v;
        if (!strcmp(name, "find")) s->find = v;
        if (!strcmp(name, "stats")) s->stats = v;
        if (!strcmp(name, "femme")) s->femme = v;
        if (!strcmp(name, "quick")) s->quick = v;
    }
    fclose(f); check(s);
}
static void settings_save(const dgr_settings *s) {
    sceIoMkdir("ux0:data", 0777); sceIoMkdir("ux0:data/DGRS00001", 0777);
    FILE *f = fopen(DATA "settings.txt", "w");
    if (!f) return;
    fprintf(f, "language %s\nmusic %d\nvolume %d\nfind %d\nstats %d\nfemme %d\nquick %d\n", dgr_language_codes[s->language], s->music, s->volume, s->find, s->stats, s->femme, s->quick);
    fclose(f); femme_note(s, 1);
}

void femme_note(const dgr_settings *s, int now) {
    static uint64_t next; static int last; uint64_t t = dgr_now_us(); SceDateTime d;
    if (!now && t < next) return;
    next = t + 30000000;
    if (sceRtcGetCurrentClockLocalTime(&d) < 0) return;
    int today = d.year * 10000 + d.month * 100 + d.day;
    if (!now && today == last) return;
    sceIoMkdir("ux0:data", 0777); sceIoMkdir("ux0:data/DGRS00001", 0777);
    FILE *f = fopen(DATA "femme.txt", "w"); if (!f) return;
    fprintf(f, "%d %08d\n", s->femme, today);
    for (int i = 0; i < FEMME_LINES; i++) fprintf(f, "%s\n", dgr_text(s->language, (dgr_text_id)(DGR_T_FEMME_1 + i)));
    if (!fclose(f)) last = today;
}

static void load_song(void) {
    FILE *f = fopen(ART "music.dgm", "rb");
    if (!f) return;
    fseek(f, 0, SEEK_END); long n = ftell(f); rewind(f);
    if (n > 5 && n < 16 << 20 && (song = malloc((size_t)n))) {
        int ok = fread(song, 1, (size_t)n, f) == (size_t)n && !memcmp(song, "DGM1", 4) && song[4] < sizeof song_name && 5 + song[4] < n;
        if (ok) { memcpy(song_name, song + 5, song[4]); audio_song(song + 5 + song[4], (size_t)n - 5 - song[4]); }
        else { free(song); song = NULL; }
    }
    fclose(f);
}

void menu_init(void) {
    back = vita2d_load_PNG_file(ART "bg.png"); title = vita2d_load_PNG_file(ART "title.png");
    if (back) vita2d_texture_set_filters(back, SCE_GXM_TEXTURE_FILTER_LINEAR, SCE_GXM_TEXTURE_FILTER_LINEAR);
    FILE *f = fopen(ART "font.ttf", "rb");
    if (f) { fclose(f); font = vita2d_load_font_file(ART "font.ttf"); }
    if (!font) spare = vita2d_load_default_pgf();
    load_song();
    dgr_log("menu: background %d title %d font %d music \"%s\"", back != NULL, title != NULL, font != NULL, song_name);
}

#ifdef DGR_TEST_KEYS
void pad_read(SceCtrlData *pad) {
    static struct { unsigned ms, buttons; } step[64]; static int n = -1; static uint64_t start;
    if (n < 0) {
        FILE *f = fopen(DATA "test-keys.txt", "r"); n = 0; start = dgr_now_us();
        while (f && n < 64 && fscanf(f, "%u %x", &step[n].ms, &step[n].buttons) == 2) n++;
        if (f) fclose(f);
    }
    memset(pad, 0, sizeof *pad); pad->lx = pad->ly = pad->rx = pad->ry = 128;
    unsigned now = (unsigned)((dgr_now_us() - start) / 1000);
    for (int i = 0; i < n && step[i].ms <= now; i++) pad->buttons = step[i].buttons;
}
#else
void pad_read(SceCtrlData *pad) { sceCtrlPeekBufferPositive(0, pad, 1); }
#endif

/* The band behind the chosen button: solid on the left, gone on the right. */
static void band(float x, float y, float w, float h) {
    vita2d_color_vertex *v = vita2d_pool_memalign(6 * sizeof *v, sizeof *v);
    if (!v) return;
    const struct { float at; unsigned colour; } edge[3] = {{0, PINK}, {.6f, RGBA8(232, 51, 107, 153)}, {1, RGBA8(232, 51, 107, 0)}};
    for (int i = 0; i < 3; i++) for (int j = 0; j < 2; j++)
        v[i * 2 + j] = (vita2d_color_vertex){x + w * edge[i].at, y + h * j, 0.5f, edge[i].colour};
    vita2d_draw_array(SCE_GXM_PRIMITIVE_TRIANGLE_STRIP, v, 6);
    vita2d_draw_rectangle(x, y, 4, h, RGBA8(255, 211, 225, 255));
}
static void arrow(float x, float y, int side, unsigned colour) {
    for (int i = 0; i < 9; i++) { float h = (i + 1) * 1.2f; vita2d_draw_rectangle(side < 0 ? x + i : x + 8 - i, y - h / 2, 1, h, colour); }
}
/* A round button of the console with its meaning, ending at x. Returns where it begins. */
static int hint(int x, int cross, const char *text) {
    x -= width_of(15, text); write_at(x, 517, WHITE, 15, text);
    x -= 17;
    vita2d_draw_fill_circle(x, 512, 10, WHITE); vita2d_draw_fill_circle(x, 512, 8.5f, RGBA8(20, 8, 30, 255));
    if (cross) for (int i = -1; i <= 1; i++) { vita2d_draw_line(x - 4 + i * .5f, 508, x + 4 + i * .5f, 516, WHITE); vita2d_draw_line(x + 4 + i * .5f, 508, x - 4 + i * .5f, 516, WHITE); }
    else { vita2d_draw_fill_circle(x, 512, 5, WHITE); vita2d_draw_fill_circle(x, 512, 3.5f, RGBA8(20, 8, 30, 255)); }
    return x - 26;
}

static void draw_main(int at, const dgr_settings *s) {
    const char *names[] = {T(PLAY), T(OPTIONS), T(QUIT)};
    if (title) vita2d_draw_texture(title, 28, 34);
    for (int i = 0; i < COUNT(names); i++) {
        int y = 278 + i * 58;
        if (i == at) band(56, y, 312, 52);
        write_at(78, y + 35, i == at ? WHITE : SOFT, 24, names[i]);
    }
    if (*song_name && s->music) {
        vita2d_draw_fill_circle(81, 514, 3.5f, SOFT); vita2d_draw_rectangle(83, 502, 1.6f, 12, SOFT); vita2d_draw_rectangle(83, 502, 5, 2.4f, SOFT);
        write_at(95, 517, SOFT, 15, song_name);
    }
    hint(932, 1, T(CONFIRM));
}

enum { ROW_LANGUAGE, ROW_MUSIC, ROW_VOLUME, ROW_COMPUTER, ROW_PAIR, ROW_STATS, ROW_FEMME, ROW_QUICK, ROWS };
static int femme_there; /* the plugin is on the console */
static void draw_options(int at, const dgr_settings *s, int has_address) {
    const char *names[ROWS] = {T(LANGUAGE), T(MUSIC), T(VOLUME), T(COMPUTER), T(PAIRING), T(STATISTICS), T(FEMME), T(QUICK)};
    char number[8]; snprintf(number, sizeof number, "%d", s->volume);
    const char *values[ROWS] = {dgr_language_names[s->language], !*song_name ? T(ABSENT) : s->music ? T(ON) : T(OFF), number, has_address && !s->find ? T(FIXED) : T(FIND),
                                T(CHANGE_CODE), s->stats ? T(YES) : T(NO), !femme_there ? T(ABSENT) : s->femme ? T(YES) : T(NO), s->quick ? T(YES) : T(NO)};
    const int arrows[ROWS] = {1, *song_name != 0, *song_name != 0, has_address, 0, 1, femme_there, 1};
    vita2d_draw_rectangle(0, 0, 960, 544, RGBA8(11, 2, 18, 212));
    write_at(112, 80, WHITE, 36, T(OPTIONS));
    for (int i = 0; i < ROWS; i++) {
        int y = 102 + i * 48;
        if (i == at) vita2d_draw_rectangle(112, y, 736, 48, PINK);
        else vita2d_draw_rectangle(112, y + 47, 736, 1, RGBA8(255, 255, 255, 28));
        write_at(134, y + 31, WHITE, 21, names[i]);
        write_at(726 - width_of(21, values[i]) / 2, y + 31, WHITE, 21, values[i]);
        if (arrows[i]) { arrow(632, y + 24, -1, i == at ? WHITE : LIGHT); arrow(811, y + 24, 1, i == at ? WHITE : LIGHT); }
    }
    hint(hint(932, 0, T(BACK)), 1, T(CHANGE));
}

int menu_run(dgr_settings *s, int has_address, int in_options) {
    int at = in_options ? ROW_PAIR : 0, changed = 0, quick_changed = 0, answer = -1;
    unsigned before = ~0u; uint64_t start = dgr_now_us(), held = 0;
    SceCtrlData pad;
    SceIoStat found; femme_there = sceIoGetstat("ur0:tai/dgr_femme.suprx", &found) >= 0;
    audio_song_play(s->music, s->volume);
    while (answer < 0) {
        femme_note(s, 0);
        if (quick_pressed() && s->quick) { answer = MENU_PLAY; break; } /* the bubble was open, behind the LiveArea */
        pad_read(&pad);
        unsigned now = pad.buttons;
        if (pad.ly < 50) now |= SCE_CTRL_UP;
        if (pad.ly > 205) now |= SCE_CTRL_DOWN;
        if (pad.lx < 50) now |= SCE_CTRL_LEFT;
        if (pad.lx > 205) now |= SCE_CTRL_RIGHT;
        unsigned hit = now & ~before; uint64_t t = dgr_now_us();
        /* A direction kept pressed repeats. */
        const unsigned ways = SCE_CTRL_UP | SCE_CTRL_DOWN | SCE_CTRL_LEFT | SCE_CTRL_RIGHT;
        if (hit & ways) held = t + 400000;
        else if (now & ways && before != ~0u && t > held) { hit |= now & ways; held = t + 130000; }
        before = now;
        int n = in_options ? ROWS : 3;
        if (hit & SCE_CTRL_UP) at = (at + n - 1) % n;
        if (hit & SCE_CTRL_DOWN) at = (at + 1) % n;
        if (!in_options) {
            if (hit & SCE_CTRL_CROSS) {
                if (at == 0) answer = MENU_PLAY;
                else if (at == 1) { in_options = 1; at = 0; }
                else answer = MENU_QUIT;
            }
        } else {
            int way = hit & SCE_CTRL_LEFT ? -1 : hit & (SCE_CTRL_RIGHT | SCE_CTRL_CROSS) ? 1 : 0;
            if (way) {
                changed = 1;
                if (at == ROW_LANGUAGE) s->language = (s->language + DGR_LANGUAGES + way) % DGR_LANGUAGES;
                if (at == ROW_MUSIC) s->music = !s->music;
                if (at == ROW_VOLUME) s->volume = hit & SCE_CTRL_CROSS ? s->volume % 10 + 1 : s->volume + way;
                if (at == ROW_COMPUTER && has_address) s->find = !s->find;
                if (at == ROW_PAIR && hit & SCE_CTRL_CROSS) answer = MENU_PAIR;
                if (at == ROW_STATS) s->stats = !s->stats;
                if (at == ROW_FEMME && femme_there) s->femme = !s->femme;
                if (at == ROW_QUICK) { s->quick = !s->quick; quick_changed = !quick_changed; }
                check(s); audio_song_play(s->music, s->volume);
            }
            if (hit & SCE_CTRL_CIRCLE) { in_options = 0; at = 1; if (changed) settings_save(s); if (quick_changed) quick_show(s->quick); changed = quick_changed = 0; }
        }

        vita2d_start_drawing(); vita2d_clear_screen();
        float slide = 7 - 7 * cosf((float)(t - start) / 16e6f * 3.14159265f);
        if (back) vita2d_draw_texture(back, -5 - slide, -8);
        if (in_options) draw_options(at, s, has_address); else draw_main(at, s);
        vita2d_end_drawing(); vita2d_swap_buffers();
    }
    if (changed) settings_save(s);
    if (quick_changed) quick_show(s->quick);
    return answer;
}

void menu_fini(void) {
    vita2d_wait_rendering_done();
    if (back) vita2d_free_texture(back);
    if (title) vita2d_free_texture(title);
    if (font) vita2d_free_font(font);
    if (spare) vita2d_free_pgf(spare);
    free(song); /* after audio_fini */
}
