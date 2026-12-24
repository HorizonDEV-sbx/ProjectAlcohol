/* The messages of Femme, with the bubble closed.
 *
 * A taiHEN plugin for the Home screen (*main), the only program that is always there. Once a minute it looks at what the app wrote.
 * A mistake here would stop the Home screen, so:
 *  - every function is a weak import, checked before the first call;
 *  - nothing is touched for a minute after the console starts, long after the Home screen is up;
 *  - S is written before sending, and after it I (sent with the bubble's icon) or K (sent as an ordinary notification). S found at the start means that sending never came back: nothing is sent any more until
 *    femme-state.txt is deleted. */
#include "femme.h"
#include "shell.h"
#include <psp2/io/fcntl.h>
#include <psp2/kernel/modulemgr.h>
#include <psp2/kernel/threadmgr.h>
#include <psp2/notificationutil.h>
#include <psp2/rtc.h>
#include <psp2/sysmodule.h>

#define DATA "ux0:data/DGRS00001/"
static SceUID thread = -1;
static volatile int running;
static uint16_t block[FEMME_BLOCK / 2] __attribute__((aligned(4)));
static char text[4096];

/* A weak import not linked to anything jumps to address 0: its code is recognisable. */
static int linked(const void *function) {
    const volatile uint32_t *code = (const volatile uint32_t *)((uintptr_t)function & ~(uintptr_t)1);
    return code && !(code[0] == 0xe24fc008u && code[1] == 0xe3a0f000u);
}
static int load(const char *path, char *out, int size) {
    SceUID f = sceIoOpen(path, SCE_O_RDONLY, 0); if (f < 0) return -1;
    int n = sceIoRead(f, out, (SceSize)size); sceIoClose(f); return n;
}
static int save_state(char letter, int day, int count) {
    char s[FEMME_STATE]; femme_state(s, letter, day, count);
    SceUID f = sceIoOpen(DATA "femme-state.txt", SCE_O_WRONLY | SCE_O_CREAT | SCE_O_TRUNC, 0666); if (f < 0) return 0;
    int n = sceIoWrite(f, s, sizeof s); return sceIoClose(f) >= 0 && n == (int)sizeof s;
}
static void save_shell(void) {
    char s[9]; for (int i = 0; i < 8; i++) s[i] = "0123456789abcdef"[shell_seen >> (28 - 4 * i) & 15];
    s[8] = '\n';
    SceUID f = sceIoOpen(DATA "femme-shell.txt", SCE_O_WRONLY | SCE_O_CREAT | SCE_O_TRUNC, 0666); if (f < 0) return;
    sceIoWrite(f, s, sizeof s); sceIoClose(f);
}
static void send(const char *line, int bytes, int today, int count) {
    if (!femme_block(block, line, bytes) || !save_state('S', today, count)) return;
    int icon = linked(taiGetModuleInfo) && linked(taiGetModuleExportFunc) && linked(sceKernelGetModuleInfo) && shell_find();
    if (!icon) save_shell();
    int r = icon ? shell_send(line, (SceSize)bytes) : sceSysmoduleLoadModule(SCE_SYSMODULE_NOTIFICATION_UTIL);
    if (!icon && r >= 0) r = linked(sceNotificationUtilSendNotification) ? sceNotificationUtilSendNotification((const SceWChar16 *)block) : -1;
    save_state(r < 0 ? 'E' : icon ? 'I' : 'K', today, count + 1); /* E: the system refused, no harm done */
}
static void look(void) {
    SceDateTime now; femme_list list; char s[FEMME_STATE], c; int sent = 0, count = 0;
    if (sceRtcGetCurrentClockLocalTime(&now) < 0) return;
    int today = now.year * 10000 + now.month * 100 + now.day, n = load(DATA "femme.txt", text, sizeof text);
    if (n <= 0 || !femme_read(&list, text, n) || load("ux0:app/DGRS00001/eboot.bin", &c, 1) != 1) return; /* the app may have been deleted */
    if (load(DATA "femme-state.txt", s, sizeof s) == (int)sizeof s) { sent = femme_number(s + 2, 8); count = femme_number(s + 11, 4); }
    if (sent < 0 || count < 0) sent = count = 0;
    /* femme-try.txt: one message at once, to try the plugin. */
    int pick = sceIoRemove(DATA "femme-try.txt") >= 0 ? count % FEMME_LINES : femme_choose(&list, today, now.hour, sent, count);
    if (pick >= 0) send(list.line[pick], list.bytes[pick], today, count);
}
static int work(SceSize size, void *data) {
    (void)size; (void)data;
    /* One second at a time, to stop at once when asked. */
    for (int s = 1; running; s++) {
        sceKernelDelayThread(1000000);
        if (s % 60 || !running) continue;
        if (s == 60) {
            char c;
            if (!linked(sceIoOpen) || !linked(sceIoRead) || !linked(sceIoWrite) || !linked(sceIoClose) || !linked(sceIoRemove)
                || !linked(sceRtcGetCurrentClockLocalTime) || !linked(sceSysmoduleLoadModule)) return 0;
            if (load(DATA "femme-state.txt", &c, 1) == 1 && c == 'S') return 0;
        }
        look();
    }
    return 0;
}
int module_start(SceSize size, const void *data) {
    (void)size; (void)data; running = 1;
    thread = sceKernelCreateThread("DGRFemme", work, 0x10000100, 0x8000, 0, 0, 0);
    if (thread >= 0) sceKernelStartThread(thread, 0, 0);
    return SCE_KERNEL_START_SUCCESS;
}
#ifdef __vita__
int _start(SceSize size, const void *data) __attribute__((weak, alias("module_start")));
#endif
int module_stop(SceSize size, const void *data) {
    (void)size; (void)data; running = 0;
    if (thread >= 0) { sceKernelWaitThreadEnd(thread, 0, 0); sceKernelDeleteThread(thread); }
    return SCE_KERNEL_STOP_SUCCESS;
}
