#include <stdint.h>
#include "ds.h"
#include "doomtype.h"
#include "d_main.h"
#include "z_zone.h"
#include "r_local.h"
#include "w_wad.h"
#include "p_local.h"
#include "g_game.h"
#include "s_sound.h"
#include "st_main.h"

gameaction_t    gameaction;
gamestate_t     gamestate;
skill_t         gameskill;
int             gamemap;
int             nextmap;
int             gametic         = 0;
int             validcount      = 1;
int             totalkills      = 0;
int             totalsecret     = 0;
int             totalitems      = 0;
int             consoleplayer   = 0;
int             leveltime       = 0;
int             compatflags     = 0;
dboolean        nomonsters      = false;
dboolean        lockmonsters    = false;
dboolean        netgame         = false;
dboolean        respawnmonsters = false;
dboolean        respawnspecials = false;
dboolean        fastparm        = false;    // checkparm of -fast
dboolean        respawnparm     = false;    // checkparm of -respawn
dboolean        respawnitem     = false;    // checkparm of -respawnitem
skill_t         startskill;
int             startmap;
dboolean        paused          = false;
dboolean        nolights        = false;
dboolean        devparm         = false;
int             dsvertices      = 0;
int             dspolygons      = 0;
int             gfxdmasize      = 0;

player_t players[MAXPLAYERS];
dboolean playeringame[MAXPLAYERS];
ticcmd_t netcmds[MAXPLAYERS][BACKUPTICS];

int maketic = 0;
int ticdup = 0;
int skiptics = 0;
fixed_t offsetms = 0;

static int      pagetic;
static int      splashstage;
static int      screenalpha;
static dboolean splashwait;

static int      cred_step;      // credits screen (after the title screen was idle)
static int      cred_next;
static int      cred_alpha1;
static int      cred_alpha2;
static int      cred_tic;

//
// D_Printf
//

void D_Printf(const char *s, ...)
{
    static char msg[100];
    va_list	va;
    
    va_start(va, s);
    vsprintf(msg, s, va);
    va_end(va);
    
    players[consoleplayer].message = msg;
}

//
// datoi
//

int datoi(const char *str)
{
    int val;
    int sign;
    int c;
    
    if (*str == '-')
    {
        sign = -1;
        str++;
    }
    else
        sign = 1;
    
    val = 0;
    
    // check for hex
    
    if(str[0] == '0' && (str[1] == 'x' || str[1] == 'X'))
    {
        str += 2;
        while (1)
        {
            c = *str++;
            if(c >= '0' && c <= '9')
                val = (val<<4) + c - '0';
            else if(c >= 'a' && c <= 'f')
                val = (val<<4) + c - 'a' + 10;
            else if(c >= 'A' && c <= 'F')
                val = (val<<4) + c - 'A' + 10;
            else
                return val*sign;
        }
    }
    
    // check for character
    
    if(str[0] == '\'')
        return sign * str[1];
    
    // assume decimal
    
    while(1)
    {
        c = *str++;
        if(c <'0' || c > '9')
            return val*sign;
        
        val = val*10 + c - '0';
    }
    
    return 0;
}

//
// datof
//

float datof(char *str)
{
    double	val;
    int		sign;
    int		c;
    int		decimal, total;
    
    if(*str == '-')
    {
        sign = -1;
        str++;
    }
    else
        sign = 1;
    
    val = 0;
    
    // check for hex
    if(str[0] == '0' && (str[1] == 'x' || str[1] == 'X'))
    {
        str += 2;
        while(1)
        {
            c = *str++;
            if(c >= '0' && c <= '9')
                val = (val*16) + c - '0';
            else if(c >= 'a' && c <= 'f')
                val = (val*16) + c - 'a' + 10;
            else if(c >= 'A' && c <= 'F')
                val = (val*16) + c - 'A' + 10;
            else
                return (float)val*sign;
        }
    }
    
    // check for character
    if(str[0] == '\'')
        return (float)sign * str[1];
    
    // assume decimal
    decimal = -1;
    total = 0;
    while(1)
    {
        c = *str++;
        if(c == '.')
        {
            decimal = total;
            continue;
        }
        if(c <'0' || c > '9')
            break;
        val = val*10 + c - '0';
        total++;
    }
    
    if(decimal == -1)
        return (float)val*sign;
    
    while (total > decimal)
    {
        val /= 10;
        total--;
    }
    
    return (float)val*sign;
}

