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
// P_Stop
//

void P_Stop(void)
{
    int i = 0;
    int action = gameaction;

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

