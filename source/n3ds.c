//
// n3ds.c - platform layer for the Nintendo 3DS
//
// Replaces ds.c of the DS original: start/exit, file access (SD card),
// input, timers, automap sub-screen and error display.
//

#include <3ds.h>
#include <citro3d.h>
#include <errno.h>
#include <malloc.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>

#include "n3ds.h"
#include "doomdef.h"
#include "d_main.h"
#include "z_zone.h"
#include "gx.h"
#include "gx_priv.h"

#define DATA_DIR    "sdmc:/3ds/doom64"

byte        bg_buffer[BGMAIN_WIDTH * BGMAIN_HEIGHT];
analog_t    i_analog;

static char     strbuffer[512];
static u32      sub_palette[256];
static u16      sub_pal15[256];
static int      loop_running = 1;
static FILE*    logfile = NULL;

static u64      time_base = 0;
static u64      timing_start = 0;
static int      linear_start_free_kb = 0;   // free linear memory after startup (see I_RamStats)

// ----------------------------------------------------------------------
// Log (log.txt next to the WAD) - very helpful for debugging
// ----------------------------------------------------------------------

void I_Log(const char* s, ...)
{
    va_list v;

    if(!logfile)
        return;

    va_start(v, s);
    vfprintf(logfile, s, v);
    va_end(v);

    fputc('\n', logfile);
    fflush(logfile);
}

// ----------------------------------------------------------------------
// Errors / text output
// ----------------------------------------------------------------------

static void WaitStartAndExit(void)
{
    while(aptMainLoop())
    {
        hidScanInput();

        if(hidKeysDown() & KEY_START)
            break;

        gspWaitForVBlank();
        gfxSwapBuffers();
    }

    I_MusicShutdown();

    if(logfile)
        fclose(logfile);

    gfxExit();
    exit(1);
}

void I_Error(const char* s, ...)
{
    va_list v;

    va_start(v, s);
    vsnprintf(strbuffer, sizeof(strbuffer), s, v);
    va_end(v);

    I_Log("ERROR: %s", strbuffer);

    // Release the GPU/framebuffer state of citro3d and set up the screens
    // again - otherwise the console framebuffer is NULL and the console
    // crashes itself (crash in consoleCls)
    C3D_Fini();
    gfxExit();
    gfxInitDefault();
    gfxSet3D(false);
    consoleInit(GFX_TOP, NULL);
    printf("\x1b[1;1HDOOM 64 - ERROR\n\n%s\n\nPress START to exit.\n", strbuffer);

    gfxFlushBuffers();
    WaitStartAndExit();
}

void I_Printf(const char* s, ...)
{
    va_list v;

    va_start(v, s);
    vsnprintf(strbuffer, sizeof(strbuffer), s, v);
    va_end(v);

    I_Log("%s", strbuffer);
}

void I_PrintWait(const char* s, ...)
{
    va_list v;

    va_start(v, s);
    vsnprintf(strbuffer, sizeof(strbuffer), s, v);
    va_end(v);

    I_Log("%s", strbuffer);
}

// ----------------------------------------------------------------------
// Files
// ----------------------------------------------------------------------

const char* I_FilePath(const char* file)
{
    static char fname[256];

    snprintf(fname, sizeof(fname), DATA_DIR "/%s", file);
    return fname;
}

int I_ReadFile(char const* name, byte** buffer)
{
    FILE* fp;

    errno = 0;

    if((fp = fopen(I_FilePath(name), "rb")))
    {
        size_t length;

        fseek(fp, 0, SEEK_END);
        length = ftell(fp);
        fseek(fp, 0, SEEK_SET);

        *buffer = Z_Malloc(length, PU_STATIC, 0);

        if(fread(*buffer, 1, length, fp) == length)
        {
            fclose(fp);
            return (int)length;
        }

        fclose(fp);
    }

    return -1;
}

long I_FileLength(FILE* handle)
{
    long savedpos;
    long length;

    savedpos = ftell(handle);

    fseek(handle, 0, SEEK_END);
    length = ftell(handle);
    fseek(handle, savedpos, SEEK_SET);

    return length;
}

int I_FileExists(char* filename)
{
    FILE* fstream;

    fstream = fopen(I_FilePath(filename), "r");

    if(fstream != NULL)
    {
        fclose(fstream);
        return 1;
    }
    else if(errno == EISDIR)
    {
        return 2;
    }

    return 0;
}

