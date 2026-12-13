#include "doomdef.h"
#include "z_zone.h"
#include "p_local.h"
#include "d_main.h"
#include "s_sound.h"
#include "p_spec.h"
#include "r_local.h"
#include "st_main.h"
#include "g_game.h"

void G_PlayerFinishLevel(int player);
void G_DoReborn(int playernum);

//
// THINKERS
//
// All thinkers should be allocated by Z_Malloc
// so they can be operated on uniformly.
// The actual structures will vary in size,
// but the first element must be thinker_t.
//
// Mobjs are now kept seperate for more optimal
// list processing.
//

thinker_t   thinkercap;		// Both the head and tail of the thinker list.
mobj_t      mobjhead;		// Both the head and tail of the mobj list.
mobj_t      *currentmobj;
thinker_t   *currentthinker;


//
// P_InitThinkers
//

void P_InitThinkers(void)
{
    thinkercap.prev = thinkercap.next  = &thinkercap;
    mobjhead.next = mobjhead.prev = &mobjhead;
}

//
// P_AddThinker
// Adds a new thinker at the end of the list.
//

void P_AddThinker(thinker_t* thinker)
{
    thinkercap.prev->next = thinker;
    thinker->next = &thinkercap;
    thinker->prev = thinkercap.prev;
    thinkercap.prev = thinker;
}

//
// P_UnlinkThinker
//

static void P_UnlinkThinker(thinker_t* thinker)
{
    thinker_t* next = currentthinker->next;
    (next->prev = currentthinker = thinker->prev)->next = next;

    Z_Free(thinker);
}

//
// P_RemoveThinker
// Deallocation is lazy -- it will not actually be freed
// until its thinking turn comes up.
//

void P_RemoveThinker(thinker_t* thinker)
{
    thinker->function.acp1 = (actionf_p1)P_UnlinkThinker;
    P_MacroDetachThinker(thinker);
}

//
// P_LinkMobj
//

void P_LinkMobj(mobj_t* mobj)
{
    mobjhead.prev->next = mobj;
    mobj->next = &mobjhead;
    mobj->prev = mobjhead.prev;
    mobjhead.prev = mobj;
}

//
// P_UnlinkMobj
//

void P_UnlinkMobj(mobj_t* mobj)
{
    /* Remove from main mobj list */
    mobj_t* next = currentmobj->next;

    /* Note that currentmobj is guaranteed to point to us,
    * and since we're freeing our memory, we had better change that. So
    * point it to mobj->prev, so the iterator will correctly move on to
    * mobj->prev->next = mobj->next */
    (next->prev = currentmobj = mobj->prev)->next = next;
}

//
// P_RunMobjs
//

void P_RunMobjs(void)
{
    for(currentmobj = mobjhead.next; currentmobj != &mobjhead; currentmobj = currentmobj->next)
    {
        // Special case only
        if(currentmobj->flags & MF_NOSECTOR)
            continue;

        if(!currentmobj->player)
        {
            // [kex] don't bother if about to be removed
            if(currentmobj->mobjfunc != P_SafeRemoveMobj)
            {
                // [kex] don't clear callback if mobj is going to be respawning
                if(currentmobj->mobjfunc != P_RespawnSpecials)
                    currentmobj->mobjfunc = NULL;

                if(lockmonsters && currentmobj->flags & MF_COUNTKILL)
                    continue;

                P_MobjThinker(currentmobj);
            }

            if(currentmobj->mobjfunc)
                currentmobj->mobjfunc(currentmobj);
        }
    }
}

//
// P_RunThinkers
//

void P_RunThinkers(void)
{
    for(currentthinker = thinkercap.next;
        currentthinker != &thinkercap;
        currentthinker = currentthinker->next)
    {
        if(currentthinker->function.acp1)
            currentthinker->function.acp1(currentthinker);
    }
}

static int keepmusic = 0;   // loading a save of the same map: do not restart the music

//
// P_Start
//

