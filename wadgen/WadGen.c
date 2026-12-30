// Emacs style mode select	 -*- C++ -*-
//-----------------------------------------------------------------------------
//
// $Id: WadGen.c 1097 2012-04-01 22:24:04Z svkaiser $
//
// This program is free software; you can redistribute it and/or modify
// it under the terms of the GNU General Public License as published by
// the Free Software Foundation; either version 2 of the License, or
// (at your option) any later version.

// This program is distributed in the hope that it will be useful,
// but WITHOUT ANY WARRANTY; without even the implied warranty of
// MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
// GNU General Public License for more details.

// You should have received a copy of the GNU General Public License
// along with this program; if not, write to the Free Software
// Foundation, Inc., 59 Temple Place, Suite 330, Boston, MA  02111-1307  USA
//
// $Author: svkaiser $
// $Revision: 1097 $
// $Date: 2012-04-01 17:24:04 -0500 (Sun, 01 Apr 2012) $
//
// DESCRIPTION: Global stuff and main application functions
//
//-----------------------------------------------------------------------------
#ifdef RCSID
static const char rcsid[] = "$Id: WadGen.c 1097 2012-04-01 22:24:04Z svkaiser $";
#endif

#include "WadGen.h"
#include "Files.h"
#include "Rom.h"
#include "Wad.h"
#include "Level.h"
#include "SndFont.h"
#include "Kpf.h"
#include "Remaster.h"

#include <stdarg.h>
#include <string.h>

#define MAX_ARGS 256
char	*ArgBuffer[MAX_ARGS+1];
int		myargc = 0;
char**	myargv;

#ifdef _WIN32
HINSTANCE	hAppInst	= NULL;
HWND		hwnd		= NULL;
HWND		hwndWait	= NULL;
HWND		hwndLoadBar	= NULL;
#endif

void WGen_ShutDownApplication(void);
static void WGen_LogLine(const char* text);

static int stepsdone = 0;              // progress steps so far
static int totalsteps = TOTALSTEPS;    // progress steps of the whole run

#ifdef _WIN32
//**************************************************************
//**************************************************************
//	LoadingDlgProc
//**************************************************************
//**************************************************************

bool __stdcall LoadingDlgProc(HWND hWnd, UINT uMsg, WPARAM wParam, LPARAM lParam)
{
    switch(uMsg)
    {
    case WM_INITDIALOG:
        hwndLoadBar = GetDlgItem(hWnd, IDC_PROGRESS);
        SendMessage(hwndLoadBar, PBM_SETRANGE32, 0, TOTALSTEPS);
        SendMessage(hwndLoadBar, PBM_SETSTEP, (WPARAM)(int)1, 0);
        return TRUE;
    case WM_PAINT:
        return TRUE;
    case WM_DESTROY:
        return TRUE;
    case WM_CLOSE:
        break;
    case WM_COMMAND:
        switch (LOWORD(wParam))
        {
        }
        break;
    }
    return FALSE;
}
#endif

//**************************************************************
//**************************************************************
//	WGen_AddLumpFile
//**************************************************************
//**************************************************************

static void WGen_AddLumpFile(const char* name)
{
    path file;
    int size;
    cache data;
    char lumpname[16];
    
    // the Content folder lies next to the program
    sprintf(file, "%s" PATH_SEP "Content" PATH_SEP "%s", wgenfile.basePath, name);
    size = File_Read(file, &data);
    
    strncpy(lumpname, name, 16);
    File_StripExt(lumpname);
    
    Wad_AddOutputLump(lumpname, size, data);
    
    Mem_Free((void**)&data);
}

//**************************************************************
//**************************************************************
//	WGen_AddDigest
//**************************************************************
//**************************************************************

static md5_context_t md5_context;

void WGen_AddDigest(char* name, int lump, int size)
{
    char buf[9];

    strncpy(buf, name, 8);
    buf[8] = '\0';

    MD5_UpdateString(&md5_context, buf);
    MD5_UpdateInt32(&md5_context, lump);
    MD5_UpdateInt32(&md5_context, size);
}

//**************************************************************
//**************************************************************
//	WGen_AddRemasterMaps
//
//	The Lost Levels (MAP34-MAP40) of the 2020 remaster, if its
//	DOOM64.WAD is in the folder "remaster" next to the program.
//	Its maps have the same format as ours (MAP01-MAP33 are byte for
//	byte the same), so they are copied as they are. The names, music
//	and cluster of the maps are in our MAPINFO.TXT.
//**************************************************************
//**************************************************************

