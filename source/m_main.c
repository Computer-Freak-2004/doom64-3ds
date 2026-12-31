#include <stdio.h>
#include <string.h>
#include "doomdef.h"
#include "d_main.h"
#include "p_local.h"
#include "sounds.h"
#include "s_sound.h"
#include "st_main.h"
#include "r_local.h"
#include "g_game.h"
#include "d_englsh.h"

typedef struct
{
    char* name;
    int x;
    int y;
} menuitem_t;

static void(*menudrawfunc)(void) = NULL;
static int m_menuitems = 0;
static int m_currentmenu = 0;
static int m_itemOn = 0;
static menuitem_t* menu;
static int menuskulldelay = 0;
static dboolean showfullitemvalue[2] = { false, false };
static int m_menualpha = 0x1F;
static int m_menuexec = -1;
static int m_menuchoice = -1;
static int m_levelwarp = 0;
static int m_newgamemap = 1;    // first map of the episode chosen in New Game
static int m_soundtest_id = 0;
static int m_bindslot = 0;      // controls menu: which of the two buttons of an action is edited
static int m_capturing = 0;     // controls menu: waiting for the button to assign
static int m_scroll = 0;        // Controls and Buttons menus: how far the lines are scrolled up (pixels)

#define MENUFONTRED ARGB16(m_menualpha, 31, 0, 0)
#define MENUFONTWHITE ARGB16(m_menualpha, 31, 31, 31)
#define M_DRAWSKULL() ST_DrawBigFont(menu[m_itemOn].x - 34, menu[m_itemOn].y - 8, MENUFONTWHITE, "*")
#define M_DRAWARROW() ST_DrawBigFont(menu[m_itemOn].x - 12, menu[m_itemOn].y - 2, MENUFONTWHITE, "/l")
#define M_DRAWDYNAMICITEM1(item, offset, color, str)            \
    ST_DrawBigFont(menulist[item].x + offset, menulist[item].y, \
    color, str)
#define M_DRAWDYNAMICITEM2(item, offset, color, str)            \
    ST_DrawMessage(menulist[item].x + offset, menulist[item].y, \
    color, str)

dboolean menuactive = false;

// Settings (sliders 0..M_SLIDERMAX)
#define M_SLIDERMAX 32
int m_brightness = 16;          // 16 = default (brightness 100)
int m_gamma = 16;               // 16 = default (no change), 0 = darker mid-tones, 32 = brighter
int m_musicvol = 20;
int m_sfxvol = 26;
int m_showmessages = 1;
int m_showstatusbar = 1;
int m_turnspeed = 24;           // factor = m_turnspeed / 8 (24 = 3x)
int m_runtoggle = 1;            // 0 = hold the run button, 1 = it toggles
extern int p_noendfade;          // p_tick.c
int m_runstate = 0;             // toggle mode: running is switched on (saved)
int m_padturn = 0;              // Circle Pad: 0 = forward/back and strafe, 1 = forward/back and turn
int m_deadzone = 8;             // Circle Pad deadzone, slider 0..M_SLIDERMAX (8 = 15 of about 155, see n3ds.c)
int m_cdeadzone = 8;            // C-Stick deadzone, like m_deadzone
int m_gyro = 0;                 // gyro aiming: 0 = Off, 1 = On (see n3ds.c)
int m_gyrostrength = 16;        // gyro aiming strength, slider 0..M_SLIDERMAX: low to high
int m_gyroaxis = 1;             // only in the settings file: gyro axis for turning, 0 = x, 1 = y, 2 = z
int m_gyroinvert = 0;           // only in the settings file: 1 = turn the other way
int m_showfps = 0;
int m_vsync = 0;                // 0 = On, 1 = Off (see GX_EndFrame); default see M_DefaultVsync
int m_fpslimit = 3;             // 0..4 = 30, 40, 50, 60 fps, no limit (see GX_EndFrame)
int m_reduceflash = 0;          // 1 = blinking sector lights and lightning are softened (r_draw.c)

//
// Button assignment
//
// Each action (ACT_*) has two slots, each holding an index into m_buttons (0 = none).
// A button may be used by one action only: assigning it takes it away from where it
// was. m_bindmask holds the DKEY bits of both slots for the game to test; it is
// rebuilt by M_ApplySettings. The D-Pad, Start and the touch screen are not assignable.
//

#define M_NUMBUTTONS 10

static const struct { const char* name; int bit; } m_buttons[M_NUMBUTTONS] =
{
    { "-", 0 }, { "A", DKEY_A }, { "B", DKEY_B }, { "X", DKEY_X }, { "Y", DKEY_Y },
    { "L", DKEY_L }, { "R", DKEY_R }, { "ZL", DKEY_ZL }, { "ZR", DKEY_ZR },
    { "Select", DKEY_SELECT }
};

// the defaults, as indices into m_buttons: fire R/ZR, use A, run L/ZL, strafe left/right
// none, next weapon X, previous weapon Y, map zoom Select, gyro B
static const int m_binddefault[NUM_ACTIONS][2] =
{
    { 6, 8 }, { 1, 0 }, { 5, 7 }, { 0, 0 }, { 0, 0 }, { 3, 0 }, { 4, 0 }, { 9, 0 }, { 2, 0 }
};

static int m_bind[NUM_ACTIONS][2] =
{
    { 6, 8 }, { 1, 0 }, { 5, 7 }, { 0, 0 }, { 0, 0 }, { 3, 0 }, { 4, 0 }, { 9, 0 }, { 2, 0 }
};

int m_bindmask[NUM_ACTIONS] =
{
    DKEY_R | DKEY_ZR, DKEY_A, DKEY_L | DKEY_ZL, 0, 0, DKEY_X, DKEY_Y, DKEY_SELECT, DKEY_B
};

static void M_ResetBindings(void)
{
    memcpy(m_bind, m_binddefault, sizeof(m_bind));
}

// Removes a button that is used twice (only possible in an edited settings file)
static void M_FixBindings(void)
{
    int a, s, a2, s2;

    for(a = 0; a < NUM_ACTIONS; a++)
    {
        for(s = 0; s < 2; s++)
        {
            if(!m_bind[a][s])
                continue;

            for(a2 = a; a2 < NUM_ACTIONS; a2++)
            {
                for(s2 = (a2 == a ? s + 1 : 0); s2 < 2; s2++)
                {
                    if(m_bind[a2][s2] == m_bind[a][s])
                        m_bind[a2][s2] = 0;
                }
            }
        }
    }
}

// Gives the button to one action slot (and takes it away from every other)
static void M_AssignButton(int action, int slot, int button)
{
    int a, s;

    for(a = 0; a < NUM_ACTIONS; a++)
    {
        for(s = 0; s < 2; s++)
        {
            if(m_bind[a][s] == button)
                m_bind[a][s] = 0;
        }
    }

    m_bind[action][slot] = button;
}

// With VSync on only 30 and 60 fps are possible, so only these can be selected
static int M_FpsLimitAllowed(int v)
{
    return m_vsync == 1 || v == 0 || v == 3;
}

// Steps to the next allowed limit (dir > 0 = up, otherwise down)
static void M_StepFpsLimit(int dir)
{
    int i;

    for(i = 0; i < 5; i++)
    {
        m_fpslimit = (m_fpslimit + (dir > 0 ? 1 : 4)) % 5;

        if(M_FpsLimitAllowed(m_fpslimit))
            break;
    }
}

// Changes a limit that is not allowed any more (40, 50 -> 30, no limit -> 60)
static void M_FixFpsLimit(void)
{
    if(!M_FpsLimitAllowed(m_fpslimit))
        m_fpslimit = (m_fpslimit < 3) ? 0 : 3;
}

