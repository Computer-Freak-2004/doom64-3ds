//
// g_save.c - save games (save/load) by saving the game state
//
// The level geometry (vertices, BSP, ...) never changes, so a save game only holds
// what can change while playing:
//   - the player, all objects (mobjs) and all running specials (thinkers:
//     doors, lifts, ceilings, floors, lights, timers, ...)
//   - sector heights/textures/lights, line specials and flags, wall textures,
//     light colors, switches, texture animations, macros and the counters
// On loading, the level is built normally first, then all objects and thinkers are
// removed and re-created from the file. Pointers are saved as indices (a number of
// the mobj, thinker, sector, line or light) and turned into pointers again.
// The file ends with a checksum of the state: after loading it is compared with
// the state that was saved (see log.txt).
//
// Not saved (they vanish on loading): laser shots in flight, objects that are about
// to be removed, the camera of the chase/free camera cheat and the message on the screen.
//

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stddef.h>
#include <stdint.h>

#include "doomdef.h"
#include "z_zone.h"
#include "p_local.h"
#include "p_spec.h"
#include "g_game.h"
#include "d_main.h"
#include "s_sound.h"
#include "r_local.h"
#include "n3ds.h"

#define SAVE_MAGIC      0x53343644      // "D64S"
#define SAVE_VERSION    3

typedef struct
{
    unsigned    magic;
    unsigned    version;
    unsigned    mobjsize;           // sizes of the structures: a different build cannot load the file
    unsigned    playersize;
    int         map;
    int         skill;
    int         nextmap;
    int         tics;               // level time at the time of saving
    unsigned    checksum;           // state checksum (G_StateChecksum)
    int         randstate;
    int         numsectors;         // must match the level that is built
    int         numlines;
    int         numsides;
    int         numlights;
    unsigned    paysize;            // size and checksum of the data behind the header
    unsigned    paysum;
} savehead_t;

extern dboolean usergame;
extern int  rndindex;
extern int  M_GetRandomState(void);
extern void M_SetRandomState(int prnd, int rnd);
extern thinker_t thinkercap;
extern mobj_t    mobjhead;
extern fixed_t   scrollfrac;
extern plat_t*   activeplats[MAXPLATS];
extern ceiling_t* activeceilings[MAXCEILINGS];
extern macroinfo_t macros;

// loaded save game, waiting for the next level start
static int          pend = 0;
static int          pend_map, pend_skill, pend_nextmap;
static unsigned     pend_checksum;
static int          pend_rand;
static unsigned char* pend_data = NULL;     // data behind the header
static unsigned     pend_size = 0;
static int          pend_counts[4];         // sectors, lines, sides, lights of the saved level

// A short checksum of the player state, the random number state and the level time
// (FNV-1a over 12 words): written into the header and compared after loading (log.txt)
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

// FNV-1a over a block of bytes (checksum of the data behind the header)
static unsigned Fnv(const unsigned char* data, unsigned n)
{
    unsigned hash = 2166136261u;

    while(n--)
    {
        hash ^= *data++;
        hash *= 16777619u;
    }

    return hash;
}

//
// Writing and reading
//
// The data is collected in memory and written in one piece (so the checksum
// can go into the header). Reading checks every access against the end of the
// data: a damaged file stops with an error and never reads beyond the buffer.
//

static unsigned char*   wbuf = NULL;
static unsigned         wlen = 0;
static unsigned         wcap = 0;
static int              wfail = 0;

static void WBytes(const void* data, unsigned n)
{
    if(wfail)
        return;

    if(wlen + n > wcap)
    {
        unsigned newcap = wcap ? wcap : 65536;
        unsigned char* newbuf;

        while(newcap < wlen + n)
            newcap *= 2;

        newbuf = (unsigned char*)realloc(wbuf, newcap);

        if(!newbuf)
        {
            wfail = 1;
            return;
        }

        wbuf = newbuf;
        wcap = newcap;
    }

    memcpy(wbuf + wlen, data, n);
    wlen += n;
}

static void W32(int v)      { WBytes(&v, 4); }
static void W16(int v)      { short s = (short)v; WBytes(&s, 2); }

static const unsigned char* read_pos;     // next byte to read from the save data
static const unsigned char* read_end;     // end of the save data

static void RBytes(void* dest, unsigned n)
{
    if(read_pos + n > read_end)
        I_Error("Save game is damaged (unexpected end)");

    memcpy(dest, read_pos, n);
    read_pos += n;
}

static int R32(void)        { int v; RBytes(&v, 4); return v; }
static int R16(void)        { short s; RBytes(&s, 2); return s; }

//
// Pointers <-> numbers (0 = NULL, otherwise index + 1)
//

#define NUM(p, base)    ((p) ? (uintptr_t)((p) - (base)) + 1 : 0)

static mobj_t**     mtab = NULL;            // load: mobj by number
static int          mtabn = 0;
static thinker_t**  ttab = NULL;            // thinkers by number (save and load)
static int          ttabn = 0;
static int*         ttype = NULL;           // save: saved type of each thinker