void P_Start(void)
{
    int i;
    mapdef_t* map;

    map = P_GetMapInfo(gamemap);

    for(i = 0; i < MAXPLAYERS; i++)
    {
        // players can't be hurt on title map
        if(map->forcegodmode)
            players[i].cheats |= CF_GODMODE;
        // turn off godmode on hectic map
        else if(map->clearchts)
            players[i].cheats &= ~CF_GODMODE;
        else
            break;
    }

    // turn off/clear some things
    AM_Stop();
    AM_Start();

    // Title/demo level: no map (saves time)
    if(map->forcegodmode || demoplayback)
        am_bottom = false;

    M_ClearRandom();

    // do a nice little fade in effect
    //P_FadeInBrightness(); // TODO

    // autoactivate line specials
    P_ActivateLineByTag(999, players[0].mo);

    // enable menu and set gamestate
    //allowmenu = true; // TODO
    gamestate = GS_LEVEL;
    
    if(keepmusic)
        keepmusic = false;
    else
        S_StartMusic(map->music);
}

//
// P_EndLevelFade
//
// Transition at the end of a level, like the original (WIPE_MeltScreen, then
// WIPE_FadeScreen): the last picture melts downwards and turns red, then it fades to black.
//
// The original draws the picture of the frame buffer over itself in every step, shifted
// a bit further down each time (6% opacity), and adds a little red. The 3DS cannot
// read the frame buffer in the GPU like this, so the same steps are computed on the CPU
// (400x240 pixels, 30 steps per second as in the original) and shown as a texture.
// A quick warp (skipping a demo) only fades to black.
//

#define ENDFADE_W           400
#define ENDFADE_H           240
#define ENDFADE_STEP_MS     33      // one step of the melt (30 per second)
#define ENDFADE_STEPS       80      // length of the melt (2.7 s)
#define ENDFADE_BLACK_MS    1430    // fade to black afterwards
#define ENDFADE_QUICK_MS    400     // quick warp: only to black
#define ENDFADE_BLEND       16      // opacity of the shifted copy (of 256)

static uint32 endfade_pix[ENDFADE_W * ENDFADE_H];   // 0x00RRGGBB
static uint32 endfade_rgba[ENDFADE_W * ENDFADE_H];  // 0xRRGGBBAA, for the texture

int p_noendfade = 0;    // set when a save is loaded: no transition for this level change

// fade in of the next level from black (like the original, about 1.7 s)
#define ENDFADE_IN_MS       1700
static int p_fadein = 0;        // 1 = the next level fades in
static int p_fadein_start = 0;  // time of the first drawn frame (ms)

// one step of the melt: the picture is mixed with a copy of itself shifted down by 'shift' lines
static void P_EndFadeStep(int step)
{
    int shift = step >> 1;      // 0.5 lines more in every step
    int x, y;

    for(y = ENDFADE_H - 1; y >= 0; y--)
    {
        uint32* row = &endfade_pix[y * ENDFADE_W];
        const uint32* src = (y - shift >= 0 && shift > 0) ? &endfade_pix[(y - shift) * ENDFADE_W] : NULL;

        for(x = 0; x < ENDFADE_W; x++)
        {
            uint32 q = row[x];

            if(src)
            {
                uint32 s = src[x];
                uint32 rb = (((q & 0x00FF00FF) * (256 - ENDFADE_BLEND)) + ((s & 0x00FF00FF) * ENDFADE_BLEND)) >> 8;
                uint32 g = ((((q >> 8) & 0xFF) * (256 - ENDFADE_BLEND)) + (((s >> 8) & 0xFF) * ENDFADE_BLEND)) >> 8;

                q = (rb & 0x00FF00FF) | (g << 8);
            }

            // a little red in every step
            if((q & 0x00FF0000) != 0x00FF0000)
                q += 0x00010000;

            row[x] = q;
        }
    }
}