static void M_ApplySettings(void)
{
    int a;

    S_SetMusicVolume((float)m_musicvol * 100.0f / M_SLIDERMAX);
    S_SetSoundVolume((float)m_sfxvol * 100.0f / M_SLIDERMAX);
    R_RefreshBrightness();

    for(a = 0; a < NUM_ACTIONS; a++)
        m_bindmask[a] = m_buttons[m_bind[a][0]].bit | m_buttons[m_bind[a][1]].bit;
}


//
// Saving/loading settings (sdmc:/3ds/doom64/settings.cfg)
//

static const struct { const char* name; int* var; int def; int max; } m_settings[] =
{
    { "brightness",  &m_brightness,   16, M_SLIDERMAX },
    { "gamma",       &m_gamma,        16, M_SLIDERMAX },
    { "musicvol",    &m_musicvol,     20, M_SLIDERMAX },
    { "sfxvol",      &m_sfxvol,       26, M_SLIDERMAX },
    { "messages",    &m_showmessages,  1, 1 },
    { "statusbar",   &m_showstatusbar, 1, 1 },
    { "fps",         &m_showfps,       0, 1 },
    { "turnspeed",   &m_turnspeed,    24, M_SLIDERMAX },
    { "runtoggle",   &m_runtoggle,     1, 1 },
    { "runstate",    &m_runstate,      0, 1 },
    { "padturn",     &m_padturn,       0, 1 },
    { "deadzone",    &m_deadzone,      8, M_SLIDERMAX },
    { "cdeadzone",   &m_cdeadzone,     8, M_SLIDERMAX },
    { "gyroon",      &m_gyro,          0, 1 },
    { "gyrostrength", &m_gyrostrength, 16, M_SLIDERMAX },
    { "gyroaxis",    &m_gyroaxis,      1, 2 },
    { "gyroinvert",  &m_gyroinvert,    0, 1 },
    { "vsync",       &m_vsync,         0, 1 },
    { "fpslimit",    &m_fpslimit,      3, 4 },
    { "reduceflash", &m_reduceflash,   0, 1 },
    { "map",         &am_visible,      1, 1 },
    { "mapzoom",     &am_zoomstep,     2, 3 },
    { "fire1",       &m_bind[ACT_FIRE][0],     6, M_NUMBUTTONS - 1 },
    { "fire2",       &m_bind[ACT_FIRE][1],     8, M_NUMBUTTONS - 1 },
    { "use1",        &m_bind[ACT_USE][0],      1, M_NUMBUTTONS - 1 },
    { "use2",        &m_bind[ACT_USE][1],      0, M_NUMBUTTONS - 1 },
    { "run1",        &m_bind[ACT_RUN][0],      5, M_NUMBUTTONS - 1 },
    { "run2",        &m_bind[ACT_RUN][1],      7, M_NUMBUTTONS - 1 },
    { "strafeleft1",  &m_bind[ACT_STRAFELEFT][0],  0, M_NUMBUTTONS - 1 },
    { "strafeleft2",  &m_bind[ACT_STRAFELEFT][1],  0, M_NUMBUTTONS - 1 },
    { "straferight1", &m_bind[ACT_STRAFERIGHT][0], 0, M_NUMBUTTONS - 1 },
    { "straferight2", &m_bind[ACT_STRAFERIGHT][1], 0, M_NUMBUTTONS - 1 },
    { "nextweap1",   &m_bind[ACT_NEXTWEAP][0], 3, M_NUMBUTTONS - 1 },
    { "nextweap2",   &m_bind[ACT_NEXTWEAP][1], 0, M_NUMBUTTONS - 1 },
    { "prevweap1",   &m_bind[ACT_PREVWEAP][0], 4, M_NUMBUTTONS - 1 },
    { "prevweap2",   &m_bind[ACT_PREVWEAP][1], 0, M_NUMBUTTONS - 1 },
    { "mapzoom1",    &m_bind[ACT_MAPZOOM][0],  9, M_NUMBUTTONS - 1 },
    { "mapzoom2",    &m_bind[ACT_MAPZOOM][1],  0, M_NUMBUTTONS - 1 },
    { "gyrobtn1",    &m_bind[ACT_GYRO][0],     2, M_NUMBUTTONS - 1 },
    { "gyrobtn2",    &m_bind[ACT_GYRO][1],     0, M_NUMBUTTONS - 1 },
};

#define M_NUMSETTINGS   (int)(sizeof(m_settings) / sizeof(m_settings[0]))

static int m_saved[M_NUMSETTINGS];
static int m_savedvalid = 0;

void M_SaveSettings(void)
{
    FILE* f;
    int i, changed = !m_savedvalid;

    for(i = 0; i < M_NUMSETTINGS && !changed; i++)
        if(m_saved[i] != *m_settings[i].var)
            changed = 1;

    if(!changed)
        return;

    f = fopen(I_FilePath("settings.cfg"), "w");
    if(!f)
        return;

    for(i = 0; i < M_NUMSETTINGS; i++)
    {
        fprintf(f, "%s %i\n", m_settings[i].name, *m_settings[i].var);
        m_saved[i] = *m_settings[i].var;
    }

    fclose(f);
    m_savedvalid = 1;
}

// VSync default: on for the New 3DS (even frame times), off for the Old 3DS (a frame that
// misses the vblank does not have to wait for the next one; hardly any tearing in tests)
static int M_DefaultVsync(void)
{
    return I_IsNew3DS() ? 0 : 1;
}

void M_LoadSettings(void)
{
    FILE* f = fopen(I_FilePath("settings.cfg"), "r");
    char key[32];
    int val, i;
    int found = 0;

    m_vsync = M_DefaultVsync();

    if(f)
    {
        while(fscanf(f, "%31s %i", key, &val) == 2)
        {
            for(i = 0; i < M_NUMSETTINGS; i++)
            {
                if(!strcmp(key, m_settings[i].name))
                {
                    found++;
                    if(val < 0) val = 0;
                    if(val > m_settings[i].max) val = m_settings[i].max;
                    if(m_settings[i].var == &m_turnspeed && val < 2) val = 2;   // turn speed at least 2
                    *m_settings[i].var = val;
                }
            }
        }
        fclose(f);

        if(!found)
            I_Log("Settings: settings.cfg has no valid entries, using the defaults");
    }
    else
        I_Log("Settings: no settings.cfg, using the defaults");

    M_FixFpsLimit();
    M_FixBindings();

    for(i = 0; i < M_NUMSETTINGS; i++)
        m_saved[i] = *m_settings[i].var;
    m_savedvalid = f != NULL;

    M_ApplySettings();
}

// Level warp (Debug menu): the next map in direction dir that is in the WAD (not MAP33, the
// title map). Returns 0 if there is none.
static int M_StepWarp(int dir)
{
    int map;

    for(map = m_levelwarp + 1 + dir; map >= 1 && map <= 99; map += dir)
    {
        if(map != 33 && G_MapExists(map))
        {
            m_levelwarp = map - 1;
            return 1;
        }
    }

    return 0;
}

static int M_Slide(int v, int dir)
{
    v += dir;
    if(v < 0) v = 0;
    if(v > M_SLIDERMAX) v = M_SLIDERMAX;
    return v;
}
int menuskullcounter = 0;