//
// dhtoi
//

int dhtoi(char* str)
{
	char *s;
	int num;

	num = 0;
	s = str;

	while(*s)
	{
		num <<= 4;
		if(*s >= '0' && *s <= '9')
			num += *s-'0';
		else if(*s >= 'a' && *s <= 'f')
			num += 10 + *s-'a';
		else if(*s >= 'A' && *s <= 'F')
			num += 10 + *s-'A';
        else
            return 0;
		s++;
	}

	return num;
}

//
// dfcmp
//

dboolean dfcmp(float f1, float f2)
{
    float precision = 0.00001f;
    if(((f1 - precision) < f2) && 
        ((f1 + precision) > f2))
    {
        return true;
    }
    else
    {
        return false;
    }
}

//
// M_ClearBox
//

void M_ClearBox (fixed_t *box)
{
    box[BOXTOP] = box[BOXRIGHT] = MININT;
    box[BOXBOTTOM] = box[BOXLEFT] = MAXINT;
}

//
// M_AddToBox
//

void M_AddToBox(fixed_t* box, fixed_t x, fixed_t y)
{
    if(x<box[BOXLEFT])
        box[BOXLEFT] = x;
    else if(x>box[BOXRIGHT])
        box[BOXRIGHT] = x;
    if(y<box[BOXBOTTOM])
        box[BOXBOTTOM] = y;
    else if(y>box[BOXTOP])
        box[BOXTOP] = y;
}

//
// M_Random
// Returns a 0-255 number
//

byte rndtable[256] = {
	0,   8, 109, 220, 222, 241, 149, 107,  75, 248, 254, 140,  16,  66 ,
	74,  21, 211,  47,  80, 242, 154,  27, 205, 128, 161,  89,  77,  36 ,
	95, 110,  85,  48, 212, 140, 211, 249,  22,  79, 200,  50,  28, 188 ,
	52, 140, 202, 120,  68, 145,  62,  70, 184, 190,  91, 197, 152, 224 ,
	149, 104,  25, 178, 252, 182, 202, 182, 141, 197,   4,  81, 181, 242 ,
	145,  42,  39, 227, 156, 198, 225, 193, 219,  93, 122, 175, 249,   0 ,
	175, 143,  70, 239,  46, 246, 163,  53, 163, 109, 168, 135,   2, 235 ,
	25,  92,  20, 145, 138,  77,  69, 166,  78, 176, 173, 212, 166, 113 ,
	94, 161,  41,  50, 239,  49, 111, 164,  70,  60,   2,  37, 171,  75 ,
	136, 156,  11,  56,  42, 146, 138, 229,  73, 146,  77,  61,  98, 196 ,
	135, 106,  63, 197, 195,  86,  96, 203, 113, 101, 170, 247, 181, 113 ,
	80, 250, 108,   7, 255, 237, 129, 226,  79, 107, 112, 166, 103, 241 ,
	24, 223, 239, 120, 198,  58,  60,  82, 128,   3, 184,  66, 143, 224 ,
	145, 224,  81, 206, 163,  45,  63,  90, 168, 114,  59,  33, 159,  95 ,
	28, 139, 123,  98, 125, 196,  15,  70, 194, 253,  54,  14, 109, 226 ,
	71,  17, 161,  93, 186,  87, 244, 138,  20,  52, 123, 251,  26,  36 ,
	17,  46,  52, 231, 232,  76,  31, 221,  84,  37, 216, 165, 212, 106 ,
	197, 242,  98,  43,  39, 175, 254, 145, 190,  84, 118, 222, 187, 136 ,
	120, 163, 236, 249 
};

int rndindex = 0;
int M_GetRandomState(void);
static int prndindex = 0;

//
// P_Random
//

int P_Random(void)
{
    prndindex = (prndindex+1)&0xff;
    return rndtable[prndindex];
}

//
// M_Random
//

int M_Random(void)
{
    rndindex = (rndindex+1)&0xff;
    return rndtable[rndindex];
}

//
// M_ClearRandom
//

void M_ClearRandom(void)
{
    rndindex = prndindex = 0;
}

//
// M_GetRandomState (checksum for save games)
//

int M_GetRandomState(void)
{
    return prndindex;
}

//
// M_SetRandomState (loading a save game)
//

void M_SetRandomState(int prnd, int rnd)
{
    prndindex = prnd & 0xff;
    rndindex = rnd & 0xff;
}

//
// P_RandomShift
//

