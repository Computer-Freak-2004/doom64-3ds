#ifndef __N3DS_H__
#define __N3DS_H__

//
// Platform header for the Nintendo 3DS port. Deliberately WITHOUT libctru/citro3d
// includes: the engine files only see this slim interface. The 3DS-specific
// includes stay in n3ds.c, gx.c, gx_tex.c and n3ds_snd.c.
//

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <stdarg.h>
#include <strings.h>
#include <math.h>
#include <ctype.h>

#include "doomtype.h"

// Port version, set in the Makefile (APP_VERSION)
#ifndef PORT_VERSION
#define PORT_VERSION "dev"
#endif

// ----------------------------------------------------------------------
// DS relics that have no meaning on the 3DS
// ----------------------------------------------------------------------
#define ITCM_CODE
#define DTCM_DATA
#define I_CheckGFX()    ((void)0)

#define SHORT(x)        (x)
#define LONG(x)         (x)

// ----------------------------------------------------------------------
// Colors (identical to libnds, so existing constants stay valid)
//   RGB15  : 5 bits per channel, red in the lower bits (BGR555)
//   ARGB16 : like RGB15, alpha (5 bits) from bit 15
// ----------------------------------------------------------------------
#define RGB15(r, g, b)      ((r) | ((g) << 5) | ((b) << 10))
#define RGB8(r, g, b)       RGB15((r) >> 3, (g) >> 3, (b) >> 3)
// 8 bits per channel (for GX_Color24): the light colors keep their full precision (the
// 15-bit colors of the DS gave visible steps in the light of walls, floors and sprites)
#define RGB24(r, g, b)      ((r) | ((g) << 8) | ((b) << 16))
#define ARGB16(a, r, g, b)  (((a) << 15) | (r) | ((g) << 5) | ((b) << 10))

// ----------------------------------------------------------------------
// Polygon flags (same bit layout as libnds)
// ----------------------------------------------------------------------
#define POLY_ALPHA(n)           ((n) << 16)
#define POLY_ID(n)              ((n) << 24)
#define POLY_CULL_NONE          (3 << 6)
// Hardware: bit 6 = draw back faces, bit 7 = draw front faces.
// The name states the side that is discarded.
#define POLY_CULL_FRONT         (1 << 6)
#define POLY_CULL_BACK          (2 << 6)
#define POLY_MODULATION         0
#define POLY_FOG                (1 << 15)
#define POLY_NEW_DEPTH          (1 << 11)
#define POLY_DEPTHTEST_EQUAL    (1 << 14)
// Not in libnds: the color is added to the pixels below (light effect planes). With
// POLY_DEPTHTEST_EQUAL it is laid over a surface that was drawn before.
#define POLY_ADDITIVE           (1 << 12)

// ----------------------------------------------------------------------
// Keys. n3ds.c translates the 3DS input into these bits: one bit per physical
// button (the menu uses them directly), plus the touch buttons. In the game the
// buttons are looked up through the button assignment (m_bindmask, see m_main.c).
// The Circle Pad and C-Stick run as analog values in i_analog instead.
// ----------------------------------------------------------------------
#define DKEY_A          (1 << 0)
#define DKEY_B          (1 << 1)
#define DKEY_SELECT     (1 << 2)
#define DKEY_START      (1 << 3)
#define DKEY_RIGHT      (1 << 4)
#define DKEY_LEFT       (1 << 5)
#define DKEY_UP         (1 << 6)
#define DKEY_DOWN       (1 << 7)
#define DKEY_R          (1 << 8)
#define DKEY_L          (1 << 9)
#define DKEY_X          (1 << 10)
#define DKEY_Y          (1 << 11)
#define DKEY_ZR         (1 << 12)   // New 3DS only
#define DKEY_ZL         (1 << 13)   // New 3DS only
#define DKEY_SLOT1      (1 << 17)   // touch buttons 1-8: select a weapon directly
#define DKEY_SLOTS      (0xFF << 17)
#define DKEY_MAPTOGGLE  (1 << 25)   // touch button: map on/off