static int remastermaps = 0;     // number of Lost Levels copied (WGen_AddRemasterMaps)
static path remasterdir;         // folder with the remaster files (Doom64.kpf, DOOMSND.DLS)
static bool fromremaster = false;    // the input is the remaster WAD (no ROM)

static void WGen_AddRemasterMaps(void)
{
    path file;
    char msg[256];
    char name[9];
    cache data = NULL;
    int size;
    int count;
    int dir;
    int map;
    int i;
    int added = 0;

    sprintf(remasterdir, "%s" PATH_SEP "remaster", wgenfile.basePath);
    sprintf(file, "%s" PATH_SEP "DOOM64.WAD", remasterdir);

    if(!File_Poke(file))
    {
        WGen_LogLine("No remaster WAD (remaster/DOOM64.WAD): without the Lost Levels");
        return;
    }

    size = File_Read(file, &data);

    if(size < 12 || memcmp(data, "IWAD", 4))
    {
        WGen_LogLine("remaster/DOOM64.WAD is not a WAD file: without the Lost Levels");
        Mem_Free((void**)&data);
        return;
    }

    count = *(int*)(data + 4);
    dir = *(int*)(data + 8);

    for(map = 34; map <= 40; map++)
    {
        sprintf(name, "MAP%02d", map);

        for(i = 0; i < count && dir + (i + 1) * 16 <= size; i++)
        {
            byte* entry = data + dir + i * 16;
            int pos = *(int*)entry;
            int len = *(int*)(entry + 4);

            if(strncmp((char*)entry + 8, name, 8) || pos < 0 || len <= 0 || pos + len > size)
                continue;

            Wad_AddOutputLump(name, len, data + pos);
            added++;
            break;
        }
    }

    sprintf(msg, "Lost Levels: %i maps copied from remaster/DOOM64.WAD", added);
    WGen_LogLine(msg);
    remastermaps = added;

    // one step more per map than with the ROM alone
    WGen_SetTotalSteps(TOTALSTEPS + added);

    Mem_Free((void**)&data);
}

//**************************************************************
//**************************************************************
//	WGen_ReadLostLevelsText
//
//	With the Lost Levels, the text at their end (cluster 7) comes
//	from the English texts of the remaster (localization/loc_english.txt
//	in Doom64.kpf next to its DOOM64.WAD), so it does not have to be
//	part of this project. It is read at the start, so that a missing
//	or damaged KPF stops WadGen before any work is done.
//**************************************************************
//**************************************************************

static byte* lostlevelstext = NULL;     // loc_english.txt of the remaster, NULL without the Lost Levels

static void WGen_ReadLostLevelsText(const char* dir)
{
    static const char* const kpfnames[] = { "Doom64.kpf", "DOOM64.KPF", "doom64.kpf", "DOOM64.kpf" };
    path file;
    int size = 0;
    int i;

    for(i = 0; i < 4; i++)
    {
        sprintf(file, "%s" PATH_SEP "%s", dir, kpfnames[i]);

        if(File_Poke(file))
            break;
    }

    if(i == 4)
        WGen_Complain("Doom64.kpf of the remaster not found in\n%s", dir);

    lostlevelstext = Kpf_ReadFile(file, "localization/loc_english.txt", &size);

    if(!lostlevelstext)
        WGen_Complain("Doom64.kpf of the remaster could not be read\n(localization/loc_english.txt is missing or damaged)");

    if(!strstr((char*)lostlevelstext, "cluster_text_7"))
        WGen_Complain("Doom64.kpf of the remaster has no text for the end of the Lost Levels\n(cluster_text_7 is missing in localization/loc_english.txt)");
}

//**************************************************************
//**************************************************************
//	WGen_AddMapInfo
//
//	MAPINFO.TXT of the Content folder. With the Lost Levels, the
//	text at their end (cluster 7) is added from the remaster (see
//	WGen_ReadLostLevelsText). The text there is one line
//	"cluster_text_7 = "...\n..."", our MAPINFO wants one quoted
//	string per line.
//**************************************************************
//**************************************************************