// Save: the numbers of the saved objects, sorted by address. A pointer to anything
// that is not in this table (an object that was freed, or that is not saved) is
// saved as 0: e.g. players[0].attacker can still point to an enemy that is gone.
typedef struct
{
    const mobj_t*   mo;
    int             num;
} mobjnum_t;

static mobjnum_t*   mnums = NULL;
static int          mnumsn = 0;

static int CompareMobjNum(const void* a, const void* b)
{
    uintptr_t mo_a = (uintptr_t)((const mobjnum_t*)a)->mo;
    uintptr_t mo_b = (uintptr_t)((const mobjnum_t*)b)->mo;

    return (mo_a > mo_b) - (mo_a < mo_b);
}

static uintptr_t MobjNum(const mobj_t* m)
{
    int low = 0;
    int high = mnumsn - 1;

    while(m && low <= high)
    {
        int mid = (low + high) / 2;

        if(mnums[mid].mo == m)
            return (uintptr_t)mnums[mid].num;

        if((uintptr_t)mnums[mid].mo < (uintptr_t)m)
            low = mid + 1;
        else
            high = mid - 1;
    }

    return 0;
}

static uintptr_t ThinkNum(const void* t)
{
    int i;

    if(!t)
        return 0;

    for(i = 0; i < ttabn; i++)
    {
        if(ttab[i] == (const thinker_t*)t)
            return (uintptr_t)i + 1;
    }

    return 0;
}

static void* ByNum(uintptr_t n, void* base, int count, size_t size)
{
    if(!n)
        return NULL;

    if(n > (uintptr_t)count)
        I_Error("Save game is damaged (bad index)");

    return (char*)base + (n - 1) * size;
}

#define SECTOR_FROM(n)  ((sector_t*)ByNum(n, sectors, numsectors, sizeof(sector_t)))
#define LINE_FROM(n)    ((line_t*)ByNum(n, lines, numlines, sizeof(line_t)))
#define LIGHT_FROM(n)   ((light_t*)ByNum(n, lights, numlights, sizeof(light_t)))

static mobj_t* MobjFrom(uintptr_t n)
{
    if(!n)
        return NULL;

    if(n > (uintptr_t)mtabn)
        I_Error("Save game is damaged (bad object)");

    return mtab[n - 1];
}

static thinker_t* ThinkFrom(uintptr_t n)
{
    if(!n)
        return NULL;

    if(n > (uintptr_t)ttabn)
        I_Error("Save game is damaged (bad thinker)");

    return ttab[n - 1];
}

//
// Thinkers
//
// Each type is listed with its function, its size and the places inside the
// structure that hold pointers. Thinkers with another function (laser shots,
// thinkers about to be removed) are not saved.
//

enum
{
    PK_SECTOR,
    PK_MOBJ,
    PK_MOBJREF,     // mobj pointer that counts as a reference (P_SetTarget)
    PK_LIGHT,
    PK_THINKER,
    PK_PLAYER,      // saved as 0/1: players[0]
    PK_FINISH,      // delay_t finishfunc: NULL or G_CompleteLevel
    PK_LIGHTFUNC    // combine_t func: the thinker type of the light it combines
};

typedef struct
{
    actionf_p1  func;
    int         size;
    int         numptrs;
    struct { int offset; int kind; } ptr[3];
} thinkdef_t;

#define PTR(type, field, kind)  { (int)offsetof(type, field), kind }

static const thinkdef_t thinkdefs[] =
{
    // light thinkers first: combine_t refers to them by their number
    { (actionf_p1)T_FireFlicker, sizeof(fireflicker_t), 1, { PTR(fireflicker_t, sector, PK_SECTOR) } },
    { (actionf_p1)T_LightFlash,  sizeof(lightflash_t),  1, { PTR(lightflash_t, sector, PK_SECTOR) } },
    { (actionf_p1)T_StrobeFlash, sizeof(strobe_t),      1, { PTR(strobe_t, sector, PK_SECTOR) } },
    { (actionf_p1)T_Glow,        sizeof(glow_t),        1, { PTR(glow_t, sector, PK_SECTOR) } },
    { (actionf_p1)T_Sequence,    sizeof(sequenceGlow_t), 2,
        { PTR(sequenceGlow_t, sector, PK_SECTOR), PTR(sequenceGlow_t, headsector, PK_SECTOR) } },
    { (actionf_p1)T_Combine,     sizeof(combine_t),     3,
        { PTR(combine_t, sector, PK_SECTOR), PTR(combine_t, combiner, PK_THINKER), PTR(combine_t, func, PK_LIGHTFUNC) } },
    { (actionf_p1)T_LightMorph,  sizeof(lightmorph_t),  2,
        { PTR(lightmorph_t, dest, PK_LIGHT), PTR(lightmorph_t, src, PK_LIGHT) } },

    { (actionf_p1)T_PlatRaise,   sizeof(plat_t),        1, { PTR(plat_t, sector, PK_SECTOR) } },
    { (actionf_p1)T_VerticalDoor, sizeof(vldoor_t),     1, { PTR(vldoor_t, sector, PK_SECTOR) } },
    { (actionf_p1)T_MoveCeiling, sizeof(ceiling_t),     1, { PTR(ceiling_t, sector, PK_SECTOR) } },
    { (actionf_p1)T_MoveFloor,   sizeof(floormove_t),   1, { PTR(floormove_t, sector, PK_SECTOR) } },
    { (actionf_p1)T_MoveSplitPlane, sizeof(splitmove_t), 1, { PTR(splitmove_t, sector, PK_SECTOR) } },

    { (actionf_p1)T_CountdownTimer, sizeof(delay_t),    1, { PTR(delay_t, finishfunc, PK_FINISH) } },
    { (actionf_p1)T_LookAtCamera, sizeof(aimcamera_t),  2,
        { PTR(aimcamera_t, viewmobj, PK_MOBJ), PTR(aimcamera_t, activator, PK_PLAYER) } },
    { (actionf_p1)T_MovingCamera, sizeof(movecamera_t), 1, { PTR(movecamera_t, player, PK_PLAYER) } },
    { (actionf_p1)T_MobjFadeThinker, sizeof(mobjfade_t), 1, { PTR(mobjfade_t, mobj, PK_MOBJREF) } },
    { (actionf_p1)T_MobjExplode, sizeof(mobjexp_t),     1, { PTR(mobjexp_t, mobj, PK_MOBJREF) } },
    { (actionf_p1)T_Quake,       sizeof(quake_t),       0, { { 0, 0 } } }
};

