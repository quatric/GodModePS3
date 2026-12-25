/* Text input with the system's on-screen keyboard. See swkbd.h. */
#include <string.h>
#include <unistd.h>
#include <sys/memory.h>
#include <sysmodule/sysmodule.h>
#include <sysutil/osk.h>
#include <sysutil/sysutil.h>
#include <whb/proc.h>

#include "screen.h"
#include "swkbd.h"
#include "system.h"

#define MAX_CHARS 255

static volatile bool done, unloaded;

static void on_osk(uint64_t event)
{
    if (event == SYSUTIL_OSK_DONE)
        done = true;
    else if (event == SYSUTIL_OSK_UNLOADED)
        unloaded = true;
}

static void widen(u16 *out, const char *s, int max)
{
    int n = 0;
    while (*s && n < max) {
        unsigned c = (unsigned char)*s++;
        if (c >= 0xE0 && (s[0] & 0xC0) == 0x80 && (s[1] & 0xC0) == 0x80) {
            c = (c & 15) << 12 | (s[0] & 63) << 6 | (s[1] & 63);
            s += 2;
        } else if (c >= 0xC0 && (s[0] & 0xC0) == 0x80) {
            c = (c & 31) << 6 | (s[0] & 63);
            s++;
        }
        out[n++] = (u16)c;
    }
    out[n] = 0;
}

static void narrow(char *out, const u16 *s, int max)
{
    int n = 0;
    for (; *s; s++) {
        unsigned c = *s;
        int need = c < 0x80 ? 1 : c < 0x800 ? 2 : 3;
        if (n + need >= max) break;
        if (need == 1) {
            out[n++] = (char)c;
        } else if (need == 2) {
            out[n++] = (char)(0xC0 | c >> 6);
            out[n++] = (char)(0x80 | (c & 63));
        } else {
            out[n++] = (char)(0xE0 | c >> 12);
            out[n++] = (char)(0x80 | (c >> 6 & 63));
            out[n++] = (char)(0x80 | (c & 63));
        }
    }
    out[n] = '\0';
}

int swkbd_input(const char *hint, char *buf, int maxlen)
{
    static u16 title[128], text[MAX_CHARS + 1], result[MAX_CHARS + 1];
    sys_mem_container_t mem;
    oskInputFieldInfo field;
    oskParam param;
    oskCallbackReturnParam ret;
    int r = -1;

    sysModuleLoad(SYSMODULE_SYSUTIL);
    if (sysMemContainerCreate(&mem, 4 * 1024 * 1024) != 0) return -1;
    widen(title, hint ? hint : "", 127);
    widen(text, buf, MAX_CHARS);
    memset(result, 0, sizeof(result));
    memset(&field, 0, sizeof(field));
    field.message = title;
    field.startText = text;
    field.maxLength = maxlen - 1 < MAX_CHARS ? maxlen - 1 : MAX_CHARS;
    memset(&param, 0, sizeof(param));
    param.allowedPanels = OSK_PANEL_TYPE_DEFAULT;
    param.firstViewPanel = OSK_PANEL_TYPE_ALPHABET;
    param.prohibitFlags = OSK_PROHIBIT_RETURN;

    done = unloaded = false;
    sys_set_osk_handler(on_osk);
    oskSetInitialInputDevice(OSK_DEVICE_PAD);
    oskSetKeyLayoutOption(OSK_10KEY_PANEL | OSK_FULLKEY_PANEL);
    oskSetLayoutMode(OSK_LAYOUTMODE_HORIZONTAL_ALIGN_CENTER | OSK_LAYOUTMODE_VERTICAL_ALIGN_BOTTOM);
    if (oskLoadAsync(mem, &param, &field) == 0) {
        while (!done && WHBProcIsRunning())
            screen_vsync();
        if (!done) oskAbort();
        memset(&ret, 0, sizeof(ret));
        ret.len = MAX_CHARS;
        ret.str = result;
        if (oskUnloadAsync(&ret) == 0) {
            for (int i = 0; !unloaded && i < 600; i++)
                screen_vsync();
            r = ret.res == OSK_OK && done ? 1 : 0;
        }
    }
    sys_set_osk_handler(NULL);
    sysMemContainerDestroy(mem);
    if (r == 1) narrow(buf, result, maxlen);
    return r;
}