static void WGen_AddMapInfo(void)
{
    path file;
    cache mapinfo = NULL;
    char* out;
    char* text;
    int size;
    int pos;

    sprintf(file, "%s" PATH_SEP "Content" PATH_SEP "MAPINFO.TXT", wgenfile.basePath);
    size = File_Read(file, &mapinfo);

    // room for the text twice (quotes and commas per line) and the cluster block
    out = (char*)Mem_Alloc(size + (lostlevelstext ? (int)strlen((char*)lostlevelstext) * 2 : 0) + 512);
    memcpy(out, mapinfo, size);
    pos = size;

    text = (remastermaps > 0 && lostlevelstext) ? strstr((char*)lostlevelstext, "cluster_text_7") : NULL;

    if(text)
        text = strchr(text, '"');

    if(text)
    {
        int lines = 1;

        pos += sprintf(out + pos,
            "\n\ncluster 7\n{\n\tpic = \"FINAL\"\n\tmusic = \"MUSFINAL\"\n"
            "\tpic_x = 0\n\tpic_y = 0\n\tscrolltextend\n\texittext =\t\"");

        // the text up to the closing quote: "\n" starts a new quoted line
        for(text++; *text && *text != '"' && *text != '\n'; text++)
        {
            if(text[0] == '\\' && text[1] == 'n')
            {
                pos += sprintf(out + pos, "\",\n\t\t\t\"");
                text++;
                lines++;
            }
            else if(text[0] == '\\' && text[1])
            {
                text++;
                out[pos++] = (*text == '"') ? '\'' : *text;   // a quote would end the string
            }
            else
                out[pos++] = *text;
        }

        pos += sprintf(out + pos, "\"\n}\n");

        sprintf(file, "Lost Levels: text for the end added (%i lines)", lines);
        WGen_LogLine(file);
    }

    Wad_AddOutputLump("MAPINFO", pos, (byte*)out);

    Mem_Free((void**)&out);
    Mem_Free((void**)&mapinfo);

    if(lostlevelstext)
        Mem_Free((void**)&lostlevelstext);
}

//**************************************************************
//**************************************************************
//	WGen_Process
//
//	The heart of the application. Opens the N64 ROM and begins
//	extracting all the sprite and gfx data from it and begins
//	converting them into the ex format (Doom64 PC).
//
//	Content packages are extracted and added to the output wad.
//
//	The main IWAD is created afterwards.
//**************************************************************
//**************************************************************

static void WGen_Finish(void);
static void WGen_ProcessRemaster(void);

// The input is the DOOM64.WAD of the 2020 remaster (starts with "IWAD"), not a ROM
static bool WGen_IsRemasterWad(void)
{
    FILE* f = fopen(wgenfile.filePath, "rb");
    char id[4] = { 0, 0, 0, 0 };

    if(!f)
        return false;

    if(fread(id, 1, 4, f) != 4)
        id[0] = 0;

    fclose(f);
    return !memcmp(id, "IWAD", 4);
}

// The heading of the progress window
static void WGen_SetTitle(const char* title)
{
#ifdef _WIN32
    SetDlgItemText(hwndWait, IDC_PROGRESSTITLE, title);
    UpdateWindow(hwndWait);
#endif
}