int P_RandomShift(int shift)
{
    int rand = P_Random();
    return (rand - P_Random()) << shift;
}

//
// EVENT HANDLING
//
// Events are asynchronous inputs generally generated by the game user.
// Events can be discarded if no responder claims them
//
event_t events[MAXEVENTS];
int eventhead = 0;
int eventtail = 0;

//
// D_PostEvent
// Called by the I/O functions when input is detected
//

void D_PostEvent(event_t* ev)
{
    events[eventhead] = *ev;
    eventhead = (eventhead + 1) & (MAXEVENTS - 1);
}

//
// D_ProcessEvents
// Send all the events of the given timestamp down the responder chain
//
void D_ProcessEvents(void)
{
    event_t* ev;
    
    for(; eventtail != eventhead; eventtail = (eventtail + 1) & (MAXEVENTS - 1))
    {
        ev = &events[eventtail];

        if(M_Responder(ev))
            continue;               // menu ate the event

        G_Responder(ev);
    }
}

// durations in microseconds
int bsptic = 0;
int rendertic = 0;
int ptic = 0;

//
// D_GetLowTic
//

static int D_GetLowTic(void)
{
    // single player only (the DS network code is not part of this port)
    return maketic;
}

//
// D_GetAdjustedTime
//

static int D_GetAdjustedTime(void)
{
    int time_ms;

    time_ms = I_GetTimeMS();
    time_ms += (offsetms / FRACUNIT);

    return (time_ms * TICRATE) / 1000;
}

//
// D_PlayersInGame
// Returns true if there are currently any players in the game.
//

static dboolean D_PlayersInGame(void)
{
	int i;

	for(i = 0; i < MAXPLAYERS; ++i)
	{
        if(playeringame[i])
			return true;
	}

	return false;
}

//
// D_UpdateTiccmd
// Builds ticcmds for console player,
// sends out a packet
//

static int gametime = 0;

void D_UpdateTiccmd(void)
{
    int nowtime;
    int newtics;
    int i;
    int gameticdiv;

    // check time
    nowtime = D_GetAdjustedTime()/ticdup;
    newtics = nowtime - gametime;
    gametime = nowtime;

    if(skiptics <= newtics)
    {
		newtics -= skiptics;
		skiptics = 0;
    }
    else
    {
		skiptics -= newtics;
		newtics = 0;
    }

    // build new ticcmds for console player(s)
    gameticdiv = gametic/ticdup;

    for(i = 0; i < newtics; i++)
    {
		ticcmd_t cmd;

		I_StartTic();
		D_ProcessEvents();

        M_Ticker();
	
		// If playing single player, do not allow tics to buffer
        // up very far

        if((!netgame || demoplayback) && maketic - gameticdiv > 2)
            break;

        // Never go more than ~200ms ahead
        if(maketic - gameticdiv > 8)
            break;

		G_BuildTiccmd(&cmd);

        netcmds[consoleplayer][maketic % BACKUPTICS] = cmd;
		++maketic;
    }
}

//
// D_MiniLoop
//

//
// D_DrawFPS - frame rate on the bottom screen
//

static int  fps_frames = 0;
static int  fps_lasttime = 0;
static int  fps_shown = 0;
static unsigned long long acc_logic = 0, acc_draw = 0, acc_wait = 0;
// time in P_Drawer for the bottom screen map and the HUD (system ticks, filled in p_tick.c)
unsigned long long acc_map = 0, acc_mapdraw = 0, acc_hud = 0;
static int  ms_map = 0, ms_mapdraw = 0, ms_hud = 0;
static unsigned long long last_tk[4];
static int  ms_tk[4];
static float acc_gpu = 0;
static int  ms_gpu = 0;
static int  ms_logic = 0, ms_draw = 0, ms_wait = 0;   // in 1/10 ms per frame