// ----------------------------------------------------------------------
// Start / exit
// ----------------------------------------------------------------------

void I_Init(void)
{
    osSetSpeedupEnable(true);       // New 3DS: 804 MHz + L2-Cache

    gfxInitDefault();
    gfxSet3D(false);

    mkdir("sdmc:/3ds", 0777);
    mkdir(DATA_DIR, 0777);

    logfile = fopen(DATA_DIR "/log.txt", "w");
    I_Log("Doom 64 3DS v%s - start (New 3DS: %s)", PORT_VERSION, "unknown");

    time_base = osGetTime();

    GX_Init();

    linear_start_free_kb = (int)(linearSpaceFree() / 1024);

    memset(sub_palette, 0, sizeof(sub_palette));
    memset(bg_buffer, 0, sizeof(bg_buffer));
    memset(&i_analog, 0, sizeof(i_analog));
}

void I_Quit(void)
{
    I_Shutdown();
    exit(0);
}

void I_Shutdown(void)
{
    // Stop the music thread first: it writes to the log and uses memory
    // that is freed here
    I_MusicShutdown();

    GX_Shutdown();
    gfxExit();

    if(logfile)
    {
        fclose(logfile);
        logfile = NULL;
    }
}

dboolean I_MainLoopRunning(void)
{
    if(!aptMainLoop())
        loop_running = 0;

    return loop_running;
}

// ----------------------------------------------------------------------
// Frames
// ----------------------------------------------------------------------

void I_StartFrame(void)
{
    GX_BeginFrame();
}

void I_FinishFrame(void)
{
    I_MusicPump();
    GX_EndFrame();
}

// ----------------------------------------------------------------------
// Input
//
// The engine works with DS key bits (DKEY_*). The 3DS keys are mapped to
// them (see the button table in the README); the Circle Pad and C-Stick
// additionally run as analog values in i_analog.
// ----------------------------------------------------------------------

static u32 ConvertKeys(u32 k)
{
    u32 d = 0;

    if(k & KEY_A)       d |= DKEY_A;
    if(k & KEY_SELECT)  d |= DKEY_SELECT;
    if(k & KEY_START)   d |= DKEY_START;
    if(k & KEY_DRIGHT)  d |= DKEY_RIGHT;
    if(k & KEY_DLEFT)   d |= DKEY_LEFT;
    if(k & KEY_DUP)     d |= DKEY_UP;
    if(k & KEY_DDOWN)   d |= DKEY_DOWN;
    if(k & KEY_X)       d |= DKEY_X;
    if(k & KEY_Y)       d |= DKEY_Y;

    // Fire is DKEY_B in the engine, on R and ZR. The physical B button is unused.
    if(k & (KEY_ZR | KEY_R)) d |= DKEY_B;
    if(k & KEY_ZL)      d |= DKEY_RUN;

    return d;
}

static float PadAxis(int v)
{
    const int dead = 15;
    float f;

    if(v > -dead && v < dead)
        return 0.0f;

    f = (float)v / 150.0f;

    if(f > 1.0f)
        f = 1.0f;
    else if(f < -1.0f)
        f = -1.0f;

    return f;
}