enum
{
    menu_newgame,
    menu_loadmain,
    menu_options1,
    menu_quitgame,
    menu_savegame,
    menu_loadgame,
    menu_options2,
    menu_mainmenu,
    menu_restartlevel,
    menu_debug,
    menu_controls,
    menu_volume,
    menu_display,
    menu_returnpaused,
    menu_quitmain_yes,
    menu_quitmain_no,
    menu_restart_yes,
    menu_restart_no,
    menu_levelwarp,
    menu_soundtest,
    menu_nolights,
    menu_godmode,
    menu_noclip,
    menu_allkeys,
    menu_allweapons,
    menu_mapall,
    menu_lockmonsters,
    menu_devmode,
    menu_fps,
    menu_returnpaused2,
    menu_brightness,
    menu_gamma,
    menu_messages,
    menu_statusbar,
    menu_flashing,
    menu_vsync,
    menu_fpslimit,
    menu_displaydefault,
    menu_returndisplay,
    menu_musicvolume,
    menu_soundvolume,
    menu_sounddefault,
    menu_returnsound,
    menu_turnspeed,
    menu_runmode,
    menu_padmode,
    menu_deadzone,
    menu_cdeadzone,
    menu_gyro,
    menu_remap,
    menu_ctrldefault,
    menu_returnctrl,
    menu_bind_fire,         // the assignable actions, in the order of ACT_*
    menu_bind_use,
    menu_bind_run,
    menu_bind_strafeleft,
    menu_bind_straferight,
    menu_bind_next,
    menu_bind_prev,
    menu_bind_map,
    menu_bind_gyro,
    menu_binddefault,
    menu_returnbind,
    menu_episode1,
    menu_episode2,
    menu_episode3,
    menu_skbaby,
    menu_skeasy,
    menu_skmedium,
    menu_skhard,
    menu_skillreturn,   // not shown: B in the skill menu (back to the episodes or the main menu)
    menu_slot1,
    menu_slot2,
    menu_slot3,
    menu_slot4,
    menu_slot5,
    menu_slot6,
    menu_slotreturn,
    NUM_MENU_ITEMS
};

#define MENU_MAINMENU       menu_newgame
#define MENU_GAMEMENU       menu_savegame
#define MENU_SLOTS          menu_slot1
#define NUM_SLOTS           6
#define MENU_GAMEOPTIONS    menu_controls
#define MENU_QUITTOMAIN     menu_quitmain_yes
#define MENU_RESTARTLEVEL   menu_restart_yes
#define MENU_DEBUGMENU      menu_levelwarp
#define MENU_DISPLAY        menu_brightness
#define MENU_VOLUME         menu_musicvolume
#define MENU_CONTROLS       menu_turnspeed
#define NUM_CONTROLS_ITEMS  9
#define MENU_BUTTONS        menu_bind_fire
#define NUM_BUTTONS_ITEMS   11
#define MENU_SKILL          menu_skbaby
#define MENU_EPISODE        menu_episode1

static char m_slotnames[6][24];
static int m_slotfull[6];       // 1 = the slot has a save game
static int m_slotmode = 0;      // 0 = save, 1 = load
static int m_delslot = 0;       // slot (1..6) that waits for the delete confirmation, 0 = none
static const char* m_slotmsg = NULL;    // message at the bottom of the slot menu (error), or NULL

static menuitem_t menulist[NUM_MENU_ITEMS] =
{
    { "New Game", 82, 144 },
    { "Load Game", 82, 160 },
    { "Options", 82, 176 },
    { "Quit Game", 82, 192 },
    { "Save Game", 82, 46 },
    { "Load Game", 82, 64 },
    { "Options", 82, 82 },
    { "Main Menu", 82, 100 },
    { "Restart Level", 82, 118 },
    { "Debug", 82, 136 },
    { "Controls", 82, 64 },
    { "Volume", 82, 82 },
    { "Display", 82, 100 },
    { "/r Return", 82, 118 },
    { "Yes", 108, 80 },
    { "No", 108, 98 },
    { "Yes", 108, 80 },
    { "No", 108, 98 },
    { "Warp To Level:", 32, 42 },
    { "Sound Test:", 32, 53 },
    { "No Lights", 32, 64 },
    { "God Mode", 32, 75 },
    { "No Clip", 32, 86 },
    { "All Keys", 32, 97 },
    { "All Weapons", 32, 108 },
    { "Map Everything", 32, 119 },
    { "Lock Monsters", 32, 130 },
    { "Developer Mode", 32, 141 },
    { "FPS Counter", 32, 152 },
    { "Return", 32, 163 },
    { "Brightness", 28, 16 },
    { "Gamma", 28, 52 },
    { "Messages:", 28, 88 },
    { "Status Bar:", 28, 104 },
    { "Flashing:", 28, 120 },
    { "VSync:", 28, 136 },
    { "FPS Limit:", 28, 152 },
    { "Default", 28, 168 },
    { "/r Return", 28, 186 },
    { "Music Volume", 64, 52 },
    { "Sound Volume", 64, 88 },
    { "Default", 64, 124 },
    { "/r Return", 64, 142 },
    { "Turn Speed", 16, 12 },
    { "Run Mode:", 16, 46 },
    { "Pad Mode:", 16, 61 },
    { "Pad Deadzone", 16, 66 },
    { "C-Stick Deadzone", 16, 69 },
    { "Gyro Aim:", 16, 72 },
    { "Remap Buttons", 16, 98 },
    { "Default", 16, 128 },
    { "/r Return", 16, 143 },
    { "Fire", 16, 28 },
    { "Use", 16, 43 },
    { "Run", 16, 58 },
    { "Strafe Left", 16, 63 },
    { "Strafe Right", 16, 68 },
    { "Next Weapon", 16, 73 },
    { "Prev Weapon", 16, 88 },
    { "Map Zoom", 16, 103 },
    { "Gyro Hold", 16, 118 },
    { "Default", 16, 140 },
    { "/r Return", 16, 155 },
    { "The Absolution", 56, 64 },     // names as in the episode table of g_game.c
    { "Fun Levels", 56, 82 },
    { "The Lost Levels", 56, 100 },
    { "Be Gentle!", 70, 64 },
    { "Bring It On!", 70, 82 },
    { "I Own Doom!", 70, 100 },
    { "Watch Me Die!", 70, 118 },
    { "", 0, 0 },
    { m_slotnames[0], 32, 52 },
    { m_slotnames[1], 32, 70 },
    { m_slotnames[2], 32, 88 },
    { m_slotnames[3], 32, 106 },
    { m_slotnames[4], 32, 124 },
    { m_slotnames[5], 32, 142 },
    { "/r Return", 32, 164 }
};

//
// M_SetMenu
//

void M_SetMenu(int item, int numitems, void(*drawer)(void))
{
    m_menuitems = numitems;
    menu = menulist + item;
    m_currentmenu = item;
    menudrawfunc = drawer;
    m_itemOn = 0;
    m_capturing = 0;
    m_delslot = 0;
    m_slotmsg = NULL;
    m_scroll = 0;
}

//
// M_ClearMenu
//

static void M_ClearMenu(void)
{
    M_SaveSettings();
    m_menualpha = 0x1F;
    m_menuitems = 0;
    menudrawfunc = NULL;
    m_itemOn = 0;
    m_delslot = 0;
}

//
// M_FadeMenuOut
//

static int M_FadeMenuOut(void)
{
    switch(gamestate)
    {
    case GS_LEVEL:
        P_Ticker();
        break;
    case GS_WISTATS:
        WI_Ticker();
        break;
    default:
        break;
    }

    m_menualpha -= 4;

    if(m_menualpha <= 1)
    {
        m_menualpha = 1;
        return 1;
    }

    return 0;
}

//
// M_FadeMenuIn
//

static int M_FadeMenuIn(void)
{
    switch(gamestate)
    {
    case GS_LEVEL:
        P_Ticker();
        break;
    case GS_WISTATS:
        WI_Ticker();
    default:
        break;
    }

    m_menualpha += 4;

    if(m_menualpha >= 0x1F)
    {
        m_menualpha = 0x1F;
        return 1;
    }

    return 0;
}

//
// M_FadeMenuDrawer
//

static void M_FadeMenuDrawer(void)
{
    switch(gamestate)
    {
    case GS_LEVEL:
        P_Drawer();
        break;
    case GS_WISTATS:
        WI_Drawer();
        break;
    case GS_FINALE:
        F_Drawer();
        break;
    default:
        D_DrawTitleBackground();
        break;
    }
}

//
// M_GenericDrawer
//