static void D_DrawFPS(void)
{
    extern int m_showfps;
    int now = I_GetTimeMS();
    int k;

    fps_frames++;
    acc_gpu += GX_GpuMs();

    if(now - fps_lasttime >= 1000)
    {
        fps_shown = (fps_frames * 1000 + (now - fps_lasttime) / 2) / (now - fps_lasttime);

        if(fps_frames > 0)
        {
            // 268111 ticks = 1 ms; result in 1/10 ms per frame
            ms_logic = (int)((acc_logic * 10) / (268111ULL * (unsigned)fps_frames));
            ms_draw  = (int)((acc_draw  * 10) / (268111ULL * (unsigned)fps_frames));
            ms_wait  = (int)((acc_wait  * 10) / (268111ULL * (unsigned)fps_frames));
            ms_map   = (int)((acc_map   * 10) / (268111ULL * (unsigned)fps_frames));
            ms_mapdraw = (int)((acc_mapdraw * 10) / (268111ULL * (unsigned)fps_frames));
            ms_hud   = (int)((acc_hud   * 10) / (268111ULL * (unsigned)fps_frames));
        }

        if(fps_frames > 0)
            ms_gpu = (int)((acc_gpu * 10.0f) / (float)fps_frames);

        // the four steps of GX_EndFrame (see gx_tk)
        for(k = 0; k < 4; k++)
        {
            if(fps_frames > 0)
                ms_tk[k] = (int)(((gx_tk[k] - last_tk[k]) * 10) / (268111ULL * (unsigned)fps_frames));

            last_tk[k] = gx_tk[k];
        }

        acc_gpu = 0;
        acc_logic = acc_draw = acc_wait = acc_map = acc_mapdraw = acc_hud = 0;
        fps_frames = 0;
        fps_lasttime = now;
    }

    if(!m_showfps)
        return;

    GX_BeginBottom();
    ST_DrawMessage(6, 160, ARGB16(31, 31, 31, 31), "FPS %i", fps_shown);
}

//
// D_PrintDevStats - Developer Mode (Options > Debug), bottom screen.
// Durations in microseconds are set in p_tick.c / r_main.c, the GX numbers
// come from the last finished frame, per-frame averages from D_DrawFPS.
//

static void D_PrintDevStats(void)
{
    int verts = gx_prev_verts;
    int tris = gx_prev_verts / 3;
    int c = ARGB16(31, 0, 31, 0);
    extern int wad_ram_bytes;
    int heap, heap_total, linear_used, linear_total;
    int mus_avg, mus_max, mus_voices, sf2_kb;

    I_RamStats(&heap, &heap_total, &linear_used, &linear_total);
    I_MusicStats(&mus_avg, &mus_max, &mus_voices, &sf2_kb);

    GX_BeginBottom();

    // RAM used/total: C heap plus linear memory
    ST_DrawMessage(0, 0, c, "RAM: %i/%ikb", heap + linear_used, heap_total + linear_total);
    // used / total: C heap (WAD copy, SoundFont, zone memory) and linear memory
    // (GPU/DSP buffers: textures, sound)
    ST_DrawMessage(0, 8, c, "Heap %i/%ikb Linear %i/%ikb", heap, heap_total, linear_used, linear_total);
    // the two big data blocks held in RAM
    ST_DrawMessage(0, 16, c, "WAD: %ikb SF2: %ikb", wad_ram_bytes / 1024, sf2_kb);

    // everything allocated through the zone allocator (Static + Cache + Audio + ...)
    ST_DrawMessage(0, 32, c, "Zone: %ikb\n", Z_FreeMemory() >> 10);
    // Static: memory in use that is never freed (level data, tables); Cache: memory that
    // may be freed when needed (e.g. textures); Audio: memory in use for sound
    ST_DrawMessage(0, 40, c, "Static %ik Cache %ik Audio %ik\n",
        Z_TagUsage(PU_STATIC) >> 10, Z_TagUsage(PU_CACHE) >> 10, Z_TagUsage(PU_AUDIO) >> 10);

    // draw blocks sent to the GPU in the last frame; VRAM used/total (texture data)
    ST_DrawMessage(0, 56, c, "Batches: %i  VRAM: %i/%ikb\n", gx_prev_batches,
        GXTex_VramKB(), GXTex_VramKB() + GXTex_VramFreeKB());
    // vertices and triangles of the last frame
    ST_DrawMessage(0, 64, c, "Vertex: %i  Tris: %i\n", verts, tris);

    // Bsp: BSP walk (which walls and sectors are visible); Scene: turning them into vertices
    ST_DrawMessage(0, 80, c, "Bsp: %i.%ims Scene: %i.%ims\n",
        bsptic / 1000, (bsptic / 100) % 10, rendertic / 1000, (rendertic / 100) % 10);
    // game tic: one run of the game logic (30 Hz), last value
    ST_DrawMessage(0, 88, c, "Game tic: %i.%ims\n", ptic / 1000, (ptic / 100) % 10);
    // HUD: status bar; Map: bottom screen map in total, of which collecting the lines
    // (the rest is sending them to the GPU); all average per frame
    ST_DrawMessage(0, 96, c, "HUD: %i.%ims Map: %i.%i (draw %i.%i)\n",
        ms_hud / 10, ms_hud % 10, ms_map / 10, ms_map % 10, ms_mapdraw / 10, ms_mapdraw % 10);
    // GPU: drawing time of the last frame on the GPU, averaged over one second
    ST_DrawMessage(0, 104, c, "GPU: %i.%ims", ms_gpu / 10, ms_gpu % 10);
    // frame split: game logic, building the frame on the CPU, submitting it to the GPU
    ST_DrawMessage(0, 112, c, "Logic %i.%i Build %i.%i Submit %i.%i",
        ms_logic / 10, ms_logic % 10, ms_draw / 10, ms_draw % 10, ms_wait / 10, ms_wait % 10);
    // the submit step in detail: cache flush, wait for the GPU/vsync, draw commands, frame end
    ST_DrawMessage(0, 120, c, "Flush %i.%i Sync %i.%i Cmds %i.%i End %i.%i",
        ms_tk[0] / 10, ms_tk[0] % 10, ms_tk[1] / 10, ms_tk[1] % 10,
        ms_tk[2] / 10, ms_tk[2] % 10, ms_tk[3] / 10, ms_tk[3] % 10);

    // memory used by the floor/ceiling vertex cache
    ST_DrawMessage(0, 128, c, "Flat cache: %ikb", r_cache_kb);

    // music: rendering time per buffer, worst case of the last second, voices. The budget is
    // the length of one buffer: 31 ms, on the Old 3DS 38 ms (lower rate, see n3ds_mus.c)
    ST_DrawMessage(0, 144, c, "Music: %i.%i max %i.%i of %ims  V%i",
        mus_avg / 1000, (mus_avg / 100) % 10, mus_max / 1000, (mus_max / 100) % 10,
        I_IsNew3DS() ? 31 : 38, mus_voices);

    // position of the player in map units (the coordinates the map tools show), at the right
    // edge in the line of the FPS (room for five digits each); the glyphs are 8 pixels wide
    if(gamestate == GS_LEVEL && players[consoleplayer].mo)
        ST_DrawMessage(180, 160, c, "X %i Y %i",
            players[consoleplayer].mo->x >> FRACBITS, players[consoleplayer].mo->y >> FRACBITS);
}

