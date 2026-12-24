/* Just enough of the console to run plugin/main.c on a computer. */
#ifndef MOCK_H
#define MOCK_H
#include <stdint.h>
typedef int SceUID; typedef unsigned SceSize; typedef uint16_t SceWChar16;
typedef struct { unsigned short year, month, day, hour, minute, second; unsigned microsecond; } SceDateTime;
enum { SCE_O_RDONLY = 1, SCE_O_WRONLY = 2, SCE_O_CREAT = 0x200, SCE_O_TRUNC = 0x400, SCE_KERNEL_START_SUCCESS = 0, SCE_KERNEL_STOP_SUCCESS = 0, SCE_SYSMODULE_NOTIFICATION_UTIL = 0x33 };
SceUID sceIoOpen(const char *path, int flags, int mode); int sceIoRead(SceUID f, void *d, SceSize n); int sceIoWrite(SceUID f, const void *d, SceSize n);
int sceIoClose(SceUID f); int sceIoRemove(const char *path); int sceRtcGetCurrentClockLocalTime(SceDateTime *t); int sceSysmoduleLoadModule(int id);
int sceNotificationUtilSendNotification(const SceWChar16 *text); typedef struct { SceSize size; struct { void *vaddr; SceSize memsz; } segments[4]; } SceKernelModuleInfo; int sceKernelGetModuleInfo(SceUID m, SceKernelModuleInfo *i);
int sceKernelDelayThread(unsigned us);
SceUID sceKernelCreateThread(const char *name, int (*f)(SceSize, void *), int priority, SceSize stack, int attr, int cpu, const void *opt);
int sceKernelStartThread(SceUID t, SceSize n, void *d); int sceKernelWaitThreadEnd(SceUID t, int *s, unsigned *us); int sceKernelDeleteThread(SceUID t);
#endif