static void M_GenericDrawer(void)
{
    int i;

    switch(m_currentmenu)
    {
    case MENU_GAMEMENU:
        ST_DrawBigFont(-1, 16, MENUFONTRED, "Paused");
        ST_DrawBigFont(-1, 160, MENUFONTWHITE, "Press Start To Exit");
        break;
    case MENU_SKILL:
        ST_DrawBigFont(-1, 16, MENUFONTRED, "Choose Your Skill...");
        break;
    case MENU_EPISODE:
        ST_DrawBigFont(-1, 16, MENUFONTRED, "Choose Your Episode...");
        break;
    case MENU_GAMEOPTIONS:
        ST_DrawBigFont(-1, 16, MENUFONTRED, "Options");
        break;
    case MENU_QUITTOMAIN:
    case MENU_RESTARTLEVEL:
        ST_DrawBigFont(-1, 16, MENUFONTRED, "Quit Game?");
        break;
    default:
        break;
    }

    for(i = 0; i < m_menuitems; i++)
        ST_DrawBigFont(menu[i].x, menu[i].y, MENUFONTRED, menu[i].name);

    M_DRAWSKULL();
}

static void M_RefreshSlots(void)
{
    int i;
    char info[16];

    for(i = 0; i < NUM_SLOTS; i++)
    {
        int r = G_SlotInfo(i + 1, info, sizeof(info));

        m_slotfull[i] = r != 0;

        if(r > 0)
            snprintf(m_slotnames[i], sizeof(m_slotnames[i]), "%i %s", i + 1, info);
        else if(r < 0)
            snprintf(m_slotnames[i], sizeof(m_slotnames[i]), "%i Invalid", i + 1);
        else
            snprintf(m_slotnames[i], sizeof(m_slotnames[i]), "%i Empty", i + 1);
    }
}

extern int ST_CenterString(const char* string);

// The slot lines stay left aligned among themselves, but the whole block is centered:
// the widest line is centered like the title. Returns the left edge.
static int M_SlotBlockX(void)
{
    int x = 124;
    int i;

    for(i = 0; i < NUM_SLOTS && i < m_menuitems; i++)
    {
        int line_x = ST_CenterString(menu[i].name);

        if(line_x < x)
            x = line_x;
    }

    return x;
}

static void M_SlotDrawer(void)
{
    int x = M_SlotBlockX();
    int i;

    ST_DrawBigFont(-1, 16, MENUFONTRED, m_slotmode ? "Load Game" : "Save Game");

    // the Return line below starts at the same edge (the skull follows menu[].x)
    for(i = 0; i < m_menuitems; i++)
        menu[i].x = x;

    for(i = 0; i < m_menuitems; i++)
        ST_DrawBigFont(menu[i].x, menu[i].y, MENUFONTRED, menu[i].name);

    // help text at the bottom edge of the screen, centered (8 pixels per character)
    if(m_delslot)
        ST_DrawMessage(128 - (29 * 4), 204, MENUFONTWHITE, "Delete save %i?  A: Yes  B: No", m_delslot);
    else if(m_slotmsg)
        ST_DrawMessage(128 - ((int)strlen(m_slotmsg) * 4), 204, MENUFONTWHITE, "%s", m_slotmsg);
    else if(m_itemOn < NUM_SLOTS && m_slotfull[m_itemOn])
        ST_DrawMessage(128 - (14 * 4), 204, MENUFONTWHITE, "X: Delete save");

    M_DRAWSKULL();
}

static void M_DrawSlider(int item, int val)
{
    int x = menulist[item].x;
    int y = menulist[item].y + 18;

    ST_DrawBigFont(x, y, MENUFONTWHITE, "/t");
    ST_DrawBigFont(x + (val * 102) / M_SLIDERMAX, y, MENUFONTWHITE, "/s");
}

//
// M_ControlsDrawer
//

static int M_IsBindRow(void)
{
    int item = m_currentmenu + m_itemOn;

    return m_currentmenu == MENU_BUTTONS && item >= menu_bind_fire && item <= menu_bind_gyro;
}

// Width of a text in the big font
static int M_TextWidth(const char* text)
{
    return 2 * (124 - ST_CenterString(text));
}

//
// Scrolling for the Controls and Buttons menus, which no longer fit on the screen (not in the
// original). The lines form one column (rowy, each rowh high) that moves up so the selected
// line stays between listtop and listbottom. Lines outside are not drawn, arrows at the right
// (outside the 256 pixel area, where the second button column of the Buttons menu ends)
// show that there is more above or below.
//

// scroll arrows: the same place in both menus
#define SCROLLARROW_X       272
#define SCROLLARROW_UP_Y    22      // top of the Buttons list
#define SCROLLARROW_DOWN_Y  174     // last line of the Buttons list

static void M_ScrollLayout(const int* rowy, const int* rowh, int x, int listtop, int listbottom)
{
    int view = listbottom - listtop;
    int total = rowy[m_menuitems - 1] + rowh[m_menuitems - 1];
    int i;

    if(rowy[m_itemOn] < m_scroll)
        m_scroll = rowy[m_itemOn];

    if(rowy[m_itemOn] + rowh[m_itemOn] > m_scroll + view)
        m_scroll = rowy[m_itemOn] + rowh[m_itemOn] - view;

    if(m_scroll > total - view)
        m_scroll = total - view;

    if(m_scroll < 0)
        m_scroll = 0;

    for(i = 0; i < m_menuitems; i++)
    {
        menu[i].x = x;
        menu[i].y = listtop + rowy[i] - m_scroll;
    }

    if(m_scroll > 0)
        ST_DrawBigFont(SCROLLARROW_X, SCROLLARROW_UP_Y, MENUFONTWHITE, "/u");

    if(m_scroll < total - view)
        ST_DrawBigFont(SCROLLARROW_X, SCROLLARROW_DOWN_Y, MENUFONTWHITE, "/d");
}

static int M_RowVisible(int i, const int* rowh, int listtop, int listbottom)
{
    return menu[i].y >= listtop && menu[i].y + rowh[i] <= listbottom;
}

// A line with a slider is drawn in two parts: when its text has scrolled out at the top, the
// slider below it is still shown (so there is no gap), and the other way round at the bottom
static int M_TextVisible(int i, int listtop, int listbottom)
{
    return menu[i].y >= listtop && menu[i].y + 16 <= listbottom;
}

static int M_SliderVisible(int i, int listtop, int listbottom)
{
    return menu[i].y + 18 >= listtop && menu[i].y + 34 <= listbottom;
}

#define CONTROLS_LISTTOP    24
#define CONTROLS_LISTBOTTOM 204