#define NUMTHINKDEFS    ((int)(sizeof(thinkdefs) / sizeof(thinkdefs[0])))
#define NUMLIGHTDEFS    6       // the first six: they can be combined

#define MAXTHINKSIZE    128

#define SAVE_PAUSED     0x100       // flag in the saved type: stopped crusher or lift

static int DefByFunc(actionf_p1 func)
{
    int i;

    for(i = 0; i < NUMTHINKDEFS; i++)
    {
        if(thinkdefs[i].func == func)
            return i;
    }

    return -1;
}

// The type of a thinker that is saved (-1: not saved). A crusher or lift that was
// stopped has no function but is still in the active lists: it is saved as paused.
static int SaveType(const thinker_t* th)
{
    int i, def_index;

    def_index = DefByFunc(th->function.acp1);

    if(def_index >= 0)
        return def_index;

    if(th->function.acp1 != NULL)
        return -1;

    for(i = 0; i < MAXCEILINGS; i++)
    {
        if((const thinker_t*)activeceilings[i] == th)
            return DefByFunc((actionf_p1)T_MoveCeiling) | SAVE_PAUSED;
    }

    for(i = 0; i < MAXPLATS; i++)
    {
        if((const thinker_t*)activeplats[i] == th)
            return DefByFunc((actionf_p1)T_PlatRaise) | SAVE_PAUSED;
    }

    return -1;
}

// the pointer slot at a place in a thinker copy
#define SLOT(buf, off)  (*(uintptr_t*)((unsigned char*)(buf) + (off)))

//
// Is this object part of the save? (not: pending removal, laser shots, the camera of the
// chase/free camera cheat). The cameras of the map (MT_CAMERA without a player) are saved:
// the camera scenes of the level look for them.
//

static int MobjSaved(const mobj_t* mo)
{
    if(mo->mobjfunc == P_SafeRemoveMobj)
        return 0;

    if(mo->type == MT_CAMERA)
        return mo->player == NULL;

    return mo->type != MT_LASERMARKER && mo->type != MT_PROJ_LASER;
}

//
// Can the game be saved right now?
//

int G_CanSave(void)
{
    return gamestate == GS_LEVEL && !demoplayback &&
        players[0].mo && players[0].playerstate == PST_LIVE && players[0].health > 0;
}

static const char* G_SlotName(int slot)
{
    static char name[16];
    snprintf(name, sizeof(name), "save%i.sav", slot);
    return I_FilePath(name);
}

// Frees the number tables of SaveState
static void FreeSaveTables(void)
{
    free(ttab);
    free(ttype);
    free(mnums);
    ttab = NULL;
    ttype = NULL;
    mnums = NULL;
    ttabn = 0;
    mnumsn = 0;
}

// Number of a light function (1..NUMLIGHTDEFS) for the save, 0 = none
static uintptr_t LightFuncNum(uintptr_t func)
{
    uintptr_t found = 0;
    int k;

    for(k = 0; k < NUMLIGHTDEFS; k++)
    {
        if(func == (uintptr_t)thinkdefs[k].func)
            found = k + 1;
    }

    return found;
}

// The camera scenes move and turn the camera object of the player. After loading, the view
// is the player, so the scenes that were running must not go on (they would move the player).
static void RemoveCameraScenes(void)
{
    thinker_t* th;
    thinker_t* next;

    for(th = thinkercap.next; th != &thinkercap; th = next)
    {
        next = th->next;

        if(th->function.acp1 == (actionf_p1)T_LookAtCamera ||
            th->function.acp1 == (actionf_p1)T_MovingCamera)
            P_RemoveThinker(th);
    }
}

//
// Writing the state
//