void WGen_Process(void)
{
    int i = 0;
    char name[9];
    path file;

    if(WGen_IsRemasterWad())
    {
        WGen_ProcessRemaster();
        return;
    }

    WGen_LogLine("Input: US Doom 64 N64 ROM");
    WGen_SetTitle("Creating game files from N64 ROM");

    // with the Lost Levels (remaster/DOOM64.WAD, see WGen_AddRemasterMaps) the KPF must be there too
    sprintf(file, "%s" PATH_SEP "remaster" PATH_SEP "DOOM64.WAD", wgenfile.basePath);

    if(File_Poke(file))
    {
        sprintf(file, "%s" PATH_SEP "remaster", wgenfile.basePath);
        WGen_ReadLostLevelsText(file);
    }

    Rom_Open();
    
    Sound_Setup();
    Sprite_Setup();
    Gfx_Setup();
    Texture_Setup();
    Level_Setup();
    
    Wad_CreateOutput();

    MD5_Init(&md5_context);
    
    // Sprites
    Wad_AddOutputLump("S_START", 0, NULL);

    for(i = 0; i < spriteExCount; i++)
        Wad_AddOutputSprite(&exSpriteLump[i]);

    Wad_AddOutputLump("S_END", 0, NULL);
    
    // Sprite Palettes
    for(i = 0; i < extPalLumpCount; i++)
        Wad_AddOutputPalette(&d64PaletteLump[i]);
    
    WGen_AddLumpFile("PALPLAY3.ACT");
    
    // Textures
    Wad_AddOutputLump("T_START", 0, NULL);

    for(i = 0; d64ExTexture[i].data; i++)
        Wad_AddOutputTexture(&d64ExTexture[i]);

    Wad_AddOutputLump("T_END", 0, NULL);
    
    // Gfx
    Wad_AddOutputLump("G_START", 0, NULL);

    for(i = 0; gfxEx[i].data; i++)
    {
        char tmp[9];

        strncpy(tmp, romWadFile.lump[gfxEx[i].lumpRef].name, 8);
        tmp[0] -= (char)0x80;
        tmp[8] = 0;

        if(!strncmp(tmp, "SYMBOLS", 8))
            continue;

        Wad_AddOutputGfx(&gfxEx[i]);
    }
    
    // Hud Sprites
    for(i = spriteExCount; i < spriteExCount+hudSpriteExCount; i++)
    {
        char tmp[9];

        strncpy(tmp, romWadFile.lump[exSpriteLump[i].lumpRef].name, 8);
        tmp[0] -= (char)0x80;
        tmp[8] = 0;

        if(!strncmp(tmp, "SFONT", 8) || !strncmp(tmp, "STATUS", 8))
            continue;

        Wad_AddOutputHudSprite(&exSpriteLump[i]);
    }

    WGen_AddLumpFile("IDLOGO.LMP");
    Wad_AddOutputLump("G_END", 0, NULL);
    
    // Midi tracks
    Wad_AddOutputLump("DS_START", 0, NULL);
    
    for(i = 0; i < (int)sseq->nentry; i++)
        Wad_AddOutputMidi(&midis[i], i);
    
    Wad_AddOutputLump("DS_END", 0, NULL);
    
    // Sounds (the port needs them in the WAD besides the SoundFont)
    for(i = 0; i < sn64->nsfx; i++)
    {
        sprintf(name, "SFX_%03d", i);
        Wad_AddOutputLump(name, sfx[i].wavsize, wavtabledata[i]);
    }

    for(i = 0; gfxEx[i].data; i++)
    {
        char tmp[9];

        strncpy(tmp, romWadFile.lump[gfxEx[i].lumpRef].name, 8);
        tmp[0] -= (char)0x80;
        tmp[8] = 0;

        if(strncmp(tmp, "SYMBOLS", 8))
            continue;

        Wad_AddOutputGfx(&gfxEx[i]);
    }

    for(i = spriteExCount; i < spriteExCount+hudSpriteExCount; i++)
    {
        char tmp[9];

        strncpy(tmp, romWadFile.lump[exSpriteLump[i].lumpRef].name, 8);
        tmp[0] -= (char)0x80;
        tmp[8] = 0;

        if(!strncmp(tmp, "SFONT", 8) || !strncmp(tmp, "STATUS", 8))
            Wad_AddOutputHudSprite(&exSpriteLump[i]);
    }

    WGen_AddLumpFile("LOADING.BIN");
    
    // Maps
    for(i = 0; i < MAXLEVELWADS; i++)
    {
        sprintf(name, "MAP%02d", i+1);
        Wad_AddOutputLump(name, levelSize[i], levelData[i]);
    }

    WGen_AddRemasterMaps();

    // Demos for the attract mode of the title screen (only the ones the ROM has)
    for(i = 0; i < 3; i++)
    {
        sprintf(name, "DEMO%iLMP", i+1);

        if(Wad_CheckLump(name) != -1)
        {
            int demolump = Wad_GetLumpNum(name);
            cache demodata = Wad_GetLump(name, true);

            Wad_AddOutputLump(name, romWadFile.lump[demolump].size, demodata);
            Mem_Free((void**)&demodata);
        }
    }

    WGen_Finish();
}

//**************************************************************
//**************************************************************
//	WGen_ProcessRemaster
//
//	The whole WAD from the 2020 remaster (Remaster.c): the input is
//	its DOOM64.WAD, Doom64.kpf and DOOMSND.DLS are in the same folder.
//**************************************************************
//**************************************************************