static void M_ControlsDrawer(void)
{
    static const char* const values[] = { "Toggle", "Hold", "Turn", "Strafe", "On", "Off" };
    // Turn Speed, the two deadzones and Gyro have a slider below them
    static const int rowy[] = { 0, 36, 54, 72, 108, 144, 188, 214, 232 };
    static const int rowh[] = { 34, 16, 16, 34, 34, 34, 16, 16, 16 };
    int i;
    int x;
    int width = 110;        // the slider
    int valuex = 0;         // the values start here (from the left edge)
    int valuew = 0;

    // All lines start at the same left edge, the whole block is centered like the title
    for(i = 0; i < m_menuitems; i++)
    {
        int item = menu_turnspeed + i;
        int text_width = M_TextWidth(menu[i].name);

        if(text_width > width)
            width = text_width;
        if((item == menu_runmode || item == menu_padmode || item == menu_gyro) && text_width + 24 > valuex)
            valuex = text_width + 24;
    }

    for(i = 0; i < (int)(sizeof(values) / sizeof(values[0])); i++)
    {
        if(M_TextWidth(values[i]) > valuew)
            valuew = M_TextWidth(values[i]);
    }

    if(valuex + valuew > width)
        width = valuex + valuew;

    x = 124 - width / 2;

    ST_DrawBigFont(-1, CONTROLS_LISTTOP - 28, MENUFONTRED, "Controls");
    M_ScrollLayout(rowy, rowh, x, CONTROLS_LISTTOP, CONTROLS_LISTBOTTOM);

    for(i = 0; i < m_menuitems; i++)
    {
        int item = menu_turnspeed + i;
        int text = M_TextVisible(i, CONTROLS_LISTTOP, CONTROLS_LISTBOTTOM);
        int slider = M_SliderVisible(i, CONTROLS_LISTTOP, CONTROLS_LISTBOTTOM);

        if(text)
            ST_DrawBigFont(menu[i].x, menu[i].y, MENUFONTRED, menu[i].name);

        switch(item)
        {
        case menu_turnspeed:
            if(slider)
                M_DrawSlider(item, (m_turnspeed * M_SLIDERMAX) / 32);
            break;
        case menu_runmode:
            if(text)
                M_DRAWDYNAMICITEM1(item, valuex, MENUFONTRED, m_runtoggle ? "Toggle" : "Hold");
            break;
        case menu_padmode:
            if(text)
                M_DRAWDYNAMICITEM1(item, valuex, MENUFONTRED, m_padturn ? "Turn" : "Strafe");
            break;
        case menu_deadzone:
            if(slider)
                M_DrawSlider(item, m_deadzone);
            break;
        case menu_cdeadzone:
            if(slider)
                M_DrawSlider(item, m_cdeadzone);
            break;
        case menu_gyro:
            // On/Off (A) and the strength as a slider below (Left/Right)
            if(slider)
                M_DrawSlider(item, m_gyrostrength);
            if(text)
                M_DRAWDYNAMICITEM1(item, valuex, MENUFONTRED, m_gyro ? "On" : "Off");
            break;
        default:
            break;
        }
    }

    M_DRAWSKULL();
}

//
// M_ButtonsDrawer
//

#define BUTTONS_LISTTOP     22
#define BUTTONS_LISTBOTTOM  190     // the help text is below

static void M_ButtonsDrawer(void)
{
    int i;
    int a;
    int s;
    int x;
    int col;            // the first button column (from the left edge), the second is 56 further
    int width = 0;
    static const int rowy[] = { 0, 18, 36, 54, 72, 90, 108, 126, 144, 170, 188 };
    static const int rowh[] = { 16, 16, 16, 16, 16, 16, 16, 16, 16, 16, 16 };

    // All lines start at the same left edge, the whole block is centered like the title
    for(i = 0; i < m_menuitems; i++)
    {
        if(M_TextWidth(menu[i].name) > width)
            width = M_TextWidth(menu[i].name);
    }

    col = width + 32;
    x = 124 - (col + 56 + 16) / 2;

    ST_DrawBigFont(-1, BUTTONS_LISTTOP - 26, MENUFONTRED, "Buttons");
    M_ScrollLayout(rowy, rowh, x, BUTTONS_LISTTOP, BUTTONS_LISTBOTTOM);

    for(i = 0; i < m_menuitems; i++)
    {
        if(M_RowVisible(i, rowh, BUTTONS_LISTTOP, BUTTONS_LISTBOTTOM))
            ST_DrawBigFont(menu[i].x, menu[i].y, MENUFONTRED, menu[i].name);
    }

    // the two buttons of each action; the one that is edited is white
    for(a = 0; a < NUM_ACTIONS; a++)
    {
        int row = menu_bind_fire + a;

        if(!M_RowVisible(row - menu_bind_fire, rowh, BUTTONS_LISTTOP, BUTTONS_LISTBOTTOM))
            continue;

        for(s = 0; s < 2; s++)
        {
            int edited = (m_currentmenu + m_itemOn == row) && s == m_bindslot;

            ST_DrawMessage(x + col + (s * 56), menulist[row].y + 4,
                edited ? MENUFONTWHITE : MENUFONTRED, "%s",
                (edited && m_capturing) ? "..." : m_buttons[m_bind[a][s]].name);
        }
    }

    // help text at the bottom edge of the screen, centered (the small font is 8 pixels per character)
    if(m_capturing)
        ST_DrawMessage(128 - (30 * 4), 204, MENUFONTWHITE, "Press a button (Start: cancel)");
    else if(M_IsBindRow())
        ST_DrawMessage(128 - (37 * 4), 204, MENUFONTWHITE, "A: assign  X: clear  Left/Right: slot");

    // the gyro only turns while its button is held: without a button it is always on
    if(!m_capturing && m_currentmenu + m_itemOn == menu_bind_gyro)
        ST_DrawMessage(128 - (35 * 4), 194, MENUFONTWHITE, "No button assigned: gyro always on");

    M_DRAWSKULL();
}

//
// M_VolumeDrawer
//

static void M_VolumeDrawer(void)
{
    int item = m_currentmenu + m_itemOn;
    const char* note = NULL;
    int i;

    ST_DrawBigFont(-1, 16, MENUFONTRED, "Volume");
    ST_DrawBigFont(menu[0].x, menu[0].y, MENUFONTRED, menu[0].name);
    M_DrawSlider(menu_musicvolume, m_musicvol);

    ST_DrawBigFont(menu[1].x, menu[1].y, MENUFONTRED, menu[1].name);
    M_DrawSlider(menu_soundvolume, m_sfxvol);

    for(i = 2; i < m_menuitems; i++)
        ST_DrawBigFont(menu[i].x, menu[i].y, MENUFONTRED, menu[i].name);

    // why there is no music or sound, at the bottom edge of the screen, centered
    // (8 pixels per character); without sound there is no music either
    if(item == menu_musicvolume)
        note = I_GetNotice(NOTICE_MUSIC) ? I_GetNotice(NOTICE_MUSIC) : I_GetNotice(NOTICE_SOUND);
    else if(item == menu_soundvolume)
        note = I_GetNotice(NOTICE_SOUND);

    if(note)
        ST_DrawMessage(128 - ((int)strlen(note) * 4), 204, MENUFONTWHITE, "%s", note);

    M_DRAWSKULL();
}

//
// M_DisplayDrawer
//

static void M_DisplayDrawer(void)
{
    static const int rowy[] = { 0, 36, 72, 90, 108, 126, 144, 162, 180 };
    int i;
    int top;

    // lines 18 apart like in the Options menu (the two sliders need a bit more room), the
    // block centered vertically; names at x 28 and values at x 148, so that the widest line
    // ("Flashing: Reduced") is centered horizontally
    top = (192 - (28 + rowy[m_menuitems - 1] + 16)) / 2;

    for(i = 0; i < m_menuitems; i++)
        menu[i].y = top + 28 + rowy[i];

    ST_DrawBigFont(-1, top, MENUFONTRED, "Display");
    ST_DrawBigFont(menu[0].x, menu[0].y, MENUFONTRED, menu[0].name);
    M_DrawSlider(menu_brightness, m_brightness);
    ST_DrawBigFont(menu[1].x, menu[1].y, MENUFONTRED, menu[1].name);
    M_DrawSlider(menu_gamma, m_gamma);

    for(i = 2; i < m_menuitems; i++)
        ST_DrawBigFont(menu[i].x, menu[i].y, MENUFONTRED, menu[i].name);

    M_DRAWDYNAMICITEM1(menu_messages, 148, MENUFONTRED, m_showmessages ? "On" : "Off");
    M_DRAWDYNAMICITEM1(menu_statusbar, 148, MENUFONTRED, m_showstatusbar ? "On" : "Off");
    M_DRAWDYNAMICITEM1(menu_vsync, 148, MENUFONTRED, m_vsync ? "Off" : "On");
    M_DRAWDYNAMICITEM1(menu_fpslimit, 148, MENUFONTRED, m_fpslimit == 0 ? "30" :
        (m_fpslimit == 1 ? "40" : (m_fpslimit == 2 ? "50" : (m_fpslimit == 3 ? "60" : "Off"))));
    M_DRAWDYNAMICITEM1(menu_flashing, 148, MENUFONTRED, m_reduceflash ? "Reduced" : "Normal");
    M_DRAWSKULL();
}

//
// M_DebugDrawer
//