static void SaveState(void)
{
    mobj_t* mo;
    thinker_t* th;
    player_t pl;
    int i, n;

    //
    // Number the objects (in the order of the list) and the thinkers; the numbers are used below
    //
    for(n = 0, mo = mobjhead.next; mo != &mobjhead; mo = mo->next)
        n += MobjSaved(mo);

    mnums = (mobjnum_t*)malloc((n ? n : 1) * sizeof(mobjnum_t));

    if(!mnums)
    {
        wfail = 1;
        return;
    }

    for(mnumsn = 0, mo = mobjhead.next; mo != &mobjhead; mo = mo->next)
    {
        if(MobjSaved(mo))
        {
            mnums[mnumsn].mo = mo;
            mnums[mnumsn].num = mnumsn + 1;
            mnumsn++;
        }
    }

    qsort(mnums, mnumsn, sizeof(mobjnum_t), CompareMobjNum);

    for(n = 0, th = thinkercap.next; th != &thinkercap; th = th->next)
        n++;

    ttab = (thinker_t**)malloc((n ? n : 1) * sizeof(thinker_t*));
    ttype = (int*)malloc((n ? n : 1) * sizeof(int));
    ttabn = 0;

    if(!ttab || !ttype)
    {
        FreeSaveTables();
        wfail = 1;
        return;
    }

    for(th = thinkercap.next; th != &thinkercap; th = th->next)
    {
        int t = SaveType(th);

        if(t >= 0)
        {
            ttype[ttabn] = t;
            ttab[ttabn++] = th;
        }
    }

    //
    // Player
    //
    pl = players[0];
    pl.mo = (mobj_t*)MobjNum(players[0].mo);
    pl.attacker = (mobj_t*)MobjNum(players[0].attacker);
    pl.cameratarget = (mobj_t*)MobjNum(players[0].cameratarget);
    pl.message = NULL;

    for(i = 0; i < NUMPSPRITES; i++)
        pl.psprites[i].state = (state_t*)NUM(players[0].psprites[i].state, states);

    WBytes(&pl, sizeof(pl));

    //
    // Objects (the same ones, in the same order as numbered above)
    //
    W32(mnumsn);

    for(mo = mobjhead.next; mo != &mobjhead; mo = mo->next)
    {
        mobj_t m;

        if(!MobjSaved(mo))
            continue;

        m = *mo;
        m.prev = m.next = m.snext = m.sprev = m.bnext = m.bprev = NULL;
        m.subsector = NULL;
        m.info = NULL;
        m.state = (state_t*)NUM(mo->state, states);
        m.target = (mobj_t*)MobjNum(mo->target);
        m.tracer = (mobj_t*)MobjNum(mo->tracer);
        m.player = (player_t*)(uintptr_t)(mo->player ? 1 : 0);
        m.mobjfunc = (mobjfunc_t)(uintptr_t)(mo->mobjfunc == P_RespawnSpecials ? 1 : 0);
        m.extradata = NULL;

        WBytes(&m, sizeof(m));
    }

    //
    // Thinkers
    //
    W32(ttabn);

    for(i = 0; i < ttabn; i++)
    {
        unsigned char buf[MAXTHINKSIZE];
        int def_index = ttype[i] & 0xff;
        const thinkdef_t* def = &thinkdefs[def_index];
        int p;

        memcpy(buf, ttab[i], def->size);

        for(p = 0; p < def->numptrs; p++)
        {
            int off = def->ptr[p].offset;
            uintptr_t v = SLOT(buf, off);

            switch(def->ptr[p].kind)
            {
            case PK_SECTOR:     v = NUM((sector_t*)v, sectors); break;
            case PK_MOBJ:
            case PK_MOBJREF:    v = MobjNum((mobj_t*)v); break;
            case PK_LIGHT:      v = NUM((light_t*)v, lights); break;
            case PK_THINKER:    v = ThinkNum((void*)v); break;
            case PK_PLAYER:     v = v ? 1 : 0; break;
            case PK_FINISH:     v = (v == (uintptr_t)G_CompleteLevel) ? 1 : 0; break;
            case PK_LIGHTFUNC:  v = LightFuncNum(v); break;
            }

            SLOT(buf, off) = v;
        }

        W16(ttype[i]);
        WBytes(buf + sizeof(thinker_t), def->size - sizeof(thinker_t));
    }

    //
    // Sectors, lines, sides, lights
    //
    for(i = 0; i < numsectors; i++)
    {
        sector_t* s = &sectors[i];

        W32(s->floorheight);
        W32(s->ceilingheight);
        W16(s->floorpic);
        W16(s->ceilingpic);
        W16(s->lightlevel);
        W16(s->special);
        W16(s->tag);
        WBytes(s->colors, sizeof(s->colors));
        W16(s->flags);
        W32(s->xoffset);
        W32(s->yoffset);
        W32(s->soundtraversed);
        W32((int)MobjNum(s->soundtarget));
        W32((int)ThinkNum(s->specialdata));
    }

    for(i = 0; i < numlines; i++)
    {
        line_t* l = &lines[i];

        W32(l->flags);
        W16(l->special);
        W16(l->tag);
        W32((int)ThinkNum(l->specialdata));
    }

    for(i = 0; i < numsides; i++)
    {
        side_t* sd = &sides[i];

        W32(sd->textureoffset);
        W32(sd->rowoffset);
        W16(sd->toptexture);
        W16(sd->bottomtexture);
        W16(sd->midtexture);
    }

    WBytes(lights, numlights * sizeof(light_t));

    //
    // Switches, texture animations, active lists
    //
    for(i = 0; i < MAXBUTTONS; i++)
    {
        W32((int)NUM(buttonlist[i].line, lines));
        W32(buttonlist[i].where);
        W32(buttonlist[i].btexture);
        W32(buttonlist[i].btimer);
    }

    W32(numanimdef);
    WBytes(animinfo, numanimdef * sizeof(animinfo_t));

    for(i = 0; i < MAXCEILINGS; i++)
        W32((int)ThinkNum(activeceilings[i]));

    for(i = 0; i < MAXPLATS; i++)
        W32((int)ThinkNum(activeplats[i]));

    //
    // Macros and counters
    //
    W32(macros.macrocount);

    for(i = 0; i < macros.macrocount; i++)
        W16(macros.def[i].count > 0 ? macros.def[i].data[0].id : 0);

    W32((int)NUM(macro, macros.def));
    W32((macro && nextmacro) ? (int)(nextmacro - macro->data) + 1 : 0);
    W32((int)MobjNum(mobjmacro));
    W32((int)ThinkNum(macrothinker));
    W16(macrocounter);
    W16(macroid);
    W16(globalint);
    W32(P_GetMacroTriggerOnce());

    WBytes(taglist, sizeof(taglist));
    W32(taglistidx);

    W32(leveltime);
    W32(totalkills);
    W32(totalitems);
    W32(totalsecret);
    W32(levelTimer);
    W32(levelTimeCount);
    W32(scrollfrac);
    W32(rndindex);

    FreeSaveTables();
}