// ----------------------------------------------------------------------
// Platform functions
// ----------------------------------------------------------------------
void        I_Init(void);
void        I_Shutdown(void);
void        I_Error(const char *s, ...);
void        I_Quit(void);
void        I_Printf(const char *s, ...);
void        I_Log(const char *s, ...);
// Short notices for the player about missing sound or music, shown in the Volume
// menu at the slider. One line is at most 32 characters.
#define NOTICE_SOUND    0
#define NOTICE_MUSIC    1
#define NUM_NOTICES     2
void        I_SetNotice(int which, const char *text);
const char* I_GetNotice(int which);     // NULL if there is nothing to report
int         I_IsNew3DS(void);   // 1 = New 3DS (also a simulated Old 3DS), 0 = Old 3DS
void        I_StartTic(void);
int         I_GetTime(void);            // tics (30 Hz) since the start
int         I_GetTimeMS(void);          // milliseconds since the start
int         I_GetTimeTicks(void);       // the same as I_GetTimeMS (used by the old DS timing code)
unsigned long long I_GetSysTick(void);   // 268.11 MHz
// RAM use for the developer stats (all in KB): C heap used and total,
// linear memory used and total
void        I_RamStats(int* heap_used_kb, int* heap_total_kb, int* linear_used_kb, int* linear_total_kb);
dboolean    I_MainLoopRunning(void);
dboolean    I_AnyInput(void);           // a button, the Circle Pad, C-Stick or touch screen is used

void        I_StartFrame(void);
void        I_FinishFrame(void);
unsigned    I_FrameNumber(void);    // number of the current frame (changes with every I_StartFrame)

const char* I_FilePath(const char* file);
int         I_ReadFile(char const* name, byte** buffer);
long        I_FileLength(FILE *handle);
int         I_FileExists(char *filename);

// Analog input (-1.0 .. 1.0), evaluated by G_BuildTiccmd
typedef struct
{
    float   move_x;     // Circle Pad  (strafe)
    float   move_y;     // Circle Pad  (forward/back)
    float   look_x;     // C-Stick     (turn)
    float   look_y;
    float   touch_x;    // touch screen: pixels dragged to the right since the last tic (turn)
    float   gyro_x;     // gyro: degrees turned to the left since the last tic (used up by G_BuildTiccmd)
} analog_t;

extern analog_t i_analog;

// Touch buttons on the bottom screen: one row along the lower edge below the level
// text, from left to right: weapons 1-8 and map on/off (9 x 35 pixels, centered).
// The map stays visible everywhere else; dragging anywhere else on the screen turns.
#define TOUCH_BTN_COUNT     9
#define TOUCH_BTN_X0        2
#define TOUCH_BTN_W         35
#define TOUCH_BTN_Y0        208
#define TOUCH_BTN_H         32

// Timing for the developer statistics (devparm)
void        I_TimingStart(void);
int         I_TimingEnd(void);
#define cpuStartTiming(n)       I_TimingStart()
#define cpuEndTiming()          I_TimingEnd()
#define timerTicks2msec(x)      (x)

void        I_SetSubPalette(int index, int r, int g, int b);
void        I_RefreshBG(void);
void        I_ClearSubBG(void);
// Map in map units, turned/moved/scaled by the GPU (fixed point values as int: fixed_t is
// not known here). Walls: built when they change (see GX_WallsBegin). Marks (player arrow,
// things): every frame after I_RefreshBG, between I_MapMarksBegin and I_MapMarksEnd.
int         I_MapWallsBegin(int scale);
int         I_AddMapWall(int x0, int y0, int x1, int y1, int c);
int         I_AppendMapWall(int x0, int y0, int x1, int y1, int c);
void        I_MapWallColor(int n, int c);
void        I_MapWallsEnd(void);
void        I_SetMapView(const float* m);
void        I_MapMarksBegin(void);
void        I_AddMapThing(int x, int y, int cosine, int sine, int filled, int c);
void        I_MapMarksEnd(void);

// Loading screen (blocking, renders a frame immediately)
void        I_ShowLoading(const byte* indexed, int w, int h, const uint16* pal,
                          int x, int y);

// Sound effects (n3ds_snd.c)
void        I_SoundInit(void);
void        I_SoundShutdown(void);
int         I_SoundReady(void);
int         I_SoundPlay(int sfx_id, const void* pcm16, int bytes, int rate,
                        int volume, int pan, dboolean loop);
void        I_SoundKill(int handle);

// Music (n3ds_mus.c)
void        I_MusicInit(void);
void        I_MusicPlay(const void* midi, int length);
void        I_MusicStop(void);
void        I_MusicPump(void);
void        I_MusicSetVolume(float percent);
void        I_MusicShutdown(void);
void        I_MusicStats(int* avg_us, int* max_us, int* voices, int* sf2_kb);

// libnds helper functions used by the engine
#define SCREEN_HEIGHT   192     // DS screen height, still used by the finale text

#define stricmp         strcasecmp
#define strnicmp        strncasecmp

static inline int div32(int num, int den)
{
    return num / den;
}

static inline unsigned sqrt32(unsigned a)
{
    return (unsigned)sqrt((double)a);
}

// libnds: fixed-point division (20.12)
static inline int divf32(int num, int den)
{
    return (int)((((int64_t)num) << 12) / den);
}

#endif // __N3DS_H__