static void M_DebugDrawer(void)
{
    int i;

     ST_DrawBigFont(-1, 16, MENUFONTRED, "Debug");

    for(i = 0; i < m_menuitems; i++)
        ST_DrawMessage(menu[i].x, menu[i].y, MENUFONTWHITE, menu[i].name);

    ST_DrawMessage(menulist[menu_levelwarp].x + 160, menulist[menu_levelwarp].y,
        MENUFONTWHITE, ":%02d", m_levelwarp + 1);

    ST_DrawMessage(menulist[menu_soundtest].x + 160, menulist[menu_soundtest].y,
        MENUFONTWHITE, ":%03d", m_soundtest_id);

    M_DRAWDYNAMICITEM2(menu_nolights, 160, MENUFONTWHITE,
        nolights ? ":On" : ":Off");
    M_DRAWDYNAMICITEM2(menu_godmode, 160, MENUFONTWHITE,
        players[consoleplayer].cheats & CF_GODMODE ? ":On" : ":Off");
    M_DRAWDYNAMICITEM2(menu_noclip, 160, MENUFONTWHITE,
        players[consoleplayer].cheats & CF_NOCLIP ? ":On" : ":Off");
    M_DRAWDYNAMICITEM2(menu_allkeys, 160, MENUFONTWHITE,
        showfullitemvalue[0] ? ":100%%" : ":-");
    M_DRAWDYNAMICITEM2(menu_allweapons, 160, MENUFONTWHITE,
        showfullitemvalue[1] ? ":100%%" : ":-");
    M_DRAWDYNAMICITEM2(menu_mapall, 160, MENUFONTWHITE,
        amCheating ? ":On" : ":Off");
    M_DRAWDYNAMICITEM2(menu_lockmonsters, 160, MENUFONTWHITE,
        lockmonsters ? ":On" : ":Off");
    M_DRAWDYNAMICITEM2(menu_devmode, 160, MENUFONTWHITE,
        devparm ? ":On" : ":Off");
    M_DRAWDYNAMICITEM2(menu_fps, 160, MENUFONTWHITE,
        m_showfps ? ":On" : ":Off");

    M_DRAWARROW();
}

//
// M_AdvanceMenu
//

static void M_AdvanceMenu(int menu, int items, void(*drawer)(void))
{
    M_SaveSettings();
    D_MiniLoop(NULL, NULL, M_FadeMenuDrawer, M_FadeMenuOut);
    M_SetMenu(menu, items, drawer);
    D_MiniLoop(NULL, NULL, M_FadeMenuDrawer, M_FadeMenuIn);
}

//
// M_SetMainMenu
//

void M_SetMainMenu(void)
{
    m_menualpha = 1;
    M_SetMenu(MENU_MAINMENU, 4, M_GenericDrawer);
    D_MiniLoop(NULL, NULL, M_FadeMenuDrawer, M_FadeMenuIn);
}

//
// M_Ticker
//