int D_MiniLoop(void(*start)(void), void(*stop)(void),
               void (*draw)(void), dboolean(*tick)(void))
{
    int action = gameaction = ga_nothing;

    if(start) start();

    while(!action)
    {
        int i = 0;
        int lowtic = 0;
        int availabletics = 0;
        int counts = 0;
        unsigned startedframe = 0;
        unsigned long long t_loop0, t_loop1, t_loop2;

        // process one or more tics
        t_loop0 = I_GetSysTick();

        // get available ticks

        D_UpdateTiccmd();
        lowtic = D_GetLowTic();

        availabletics = lowtic - gametic/ticdup;

        // decide how many tics to run

        counts = availabletics;

        if(counts < 1) counts = 1;

        // wait for new tics if needed

        while(!D_PlayersInGame() || lowtic < gametic/ticdup + counts)	
        {
            D_UpdateTiccmd();
            lowtic = D_GetLowTic();
	
            if(lowtic < gametic/ticdup)
                I_Error("D_MiniLoop: lowtic < gametic");

            // 3DS: no new tic due -> draw an in-between frame (60 fps).
            // Drawing waits for the buffer swap, no sleep needed.
            goto drawframe;
        }

        // run the count * ticdup dics
        while(counts--)
        {
            for(i = 0; i < ticdup; i++)
            {
                // check that there are players in the game.  if not, we cannot
                // run a tic.
        
                if(!D_PlayersInGame())
                    break;
    
                if(gametic / ticdup > lowtic)
                    I_Error("gametic>lowtic");

                R_InterpSnapshot();
                G_Ticker();

                if(tick)
                    action = tick();

                if(gameaction != ga_nothing)
                    action = gameaction;

                gametic++;
	    
                // modify command for duplicated tics
                if(i != ticdup-1)
                {
                   ticcmd_t *cmd;
                   int buf;
                   int j;
				
                   buf = (gametic / ticdup) % BACKUPTICS; 
                   for(j = 0; j < MAXPLAYERS; j++)
                   {
                       cmd = &netcmds[j][buf];
                       if(cmd->buttons & BT_SPECIAL)
                           cmd->buttons = 0;
                   }
                }
            }

            D_UpdateTiccmd();   // check for new console commands
        }

drawframe:

        t_loop1 = I_GetSysTick();
        acc_logic += (t_loop1 - t_loop0);

        // fraction of the running tic for interpolation (0..1)
        r_frac = (fixed_t)((((int64_t)I_GetTimeMS() * TICRATE) % 1000) * FRACUNIT / 1000);

        S_UpdateSounds();
        
        // Update display, next frame, with current state.
        // 3DS: one frame is built completely (BeginFrame ... EndFrame)

        // If the loop is about to exit, do not submit a frame: otherwise
        // an empty (cleared) frame flashes up (DS: the image stayed on screen).
        if(!action)
        {
            I_StartFrame();
            startedframe = I_FrameNumber();

            if(draw && !action)
                draw();

            if(menuactive)
                M_Drawer();

            D_DrawFPS();

            // send out any new accumulation
            D_UpdateTiccmd();

            // force garbage collection
            Z_FreeAlloca();

            if(devparm)
                D_PrintDevStats();

            t_loop2 = I_GetSysTick();
            acc_draw += (t_loop2 - t_loop1);

            // A menu change inside this frame (D_UpdateTiccmd -> M_Responder) runs
            // nested loops with their own frames. The frame buffers then belong to the
            // last nested frame (already shown): do not send this frame a second time.
            if(I_FrameNumber() == startedframe)
                I_FinishFrame();
            else
                I_MusicPump();
            acc_wait += (I_GetSysTick() - t_loop2);
        }
        else
        {
            D_UpdateTiccmd();
            Z_FreeAlloca();
        }

        if(!I_MainLoopRunning())
        {
            I_Shutdown();
            exit(0);
        }
    }

    if(stop) stop();

    return action;
}

