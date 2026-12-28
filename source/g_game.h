#ifndef __G_GAME__
#define __G_GAME__

#include "doomdef.h"
#include "d_main.h"

extern dboolean sendpause;
extern int buttons;

//
// GAME
//

void G_InitNew(skill_t skill, int map);
void G_DeferedInitNew(skill_t skill, int map);
void G_PlayDemo(const char* name);
void G_CompleteLevel(void);
void G_ExitLevel(void);
void G_SecretExitLevel(int map);
void G_Ticker(void);
void G_ScreenShot(void);
void G_RunTitleMap(void);
void G_RunGame(void);
void G_BuildTiccmd(ticcmd_t* cmd);

// episodes (New Game)
dboolean    G_MapExists(int map);
int         G_NumEpisodes(void);
const char* G_EpisodeName(int episode);
int         G_EpisodeStartMap(int episode);

// g_save.c
int  G_CanSave(void);
int  G_SaveToSlot(int slot);
int  G_LoadFromSlot(int slot);
int  G_SlotInfo(int slot, char* out, int len);
void G_DeleteSlot(int slot);
int  G_LoadPending(void);
int  G_KeepMusic(void);
void G_ApplyPendingLoad(void);
void G_AfterLevelStart(void);

dboolean G_CheckDemoStatus(void);
dboolean G_Responder(event_t* ev);

#endif