// the picture of the melt as a full-screen quad (brightness 1..31)
static void P_EndFadeDraw(gxtex_t* tex, int brightness)
{
    int i;

    for(i = 0; i < ENDFADE_W * ENDFADE_H; i++)
        endfade_rgba[i] = (endfade_pix[i] << 8) | 0xFF;

    GXTex_UpdateRGBA(tex, endfade_rgba, ENDFADE_W, ENDFADE_H);

    GX_Begin2DTopLeft();
    GX_PolyFormat(POLY_ALPHA(31) | POLY_ID(0) | POLY_CULL_NONE | POLY_MODULATION);
    GX_Texture(tex, GXT_CLAMP_S | GXT_CLAMP_T);
    GX_Color15(RGB15(brightness, brightness, brightness));
    GX_Begin(GX_QUADS);
    GX_TexCoord(0, 0);
    GX_Vertex2(0, 0);
    GX_TexCoord((float)ENDFADE_W, 0);
    GX_Vertex2((float)ENDFADE_W, 0);
    GX_TexCoord((float)ENDFADE_W, (float)ENDFADE_H);
    GX_Vertex2((float)ENDFADE_W, (float)ENDFADE_H);
    GX_TexCoord(0, (float)ENDFADE_H);
    GX_Vertex2(0, (float)ENDFADE_H);
    GX_End();
}

// bottom screen during the transition: map and info as before
static void P_EndFadeBottom(void)
{
    if(!am_bottom)
        return;

    if(am_visible)
        I_RefreshBG();

    ST_DrawMapInfo();
}

static void P_EndLevelFade(dboolean quick)
{
    extern int r_newtic;
    int start;
    int now;
    int steps = 0;
    gxtex_t* tex;
    int i;

    r_frac = FRACUNIT;      // the level is frozen: show the last state, no interpolation

    if(quick)
    {
        start = I_GetTimeMS();

        do
        {
            now = I_GetTimeMS() - start;

            if(now > ENDFADE_QUICK_MS)
                now = ENDFADE_QUICK_MS;

            r_newtic = 0;
            I_StartFrame();
            P_Drawer();
            ST_DrawScreenFade(RGB15(0, 0, 0), 1 + ((now * 30) / ENDFADE_QUICK_MS));
            I_FinishFrame();
        }
        while(now < ENDFADE_QUICK_MS);

        return;
    }

    // two normal frames: both screen buffers then hold the last picture.
    // Not in the title map: its camera is already gone in the last tic (the view would be
    // drawn from the player, black), the pictures shown before are taken as they are.
    if(!(demoplayback && gamemap == 33))
    {
        for(i = 0; i < 2; i++)
        {
            r_newtic = 0;
            I_StartFrame();
            P_Drawer();
            I_FinishFrame();
        }
    }

    tex = GXTex_CreateRGBA(GX_KEY(GXK_MISC, 7, 0), 512, 256);

    if(!tex || !GX_CaptureTop(endfade_pix))
        return;     // no transition

    // the melt
    start = I_GetTimeMS();

    while(steps < ENDFADE_STEPS)
    {
        int due = ((I_GetTimeMS() - start) / ENDFADE_STEP_MS) + 1;
        int n = 0;

        if(due > ENDFADE_STEPS)
            due = ENDFADE_STEPS;

        // a slow frame catches up, but not with more than 3 steps at once
        while(steps < due && n < 3)
        {
            P_EndFadeStep(steps);
            steps++;
            n++;
        }

        I_StartFrame();
        P_EndFadeDraw(tex, 31);
        P_EndFadeBottom();
        I_FinishFrame();
    }

    // fade to black
    start = I_GetTimeMS();

    do
    {
        now = I_GetTimeMS() - start;

        if(now > ENDFADE_BLACK_MS)
            now = ENDFADE_BLACK_MS;

        I_StartFrame();
        P_EndFadeDraw(tex, 31 - ((now * 30) / ENDFADE_BLACK_MS));
        P_EndFadeBottom();
        I_FinishFrame();
    }
    while(now < ENDFADE_BLACK_MS);
}

//
// P_Stop
//

