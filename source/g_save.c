//
// g_save.c - save games (save/load) by replay
//
// Doom is deterministic. A save game therefore consists of:
//   - level, skill and the player state at level start
//   - all inputs (ticcmds) since level start
// On loading, the level is built normally and the inputs are replayed
// fast-forward without video and sound. A checksum of position,
// health and random counter reports if the replay deviates.
//

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "doomdef.h"
#include "p_local.h"
#include "g_game.h"
#include "d_main.h"
#include "s_sound.h"
#include "r_local.h"
#include "n3ds.h"

#define SAVE_MAGIC      0x53343644      // "D64S"
#define SAVE_VERSION    1
#define MAX_TICS        216000          // 2 hours

typedef struct
{
    unsigned    magic;
    unsigned    version;
    unsigned    playersize;
    unsigned    cmdsize;
    int         map;
    int         skill;
    int         tics;
    unsigned    checksum;
    int         randstate;
} savehead_t;

extern dboolean usergame;

int g_ffwd = 0;                         // 1 = fast-forward (no sound)

static player_t     lv_player;          // player at level start
static int          lv_valid = 0;
static ticcmd_t*    rec = NULL;         // inputs since level start
static int          rec_n = 0;
static int          rec_cap = 0;
static int          rec_overflow = 0;

// loaded save game
static int          pend = 0;
static int          pend_map, pend_skill, pend_tics;
static unsigned     pend_checksum;
static int          pend_rand;
static player_t     pend_player;
static ticcmd_t*    pend_cmds = NULL;

extern int M_GetRandomState(void);

static unsigned G_StateChecksum(void)
{
    player_t* p = &players[0];
    unsigned h = 2166136261u;
    unsigned v[12];
    int i;

    if(!p->mo)
        return 0;

    v[0] = (unsigned)p->mo->x;
    v[1] = (unsigned)p->mo->y;
    v[2] = (unsigned)p->mo->z;
    v[3] = (unsigned)p->mo->angle;
    v[4] = (unsigned)p->health;
    v[5] = (unsigned)p->armorpoints;
    v[6] = (unsigned)p->ammo[0] + ((unsigned)p->ammo[1] << 10) + ((unsigned)p->ammo[2] << 20);
    v[7] = (unsigned)M_GetRandomState();
    v[8] = (unsigned)leveltime;
    v[9] = (unsigned)p->readyweapon;
    v[10] = (unsigned)p->killcount;
    v[11] = (unsigned)p->itemcount;

    for(i = 0; i < 12; i++)
    {
        h ^= v[i];
        h *= 16777619u;
    }

    return h;
}

// Called at every level start (G_DoLoadLevel), before the level is built
void G_SaveLevelStart(void)
{
    player_t* p = &players[0];

    p->attacker = NULL;

    memcpy(&lv_player, p, sizeof(player_t));
    lv_player.mo = NULL;
    lv_player.message = NULL;
    lv_player.attacker = NULL;
    lv_player.cameratarget = NULL;
    memset(lv_player.psprites, 0, sizeof(lv_player.psprites));
    lv_valid = 1;

    rec_n = 0;
    rec_overflow = 0;
}

// Called from P_Ticker when a game tic is actually run
void G_SaveRecordTic(void)
{
    if(gamestate != GS_LEVEL || demoplayback)
        return;

    if(rec_n >= MAX_TICS)
    {
        rec_overflow = 1;
        return;
    }

    if(rec_n >= rec_cap)
    {
        int ncap = rec_cap ? rec_cap * 2 : 4096;
        ticcmd_t* nr = (ticcmd_t*)realloc(rec, ncap * sizeof(ticcmd_t));

        if(!nr)
        {
            rec_overflow = 1;
            return;
        }

        rec = nr;
        rec_cap = ncap;
    }

    rec[rec_n++] = players[0].cmd;
}

int G_CanSave(void)
{
    return gamestate == GS_LEVEL && !demoplayback && lv_valid && !rec_overflow &&
        players[0].mo && players[0].playerstate == PST_LIVE && players[0].health > 0;
}

static const char* G_SlotName(int slot)
{
    static char name[16];
    snprintf(name, sizeof(name), "save%i.sav", slot);
    return I_FilePath(name);
}