static void WGen_ProcessRemaster(void)
{
    path outFile;
    path dlsFile;
    char* sep;

    strcpy(remasterdir, wgenfile.filePath);
    sep = strrchr(remasterdir, PATH_SEP[0]);

    if(sep)
        *sep = 0;
    else
        strcpy(remasterdir, ".");

    // the result is also called DOOM64.WAD: never write it over the input
    sprintf(outFile, "%s" PATH_SEP "DOOM64.WAD", wgenfile.outPath);

    if(!strcmp(outFile, wgenfile.filePath))
        WGen_Complain("The remaster's DOOM64.WAD must not be in the folder of WadGen (the result is written there)");

    // the files next to the remaster's WAD, checked before any work is done
    sprintf(dlsFile, "%s" PATH_SEP "DOOMSND.DLS", remasterdir);

    if(!File_Poke(dlsFile))
        WGen_Complain("DOOMSND.DLS of the remaster not found in\n%s", remasterdir);

    WGen_ReadLostLevelsText(remasterdir);

    WGen_LogLine("Input: DOOM64.WAD of the 2020 remaster");
    WGen_SetTitle("Creating game files from Remaster files");
    fromremaster = true;

    Wad_CreateOutput();
    MD5_Init(&md5_context);

    remastermaps = Remaster_Process(wgenfile.filePath, remasterdir, WGen_AddLumpFile);

    WGen_Finish();
}

//**************************************************************
//**************************************************************
//	WGen_Finish
//
//	The text lumps, the checksum and writing the files (both ways)
//**************************************************************
//**************************************************************

static void WGen_Finish(void)
{
    path outFile;
    md5_digest_t digest;

    WGen_AddMapInfo();
    WGen_AddLumpFile("ANIMDEFS.TXT");
    WGen_AddLumpFile("SKYDEFS.TXT");

    MD5_Final(digest, &md5_context);

    Wad_AddOutputLump("CHECKSUM", sizeof(md5_digest_t), digest);
    
    // End of wad marker :)
    Wad_AddOutputLump("ENDOFWAD", 0, NULL);
    
    WGen_UpdateProgress("Writing IWAD File...");
    sprintf(outFile, "%s" PATH_SEP "DOOM64.WAD", wgenfile.outPath);
    Wad_WriteOutput(outFile);
    
    // Write out the soundfont file
#ifdef USE_SOUNDFONTS
    WGen_UpdateProgress("Writing Soundfont File...");
    SF_WriteSoundFont();
#endif

    // Done: close the progress window before the message
#ifdef _WIN32
    DestroyWindow(hwndWait);
    hwndWait = NULL;
#endif
    WGen_Printf("Successfully created:\n%s" PATH_SEP "DOOM64.WAD\n%s" PATH_SEP "DOOMSND.SF2\n\nLog: %s" PATH_SEP "WadGen.log", wgenfile.outPath, wgenfile.outPath, wgenfile.outPath);

#ifdef _DEBUG
    {
        FILE* md5info;
        path tbuff;
        int i;
        int j = 0;
        
        do { sprintf(tbuff, "md5info%02d.txt", j++); } while(File_Poke(tbuff));

        md5info = fopen(tbuff, "w");

        fprintf(md5info, "static const md5_digest_t <rename me> =\n");
        fprintf(md5info, "{ ");

        for(i = 0; i < 16; i++)
        {
            fprintf(md5info, "0x%02x", digest[i]);
            if(i < 15) fprintf(md5info, ",");
            else fprintf(md5info, " ");
        }

        fprintf(md5info, "};\n");
        fclose(md5info);
    }
#endif
}

#ifdef _WIN32
//**************************************************************
//**************************************************************
//	WinMain
//
//	Used some code from Doom's I_Main to setup arguments
//	so the base path of the executable can easily be obtained
//
//	No main dialog window is actually used for this application
//**************************************************************
//**************************************************************