//
// Splash_Start
//

static void Splash_Start(void)
{
    screenalpha = 0x1F;
    splashstage = 0;
    splashwait = false;
    menuactive = false;
    gamestate = GS_SKIPPABLE;
    pagetic = gametic;
    gameaction = ga_nothing;
}

//
// Splash_Stop
//

static void Splash_Stop(void)
{
    gamestate = GS_NONE;
    gameaction = ga_nothing;
    menuactive = false;
}

//
// Splash_Drawer
//

static void Splash_Drawer(void)
{
    I_CheckGFX();

    GX_Begin2DCenter();
    GX_SetClearColor(0x1F0000);

    if(screenalpha > 1)
    {
        GX_PolyFormat(POLY_ALPHA(screenalpha) | POLY_ID(63) | POLY_CULL_NONE | POLY_MODULATION);
        GX_NoTexture();
        GX_Color15(0);
        GX_ScreenRect();
    }

    if(screenalpha < 0x1F)
    {
        switch(splashstage)
        {
        case 0:
            R_SlamBackground("IDLOGO", 70, 28, 0xFFFFF);
            break;
        case 1:
            R_SlamBackground("WMSCRED1", 0, 58, 0xFFFFF);
            break;
        case 2:
            R_SlamBackground("USLEGAL", 0, 50, 0xFFFFF);
            break;
        default:
            break;
        }
    }
}

//
// Splash_Ticker
//

static int Splash_Ticker(void)
{
    if(splashstage >= 3)
        return 1;

    if(!splashwait)
    {
        screenalpha -= 4;

        if(screenalpha <= 1)
        {
            screenalpha = 1;
            pagetic = gametic;
            splashwait = true;
        }
    }
    else
    {
        if(screenalpha > 1)
        {
            screenalpha += 4;

            if(screenalpha >= 0x1F)
            {
                splashstage++;
                screenalpha = 0x1F;
                splashwait = false;
            }
        }
        else if((gametic - pagetic) >= (TICRATE * 2))
            screenalpha = 2;
    }

    return 0;
}

//
// D_SplashScreen
//

static void D_SplashScreen(void)
{
    int skip = 0;

    if(gameaction || netgame)
        return;

    skip = D_MiniLoop(Splash_Start, Splash_Stop, Splash_Drawer, Splash_Ticker);

    if(skip != ga_title)
    {
        G_RunTitleMap();
        gameaction = ga_title;
    }
}

//
// Title_Drawer
//