int G_SaveToSlot(int slot)
{
    FILE* f;
    savehead_t h;

    if(!G_CanSave())
        return 0;

    f = fopen(G_SlotName(slot), "wb");

    if(!f)
        return 0;

    memset(&h, 0, sizeof(h));
    h.magic = SAVE_MAGIC;
    h.version = SAVE_VERSION;
    h.playersize = sizeof(player_t);
    h.cmdsize = sizeof(ticcmd_t);
    h.map = gamemap;
    h.skill = gameskill;
    h.tics = rec_n;
    h.checksum = G_StateChecksum();
    h.randstate = M_GetRandomState();

    fwrite(&h, sizeof(h), 1, f);
    fwrite(&lv_player, sizeof(player_t), 1, f);
    fwrite(rec, sizeof(ticcmd_t), rec_n, f);

    if(fclose(f) != 0)
        return 0;

    I_Log("Save %i written: level %i, %i tics", slot, gamemap, rec_n);
    return 1;
}

// Short info for the menu; returns 0 if the slot is empty
int G_SlotInfo(int slot, char* out, int len)
{
    FILE* f = fopen(G_SlotName(slot), "rb");
    savehead_t h;
    int secs;

    if(!f)
        return 0;

    if(fread(&h, sizeof(h), 1, f) != 1 || h.magic != SAVE_MAGIC ||
        h.version != SAVE_VERSION || h.playersize != sizeof(player_t) ||
        h.cmdsize != sizeof(ticcmd_t))
    {
        fclose(f);
        return 0;
    }

    fclose(f);
    secs = h.tics / TICRATE;
    snprintf(out, len, "L%i %i:%02d", h.map, secs / 60, secs % 60);
    return 1;
}

// Reads the save game and remembers it for the next level start
int G_LoadFromSlot(int slot)
{
    FILE* f = fopen(G_SlotName(slot), "rb");
    savehead_t h;

    if(!f)
        return 0;

    if(fread(&h, sizeof(h), 1, f) != 1 || h.magic != SAVE_MAGIC ||
        h.version != SAVE_VERSION || h.playersize != sizeof(player_t) ||
        h.cmdsize != sizeof(ticcmd_t) || h.tics < 0 || h.tics > MAX_TICS)
    {
        fclose(f);
        I_Log("Save %i: invalid", slot);
        return 0;
    }

    free(pend_cmds);
    pend_cmds = (ticcmd_t*)malloc((h.tics ? h.tics : 1) * sizeof(ticcmd_t));

    if(!pend_cmds ||
        fread(&pend_player, sizeof(player_t), 1, f) != 1 ||
        (h.tics && fread(pend_cmds, sizeof(ticcmd_t), h.tics, f) != (size_t)h.tics))
    {
        fclose(f);
        free(pend_cmds);
        pend_cmds = NULL;
        I_Log("Save %i: read error", slot);
        return 0;
    }

    fclose(f);

    pend_map = h.map;
    pend_skill = h.skill;
    pend_tics = h.tics;
    pend_checksum = h.checksum;
    pend_rand = h.randstate;
    pend = 1;
    return 1;
}

int G_LoadPending(void)
{
    return pend;
}

// Start of G_DoLoadLevel: set player state and target level
void G_ApplyPendingLoad(void)
{
    if(!pend)
        return;

    memcpy(&players[0], &pend_player, sizeof(player_t));
    gamemap = pend_map;
    nextmap = pend_map;
    gameskill = (skill_t)pend_skill;
    usergame = true;
}

// End of P_Start: replay the inputs fast-forward
void G_AfterLevelStart(void)
{
    int i;
    unsigned chk;
    dboolean oldmenu;

    if(!pend)
        return;

    pend = 0;

    oldmenu = menuactive;
    menuactive = false;
    paused = false;
    g_ffwd = 1;

    for(i = 0; i < pend_tics; i++)
    {
        players[0].cmd = pend_cmds[i];
        P_Ticker();
    }

    g_ffwd = 0;
    menuactive = oldmenu;

    chk = G_StateChecksum();

    if(chk != pend_checksum || M_GetRandomState() != pend_rand)
        I_Log("Loading save: DEVIATION after %i tics (checksum %08x, expected %08x), leveltime %i",
            pend_tics, chk, pend_checksum, leveltime);
    else
        I_Log("Save loaded: %i tics, checksum matches, leveltime %i", pend_tics, leveltime);

    free(pend_cmds);
    pend_cmds = NULL;

    R_InterpSnapshot();
}