void M_Ticker(void)
{
    int i;
    int exec;
    int loaded = 0;     // result of G_LoadFromSlot (negative: the level is not in the WAD)
    player_t* p;

    p = &players[consoleplayer];

    if(!(menuskulldelay++ & 3))
        menuskullcounter = ((menuskullcounter + 1) & 7);

    if(m_menuexec <= -1)
        return;

    exec = m_menuexec;
    m_menuexec = -1;

    if(m_menuchoice == 0 || m_menuchoice == 1)
    {
        int dir = m_menuchoice ? 1 : -1;
        int handled = 1;

        switch(exec)
        {
        case menu_brightness:  m_brightness = M_Slide(m_brightness, dir); break;
        case menu_gamma:       m_gamma = M_Slide(m_gamma, dir); break;
        case menu_musicvolume: m_musicvol = M_Slide(m_musicvol, dir); break;
        case menu_soundvolume: m_sfxvol = M_Slide(m_sfxvol, dir); break;
        case menu_messages:    m_showmessages ^= 1; break;
        case menu_statusbar:   m_showstatusbar ^= 1; break;
        case menu_fps:         m_showfps ^= 1; break;
        case menu_vsync:       m_vsync ^= 1; M_FixFpsLimit(); break;
        case menu_fpslimit:    M_StepFpsLimit(dir); break;
        case menu_flashing:    m_reduceflash ^= 1; break;
        case menu_turnspeed:   m_turnspeed = M_Slide(m_turnspeed, dir); break;
        case menu_runmode:     m_runtoggle ^= 1; break;
        case menu_padmode:     m_padturn ^= 1; break;
        case menu_deadzone:    m_deadzone = M_Slide(m_deadzone, dir); break;
        case menu_cdeadzone:   m_cdeadzone = M_Slide(m_cdeadzone, dir); break;
        case menu_gyro:        m_gyrostrength = M_Slide(m_gyrostrength, dir); break;
        default: handled = 0; break;
        }

        if(handled)
        {
            S_StartSound(NULL, sfx_switch2);
            M_ApplySettings();
            m_menuchoice = -1;
            return;
        }
    }

    if(m_menuchoice == 0)
    {
        switch(exec)
        {
        case menu_levelwarp:
            if(M_StepWarp(-1))
                S_StartSound(NULL, sfx_switch2);
            break;
        case menu_soundtest:
            m_soundtest_id--;
            if(m_soundtest_id < 0)
                m_soundtest_id = 0;
            else
                S_StartSound(NULL, sfx_switch2);
            break;
        default:
            break;
        }
    }
    else if(m_menuchoice == 1)
    {
        switch(exec)
        {
        case menu_levelwarp:
            if(M_StepWarp(1))
                S_StartSound(NULL, sfx_switch2);
            break;
        case menu_soundtest:
            m_soundtest_id++;
            if(m_soundtest_id > 123)
                m_soundtest_id = 123;
            else
                S_StartSound(NULL, sfx_switch2);
            break;
        default:
            break;
        }
    }
    else
    {
        switch(exec)
        {
        case menu_newgame:
            S_StartSound(NULL, sfx_pistol);
            m_newgamemap = 1;

            // the episode menu only when there is more than one episode
            if(G_NumEpisodes() > 1)
                M_AdvanceMenu(MENU_EPISODE, G_NumEpisodes(), M_GenericDrawer);
            else
                M_AdvanceMenu(MENU_SKILL, 4, M_GenericDrawer);
            break;
        case menu_episode1:
        case menu_episode2:
        case menu_episode3:
            S_StartSound(NULL, sfx_pistol);
            m_newgamemap = G_EpisodeStartMap(exec - menu_episode1);
            M_AdvanceMenu(MENU_SKILL, 4, M_GenericDrawer);
            break;
        case menu_skillreturn:
            S_StartSound(NULL, sfx_pistol);
            if(G_NumEpisodes() > 1)
                M_AdvanceMenu(MENU_EPISODE, G_NumEpisodes(), M_GenericDrawer);
            else
                M_AdvanceMenu(MENU_MAINMENU, 4, M_GenericDrawer);
            break;
        case menu_quitgame:
            S_StartSound(NULL, sfx_pistol);
            M_SaveSettings();
            I_Quit();
            break;
        case menu_savegame:
            if(!G_CanSave())
            {
                S_StartSound(NULL, sfx_oof);
                break;
            }
            S_StartSound(NULL, sfx_pistol);
            m_slotmode = 0;
            M_RefreshSlots();
            M_AdvanceMenu(MENU_SLOTS, NUM_SLOTS + 1, M_SlotDrawer);
            break;
        case menu_loadmain:
        case menu_loadgame:
            S_StartSound(NULL, sfx_pistol);
            m_slotmode = 1;
            M_RefreshSlots();
            M_AdvanceMenu(MENU_SLOTS, NUM_SLOTS + 1, M_SlotDrawer);
            break;
        case menu_slot1:
        case menu_slot2:
        case menu_slot3:
        case menu_slot4:
        case menu_slot5:
        case menu_slot6:
            if(m_slotmode == 0)
            {
                if(G_SaveToSlot(exec - menu_slot1 + 1))
                {
                    S_StartSound(NULL, sfx_pistol);
                    M_AdvanceMenu(MENU_GAMEMENU, 6, M_GenericDrawer);
                }
                else
                {
                    S_StartSound(NULL, sfx_oof);
                    m_slotmsg = "Save failed (SD card full?)";
                }
            }
            else if((loaded = G_LoadFromSlot(exec - menu_slot1 + 1)) > 0)
            {
                S_StartSound(NULL, sfx_pistol);

                if(gamestate == GS_NONE)
                {
                    D_MiniLoop(NULL, NULL, M_FadeMenuDrawer, M_FadeMenuOut);
                    G_DeferedInitNew(sk_medium, startmap);
                }
                else
                {
                    gameaction = ga_loadlevel;
                    p_noendfade = 1;    // loading a save: no end-of-level transition
                }

                M_ClearMenu();
                menuactive = false;
            }
            else
            {
                S_StartSound(NULL, sfx_oof);

                if(loaded < 0)
                    m_slotmsg = "Level not in DOOM64.WAD";
                else
                    m_slotmsg = m_slotfull[exec - menu_slot1] ? "Damaged or old save game" : "Slot is empty";
            }
            break;
        case menu_slotreturn:
            S_StartSound(NULL, sfx_pistol);
            if(gamestate == GS_NONE)
                M_AdvanceMenu(MENU_MAINMENU, 4, M_GenericDrawer);
            else
                M_AdvanceMenu(MENU_GAMEMENU, 6, M_GenericDrawer);
            break;
        case menu_skbaby:
        case menu_skeasy:
        case menu_skmedium:
        case menu_skhard:
            S_StartSound(NULL, sfx_pistol);
            D_MiniLoop(NULL, NULL, M_FadeMenuDrawer, M_FadeMenuOut);
            G_DeferedInitNew(exec - menu_skbaby, m_newgamemap);
            M_ClearMenu();
            break;
        case menu_options1:
        case menu_options2:
            S_StartSound(NULL, sfx_pistol);
            M_AdvanceMenu(MENU_GAMEOPTIONS, 4, M_GenericDrawer);
            break;
        case menu_mainmenu:
            S_StartSound(NULL, sfx_pistol);
            M_AdvanceMenu(MENU_QUITTOMAIN, 2, M_GenericDrawer);
            break;
        case menu_restartlevel:
            S_StartSound(NULL, sfx_pistol);
            M_AdvanceMenu(MENU_RESTARTLEVEL, 2, M_GenericDrawer);
            break;
        case menu_debug:
            S_StartSound(NULL, sfx_pistol);
            M_AdvanceMenu(MENU_DEBUGMENU, 12, M_DebugDrawer);
            showfullitemvalue[0] = showfullitemvalue[1] = false;
            break;
        case menu_volume:
            S_StartSound(NULL, sfx_pistol);
            M_AdvanceMenu(MENU_VOLUME, 4, M_VolumeDrawer);
            break;
        case menu_display:
            S_StartSound(NULL, sfx_pistol);
            M_AdvanceMenu(MENU_DISPLAY, 9, M_DisplayDrawer);
            break;
        case menu_returnpaused:
        case menu_returnpaused2:
        case menu_quitmain_no:
        case menu_restart_no:
            S_StartSound(NULL, sfx_pistol);
            if(gamestate == GS_NONE)
                M_AdvanceMenu(MENU_MAINMENU, 4, M_GenericDrawer);
            else
                M_AdvanceMenu(MENU_GAMEMENU, 6, M_GenericDrawer);
            break;
        case menu_quitmain_yes:
            S_StartSound(NULL, sfx_pistol);
            M_ClearMenu();
            menuactive = false;
            gameaction = ga_title;
            break;
        case menu_restart_yes:
            S_StartSound(NULL, sfx_pistol);
            M_ClearMenu();
            menuactive = false;
            gameaction = ga_loadlevel;
            nextmap = gamemap;
            players[consoleplayer].playerstate = PST_REBORN;
        break;
        case menu_returndisplay:
        case menu_returnsound:
            S_StartSound(NULL, sfx_pistol);
            M_AdvanceMenu(MENU_GAMEOPTIONS, 4, M_GenericDrawer);
            break;
        case menu_levelwarp:
            gameaction = ga_warplevel;
            gamemap = nextmap = m_levelwarp + 1;
            M_ClearMenu();
            menuactive = false;
            break;
        case menu_soundtest:
            S_StartSound(NULL, m_soundtest_id + 1);
            break;
        case menu_messages:
            m_showmessages ^= 1;
            S_StartSound(NULL, sfx_switch2);
            break;
        case menu_statusbar:
            m_showstatusbar ^= 1;
            S_StartSound(NULL, sfx_switch2);
            break;
        case menu_fps:
            m_showfps ^= 1;
            S_StartSound(NULL, sfx_switch2);
            break;
        case menu_vsync:
            m_vsync ^= 1;
            M_FixFpsLimit();
            S_StartSound(NULL, sfx_switch2);
            break;
        case menu_fpslimit:
            M_StepFpsLimit(1);
            S_StartSound(NULL, sfx_switch2);
            break;
        case menu_flashing:
            m_reduceflash ^= 1;
            S_StartSound(NULL, sfx_switch2);
            break;
        case menu_controls:
            S_StartSound(NULL, sfx_pistol);
            M_AdvanceMenu(MENU_CONTROLS, NUM_CONTROLS_ITEMS, M_ControlsDrawer);
            break;
        case menu_runmode:
            m_runtoggle ^= 1;
            S_StartSound(NULL, sfx_switch2);
            break;
        case menu_padmode:
            m_padturn ^= 1;
            S_StartSound(NULL, sfx_switch2);
            break;
        case menu_remap:
            S_StartSound(NULL, sfx_pistol);
            M_AdvanceMenu(MENU_BUTTONS, NUM_BUTTONS_ITEMS, M_ButtonsDrawer);
            break;
        case menu_binddefault:
            M_ResetBindings();
            S_StartSound(NULL, sfx_switch2);
            M_ApplySettings();
            break;
        case menu_returnbind:
            S_StartSound(NULL, sfx_pistol);
            M_AdvanceMenu(MENU_CONTROLS, NUM_CONTROLS_ITEMS, M_ControlsDrawer);
            break;
        case menu_gyro:
            m_gyro ^= 1;
            S_StartSound(NULL, sfx_switch2);
            break;
        case menu_ctrldefault:
            m_turnspeed = 24; m_runtoggle = 1; m_padturn = 0; m_deadzone = 8; m_cdeadzone = 8; m_gyro = 0; m_gyrostrength = 16;
            M_ResetBindings();
            S_StartSound(NULL, sfx_switch2);
            M_ApplySettings();
            break;
        case menu_returnctrl:
            S_StartSound(NULL, sfx_pistol);
            M_AdvanceMenu(MENU_GAMEOPTIONS, 4, M_GenericDrawer);
            break;
        case menu_displaydefault:
            m_brightness = 16; m_gamma = 16; m_showmessages = 1; m_showstatusbar = 1; m_vsync = M_DefaultVsync(); m_fpslimit = 3; m_reduceflash = 0;
            S_StartSound(NULL, sfx_switch2);
            M_ApplySettings();
            break;
        case menu_sounddefault:
            m_musicvol = 20; m_sfxvol = 26;
            S_StartSound(NULL, sfx_switch2);
            M_ApplySettings();
            break;
        case menu_nolights:
            S_StartSound(NULL, sfx_switch2);
            nolights ^= 1;
            break;
        case menu_godmode:
            S_StartSound(NULL, sfx_switch2);
            p->cheats ^= CF_GODMODE;
            ST_ShowMessage((p->cheats & CF_GODMODE) ? STSTR_DQDON : STSTR_DQDOFF);
            break;
        case menu_noclip:
            S_StartSound(NULL, sfx_switch2);
            p->cheats ^= CF_NOCLIP;
            ST_ShowMessage((p->cheats & CF_NOCLIP) ? STSTR_NCON : STSTR_NCOFF);
            break;
        case menu_allkeys:
            for(i = 0; i < NUMCARDS; i++)
                p->cards[i] = true;

            showfullitemvalue[0] = true;
            ST_ShowMessage(STSTR_KFAADDED);
            break;
        case menu_allweapons:
            S_StartSound(NULL, sfx_switch2);
            for(i = 0; i < NUMWEAPONS; i++)
                p->weaponowned[i] = true;

            if(!p->backpack)
            {
                p->backpack = true;

                for (i = 0; i < NUMAMMO; i++)
                    p->maxammo[i] *= 2;
            }

            for (i = 0; i < NUMAMMO; i++)
                p->ammo[i] = p->maxammo[i];

            // Unmaker: all three upgrades
            p->artifacts |= (1<<ART_FAST) | (1<<ART_DOUBLE) | (1<<ART_TRIPLE);

            showfullitemvalue[1] = true;
            ST_ShowMessage(STSTR_FAADDED);
            break;
        case menu_mapall:
            S_StartSound(NULL, sfx_switch2);
            amCheating ^= 2;
            ST_ShowMessage((amCheating & 2) ? STSTR_MAPON : STSTR_MAPOFF);
            break;
        case menu_lockmonsters:
            S_StartSound(NULL, sfx_switch2);
            lockmonsters ^= 1;
            ST_ShowMessage(lockmonsters ? STSTR_LOCKON : STSTR_LOCKOFF);
            break;
        case menu_devmode:
            S_StartSound(NULL, sfx_switch2);
            devparm ^= 1;
            ST_ShowMessage(devparm ? STSTR_DEVON : STSTR_DEVOFF);
            break;
        default:
            break;
        }
    }

    m_menuchoice = -1;
}

