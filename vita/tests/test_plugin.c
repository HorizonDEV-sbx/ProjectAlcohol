/* Runs the whole plugin against a pretend console: a clock, three files and the notification call. */
#include "../plugin/main.c"
#include <stdio.h>
#include <string.h>
static struct { char name[24], data[4096]; int size, there; } files[5] = {{"femme.txt", "", 0, 0}, {"femme-state.txt", "", 0, 0}, {"femme-try.txt", "", 0, 0}, {"eboot.bin", "x", 1, 1}, {"femme-shell.txt", "", 0, 0}};
static long clock_s, stop_at; static int sent, open_files, refuse, at_day[64], first_send; static char shown[128];
static int find(const char *p) { const char *n = strrchr(p, '/') + 1; for (int i = 0; i < 5; i++) if (!strcmp(files[i].name, n)) return i; return -1; }
SceUID sceIoOpen(const char *p, int flags, int mode) { (void)mode; int i = find(p); if (i < 0 || (!files[i].there && !(flags & SCE_O_CREAT))) return -1; if (flags & SCE_O_TRUNC) files[i].size = 0; files[i].there = 1; open_files++; return i; }
int sceIoRead(SceUID f, void *d, SceSize n) { if ((int)n > files[f].size) n = (SceSize)files[f].size; memcpy(d, files[f].data, n); return (int)n; }
int sceIoWrite(SceUID f, const void *d, SceSize n) { memcpy(files[f].data, d, n); files[f].size = (int)n; return (int)n; }
int sceIoClose(SceUID f) { (void)f; open_files--; return 0; }
int sceIoRemove(const char *p) { int i = find(p); if (!files[i].there) return -1; files[i].there = 0; return 0; }
int sceRtcGetCurrentClockLocalTime(SceDateTime *t) { t->year = 2026; t->month = 12; t->day = (unsigned short)(1 + clock_s / 86400); t->hour = (unsigned short)(clock_s / 3600 % 24); return 0; }
int sceSysmoduleLoadModule(int id) { return id == 0x33 ? 0 : -1; }
int sceNotificationUtilSendNotification(const SceWChar16 *t) {
    if (!sent) first_send = (int)clock_s;
    at_day[sent++] = (int)(clock_s / 86400) + 1; int i = 0; for (; t[i]; i++) shown[i] = t[i] < 128 ? (char)t[i] : '?'; shown[i] = 0;
    return refuse ? -1 : 0;
}
/* The Home screen of a known firmware. Its functions are ours, put in place of the ones that shell_find() finds. */
static uint32_t shell_nid; static int inits, cleans; static char fields[0x100][80];
int taiGetModuleInfo(const char *name, tai_info *i) { i->module = 7; i->nid = shell_nid; return strcmp(name, "SceShell") || !shell_nid ? -1 : 0; }
int taiGetModuleExportFunc(const char *m, uint32_t l, uint32_t f, uintptr_t *a) { *a = 0x1001; return strcmp(m, "SceLsdb") || l != 0xffffffff || f != 0x315b9fd6 ? -1 : 0; }
int sceKernelGetModuleInfo(SceUID m, SceKernelModuleInfo *i) { i->segments[0].vaddr = (void *)0x81000000; i->segments[0].memsz = 0x500000; return m == 7 ? 0 : -1; }
static uint8_t *notice_at;
static int mock_init(void *n) { notice_at = n; inits++; return 0; }
static int mock_text(void *f, const char *t, SceSize n) { snprintf(fields[(uint8_t *)f - notice_at], 80, "%.*s", (int)n, t); return 0; }
static int mock_clean(void *n) { cleans += n == notice_at; return 0; }
static int mock_send(void *n, int one) { sent++; return n == notice_at && one == 1 && files[1].data[0] == 'S' ? 0 : -1; }
int sceKernelDelayThread(unsigned us) { clock_s += us / 1000000; if (clock_s >= stop_at) running = 0; return 0; }
SceUID sceKernelCreateThread(const char *n, int (*f)(SceSize, void *), int p, SceSize s, int a, int c, const void *o) { (void)n; (void)f; (void)p; (void)s; (void)a; (void)c; (void)o; return 1; }
int sceKernelStartThread(SceUID t, SceSize n, void *d) { (void)t; (void)n; (void)d; return 0; }
int sceKernelWaitThreadEnd(SceUID t, int *s, unsigned *us) { (void)t; (void)s; (void)us; return 0; }
int sceKernelDeleteThread(SceUID t) { (void)t; return 0; }
static int bad; static void ok(int c, const char *what) { printf("%s   %s\n", c ? "ok" : "FAIL", what); bad |= !c; }
static void list(int on) { files[0].there = 1; files[0].size = snprintf(files[0].data, sizeof files[0].data, "%d 20261201\n1\n2\n3\n4\n5\n6\n7\n8\n9\n10\n11\n12\n", on); }
static void run(int day, int hour, long hours) { sent = 0; clock_s = (day - 1) * 86400L + hour * 3600L; stop_at = clock_s + hours * 3600; module_start(0, 0); work(0, 0); module_stop(0, 0); }

int main(void) {
    run(2, 0, 48); ok(!sent, "nothing without the app's file");
    list(1); run(1, 0, 24 * 14); ok(sent == 6 && at_day[0] == 2 && at_day[1] == 4 && at_day[5] == 14, "two weeks: messages on days 1, 3, 5, 7, 10 and 13 of absence");
    run(14, 21, 2); ok(!sent, "restarting the console the same day does not repeat it");
    files[1].there = 0; files[2].there = 1; run(1, 3, 1); ok(sent == 1 && first_send == 3 * 3600 + 60 && !strcmp(shown, "1") && !files[2].there, "femme-try.txt sends one after a minute, once");
    files[1].there = 0; list(0); run(1, 0, 24 * 9); ok(!sent, "off: nothing");
    list(1); files[3].there = 0; run(1, 0, 24 * 9); ok(!sent, "bubble deleted: nothing"); files[3].there = 1;
    refuse = 1; run(2, 0, 24); ok(sent == 1 && files[1].data[0] == 'E', "a refusal is written down, and not repeated the same day"); refuse = 0;
    files[1].there = 0; files[2].there = 1; run(2, 0, 1); files[1].data[0] = 'S'; files[2].there = 1; run(3, 0, 24 * 5); ok(!sent, "after a sending that never came back the plugin stays quiet");
    ok(!shell_find(), "unknown Home screen: the ordinary notification");
    shell_nid = 0x12ab34cd; files[1].there = 0; files[2].there = 1; run(1, 3, 1); ok(files[1].data[0] == 'K' && !memcmp(files[4].data, "12ab34cd\n", 9), "...and its number is written down");
    shell_nid = 0x5549bf1f; ok(shell_find() && (uintptr_t)notice_init == 0x81429755 && (uintptr_t)notice_text == 0x8140925d && (uintptr_t)notice_clean == 0x81416831, "3.65: the functions are found where they are");
    notice_init = mock_init; notice_text = mock_text; notice_clean = mock_clean; notice_send = mock_send;
    files[1].there = 0; files[2].there = 1; run(1, 3, 1);
    ok(sent == 1 && files[1].data[0] == 'I' && inits == 1 && cleans == 1 && !strcmp(fields[0xbc], "1") && !strcmp(fields[0x30], "ux0:app/DGRS00001/sce_sys/icon0.png") && !strcmp(fields[0xcc], "DGRS00001"), "sent with the icon of the bubble, which it opens");
    ok(!open_files, "every file is closed");
    puts(bad ? "PLUGIN TESTS FAILED" : "all plugin tests passed"); return bad;
}