int G_SaveToSlot(int slot)
{
    FILE* f;
    savehead_t h;
    char tmpname[300];
    int ok = 0;

    if(!G_CanSave())
        return 0;

    wbuf = NULL;
    wlen = wcap = 0;
    wfail = 0;

    SaveState();

    if(wfail)
    {
        free(wbuf);
        wbuf = NULL;
        I_Log("Save %i: out of memory", slot);
        return 0;
    }

    memset(&h, 0, sizeof(h));
    h.magic = SAVE_MAGIC;
    h.version = SAVE_VERSION;
    h.mobjsize = sizeof(mobj_t);
    h.playersize = sizeof(player_t);
    h.map = gamemap;
    h.skill = gameskill;
    h.nextmap = nextmap;
    h.tics = leveltime;
    h.checksum = G_StateChecksum();
    h.randstate = M_GetRandomState();
    h.numsectors = numsectors;
    h.numlines = numlines;
    h.numsides = numsides;
    h.numlights = numlights;
    h.paysize = wlen;
    h.paysum = Fnv(wbuf, wlen);

    // Written to a temporary file first, so that a full or removed SD card
    // does not destroy the save game that is already in the slot.
    snprintf(tmpname, sizeof(tmpname), "%s.tmp", G_SlotName(slot));
    f = fopen(tmpname, "wb");

    if(f)
    {
        ok = fwrite(&h, sizeof(h), 1, f) == 1 && fwrite(wbuf, 1, wlen, f) == wlen;

        if(fclose(f) != 0)
            ok = 0;
    }

    if(!ok)
        remove(tmpname);        // the old save game is still there
    else
    {
        remove(G_SlotName(slot));
        ok = rename(tmpname, G_SlotName(slot)) == 0;
    }

    if(!ok)
    {
        free(wbuf);
        wbuf = NULL;
        I_Log("Save %i: could not write the file (SD card full?)", slot);
        return 0;
    }

    I_Log("Save %i written: level %i, %i tics, %u bytes", slot, gamemap, leveltime, wlen);

    free(wbuf);
    wbuf = NULL;
    return 1;
}

static int HeaderOk(const savehead_t* h)
{
    return h->magic == SAVE_MAGIC && h->version == SAVE_VERSION &&
        h->mobjsize == sizeof(mobj_t) && h->playersize == sizeof(player_t) &&
        h->paysize < 16 * 1024 * 1024;
}

// Deletes the save game of a slot (the menu asks first)
void G_DeleteSlot(int slot)
{
    remove(G_SlotName(slot));
}

// Short info for the menu; returns 0 if the slot is empty, -1 if there is a file
// that cannot be used (damaged, or from another version)
int G_SlotInfo(int slot, char* out, int len)
{
    FILE* f = fopen(G_SlotName(slot), "rb");
    savehead_t h;
    int secs;

    if(!f)
        return 0;

    if(fread(&h, sizeof(h), 1, f) != 1 || !HeaderOk(&h))
    {
        fclose(f);
        return -1;
    }

    fclose(f);
    secs = h.tics / TICRATE;
    snprintf(out, len, "L%i %i:%02d", h.map, secs / 60, secs % 60);
    return 1;
}