//
// D_DrawTitleBackground
// The title logo and the version of the port (APP_VERSION in the Makefile). Drawn by the
// title screen and by the menu fades on it (M_FadeMenuDrawer), so both look the same.
//

void D_DrawTitleBackground(void)
{
    GX_Begin2DCenter();     // logo 1:1, matching the menu items
    GX_SetClearColor(0x1F0000);
    R_SlamBackground("TITLE", 23, 40, 0xFFFFF);

    // bottom right of the screen (the virtual 256 wide area reaches to x 328 there;
    // 8 pixels per character)
    ST_DrawMessage(324 - ((int)strlen("v" PORT_VERSION) * 8), 204,
        ARGB16(31, 31, 31, 31), "v%s", PORT_VERSION);
}

static void Title_Drawer(void)
{
    I_CheckGFX();
    D_DrawTitleBackground();
}

static dboolean titlemusic = false;    // title music runs through title screen and credits

//
// Title_Ticker
//

// After 30 seconds without input the credits come (see D_DoomLoop). Every input, also in
// the menus, starts the wait again.
static int Title_Ticker(void)
{
    if(I_AnyInput())
        pagetic = gametic;

    if((gametic - pagetic) >= (TICRATE * 30))
        return 1;

    return 0;
}

//
// Title_StopMusic
//

static void Title_StopMusic(void)
{
    if(titlemusic)
    {
        S_StopMusic();
        titlemusic = false;
    }
}

//
// Title_Start
//

static void Title_Start(void)
{
    gameaction = ga_nothing;
    pagetic = gametic;
    menuactive = true;
    paused = false;
    gamestate = GS_NONE;

    if(!titlemusic)
    {
        S_StartMusic(mus_title);
        titlemusic = true;
    }

    M_SetMainMenu();
}

//
// Title_Stop
//

static void Title_Stop(void)
{
    menuactive = false;

    // the music keeps playing: it continues in the credits (see Title_StopMusic)
}

//
// Credits_Start
//

static void Credits_Start(void)
{
    cred_step = 0;
    cred_next = 0;
    cred_alpha1 = 0;
    cred_alpha2 = 0;
    cred_tic = 0;
    menuactive = false;
    gamestate = GS_SKIPPABLE;
    gameaction = ga_nothing;
}

//
// Credits_Stop
//

static void Credits_Stop(void)
{
    gamestate = GS_NONE;
    gameaction = ga_nothing;
    menuactive = false;
}

//
// Credits_Image
// alpha: 0..255, like in the N64 game
//

static void Credits_Image(const char* name, int x, int y, int alpha)
{
    int a = (alpha * 31) / 255;

    if(a < 1)
        return;

    R_SlamBackground(name, x, y, (1 << 20) | (a << 15) | 0x7FFF);   // palette index 0 transparent
}

//
// Credits_Fans
// Third page: the people behind Doom64 EX (as in wadgen/Content/FANCRED.PNG) and the
// 3DS port, as text, so the WADs made with 1.0 keep working. Role NULL: one more name.
//

static const char* const fancred[][2] =
{
    { "Programming",        "Samuel Villarreal" },
    { "Config System",      "Paul Brook" },
    { "Additional Code",    "Lee Killough" },
    { NULL,                 "James Haley" },
    { "Linux Support",      "Urchlay B.Watson" },
    { "Network System",     "Simon Howard" },
    { "Special Thanks",     "Adam Gashlin" },
    { NULL,                 "Josh V." },
    { NULL,                 "Elbryan42" },
    { NULL,                 "Doomworld.com" },
    { NULL,                 "Andrew Apted" },
    { "3DS Port",           "Computer-Freak-2004" },
    { NULL,                 "Claude" }
};

#define NUMFANCRED  ((int)(sizeof(fancred) / sizeof(fancred[0])))

static void Credits_Fans(void)
{
    int i;
    int y = 17;     // the 158 pixels high list centered (192 high pass)
    int a1 = (cred_alpha1 * 31) / 255;
    int a2 = (cred_alpha2 * 31) / 255;

    GX_SetClearColor(0);

    for(i = 0; i < NUMFANCRED; i++)
    {
        if(i > 0)
            y += fancred[i][0] ? 15 : 10;

        if(fancred[i][0] && a1 > 0)
            ST_DrawMessage(-20, y, ARGB16(a1, 24, 24, 24), fancred[i][0]);

        if(a2 > 0)
            ST_DrawMessage(140, y, ARGB16(a2, 24, 24, 24), fancred[i][1]);
    }
}