void I_StartTic(void)
{
    u32 keys;
    event_t ev;
    circlePosition cp;
    circlePosition cs;

    hidScanInput();

    if((keys = ConvertKeys(hidKeysDown())))
    {
        ev.type = ev_btndown;
        ev.data = keys;
        D_PostEvent(&ev);
    }

    if((keys = ConvertKeys(hidKeysUp())))
    {
        ev.type = ev_btnup;
        ev.data = keys;
        D_PostEvent(&ev);
    }

    if((keys = ConvertKeys(hidKeysHeld())))
    {
        ev.type = ev_btnheld;
        ev.data = keys;
        D_PostEvent(&ev);
    }

    hidCircleRead(&cp);
    hidCstickRead(&cs);

    // Circle Pad as digital directions in the menu (edge detection)
    u32 pad_cur = 0;
    {
        static u32 pad_prev = 0;
        u32 pad_dn, pad_up;
        u32 pad_now = 0;
        extern dboolean menuactive;

        if(menuactive)
        {
            if(cp.dy > 60)  pad_now |= DKEY_UP;
            if(cp.dy < -60) pad_now |= DKEY_DOWN;
            if(cp.dx < -60) pad_now |= DKEY_LEFT;
            if(cp.dx > 60)  pad_now |= DKEY_RIGHT;
        }

        pad_cur = pad_now;
        pad_dn = pad_now & ~pad_prev;
        pad_up = pad_prev & ~pad_now;
        pad_prev = pad_now;

        if(pad_dn)
        {
            ev.type = ev_btndown;
            ev.data = pad_dn;
            D_PostEvent(&ev);
        }
        if(pad_up)
        {
            ev.type = ev_btnup;
            ev.data = pad_up;
            D_PostEvent(&ev);
        }
    }

    // key repeat in the menu (hold left/right)
    {
        static u32 rep_prev = 0;
        static s64 rep_next[2];
        u32 rep_now = 0;
        s64 now = (s64)osGetTime();
        int i;

        if(menuactive)
        {
            rep_now = (ConvertKeys(hidKeysHeld()) | pad_cur) & (DKEY_LEFT | DKEY_RIGHT);

            // left and right at the same time: no repeat
            if(rep_now == (DKEY_LEFT | DKEY_RIGHT))
                rep_now = 0;
        }

        for(i = 0; i < 2; i++)
        {
            u32 bit = i ? DKEY_RIGHT : DKEY_LEFT;

            if(!(rep_now & bit))
                continue;

            if(!(rep_prev & bit))
                rep_next[i] = now + 350;
            else if(now >= rep_next[i])
            {
                rep_next[i] = now + 70;
                ev.type = ev_btndown;
                ev.data = bit;
                D_PostEvent(&ev);
            }
        }

        rep_prev = rep_now;
    }

    i_analog.move_x = PadAxis(cp.dx);
    i_analog.move_y = PadAxis(cp.dy);
    i_analog.look_x = PadAxis(cs.dx);
    i_analog.look_y = PadAxis(cs.dy);
}

// ----------------------------------------------------------------------
// Time
// ----------------------------------------------------------------------

int I_GetTimeTicks(void)
{
    return (int)(osGetTime() - time_base);
}

int I_GetTime(void)
{
    return (int)(((osGetTime() - time_base) * TICRATE) / 1000);
}

unsigned long long dbg_tk[4];
int dbg_n[4];

unsigned long long I_GetSysTick(void)
{
    return (unsigned long long)svcGetSystemTick();
}

int I_GetTimeMS(void)
{
    return (int)(osGetTime() - time_base);
}

void I_Sleep(uint32 ms)
{
    svcSleepThread((s64)ms * 1000000LL);
}

// The system functions for the application memory (osGetMemRegionUsed/Size)
// are not reliable (in Azahar the used part is larger than the total), so the
// two memory areas of the program are counted directly: the C heap and the
// linear memory. The linear memory only reports its free part; the part used
// since startup is the free amount after GX_Init minus the free amount now.
// What is allocated before that (vertex buffer, render targets) is not included.
void I_RamStats(int* heap_kb, int* linear_used_kb, int* linear_free_kb)
{
    *heap_kb = (int)(mallinfo().uordblks / 1024);
    *linear_free_kb = (int)(linearSpaceFree() / 1024);
    *linear_used_kb = linear_start_free_kb - *linear_free_kb;
}

void I_TimingStart(void)
{
    timing_start = svcGetSystemTick();
}

int I_TimingEnd(void)
{
    // microseconds since I_TimingStart
    return (int)((svcGetSystemTick() - timing_start) / (SYSCLOCK_ARM11 / 1000000));
}

// ----------------------------------------------------------------------
// Map (bottom screen). The engine draws into a 320x240 buffer with a
// palette (native resolution of the bottom screen); it is uploaded as a
// texture and drawn as a full-screen rectangle.
// ----------------------------------------------------------------------

void I_SetSubPalette(int index, int r, int g, int b)
{
    // RGBA8 with R in bits 24-31 (PICA RGBA8 order)
    sub_palette[index & 255] = ((u32)(r & 255) << 24) | ((u32)(g & 255) << 16) |
                               ((u32)(b & 255) << 8) | 0xFF;
    sub_pal15[index & 255] = (u16)(((r & 255) >> 3) | (((g & 255) >> 3) << 5) | (((b & 255) >> 3) << 10));
}

