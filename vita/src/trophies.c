#include "trophies.h"
#include "video.h"
#include <psp2/apputil.h>
#include <psp2/common_dialog.h>
#include <psp2/kernel/threadmgr.h>
#include <psp2/sysmodule.h>
#include <psp2/system_param.h>
#include <pthread.h>
#include <string.h>

/* Missing from the VitaSDK headers. */
typedef struct { int sdkVersion; SceCommonDialogParam commonParam; int context; int options; uint8_t reserved[128]; } SetupParam;
typedef struct { int result; uint8_t reserved[128]; } SetupResult;
typedef struct { uint32_t bits[4]; } UnlockState;
int sceNpTrophyInit(void *options);
int sceNpTrophyTerm(void);
int sceNpTrophyCreateContext(int *context, const void *id, const void *signature, uint64_t options);
int sceNpTrophyDestroyContext(int context);
int sceNpTrophyCreateHandle(int *handle);
int sceNpTrophyDestroyHandle(int handle);
int sceNpTrophySetupDialogInit(SetupParam *param);
SceCommonDialogStatus sceNpTrophySetupDialogGetStatus(void);
int sceNpTrophySetupDialogGetResult(SetupResult *result);
int sceNpTrophySetupDialogAbort(void);
int sceNpTrophySetupDialogTerm(void);
int sceNpTrophyUnlockTrophy(int context, int handle, int id, int *platinum);
int sceNpTrophyGetTrophyUnlockState(int context, int handle, UnlockState *state, uint32_t *count);

#define ALREADY_INITIALIZED ((int)0x80551602)
#define ALREADY_UNLOCKED ((int)0x8055160F)
#define TRIES 3

static int context = -1, loaded;
static volatile int running;
static uint64_t wanted, given;
static uint8_t failures[64];
static pthread_mutex_t lock = PTHREAD_MUTEX_INITIALIZER;
static pthread_t thread;

static int setup_dialog(void) {
    SceAppUtilInitParam init; SceAppUtilBootParam boot;
    memset(&init, 0, sizeof init); memset(&boot, 0, sizeof boot);
    sceAppUtilInit(&init, &boot);
    SceCommonDialogConfigParam config; sceCommonDialogConfigParamInit(&config);
    int language = SCE_SYSTEM_PARAM_LANG_ITALIAN, enter = SCE_SYSTEM_PARAM_ENTER_BUTTON_CROSS;
    sceAppUtilSystemParamGetInt(SCE_SYSTEM_PARAM_ID_LANG, &language);
    sceAppUtilSystemParamGetInt(SCE_SYSTEM_PARAM_ID_ENTER_BUTTON, &enter);
    config.language = (SceSystemParamLang)language; config.enterButtonAssign = (SceSystemParamEnterButtonAssign)enter;
    sceCommonDialogSetConfigParam(&config);

    SetupParam p; memset(&p, 0, sizeof p);
    _sceCommonDialogSetMagicNumber(&p.commonParam);
    p.sdkVersion = PSP2_SDK_VERSION; p.context = context;
    int err = sceNpTrophySetupDialogInit(&p);
    if (err < 0) return err;
    uint64_t start = sceKernelGetSystemTimeWide(); int aborted = 0;
    while (sceNpTrophySetupDialogGetStatus() == SCE_COMMON_DIALOG_STATUS_RUNNING) {
        uint64_t t = sceKernelGetSystemTimeWide() - start;
        if (t > 60000000 && !aborted) { aborted = 1; sceNpTrophySetupDialogAbort(); }
        if (t > 65000000) break; /* never keep the player from the game */
        vita2d_start_drawing(); vita2d_clear_screen(); vita2d_end_drawing();
        vita2d_common_dialog_update(); vita2d_swap_buffers();
    }
    SetupResult r; memset(&r, 0, sizeof r);
    err = sceNpTrophySetupDialogGetResult(&r);
    sceNpTrophySetupDialogTerm();
    return err < 0 ? err : aborted ? -1 : r.result;
}

static void *unlock_loop(void *arg) {
    (void)arg;
    sceKernelChangeThreadPriority(SCE_KERNEL_THREAD_ID_SELF, 170);
    while (running) {
        pthread_mutex_lock(&lock); uint64_t missing = wanted & ~given; pthread_mutex_unlock(&lock);
        for (int id = 1; id < 64 && running; id++) {
            if (!(missing >> id & 1)) continue;
            int handle = -1, platinum = -1, err = sceNpTrophyCreateHandle(&handle);
            if (err >= 0) { err = sceNpTrophyUnlockTrophy(context, handle, id, &platinum); sceNpTrophyDestroyHandle(handle); }
            dgr_log("trophies: %d answer 0x%08x platinum %d", id, (unsigned)err, platinum);
            if (err >= 0 || err == ALREADY_UNLOCKED || ++failures[id] >= TRIES) given |= 1ULL << id;
        }
        for (int i = 0; i < 10 && running; i++) sceKernelDelayThread(100000);
    }
    return NULL;
}

void trophies_init(void) {
    static const uint8_t id[12] = {'D', 'G', 'R', 'S', '0', '0', '0', '0', '1', 0, 0, 0}; /* DGRS00001_00 */
    static const uint8_t signature[160] = {0xb9, 0xdd, 0xe1, 0x3b, 0x01, 0x00};           /* NoTrpDrm skips the check */
    int err = sceSysmoduleLoadModule(SCE_SYSMODULE_NP_TROPHY);
    if (err < 0) { dgr_log("trophies: module 0x%08x", (unsigned)err); return; }
    err = sceNpTrophyInit(NULL);
    if (err < 0 && err != ALREADY_INITIALIZED) { dgr_log("trophies: init 0x%08x", (unsigned)err); return; }
    loaded = 1;
    err = sceNpTrophyCreateContext(&context, id, signature, 0);
    dgr_log("trophies: context 0x%08x%s", (unsigned)err, err < 0 ? " (package or NoTrpDrm plugin missing)" : "");
    if (err < 0) { context = -1; return; }
    err = setup_dialog();
    dgr_log("trophies: set installed 0x%08x", (unsigned)err);
    if (err < 0) return;
    int handle = -1; UnlockState s; uint32_t count = 0; memset(&s, 0, sizeof s);
    if (sceNpTrophyCreateHandle(&handle) >= 0) {
        err = sceNpTrophyGetTrophyUnlockState(context, handle, &s, &count);
        if (err >= 0) given = (uint64_t)s.bits[1] << 32 | s.bits[0];
        dgr_log("trophies: state 0x%08x, %u in the set, have 0x%08x%08x", (unsigned)err, (unsigned)count, (unsigned)s.bits[1], (unsigned)s.bits[0]);
        sceNpTrophyDestroyHandle(handle);
    }
    running = 1;
    if (pthread_create(&thread, NULL, unlock_loop, NULL)) running = 0;
}

void trophies_unlocked(uint64_t mask) { pthread_mutex_lock(&lock); wanted |= mask; pthread_mutex_unlock(&lock); }

void trophies_fini(void) {
    if (running) { running = 0; pthread_join(thread, NULL); }
    if (context >= 0) sceNpTrophyDestroyContext(context);
    if (loaded) sceNpTrophyTerm();
    context = -1; loaded = 0;
}