//
// Credits_Drawer
//

static void Credits_Drawer(void)
{
    int c;

    I_CheckGFX();

    GX_Begin2DCenter();

    if(cred_next == 0)
    {
        // dark blue background
        c = (((cred_alpha1 * 16) / 255) * 31) / 255;
        GX_SetClearColor(c << 10);

        // moved from the N64 values (68,21) and (32,41) so that the page is centered on the screen
        Credits_Image("IDCRED1", 42, 0, cred_alpha1);
        Credits_Image("IDCRED2", 6, 20, cred_alpha2);
    }
    else if(cred_next == 2)
        Credits_Fans();
    else
    {
        // dark gray background
        // 8 bit gray (0..30 like the N64) as a screen rectangle: the 5 bit clear color only has 4 steps
        c = (cred_alpha1 * 30) / 255;
        GX_SetClearColor(0);

        if(c > 0)
        {
            GX_PolyFormat(POLY_ALPHA(31) | POLY_ID(63) | POLY_CULL_NONE | POLY_MODULATION);
            GX_NoTexture();
            GX_ColorRGB(c, c, c);
            GX_ScreenRect();
        }

        // moved from the N64 values (22,82) and (29,28): centered, and the last line must not be cut off
        Credits_Image("WMSCRED1", -6, 46, cred_alpha1);
        Credits_Image("WMSCRED2", 1, -4, cred_alpha2);
    }
}

//
// Credits_Ticker
// Same timing as the N64 game: fade in both images, hold for 6 seconds, fade out,
// first the id logo, then the Midway logo, then the fan credits (roles, then names).
// A button press ends it (GS_SKIPPABLE).
//

static int Credits_Ticker(void)
{
    if(cred_next >= 3)
        return 1;

    if(cred_step == 0)
    {
        cred_alpha1 += 8;

        if(cred_alpha1 >= 255)
        {
            cred_alpha1 = 255;
            cred_step = 1;
        }
    }
    else if(cred_step == 1)
    {
        cred_alpha2 += 8;

        if(cred_alpha2 >= 255)
        {
            cred_alpha2 = 255;
            cred_tic = gametic;
            cred_step = 2;
        }
    }
    else if(cred_step == 2)
    {
        if((gametic - cred_tic) >= (TICRATE * 6))
            cred_step = 3;
    }
    else
    {
        cred_alpha1 -= 8;
        cred_alpha2 -= 8;

        if(cred_alpha1 < 0)
        {
            cred_next++;
            cred_alpha1 = 0;
            cred_alpha2 = 0;
            cred_step = 0;
        }
    }

    return 0;
}

//
// D_DoomLoop
// Main game loop
//

static void D_DoomLoop(void)
{
    int exit;

    if(netgame)
        gameaction = ga_newgame;

    exit = gameaction;
    
    while(1)
    {
        exit = D_MiniLoop(Title_Start, Title_Stop, Title_Drawer, Title_Ticker);

        if(exit == ga_newgame || exit == ga_loadgame)
        {
            Title_StopMusic();
            G_RunGame();
        }
        else
        {
            if(gameaction == ga_title)
                continue;

            // title screen idle: credits, then the title map
            if(D_MiniLoop(Credits_Start, Credits_Stop, Credits_Drawer, Credits_Ticker) == ga_title)
                continue;

            Title_StopMusic();
            G_RunTitleMap();

            continue;
        }
    }
}

//
// D_DebugParams
//

static void D_DebugParams(void)
{
    // The DS startup dialog (hold Y/B) does not exist on the 3DS.
}

//
// D_DoomMain
//

void D_DoomMain(void)
{
    I_Printf("I_Init\n");
    I_Init();
    I_Printf("Z_Init\n");
    Z_Init();
    I_Printf("W_Init\n");
    W_Init();
    I_Printf("R_Init\n");
    R_Init();
    I_Printf("P_Init\n");
    P_Init();
    I_Printf("ST_Init\n");
    ST_Init();
    I_Printf("S_Init\n");
    S_Init();
    M_LoadSettings();

    gameaction = ga_nothing;
    gamestate = GS_NONE;
    gametic = 0;
    startskill = sk_medium;
    gameskill = sk_medium;
    startmap = 1;
    ticdup = 1;
    offsetms = 0;
    playeringame[0] = true;

    D_DebugParams();
    D_SplashScreen();
    D_DoomLoop();
}