void P_Stop(void)
{
    int i = 0;
    int action = gameaction;

    // end-of-level transition (not when a savegame is loaded)
    if(gamestate == GS_LEVEL && leveltime && gameaction != ga_loadgame &&
       gameaction != ga_warplevel && !p_noendfade)
    {
        P_EndLevelFade(gameaction == ga_warpquick);

        // only now: the frames of the transition itself must not be faded
        p_fadein = 1;
        p_fadein_start = 0;
    }

    p_noendfade = 0;

    //
    // [d64] stop plasma buzz
    //
    S_StopSound(NULL, sfx_electric);

    for(i = 0; i < MAXPLAYERS; i++)
    {
        // take away cards and stuff
        if(playeringame[i])
            G_PlayerFinishLevel(i);
    }

    // TODO
    /*
    // [kex] reset damage indicators
    if(p_damageindicator.value)
        ST_ClearDamageMarkers();*/

    // free level tags
    Z_FreeTags(PU_AUDIO, PU_PURGELEVEL);

    // TODO
    AM_Stop();

    // music continues on exit if defined, or when a save of this map is loaded
    keepmusic = G_KeepMusic();

    if(!keepmusic && !P_GetMapInfo(gamemap)->contmusexit)
        S_StopMusic();

    if(demoplayback)
        demoplayback = false;

    // TODO
    /*
    // do wipe/melt effect
    if(gameaction != ga_loadgame)
    {
        if(gameaction != ga_warpquick)
            WIPE_MeltScreen();
        else
        {
            S_StopMusic();
            WIPE_FadeScreen(8);
        }
    }*/

    S_ResetSound();

    gamestate = GS_NONE;
    gameaction = action;
}

//
// P_Drawer
//

// time spent on the HUD and the bottom screen map (system ticks), shown in the dev stats (d_main.c)
extern unsigned long long acc_map, acc_mapdraw, acc_hud;

void P_Drawer(void)
{
    // [kex] don't draw on first tic
    if(!leveltime)
        return;

    R_InterpBegin();

    R_DrawFrame();

    R_InterpEnd();

    {
        unsigned long long t0 = I_GetSysTick();

        ST_Drawer();
        acc_hud += I_GetSysTick() - t0;
    }

    // fade in from black after the transition at the end of a level
    if(p_fadein)
    {
        int now = I_GetTimeMS();
        int t;

        if(!p_fadein_start)
            p_fadein_start = now;

        t = now - p_fadein_start;

        if(t >= ENDFADE_IN_MS)
            p_fadein = 0;
        else
            ST_DrawScreenFade(RGB15(0, 0, 0), 1 + (((ENDFADE_IN_MS - t) * 30) / ENDFADE_IN_MS));
    }

    if(am_bottom)
    {
        unsigned long long t0 = I_GetSysTick();

        // The map lines are rebuilt every second logic tic (15 Hz), but not in the
        // frame that runs the tic (it already has the logic and the full scene)
        // but in the following interpolated frame, which is lighter. If no such
        // frame comes (30 fps), the rebuild happens in the next tic frame.
        // The lines are drawn in every frame.
        extern int r_newtic;
        static int map_pending = 0;

        int redraw = 0;

        // every second tic only: the map is hardly noticeable at this rate
        if(r_newtic)
        {
            redraw = map_pending;
            map_pending = (leveltime & 1);
        }
        else if(map_pending)
        {
            redraw = 1;
            map_pending = 0;
        }

        if(!am_visible)
        {
            // map off (touch button): nothing is built or drawn
            I_ClearSubBG();
        }
        else
        {
            if(redraw)
                redraw = AM_NeedRedraw();

            if(redraw)
            {
                unsigned long long t1 = I_GetSysTick();

                I_ClearSubBG();
                AM_Drawer();
                acc_mapdraw += I_GetSysTick() - t1;
            }

            I_RefreshBG();
        }

        ST_DrawMapInfo();
        ST_DrawTouch();
        acc_map += I_GetSysTick() - t0;
    }
}

//
// P_Ticker
//

extern int ptic;

int P_Ticker(void)
{
    int i;
    
    if(paused)
        return 0;
    
    // pause if in menu and at least one tic has been run
    if(!netgame && menuactive &&
        !demoplayback && players[consoleplayer].viewz != 1)
        return 0;
    
    for(i = 0; i < MAXPLAYERS; i++)
    {
        if(playeringame[i])
        {
            // do player reborns if needed
            if(players[i].playerstate == PST_REBORN)
                G_DoReborn(i);

            P_PlayerThink(&players[i]);
        }
    }

    if(devparm)
        cpuStartTiming(2);
    
    P_RunThinkers();
    P_ScanSights();
    P_RunMobjs();
    P_UpdateSpecials();
    P_RunMacros();
    
    ST_Ticker();
    AM_Ticker();

    if(devparm)
        ptic = timerTicks2msec(cpuEndTiming());
    
    // for par times
    leveltime++;

    return gameaction;
}