void I_ClearSubBG(void)
{
    memset(bg_buffer, 0, sizeof(bg_buffer));
}

dboolean I_DmaBGBusy(void)
{
    return false;
}

void I_RefreshBG(int update)
{
    gxtex_t* tex;
    int fresh = 0;

    // texture 512x256 (next power of two), map native 320x240, 8 bit + palette
    tex = GXTex_Find(GX_KEY(GXK_MISC, 1, 0));

    if(!tex)
    {
        tex = GXTex_Create8(GX_KEY(GXK_MISC, 1, 0), 512, 256, bg_buffer,
            BGMAIN_WIDTH, BGMAIN_HEIGHT, BGMAIN_WIDTH, sub_pal15, GXT_TRANS0_ALWAYS);
        fresh = 1;
    }

    if(!tex)
        return;

    if(update && !fresh)
        GXTex_Update8(tex, bg_buffer, BGMAIN_WIDTH, BGMAIN_HEIGHT, BGMAIN_WIDTH,
            sub_pal15, GXT_TRANS0_ALWAYS);

    if(update || fresh)
        memset(bg_buffer, 0, sizeof(bg_buffer));

    GX_BeginBottom();
    GX_PolyFormat(POLY_ALPHA(31) | POLY_CULL_NONE);
    GX_Texture(tex, GXT_CLAMP_S | GXT_CLAMP_T);
    GX_ColorRGB(255, 255, 255);

    GX_Begin(GX_QUADS);
    GX_TexCoord(0.0f, 0.0f);
    GX_Vertex2(0.0f, 0.0f);
    GX_TexCoord(0.0f, (float)BGMAIN_HEIGHT);
    GX_Vertex2(0.0f, (float)BGMAIN_HEIGHT);
    GX_TexCoord((float)BGMAIN_WIDTH, (float)BGMAIN_HEIGHT);
    GX_Vertex2((float)BGMAIN_WIDTH, (float)BGMAIN_HEIGHT);
    GX_TexCoord((float)BGMAIN_WIDTH, 0.0f);
    GX_Vertex2((float)BGMAIN_WIDTH, 0.0f);
    GX_End();
}

// ----------------------------------------------------------------------
// Loading screen (blocking)
// ----------------------------------------------------------------------

void I_ShowLoading(const byte* indexed, int w, int h, const uint16* pal, int x, int y)
{
    gxtex_t* tex;
    int tw = 1;
    int th = 1;

    while(tw < w)
        tw <<= 1;
    while(th < h)
        th <<= 1;

    if(tw < 8)
        tw = 8;
    if(th < 8)
        th = 8;

    tex = GXTex_Create8(GX_KEY(GXK_MISC, 2, 0), tw, th, indexed, w, h, w, pal, GXT_TRANS0_NEVER);

    // The key is fixed: always set the contents (image and palette) anew
    if(tex && GXTex_Width(tex) == tw && GXTex_Height(tex) == th)
        GXTex_Update8(tex, indexed, w, h, w, pal, GXT_TRANS0_NEVER);

    GX_BeginFrame();
    GX_SetClearColor(0);
    GX_Begin2DCenter();
    GX_PolyFormat(POLY_ALPHA(31) | POLY_CULL_NONE);

    if(tex)
    {
        GX_Texture(tex, GXT_CLAMP_S | GXT_CLAMP_T);
        GX_ColorRGB(255, 255, 255);

        GX_Begin(GX_QUADS);
        GX_TexCoord(0.0f, 0.0f);
        GX_Vertex2((float)x, (float)y);
        GX_TexCoord(0.0f, (float)h);
        GX_Vertex2((float)x, (float)(y + h));
        GX_TexCoord((float)w, (float)h);
        GX_Vertex2((float)(x + w), (float)(y + h));
        GX_TexCoord((float)w, 0.0f);
        GX_Vertex2((float)(x + w), (float)y);
        GX_End();
    }

    GX_EndFrame();
}

// ----------------------------------------------------------------------
// Program start
// ----------------------------------------------------------------------

extern void D_DoomMain(void);

int main(int argc, char** argv)
{
    (void)argc;
    (void)argv;

    D_DoomMain();
    I_Shutdown();

    return 0;
}