int __stdcall WinMain(HINSTANCE hInstance, HINSTANCE hPrevInstance, LPSTR lpCmdLine, int nCmdShow)
{
    char	*p;
    char	*start;
    char	**arg;
    
    hAppInst = hInstance;
    
    arg=ArgBuffer;
    p=lpCmdLine;
    myargc=1;
    // the full name of the program: the Content folder is searched next to it
    {
        static char exename[MAX_PATH];

        if(!GetModuleFileName(NULL, exename, MAX_PATH))
            strcpy(exename, "WadGen");

        *(arg++)=exename;
    }
    
    while (*p&&(myargc<MAX_ARGS))
    {
        while (*p&&isspace(*p))
            p++;
        if (!*p)
            break;
        start=p;
        while (*p&&!isspace(*p))
            p++;
        *arg=(char *)Mem_Alloc(p-start+1);
        (*arg)[p-start]=0;
        strncpy(*arg, start, p-start);
        arg++;
        myargc++;
    }
    *arg=NULL;
    myargv=ArgBuffer;
    
    InitCommonControls();
    
    // Start looking for the ROM..
    if(File_Dialog(&wgenfile, FILEDLGTYPE, "Select the Doom64 ROM or the DOOM64.WAD of the remaster game directory...", hwnd))
    {
        hwndWait = CreateDialog(hAppInst, MAKEINTRESOURCE(IDD_DIALOG2), NULL, (DLGPROC)LoadingDlgProc);
        WGen_Process();
        WGen_ShutDownApplication();
    }
    
    return 0;
}
#else
int main(int argc, char* argv[])
{
    myargc = argc;
    myargv = argv;
    char	*p;
    char	*start;
    char	**arg;
    
    if(argc < 2)
    {
        WGen_Printf("Usage: WadGen <US Doom 64 ROM (.z64, .n64, .v64)>\n"
                    "   or: WadGen <DOOM64.WAD in the game folder of the 2020 remaster>");
        return 0;
    }
    File_Prepare(&wgenfile, argv[1]);
    WGen_Process();
    WGen_ShutDownApplication();
    
    return 0;
}
#endif

//**************************************************************
//**************************************************************
//	WGen_Printf
//**************************************************************
//**************************************************************

// Everything that is reported is also written to WadGen.log (next to the output files).
// On screen there is only the current step and the result.
static FILE* wgen_log = NULL;

static void WGen_LogLine(const char* text)
{
    if(!wgen_log)
    {
        path logFile;

        if(!wgenfile.outPath[0])
            return;

        sprintf(logFile, "%s" PATH_SEP "WadGen.log", wgenfile.outPath);
        wgen_log = fopen(logFile, "w");

        if(!wgen_log)
            return;
    }

    fprintf(wgen_log, "%s\n", text);
    fflush(wgen_log);   // also complete after an error exit
}

void WGen_Log(const char* s, ...)
{
    char msg[1024];
    va_list v;

    va_start(v, s);
    vsprintf(msg, s, v);
    va_end(v);

    WGen_LogLine(msg);
}

// Writes msg to the log and shows it (on Windows in a message box, as an error or as info)
static void WGen_Show(const char* msg, int error)
{
    WGen_LogLine(msg);

#ifdef _WIN32
    if(error)
        MessageBox(NULL, msg, "Error", MB_OK | MB_ICONERROR);
    else
        MessageBox(NULL, msg, "Info", MB_OK | MB_ICONINFORMATION);
#else
    (void)error;
    printf("\r%-70s\r%s\n", "", msg);     // replaces the progress line
#endif
}

void WGen_Printf(char* s, ...)
{
    char msg[1024];
    va_list v;
    
    va_start(v,s);
    vsprintf(msg,s,v);
    va_end(v);

    WGen_Show(msg, 0);
}

//**************************************************************
//**************************************************************
//	WGen_Complain
//**************************************************************
//**************************************************************

void WGen_Complain(char *fmt, ...)
{
    va_list	va;
    char	buff[1024];
    char	msg[1024 + MAX_PATH + 32];     // buff, the folder of the log and the text around them
    
#ifdef _WIN32
    if(hwndWait) EndDialog(hwndWait, FALSE);
#endif
    
    va_start(va, fmt);
    vsprintf(buff, fmt, va);
    va_end(va);
    if(wgenfile.outPath[0])
        sprintf(msg, "ERROR: %s\n\nLog: %s" PATH_SEP "WadGen.log", buff, wgenfile.outPath);
    else
        sprintf(msg, "ERROR: %s", buff);

    WGen_Show(msg, 1);

    exit(1);
}

//**************************************************************
//**************************************************************
//	WGen_UpdateProgress
//**************************************************************
//**************************************************************

// The number of progress steps of the whole run, when it differs from the ROM's (TOTALSTEPS)
void WGen_SetTotalSteps(int total)
{
    totalsteps = total;

#ifdef _WIN32
    SendMessage(hwndLoadBar, PBM_SETRANGE32, 0, totalsteps);
#endif
}

int WGen_StepsDone(void)
{
    return stepsdone;
}

