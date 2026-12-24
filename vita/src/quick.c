#include "quick.h"
#include "core/client.h"
#include "video.h"
#include <psp2/apputil.h>
#include <psp2/appmgr.h>
#include <psp2/io/fcntl.h>
#include <psp2/sysmodule.h>
#include <string.h>

/* Not in the headers of older VitaSDKs. The last argument: 0 for the ordinary layer. */
int sceLiveAreaUpdateFrameSync(const char *version, const char *xml, int bytes, const char *folder, int layer);

enum { FROM_LIVEAREA = 5 };
/* The first is the same as in template.xml. The second has a blank and no target: nothing to see or to press. */
static const char shown[] = "<frame id=\"frame2\"><liveitem><image>quick.png</image><target>psla:-play</target></liveitem></frame>";
static const char hidden[] = "<frame id=\"frame2\"><liveitem><text><str size=\"20\"> </str></text></liveitem></frame>";

void quick_show(int on) {
    const char *frame = on ? shown : hidden;
    int err = sceSysmoduleLoadModule(SCE_SYSMODULE_LIVEAREA);
    if (err >= 0) err = sceLiveAreaUpdateFrameSync("01.00", frame, (int)strlen(frame), "app0:sce_sys/livearea/contents", 0);
    dgr_log("quick start: %s in the LiveArea, answer 0x%08x", on ? "shown" : "hidden", (unsigned)err);
}
void quick_init(int on) {
    SceAppUtilInitParam init; SceAppUtilBootParam boot;
    memset(&init, 0, sizeof init); memset(&boot, 0, sizeof boot);
    int err = sceAppUtilInit(&init, &boot);
    if (err < 0) dgr_log("quick start: AppUtil 0x%08x", (unsigned)err);
    if (!on) quick_show(0); /* installing the bubble again brings the button back */
}
int quick_pressed(void) {
    /* The system is asked at the start, and for two seconds after coming back from the LiveArea: an old press can never start the game again. */
    static uint64_t next, until; static int started; uint64_t t = dgr_now_us();
    if (!started) { started = 1; until = t + 1; }
    else {
        if (t < next) return 0;
        next = t + 250000;
        SceAppMgrSystemEvent e; memset(&e, 0, sizeof e);
        for (int i = 0; i < 8 && sceAppMgrReceiveSystemEvent(&e) >= 0; i++) if (e.systemEvent == SCE_APPMGR_SYSTEMEVENT_ON_RESUME) { until = t + 2000000; break; }
        if (t >= until) return 0;
    }
#ifdef DGR_TEST_KEYS
    /* The emulator has no LiveArea: a file stands for the press. */
    if (sceIoRemove("ux0:data/DGRS00001/test-quick.txt") >= 0) { until = 0; return 1; }
#endif
    static SceAppUtilAppEventParam event; static char text[2048];
    memset(&event, 0, sizeof event);
    if (sceAppUtilReceiveAppEvent(&event) < 0 || event.type != FROM_LIVEAREA) return 0;
    memset(text, 0, sizeof text);
    int err = sceAppUtilAppEventParseLiveArea(&event, text); text[sizeof text - 1] = 0;
    dgr_log("quick start: LiveArea says \"%s\", 0x%08x", text, (unsigned)err);
    if (err < 0 || !strstr(text, "-play")) return 0;
    until = 0; return 1;
}

/* vita-elf-create writes about 4 KB after the code, before the next multiple of 64 KB where the data begin. When the code happens to end right
 * there it stops with "Cannot allocate ... segment 1 overlaps": this filler moves the end past it. Change its size if that happens again. */
__attribute__((used)) static const char filler[4096] = {1};
