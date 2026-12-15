//
// w_file.c - access to DOOM64.WAD
//
// The whole WAD is read into RAM at the start (single SD card reads cost about 8 ms each).
// If the memory is needed for the SoundFont (Old 3DS), the copy is dropped again and
// the reads go to the SD card.
//

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "doomtype.h"
#include "z_zone.h"
#include "w_file.h"
#include "n3ds.h"

typedef struct
{
    wad_file_t wad;
    FILE *fstream;
    byte *cache;        // whole WAD in RAM (SD accesses cost ~8 ms per call)
} stdc_wad_file_t;

wad_file_class_t stdc_wad_file;

int wad_ram_bytes = 0;      // size of the WAD copy in RAM (0 = not cached)

static stdc_wad_file_t *cached_wad = NULL;  // the WAD that holds the RAM copy

// Frees the RAM copy of the WAD, reads then go to the SD card again (slower).
// The music uses it when the memory (an Old 3DS has less) does not hold both
// the WAD and the SoundFont.
void W_DropRamCache(void)
{
    if(!cached_wad)
        return;

    free(cached_wad->cache);
    cached_wad->cache = NULL;
    cached_wad = NULL;
    wad_ram_bytes = 0;
    I_Log("WAD: RAM cache dropped (memory is needed for the SoundFont)");
}

static wad_file_t *W_StdC_OpenFile(char *path)
{
    stdc_wad_file_t *result;
    FILE *fstream;

    fstream = fopen(I_FilePath(path), "rb");

    if(fstream == NULL)
        return NULL;

    // Create a new stdc_wad_file_t to hold the file handle.

    result = Z_Malloc(sizeof(stdc_wad_file_t), PU_STATIC, 0);
    result->wad.file_class = &stdc_wad_file;
    result->wad.mapped = NULL;
    result->wad.length = I_FileLength(fstream);
    result->fstream = fstream;
    result->cache = (byte*)malloc(result->wad.length);

    if(result->cache)
    {
        size_t got;
        fseek(fstream, 0, SEEK_SET);
        got = fread(result->cache, 1, result->wad.length, fstream);
        if(got != (size_t)result->wad.length)
        {
            free(result->cache);
            result->cache = NULL;
        }
    }
    wad_ram_bytes = result->cache ? (int)result->wad.length : 0;
    cached_wad = result->cache ? result : NULL;
    I_Log("WAD: %i bytes, RAM cache %s", (int)result->wad.length, result->cache ? "on" : "off");

    return &result->wad;
}

static void W_StdC_CloseFile(wad_file_t *wad)
{
    stdc_wad_file_t *stdc_wad;

    stdc_wad = (stdc_wad_file_t *) wad;

    if(stdc_wad == cached_wad)
        cached_wad = NULL;

    free(stdc_wad->cache);
    fclose(stdc_wad->fstream);
    Z_Free(stdc_wad);
}

// Read data from the specified position in the file into the
// provided buffer.  Returns the number of bytes read.

static size_t W_StdC_Read(wad_file_t *wad, unsigned int offset,
                   void *buffer, size_t buffer_len)
{
    stdc_wad_file_t *stdc_wad;
    size_t result;

    stdc_wad = (stdc_wad_file_t *) wad;

    if(stdc_wad->cache)
    {
        if(offset >= (unsigned)stdc_wad->wad.length)
            return 0;
        if(buffer_len > (size_t)stdc_wad->wad.length - offset)
            buffer_len = (size_t)stdc_wad->wad.length - offset;
        memcpy(buffer, stdc_wad->cache + offset, buffer_len);
        return buffer_len;
    }

    fseek(stdc_wad->fstream, offset, SEEK_SET);
    result = fread(buffer, 1, buffer_len, stdc_wad->fstream);

    return result;
}


wad_file_class_t stdc_wad_file = 
{
    W_StdC_OpenFile,
    W_StdC_CloseFile,
    W_StdC_Read,
};

wad_file_t *W_OpenFile(char *path)
{
    return stdc_wad_file.OpenFile(path);
}

void W_CloseFile(wad_file_t *wad)
{
    wad->file_class->CloseFile(wad);
}

size_t W_Read(wad_file_t *wad, unsigned int offset,
              void *buffer, size_t buffer_len)
{
    return wad->file_class->Read(wad, offset, buffer, buffer_len);
}

//
// W_FindIWAD
// The WAD is always DOOM64.WAD in the data folder (sdmc:/3ds/doom64/, see I_FilePath).
// Returns its name, or NULL if it is not there.
//

char *W_FindIWAD(void)
{
    return I_FileExists("DOOM64.WAD") ? "DOOM64.WAD" : NULL;
}