void WGen_UpdateProgress(char *fmt, ...)
{
    va_list	va;
    char	buff[1024];

    va_start(va, fmt);
    vsprintf(buff, fmt, va);
    va_end(va);

    stepsdone++;

#ifdef _WIN32
    // never past the end: the bar would jump back to the start
    if((int)SendMessage(hwndLoadBar, PBM_GETPOS, 0, 0) < totalsteps)
        SendMessage(hwndLoadBar, PBM_STEPIT, 0, 0);
    SetDlgItemText(hwndWait, IDC_PROGRESSTEXT, buff);
    UpdateWindow(hwndWait);
#else
    // one line that is overwritten with every step
    printf("\r%-70.70s", buff);
    fflush(stdout);
#endif

    WGen_LogLine(buff);
}

//**************************************************************
//**************************************************************
//	WGen_ShutDownApplication
//**************************************************************
//**************************************************************

void WGen_ShutDownApplication(void)
{
    // from the remaster no ROM was opened
    if(!fromremaster)
        Rom_Close();

    if(wgen_log)
    {
        fclose(wgen_log);
        wgen_log = NULL;
    }
}

//**************************************************************
//**************************************************************
//	WGen_ConvertN64Pal
//
//	N64 stores its RGB values a bit differently than that of the
//	PC/Windows format. This algorithm will convert any 16 bit
//	N64 palette (always 512 bytes) into a 768 byte PC/Win32 palette.
//
//	palette:	Palette struct to be used to convert the N64 pal to.
//	data:		Data that contains the pointer to the N64 pal data
//				Its important to always use words when reading
//				the N64 palette format for simplicity sakes.
//	indexes:	How many indexes are we going to convert? Usually
//				16 or 256
//**************************************************************
//**************************************************************
#if 1
// new algorithm contributed by Daniel Swanson (DaniJ)
void WGen_ConvertN64Pal(dPalette_t* palette, word* data, int indexes)
{
    int i;
    short val;
    cache p = (cache)data;
    
    for(i = 0; i < indexes; i++)
    {
        // Read the next packed short from the input buffer.
        val = *(short*)p;
        p += 2;
        val = WGen_Swap16(val);
        
        // Unpack and expand to 8bpp, then flip from BGR to RGB.
        palette[i].b = (val & 0x003E) << 2;
        palette[i].g = (val & 0x07C0) >> 3;
        palette[i].r = (val & 0xF800) >> 8;
        palette[i].a = 0xff;	// Alpha is always 255..
    }
}
#else
// old algorithm
void WGen_ConvertN64Pal(dPalette_t* palette, word* data, int indexes)
{
    short g, r, b, start;
    int i, j;
    
    g = r = b = 0;
    
    for(i = 0; i < indexes; i++)
    {
        g = r = b = start = 0;
        for(j = 0; j < data[i]; j++)
        {
            if(j & 256)
            {
                g+=32;
                if(g >= 256)
                {
                    r += 8;
                    g = start;
                }
                if(r >= 256)
                {
                    b += 8;
                    r = 0;
                }
                if(b >= 256)
                {
                    start += 8;
                    b = 0;
                }
            }
        }
        if(r >= 32)
            r = r + (r / 32);
        if(g >= 32)
            g = g + (g / 32);
        if(b >= 32)
            b = b + (b / 32);
        
        palette[i].r = (byte)r;
        palette[i].g = (byte)g;
        palette[i].b = (byte)b;
        palette[i].a = 0xff;	// Alpha is always 255..
    }
}
#endif

//**************************************************************
//**************************************************************
//	WGen_GetSizeDS
//**************************************************************
//**************************************************************

int WGen_GetSizeDS(int size)
{
    if(size == 8  ) return 0;
    if(size == 16 ) return 1;
    if(size == 32 ) return 2;
    if(size == 64 ) return 3;
    if(size == 128) return 4;
    if(size == 256) return 5;
    
    return 0;
}

//**************************************************************
//**************************************************************
//	WGen_Swap16
//
//	Needed mostly for sprites
//**************************************************************
//**************************************************************

int WGen_Swap16(int x)
{
    return(((word)(x & 0xff) << 8) | ((word)x >> 8));
}

//**************************************************************
//**************************************************************
//	WGen_Swap32
//**************************************************************
//**************************************************************

uint WGen_Swap32(unsigned int x)
{
    return(
        ((x & 0xff) << 24)          |
        (((x >> 8) & 0xff) << 16)   |
        (((x >> 16) & 0xff) << 8)   |
        ((x >> 24) & 0xff)
        );
}
