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
#include <math.h>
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

analog_t    i_analog;

static char     strbuffer[512];
static u32      sub_palette[256];
static int      loop_running = 1;
static FILE*    logfile = NULL;

static u64      time_base = 0;
static u64      timing_start = 0;
static int      linear_total_kb = 0;        // size of the linear memory, taken at startup (see I_RamStats)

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
    consoleInit(GFX_BOTTOM, NULL);      // the text is on the bottom screen
    printf("\x1b[1;1HDOOM 64 - ERROR\n\n%s\n\nPress START to exit.\n", strbuffer);

    gfxFlushBuffers();
    WaitStartAndExit();
}

static const char* notices[2];

void I_SetNotice(int which, const char* text)
{
    if(which < 0 || which > 1)
        return;

    notices[which] = text;      // a string constant
    I_Log("Notice: %s", text);
}

const char* I_GetNotice(int which)
{
    return (which >= 0 && which <= 1) ? notices[which] : NULL;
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

// Size of the linear memory (GPU/DSP data). libctru gives it 32 MB by default and the
// heap gets the rest. An Old 3DS has 64 MB in total, so the heap of 30 MB cannot hold the
// WAD (18 MB) and the SoundFont (14 MB) together. 22 MB are enough for the renderer
// (about 11 MB) and the textures (the texture budget is 60% of the free linear memory); the
// heap gets the other 10 MB (about 40 MB on an Old 3DS, a New 3DS has far more). The log
// shows the resulting sizes at startup.
u32 __ctru_linear_heap_size = 22 * 1024 * 1024;

static int device_is_new = 0;

int I_IsNew3DS(void)
{
    return device_is_new;
}

// Writes the model and the memory to the log, so that every log from a different
// device can be compared at a glance. An Old 3DS has less memory. Luma3DS only lowers
// the clock when it simulates an Old 3DS on a New 3DS, so the model stays "New 3DS" then.
static void LogDevice(void)
{
    bool is_new = false;

    if(R_FAILED(APT_CheckNew3DS(&is_new)))
        I_Log("Device: model unknown (APT_CheckNew3DS failed)");
    else
        I_Log("Device: %s 3DS", is_new ? "New" : "Old");

    device_is_new = is_new;

    I_Log("Memory: application region %u KB (free %u KB), heap %u KB, linear free %u KB",
        (unsigned)(osGetMemRegionSize(MEMREGION_APPLICATION) >> 10),
        (unsigned)(osGetMemRegionFree(MEMREGION_APPLICATION) >> 10),
        (unsigned)(envGetHeapSize() >> 10),
        (unsigned)(linearSpaceFree() >> 10));
}

void I_Init(void)
{
    osSetSpeedupEnable(true);       // New 3DS: 804 MHz + L2-Cache

    gfxInitDefault();
    gfxSet3D(false);

    // Before the first allocation linearSpaceFree() reports 0, so the size of the linear
    // memory is taken here (after the frame buffers of libctru, before the renderer).
    linear_total_kb = (int)(linearSpaceFree() / 1024);

    mkdir("sdmc:/3ds", 0777);
    mkdir(DATA_DIR, 0777);

    logfile = fopen(DATA_DIR "/log.txt", "w");
    I_Log("Doom 64 3DS v%s - start", PORT_VERSION);
    LogDevice();

    time_base = osGetTime();

    GX_Init();

    memset(sub_palette, 0, sizeof(sub_palette));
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

extern u32 gx_frame;    // gx.c

unsigned I_FrameNumber(void)
{
    return (unsigned)gx_frame;
}

void I_FinishFrame(void)
{
    I_MusicPump();
    GX_EndFrame();
}

// ----------------------------------------------------------------------
// Input
//
// Every physical button has its own engine key bit (DKEY_*). What a button does
// in the game is decided by the button assignment (see m_main.c), in the menu the
// buttons have fixed meanings. The Circle Pad and C-Stick additionally run as
// analog values in i_analog.
// ----------------------------------------------------------------------

static u32 ConvertKeys(u32 k)
{
    u32 d = 0;

    if(k & KEY_A)       d |= DKEY_A;
    if(k & KEY_B)       d |= DKEY_B;
    if(k & KEY_X)       d |= DKEY_X;
    if(k & KEY_Y)       d |= DKEY_Y;
    if(k & KEY_L)       d |= DKEY_L;
    if(k & KEY_R)       d |= DKEY_R;
    if(k & KEY_ZL)      d |= DKEY_ZL;
    if(k & KEY_ZR)      d |= DKEY_ZR;
    if(k & KEY_SELECT)  d |= DKEY_SELECT;
    if(k & KEY_START)   d |= DKEY_START;
    if(k & KEY_DRIGHT)  d |= DKEY_RIGHT;
    if(k & KEY_DLEFT)   d |= DKEY_LEFT;
    if(k & KEY_DUP)     d |= DKEY_UP;
    if(k & KEY_DDOWN)   d |= DKEY_DOWN;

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

// Gyro aiming (Controls menu: Gyro): turning the console turns the view. The angle is the
// measured rotation speed times the time since the last call, collected in i_analog.gyro_x
// until G_BuildTiccmd uses it. The sensor is only switched on while the option is on.
// Which of the three gyro axes is the vertical one depends on how the console is held, the
// settings file has `gyroaxis` (0 = x, 1 = y, 2 = z) and `gyroinvert` for that.
// The gyro button is assigned in Options > Controls > Remap Buttons.
static void UpdateGyro(void)
{
    extern int m_gyro, m_gyrostrength, m_gyroaxis, m_gyroinvert;
    extern dboolean menuactive;
    // The strength slider (Controls menu), 0..32: turning speed from low to high
    static const float gain_low = 4.5f;
    static const float gain_high = 12.0f;
    static int enabled = 0;
    static float dps_coeff = 14.375f;       // raw value per degree per second
    static float bias = 0.0f;               // rest value of the sensor (dps), follows slowly
    static u64 last_tick = 0;
    angularRate rate;
    float raw, dps, dt;
    u64 now;

    if(m_gyro == 0)
    {
        if(enabled)
        {
            HIDUSER_DisableGyroscope();
            enabled = 0;
        }

        i_analog.gyro_x = 0.0f;
        return;
    }

    if(!enabled)
    {
        float coeff = 0.0f;

        if(R_FAILED(HIDUSER_EnableGyroscope()))
        {
            m_gyro = 0;
            return;
        }

        if(R_SUCCEEDED(HIDUSER_GetGyroscopeRawToDpsCoefficient(&coeff)) && coeff > 1.0f)
            dps_coeff = coeff;

        enabled = 1;
        last_tick = 0;
    }

    now = svcGetSystemTick();

    if(last_tick == 0)
    {
        last_tick = now;
        return;
    }

    dt = (float)(now - last_tick) / (float)SYSCLOCK_ARM11;
    last_tick = now;

    if(dt > 0.1f)
        dt = 0.1f;

    hidGyroRead(&rate);
    raw = (float)(m_gyroaxis == 1 ? rate.y : (m_gyroaxis == 2 ? rate.z : rate.x));
    dps = raw / dps_coeff;

    // while the console lies still the value is the rest value: follow it slowly
    if(fabsf(dps - bias) < 2.0f)
        bias += (dps - bias) * 0.02f;

    dps -= bias;

    if(fabsf(dps) < 0.4f)
        dps = 0.0f;

    if(m_gyroinvert)
        dps = -dps;

    // only collected while playing, and only while the gyro button is held (so the console can
    // be turned back without turning the view); no button assigned = always
    if(menuactive || gamestate != GS_LEVEL ||
        (m_bindmask[ACT_GYRO] && !(ConvertKeys(hidKeysHeld()) & m_bindmask[ACT_GYRO])))
        i_analog.gyro_x = 0.0f;
    else
        i_analog.gyro_x += dps * dt * (gain_low + (gain_high - gain_low) * (float)m_gyrostrength / 32.0f);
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

    // Key repeat in the menu: a direction that is held repeats after a short delay
    {
        static const u32 rep_bits[4] = { DKEY_LEFT, DKEY_RIGHT, DKEY_UP, DKEY_DOWN };
        static u32 rep_prev = 0;
        static s64 rep_next[4];
        u32 rep_now = 0;
        s64 now = (s64)osGetTime();
        int i;

        if(menuactive)
        {
            rep_now = (ConvertKeys(hidKeysHeld()) | pad_cur) &
                (DKEY_LEFT | DKEY_RIGHT | DKEY_UP | DKEY_DOWN);

            // opposite directions at the same time cancel each other
            if((rep_now & (DKEY_LEFT | DKEY_RIGHT)) == (DKEY_LEFT | DKEY_RIGHT))
                rep_now &= ~(DKEY_LEFT | DKEY_RIGHT);

            if((rep_now & (DKEY_UP | DKEY_DOWN)) == (DKEY_UP | DKEY_DOWN))
                rep_now &= ~(DKEY_UP | DKEY_DOWN);
        }

        for(i = 0; i < 4; i++)
        {
            u32 bit = rep_bits[i];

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

    UpdateGyro();

    // Touch screen, only while playing (not in the menu): a touch that starts on a
    // button holds that button (weapons 1-8, map on/off), a touch that starts anywhere
    // else turns by the distance dragged. The decision is made when the finger goes
    // down, so sliding over a button does not press it.
    {
        static u32 touch_prev = 0;      // button bits held by the touch in the last call
        static u32 touch_mode = 0;      // button bits of the current touch, 0 = turning
        static int touch_lastx = 0;
        static int touch_active = 0;    // a touch that began while playing is going on
        extern dboolean menuactive;
        u32 touch_now = 0;
        u32 touch_dn, touch_up;

        i_analog.touch_x = 0.0f;

        if(!menuactive && gamestate == GS_LEVEL && (hidKeysHeld() & KEY_TOUCH))
        {
            touchPosition tp;

            hidTouchRead(&tp);

            // A finger that is already down when the game starts looking at it (e.g. it
            // came from the menu) is treated as a new touch, so there is no stale position
            // that would cause a jump.
            if(!touch_active || (hidKeysDown() & KEY_TOUCH))
            {
                touch_active = 1;
                touch_mode = 0;
                touch_lastx = tp.px;

                if(tp.py >= TOUCH_BTN_Y0 && tp.px >= TOUCH_BTN_X0)
                {
                    int n = (tp.px - TOUCH_BTN_X0) / TOUCH_BTN_W;

                    if(n < TOUCH_BTN_COUNT - 1)
                        touch_mode = DKEY_SLOT1 << n;
                    else if(n == TOUCH_BTN_COUNT - 1)
                        touch_mode = DKEY_MAPTOGGLE;
                }
            }

            if(touch_mode)
                touch_now = touch_mode;
            else
            {
                i_analog.touch_x = (float)(tp.px - touch_lastx);
                touch_lastx = tp.px;
            }
        }
        else
        {
            touch_active = 0;
        }

        touch_dn = touch_now & ~touch_prev;
        touch_up = touch_prev & ~touch_now;
        touch_prev = touch_now;

        if(touch_dn)
        {
            ev.type = ev_btndown;
            ev.data = touch_dn;
            D_PostEvent(&ev);
        }
        if(touch_up)
        {
            ev.type = ev_btnup;
            ev.data = touch_up;
            D_PostEvent(&ev);
        }
    }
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
// two memory areas of the program are counted directly: the C heap (malloc) and
// the linear memory (what the GPU and DSP read). The heap size is known, for the
// linear memory only the free part can be asked: it is the free amount at startup
// (after gfxInitDefault, see I_Init) minus the free amount now.
void I_RamStats(int* heap_used_kb, int* heap_total_kb, int* linear_used_kb, int* linear_total_kb_out)
{
    *heap_used_kb = (int)(mallinfo().uordblks / 1024);
    *heap_total_kb = (int)(envGetHeapSize() / 1024);
    *linear_total_kb_out = linear_total_kb;
    *linear_used_kb = linear_total_kb - (int)(linearSpaceFree() / 1024);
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
}

void I_ClearSubBG(void)
{
    GX_LinesClear();
}

// Adds a line to the map (target pixels, c = color of the sub palette)
void I_AddMapLine(int x0, int y0, int x1, int y1, int c)
{
    u32 col = sub_palette[c & 255];

    GX_LineAdd(x0, y0, x1, y1, (int)(col >> 24), (int)((col >> 16) & 255), (int)((col >> 8) & 255));
}

// Draws the lines of the map on the bottom screen (every frame)
void I_RefreshBG(void)
{
    GX_BeginBottom();
    GX_LinesDraw();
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