//
// M_Drawer
//

void M_Drawer(void)
{
    int alpha;

    I_CheckGFX();

    if(m_currentmenu != MENU_MAINMENU)
        alpha = gamestate == GS_LEVEL ? 16 : 24;
    else
        alpha = 20;

    // darkened background over the whole screen
    GX_Begin2DTopLeft();
    GX_PolyFormat(POLY_ALPHA(alpha) | POLY_ID(63) | POLY_CULL_NONE | POLY_MODULATION);
    GX_NoTexture();
    GX_Color15(0);
    GX_ScreenRect();

    // menus in 1:1 pixels, centered
    GX_Begin2DCenter();

    if(menudrawfunc)
        menudrawfunc();
}

//
// M_Responder
//

// The menu item that the B button executes in the current menu (the Return item of
// a submenu, "No" in a question), -1 if the menu has no way back
static int M_BackItem(void)
{
    switch(m_currentmenu)
    {
    case MENU_SKILL:        return menu_skillreturn;
    case MENU_EPISODE:
    case MENU_GAMEOPTIONS:  return menu_returnpaused;
    case MENU_SLOTS:        return menu_slotreturn;
    case MENU_CONTROLS:     return menu_returnctrl;
    case MENU_BUTTONS:      return menu_returnbind;
    case MENU_VOLUME:       return menu_returnsound;
    case MENU_DISPLAY:      return menu_returndisplay;
    case MENU_DEBUGMENU:    return menu_returnpaused2;
    case MENU_QUITTOMAIN:   return menu_quitmain_no;
    case MENU_RESTARTLEVEL: return menu_restart_no;
    default:                return -1;
    }
}

// A button was pressed while the button of an action is being assigned
static void M_CaptureButton(int data)
{
    int b;
    int action = m_currentmenu + m_itemOn - menu_bind_fire;

    if(data & DKEY_START)
    {
        m_capturing = 0;
        return;
    }

    // the first assignable button of those that went down (not the D-Pad)
    for(b = 1; b < M_NUMBUTTONS; b++)
    {
        if(data & m_buttons[b].bit)
            break;
    }

    if(b == M_NUMBUTTONS)
        return;

    M_AssignButton(action, m_bindslot, b);
    M_ApplySettings();
    m_capturing = 0;
    S_StartSound(NULL, sfx_switch2);
}

// A, X and Left/Right on an action of the controls menu
static void M_BindKey(int data)
{
    int action = m_currentmenu + m_itemOn - menu_bind_fire;

    if(data & DKEY_A)
        m_capturing = 1;
    else if(data & DKEY_X)
    {
        m_bind[action][m_bindslot] = 0;
        M_ApplySettings();
    }
    else if(data & DKEY_LEFT)
        m_bindslot = 0;
    else
        m_bindslot = 1;

    S_StartSound(NULL, sfx_switch2);
}

dboolean M_Responder(event_t* ev)
{
    int rc = false;

    if(m_menualpha < 0x1F)
        return false;

    // while a button is assigned, every press goes to the assignment (also Start and B);
    // releases still pass on so that no button stays marked as held
    if(menuactive && m_capturing)
    {
        if(ev->type != ev_btndown)
            return false;

        M_CaptureButton(ev->data);
        return true;
    }

    // delete confirmation: A deletes, every other button cancels (all presses are used up here)
    if(menuactive && m_delslot)
    {
        if(ev->type != ev_btndown)
            return false;

        if(ev->data & DKEY_A)
        {
            G_DeleteSlot(m_delslot);
            M_RefreshSlots();
            S_StartSound(NULL, sfx_pistol);
        }
        else
            S_StartSound(NULL, sfx_switch2);

        m_delslot = 0;
        return true;
    }

    if(ev->type == ev_btndown)
    {
        if(gamestate != GS_NONE)
        {
            if(ev->data & DKEY_START && gamestate != GS_SKIPPABLE)
            {
                menuactive ^= 1;

                if(menuactive && (gamestate == GS_LEVEL || gamestate == GS_FINALE))
                    M_SetMenu(MENU_GAMEMENU, 6, M_GenericDrawer);

                rc = true;
            }
        }

        if(menuactive && m_menuitems > 0)
        {
            if(ev->data & DKEY_DOWN)
            {
                rc = true;

                S_StartSound(NULL, sfx_switch1);
                m_slotmsg = NULL;
                m_itemOn++;
                if(m_itemOn >= m_menuitems)
                    m_itemOn = 0;
            }
            if(ev->data & DKEY_UP)
            {
                rc = true;

                S_StartSound(NULL, sfx_switch1);
                m_slotmsg = NULL;
                m_itemOn--;
                if(m_itemOn < 0)
                    m_itemOn = (m_menuitems - 1);
            }
            if(m_currentmenu == MENU_SLOTS && (ev->data & DKEY_X) && m_itemOn < NUM_SLOTS && m_slotfull[m_itemOn])
            {
                rc = true;
                m_delslot = m_itemOn + 1;
                S_StartSound(NULL, sfx_switch2);
            }
            else if(M_IsBindRow() && (ev->data & (DKEY_A | DKEY_X | DKEY_LEFT | DKEY_RIGHT)))
            {
                rc = true;
                M_BindKey(ev->data);
            }
            else if(ev->data & DKEY_A)
            {
                rc = true;
                m_menuexec = m_currentmenu + m_itemOn;
            }
            else if(ev->data & DKEY_LEFT)
            {
                rc = true;
                m_menuchoice = 0;
                m_menuexec = m_currentmenu + m_itemOn;
            }
            else if(ev->data & DKEY_RIGHT)
            {
                rc = true;
                m_menuchoice = 1;
                m_menuexec = m_currentmenu + m_itemOn;
            }
            else if(ev->data & DKEY_B)
            {
                // B goes one menu back
                int back = M_BackItem();

                if(back >= 0)
                {
                    rc = true;
                    m_menuchoice = -1;
                    m_menuexec = back;
                }
            }
        }
    }
    else if(ev->type == ev_btnup)
    {
    }

    return rc;
}

