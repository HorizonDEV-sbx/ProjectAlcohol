/* A notification with the bubble's own icon, that opens the bubble when touched.
 *
 * sceNotificationUtil shows the icon of the program that calls it, and here that is the Home screen. The Home screen makes its own notifications
 * with functions it does not export: their places are known for firmware 3.60 and 3.65. Found by Princess of Sleeping
 * (github.com/Princess-of-Sleeping/SceShell-Notice-PoC), also used by VitaDB Downloader, from which the fields below are taken.
 * On other firmwares shell_find() answers 0 and the ordinary notification is used. */
#ifndef DGR_SHELL_H
#define DGR_SHELL_H
#include <psp2/kernel/modulemgr.h>
#include <stdint.h>
#define BUBBLE "DGRS00001"

typedef struct { uint32_t size; SceUID module; uint32_t nid; char name[27]; uint32_t exports, exports_end, imports, imports_end; } tai_info;
int taiGetModuleInfo(const char *name, tai_info *info);
int taiGetModuleExportFunc(const char *module, uint32_t library, uint32_t function, uintptr_t *address);

static int (*notice_init)(void *notice), (*notice_text)(void *field, const char *text, SceSize bytes), (*notice_clean)(void *notice);
static int (*notice_send)(void *notice, int one);

static uint32_t shell_seen; /* which Home screen this is: written in femme-shell.txt when it is not a known one */
static int shell_find(void) {
    static const struct { uint32_t nid, init, text, clean; } known[] = {
        {0x0552f692, 0x42930c, 0x408e14, 0x4163e8},  /* 3.60 */
        {0x5549bf1f, 0x429754, 0x40925c, 0x416830}}; /* 3.65 */
    static tai_info shell; static SceKernelModuleInfo module; uintptr_t send = 0;
    if (notice_send) return 1;
    shell.size = sizeof shell; module.size = sizeof module;
    if (taiGetModuleInfo("SceShell", &shell) < 0) return 0;
    shell_seen = shell.nid;
    for (unsigned i = 0; i < sizeof known / sizeof *known; i++) {
        if (shell.nid != known[i].nid || sceKernelGetModuleInfo(shell.module, &module) < 0) continue;
        uintptr_t start = (uintptr_t)module.segments[0].vaddr;
        if (!start || module.segments[0].memsz <= known[i].init) return 0; /* the farthest of the three */
        if (taiGetModuleExportFunc("SceLsdb", 0xffffffff, 0x315b9fd6, &send) < 0 || !send) return 0;
        notice_init = (void *)((start + known[i].init) | 1); notice_text = (void *)((start + known[i].text) | 1);
        notice_clean = (void *)((start + known[i].clean) | 1); notice_send = (void *)send;
        return 1;
    }
    return 0;
}
static SceSize shell_length(const char *s) { SceSize n = 0; while (s[n]) n++; return n; }
static int shell_send(const char *text, SceSize bytes) {
    static const char icon[] = "ux0:app/" BUBBLE "/sce_sys/icon0.png";
    static uint32_t notice[0x100 / 4 + 16]; uint8_t *n = (uint8_t *)notice;
    for (unsigned i = 0; i < sizeof notice / 4; i++) notice[i] = 0;
    notice_init(n);
    notice_text(n, BUBBLE, shell_length(BUBBLE)); notice_text(n + 0x0c, "FEMME", 5);
    notice[0x28 / 4] = 2;       /* touching it opens a program... */
    n[0x2c] = 1;
    notice_text(n + 0x30, icon, sizeof icon - 1);
    notice_text(n + 0xbc, text, bytes);
    notice[0xc8 / 4] = 0x20000;
    notice_text(n + 0xcc, BUBBLE, shell_length(BUBBLE)); /* ...this one */
    notice_text(n + 0xd8, "femme", 5);
    int r = notice_send(n, 1);
    notice_clean(n);
    return r;
}
#endif