// Reads the save game and remembers it for the next level start. Returns 1, 0 if the slot is
// empty or the file cannot be used, -1 if its map is not in the WAD (e.g. a Lost Level with
// a WAD made from the ROM)
int G_LoadFromSlot(int slot)
{
    FILE* f = fopen(G_SlotName(slot), "rb");
    savehead_t h;

    if(!f)
        return 0;

    if(fread(&h, sizeof(h), 1, f) != 1 || !HeaderOk(&h))
    {
        fclose(f);
        I_Log("Save %i: invalid or from another version", slot);
        return 0;
    }

    free(pend_data);
    pend_data = (unsigned char*)malloc(h.paysize ? h.paysize : 1);

    if(!pend_data || fread(pend_data, 1, h.paysize, f) != h.paysize ||
        Fnv(pend_data, h.paysize) != h.paysum)
    {
        fclose(f);
        free(pend_data);
        pend_data = NULL;
        I_Log("Save %i: damaged", slot);
        return 0;
    }

    fclose(f);

    if(!G_MapExists(h.map))
    {
        free(pend_data);
        pend_data = NULL;
        I_Log("Save %i: level %i is not in the WAD", slot, h.map);
        return -1;
    }

    pend_map = h.map;
    pend_skill = h.skill;
    pend_nextmap = h.nextmap;
    pend_checksum = h.checksum;
    pend_rand = h.randstate;
    pend_size = h.paysize;
    pend_counts[0] = h.numsectors;
    pend_counts[1] = h.numlines;
    pend_counts[2] = h.numsides;
    pend_counts[3] = h.numlights;
    pend = 1;
    return 1;
}

int G_LoadPending(void)
{
    return pend;
}

// True while a save of the map being played is loaded: the music keeps playing
int G_KeepMusic(void)
{
    return pend && gamestate == GS_LEVEL && pend_map == gamemap;
}

// Start of G_DoLoadLevel: set the target level
void G_ApplyPendingLoad(void)
{
    if(!pend)
        return;

    gamemap = pend_map;
    nextmap = pend_nextmap;
    gameskill = (skill_t)pend_skill;
    usergame = true;
}

//
// Removing everything the level start created
//

static void ClearState(void)
{
    mobj_t* mo;
    thinker_t* th;
    int i;

    for(mo = mobjhead.next; mo != &mobjhead; )
    {
        mobj_t* next = mo->next;

        P_UnsetThingPosition(mo);
        Z_Free(mo);
        mo = next;
    }

    for(th = thinkercap.next; th != &thinkercap; )
    {
        thinker_t* next = th->next;

        Z_Free(th);
        th = next;
    }

    P_InitThinkers();
    P_InitMacroVars();
    players[0].mo = NULL;

    for(i = 0; i < numsectors; i++)
    {
        sectors[i].soundtarget = NULL;
        sectors[i].specialdata = NULL;
        sectors[i].thinglist = NULL;
    }

    // The block lists start empty as well, like the sector lists above: the loaded objects are
    // linked in again, and no list may keep a pointer to an object freed above (a stale entry
    // there crashes later when a shot or a move walks through that block)
    memset(blocklinks, 0, sizeof(*blocklinks) * bmapwidth * bmapheight);

    for(i = 0; i < numlines; i++)
        lines[i].specialdata = NULL;

    for(i = 0; i < MAXCEILINGS; i++)
        activeceilings[i] = NULL;

    for(i = 0; i < MAXPLATS; i++)
        activeplats[i] = NULL;

    memset(buttonlist, 0, sizeof(buttonlist));
}

//
// Re-creating the state
//

static void RestoreState(void)
{
    player_t pl;
    int i, n;
    int nmobjs;
    mobj_t** mlist;
    int* defs;      // thinker type (index into thinkdefs) per loaded thinker

    read_pos = pend_data;
    read_end = pend_data + pend_size;

    ClearState();

    //
    // Player (pointers are set below, when the objects exist)
    //
    RBytes(&pl, sizeof(pl));

    //
    // Objects
    //
    nmobjs = R32();

    if(nmobjs < 0 || nmobjs > 100000)
        I_Error("Save game is damaged (object count)");

    mlist = (mobj_t**)malloc((nmobjs ? nmobjs : 1) * sizeof(mobj_t*));

    if(!mlist)
        I_Error("Loading save: out of memory");

    mtab = mlist;
    mtabn = nmobjs;

    for(i = 0; i < nmobjs; i++)
    {
        mobj_t* mo = (mobj_t*)Z_Calloc(sizeof(mobj_t), PU_LEVEL, NULL);

        RBytes(mo, sizeof(mobj_t));
        mlist[i] = mo;
    }

    for(i = 0; i < nmobjs; i++)
    {
        mobj_t* mo = mlist[i];
        uintptr_t state = (uintptr_t)mo->state;
        uintptr_t target = (uintptr_t)mo->target;
        uintptr_t tracer = (uintptr_t)mo->tracer;
        int isplayer = mo->player ? 1 : 0;
        int respawn = (uintptr_t)mo->mobjfunc ? 1 : 0;

        if(state > NUMSTATES || (unsigned)mo->type >= NUMMOBJTYPES)
            I_Error("Save game is damaged (object)");

        mo->info = &mobjinfo[mo->type];
        mo->state = state ? &states[state - 1] : NULL;
        mo->player = isplayer ? &players[0] : NULL;
        mo->mobjfunc = respawn ? P_RespawnSpecials : NULL;
        mo->extradata = NULL;
        mo->target = NULL;
        mo->tracer = NULL;
        mo->refcount = 0;

        // interpolation starts again
        mo->ivalid = 0;
        mo->iswapped = 0;

        P_LinkMobj(mo);
        P_SetThingPosition(mo);

        // targets (they count references, so they are set after all objects exist)
        mo->cx = (fixed_t)target;
        mo->cy = (fixed_t)tracer;
    }

    for(i = 0; i < nmobjs; i++)
    {
        mobj_t* mo = mlist[i];

        P_SetTarget(&mo->target, MobjFrom((uintptr_t)mo->cx));
        P_SetTarget(&mo->tracer, MobjFrom((uintptr_t)mo->cy));
        mo->cx = mo->cy = 0;
    }

    //
    // Player
    //
    players[0] = pl;
    players[0].mo = MobjFrom((uintptr_t)pl.mo);
    // attacker and cameratarget are not essential: a number outside the list (older saves
    // could contain a stale pointer) simply means none
    players[0].attacker = (uintptr_t)pl.attacker <= (uintptr_t)mtabn ? MobjFrom((uintptr_t)pl.attacker) : NULL;
    players[0].cameratarget = (uintptr_t)pl.cameratarget <= (uintptr_t)mtabn ? MobjFrom((uintptr_t)pl.cameratarget) : NULL;
    players[0].message = NULL;

    for(i = 0; i < NUMPSPRITES; i++)
    {
        uintptr_t st = (uintptr_t)pl.psprites[i].state;

        if(st > NUMSTATES)
            I_Error("Save game is damaged (weapon state)");

        players[0].psprites[i].state = st ? &states[st - 1] : NULL;
    }

    // debug cameras are not saved
    players[0].cheats &= ~(CF_CHASECAM | CF_FLOATCAM | CF_SPECTATOR);

    if(!players[0].mo)
        I_Error("Save game is damaged (no player)");

    // The view is always the player again (a camera scene that was running is ended below)
    players[0].cameratarget = players[0].mo;

    //
    // Thinkers
    //
    n = R32();

    if(n < 0 || n > 100000)
        I_Error("Save game is damaged (thinker count)");

    ttab = (thinker_t**)malloc((n ? n : 1) * sizeof(thinker_t*));

    if(!ttab)
        I_Error("Loading save: out of memory");

    ttabn = n;

    defs = (int*)malloc((n ? n : 1) * sizeof(int));

    if(!defs)
        I_Error("Loading save: out of memory");

    for(i = 0; i < n; i++)
    {
        int type = R16();
        int paused = type & SAVE_PAUSED;
        int def_index = type & 0xff;
        const thinkdef_t* def;
        thinker_t* th;

        if(def_index >= NUMTHINKDEFS)
            I_Error("Save game is damaged (thinker type)");

        def = &thinkdefs[def_index];
        th = (thinker_t*)Z_Malloc(def->size, PU_LEVSPEC, 0);
        memset(th, 0, def->size);
        RBytes((unsigned char*)th + sizeof(thinker_t), def->size - sizeof(thinker_t));
        th->function.acp1 = paused ? NULL : def->func;
        P_AddThinker(th);

        ttab[i] = th;
        defs[i] = def_index;
    }

    // pointers inside the thinkers (they can refer to each other)
    for(i = 0; i < n; i++)
    {
        const thinkdef_t* def = &thinkdefs[defs[i]];
        int p;

        for(p = 0; p < def->numptrs; p++)
        {
            uintptr_t* slot = &SLOT(ttab[i], def->ptr[p].offset);
            uintptr_t v = *slot;

            switch(def->ptr[p].kind)
            {
            case PK_SECTOR:     v = (uintptr_t)SECTOR_FROM(v); break;
            case PK_MOBJ:
            case PK_MOBJREF:    v = (uintptr_t)MobjFrom(v); break;
            case PK_LIGHT:      v = (uintptr_t)LIGHT_FROM(v); break;
            case PK_THINKER:    v = (uintptr_t)ThinkFrom(v); break;
            case PK_PLAYER:     v = v ? (uintptr_t)&players[0] : 0; break;
            case PK_FINISH:     v = v ? (uintptr_t)G_CompleteLevel : 0; break;
            case PK_LIGHTFUNC:
                if(v > NUMLIGHTDEFS)
                    I_Error("Save game is damaged (light type)");

                v = v ? (uintptr_t)thinkdefs[v - 1].func : 0;
                break;
            }

            *slot = v;
        }

        // the objects that are referred to count it
        for(p = 0; p < def->numptrs; p++)
        {
            if(def->ptr[p].kind == PK_MOBJREF)
            {
                mobj_t** mp = (mobj_t**)&SLOT(ttab[i], def->ptr[p].offset);
                mobj_t* target = *mp;

                *mp = NULL;
                P_SetTarget(mp, target);

                // fade and explode need their object: it was not saved
                // (a laser marker or an object that was being removed)
                if(!target)
                    P_RemoveThinker(ttab[i]);
            }
        }
    }

    free(defs);

    //
    // Sectors, lines, sides, lights
    //
    for(i = 0; i < numsectors; i++)
    {
        sector_t* s = &sectors[i];

        s->floorheight = R32();
        s->ceilingheight = R32();
        s->floorpic = (word)R16();
        s->ceilingpic = (word)R16();
        s->lightlevel = (short)R16();
        s->special = (short)R16();
        s->tag = (short)R16();
        RBytes(s->colors, sizeof(s->colors));
        s->flags = (word)R16();
        s->xoffset = R32();
        s->yoffset = R32();
        s->soundtraversed = R32();
        P_SetTarget(&s->soundtarget, MobjFrom((uintptr_t)(unsigned)R32()));
        s->specialdata = ThinkFrom((uintptr_t)(unsigned)R32());

        // the heights of the in-between frames start from here
        s->frame_z1[0] = s->frame_z1[1] = s->floorheight;
        s->frame_z2[0] = s->frame_z2[1] = s->ceilingheight;
    }

    for(i = 0; i < numlines; i++)
    {
        line_t* l = &lines[i];

        l->flags = R32();
        l->special = (short)R16();
        l->tag = (short)R16();
        l->specialdata = ThinkFrom((uintptr_t)(unsigned)R32());
    }

    for(i = 0; i < numsides; i++)
    {
        side_t* sd = &sides[i];

        sd->textureoffset = R32();
        sd->rowoffset = R32();
        sd->toptexture = (short)R16();
        sd->bottomtexture = (short)R16();
        sd->midtexture = (short)R16();
    }

    RBytes(lights, numlights * sizeof(light_t));

    //
    // Switches, texture animations, active lists
    //
    for(i = 0; i < MAXBUTTONS; i++)
    {
        button_t* b = &buttonlist[i];

        b->line = LINE_FROM((uintptr_t)(unsigned)R32());
        b->where = (bwhere_e)R32();
        b->btexture = R32();
        b->btimer = R32();
        b->soundorg = NULL;

        if(b->line && b->line->frontsector && SWITCHMASK(b->line->flags))
            b->soundorg = (mobj_t*)&b->line->frontsector->soundorg;
    }

    n = R32();

    if(n != numanimdef)
        I_Error("Save game does not match the level (animations)");

    RBytes(animinfo, numanimdef * sizeof(animinfo_t));

    for(i = 0; i < MAXCEILINGS; i++)
        activeceilings[i] = (ceiling_t*)ThinkFrom((uintptr_t)(unsigned)R32());

    for(i = 0; i < MAXPLATS; i++)
        activeplats[i] = (plat_t*)ThinkFrom((uintptr_t)(unsigned)R32());

    //
    // Macros and counters
    //
    n = R32();

    if(n != macros.macrocount)
        I_Error("Save game does not match the level (macros)");

    for(i = 0; i < macros.macrocount; i++)
    {
        int id = R16();

        if(macros.def[i].count > 0)
            macros.def[i].data[0].id = (short)id;
    }

    n = R32();

    if(n < 0 || n > macros.macrocount)
        I_Error("Save game is damaged (macro)");

    macro = n ? &macros.def[n - 1] : NULL;

    n = R32();

    if(macro && n > 0 && n <= macro->count)
        nextmacro = &macro->data[n - 1];
    else
        nextmacro = NULL;

    mobjmacro = MobjFrom((uintptr_t)(unsigned)R32());
    macrothinker = ThinkFrom((uintptr_t)(unsigned)R32());
    macrocounter = (short)R16();
    macroid = (short)R16();
    globalint = (short)R16();
    P_SetMacroTriggerOnce(R32());

    RBytes(taglist, sizeof(taglist));
    taglistidx = R32() & (MAXQUEUELIST - 1);

    leveltime = R32();
    totalkills = R32();
    totalitems = R32();
    totalsecret = R32();
    levelTimer = R32();
    levelTimeCount = R32();
    scrollfrac = R32();
    n = R32();
    M_SetRandomState(pend_rand, n);

    RemoveCameraScenes();

    free(ttab);
    ttab = NULL;
    ttabn = 0;
    free(mlist);
    mtab = NULL;
    mtabn = 0;
}

// End of P_Start: put the saved state into the freshly built level
void G_AfterLevelStart(void)
{
    unsigned chk;

    if(!pend)
        return;

    pend = 0;

    // the level that was built must be the one that was saved
    if(pend_counts[0] != numsectors || pend_counts[1] != numlines ||
        pend_counts[2] != numsides || pend_counts[3] != numlights)
        I_Error("Save game does not match the level (is DOOM64.WAD the same?)");

    RestoreState();

    free(pend_data);
    pend_data = NULL;

    R_RefreshBrightness();
    P_RefreshWeaponSounds(&players[0]);

    chk = G_StateChecksum();

    if(chk != pend_checksum)
        I_Log("Loading save: DEVIATION (checksum %08x, expected %08x), leveltime %i",
            chk, pend_checksum, leveltime);
    else
        I_Log("Save loaded: checksum matches, leveltime %i", leveltime);

    R_InterpSnapshot();
}
