#include "sounds.h"
#include "s_sound.h"
#include "z_zone.h"
#include "m_fixed.h"
#include "p_local.h"
#include "tables.h"
#include "r_local.h"
#include "d_main.h"

// Adjustable by menu.
#define NORM_VOLUME     127
#define NORM_SEP        128

// when to clip out sounds
// Does not fit the large outdoor areas.
#define S_CLIPPING_DIST (1200<<FRACBITS)

// Distance to origin when sounds should be maxed out.
// This should relate to movement clipping resolution
// (see BLOCKMAP handling).

#define S_MAX_DIST (NORM_VOLUME * (S_CLIPPING_DIST >> FRACBITS))    // [d64]
#define S_CLOSE_DIST (200 << FRACBITS)
#define S_ATTENUATOR ((S_CLIPPING_DIST - S_CLOSE_DIST) >> FRACBITS)

#define S_PITCH_PERTURB         1
#define S_STEREO_SWING          (96*0x10000)

// percent attenuation from front to back
#define S_IFRACVOL              30

dboolean nosound = false;
dboolean nomusic = false;

static int lastmusic = 0;

typedef struct
{
    int handle;
    int starttic;
    int volume;         // volume it was started with (in the tic starttic)
    fixed_t org_x;
    fixed_t org_y;
} sfxchannel_t;

static sfxchannel_t sfxchannels[NUMSFX];
static sfxchannel_t* sfxchan_ptr[16];

//
// Internals.
//
int S_AdjustSoundParams(fixed_t x, fixed_t y, int* vol, int* sep);

//
// S_Init
//
// Initializes sound stuff, including volume
// and the sequencer
//

void S_Init(void)
{
    if(nosound && nomusic)
        return;

    I_SoundInit();
    I_MusicInit();

    S_SetMusicVolume(80);
    S_SetSoundVolume(80);
}

//
// S_SetSoundVolume
//

// Loudness of the sound effects at the top of the volume slider: 80% of full scale, so loud
// effects together with the music do not get too loud
#define SFX_MAX_SCALE   0.8f

float s_sfxscale = 0.8f;

void S_SetSoundVolume(float volume)
{
    if(volume < 0) volume = 0;
    if(volume > 100) volume = 100;
    s_sfxscale = volume / 100.0f * SFX_MAX_SCALE;
}

//
// S_SetMusicVolume
//

void S_SetMusicVolume(float volume)
{
    I_MusicSetVolume(volume);
}

//
// S_StartMusic
//

// Lump names of the music numbers below NUMMUS
static const char* const musnames[NUMMUS] =
{
    "MUSAMB01", "MUSAMB02", "MUSAMB03", "MUSAMB04", "MUSAMB05",
    "MUSAMB06", "MUSAMB07", "MUSAMB08", "MUSAMB09", "MUSAMB10",
    "MUSAMB11", "MUSAMB12", "MUSAMB13", "MUSAMB14", "MUSAMB15",
    "MUSAMB16", "MUSAMB17", "MUSAMB18", "MUSAMB19", "MUSAMB20",
    "MUSFINAL", "MUSDONE", "MUSINTRO", "MUSTITLE"
};

void S_StartMusic(int mnum)
{
    int lump;

    if(nomusic)
        return;

    if(mnum <= -1)
        return;

    lastmusic = mnum;

    // MAPINFO/finale give the lump offset from DS_START+1 (e.g. 93 = MUSAMB01)
    if(mnum >= NUMMUS)
    {
        lump = W_CheckNumForName("DS_START");

        if(lump < 0)
            return;

        lump += 1 + mnum;

        if(lump >= W_GetNumForName("DS_END"))
            return;
    }
    else
        lump = W_CheckNumForName(musnames[mnum]);

    I_Log("Music: S_StartMusic %i (lump %i)", mnum, lump);

    if(lump < 0)
        return;

    I_MusicPlay(W_CacheLumpNum(lump, PU_CACHE), W_LumpLength(lump));
}

//
// S_StopMusic
//

void S_StopMusic(void)
{
    I_MusicStop();
    lastmusic = 0;
}

//
// S_ResetSound
//

void S_ResetSound(void)
{
    if(nosound && nomusic)
		return;
}

//
// S_PauseSound
//

void S_PauseSound(void)
{
    if(nosound && nomusic)
        return;
}

//
// S_ResumeSound
//

void S_ResumeSound(void)
{
    if(nosound && nomusic)
        return;
}

//
// S_StopSound
//

void S_StopSound(mobj_t* origin, int sfx_id)
{
    sfxchannel_t* sfxchan = &sfxchannels[sfx_id];
    // TODO
    // TEMP
    if(sfx_id == 0) return;
    if(sfxchan->handle < 0 || sfxchan->handle >= 16)
        return;
    sfxchan_ptr[sfxchan->handle] = NULL;
    I_SoundKill(sfxchan->handle);
}

//
// S_GetActiveSounds
//

int S_GetActiveSounds(void)
{
    return 0;
}

//
// S_RemoveOrigin
//

void S_RemoveOrigin(mobj_t* origin)
{
}

//
// S_UpdateSounds
//

void S_UpdateSounds(void)
{
    // TODO - do this on ARM7
    /*int i;

    for(i = 0; i < 16; i++)
    {
        sfxchannel_t* sfxchan = sfxchan_ptr[i];

        if(!sfxchan)
            continue;

        if(sfxchan->data == NULL)
            continue;

        if(sfxchan->org_x | sfxchan->org_y)
        {
            int volume = NORM_VOLUME;
            int sep = NORM_SEP;

            if(!S_AdjustSoundParams(sfxchan->org_x, sfxchan->org_y, &volume, &sep))
            {
                sfxchan_ptr[sfxchan->handle] = NULL;
                soundKill(sfxchan->handle);
                return;
            }

            soundSetVolume(sfxchan->handle, volume);
            soundSetPan(sfxchan->handle, sep / 2);
        }
    }*/
}

//
// S_StartSound
//

void S_StartSound(mobj_t* origin, int sfx_id)
{
    int volume;
    int sep;
    //int reverb;

    if(nosound)
        return;

    if(sfx_id == sfx_None)
        return;

    if(origin && origin != players[consoleplayer].cameratarget)
    {
        if(!S_AdjustSoundParams(origin->x, origin->y, &volume, &sep))
            return;
    }
    else
    {
        sep = NORM_SEP;
        volume = NORM_VOLUME;
    }

    // TODO
    /*reverb = 0;
    
    if(origin)
    {
        subsector_t* subsector;
        
        subsector = R_PointInSubsector(origin->x, origin->y);

        if(subsector->sector->flags & MS_REVERB)
            reverb = 16;
        else if(subsector->sector->flags & MS_REVERBHEAVY)
            reverb = 32;
    }*/

    // Assigns the handle to one of the channels in the mix/output buffer.
    
    {
        char name[16];      // "SFX_" and the number (12 would be enough for any int)
        int lump;
        sfxchannel_t* sfxchan;

        sprintf(name, "SFX_%03d", sfx_id - 1);
        lump = W_GetNumForName(name);

        sfxchan = &sfxchannels[sfx_id];

        // A sound plays once per tic. Started again in the same tic, the louder one is kept:
        // a teleport plays its sound at the start and at the destination, and the start is
        // far away from the player, who was already moved.
        if(sfxchan->starttic == gametic)
        {
            if(volume <= sfxchan->volume)
                return;

            if(sfxchan->handle >= 0 && sfxchan->handle < 16 && sfxchan_ptr[sfxchan->handle] == sfxchan)
            {
                sfxchan_ptr[sfxchan->handle] = NULL;
                I_SoundKill(sfxchan->handle);
            }
        }

        sfxchan->starttic = gametic;
        sfxchan->volume = volume;
        if(origin)
        {
            sfxchan->org_x = origin->x;
            sfxchan->org_y = origin->y;
        }
        else
        {
            sfxchan->org_x = 0;
            sfxchan->org_y = 0;
        }

        sfxchan->handle = I_SoundPlay(
            sfx_id,
            W_CacheLumpNum(lump, PU_AUDIO),
            W_LumpLength(lump),
            11025,
            (int)((sfx_id == sfx_electric ? 20 : volume) * (s_sfxscale / 0.8f)),
            sep / 2,
            sfx_id == sfx_electric ? true : false
            );

        if(sfxchan->handle >= 0 && sfxchan->handle < 16)
            sfxchan_ptr[sfxchan->handle] = &sfxchannels[sfx_id];
    }
}

//
// S_AdjustSoundParams
//
// Changes volume, stereo-separation, and pitch variables
// from the norm of a sound effect to be played.
// If the sound is not audible, returns a 0.
// Otherwise, modifies parameters and returns 1.
//

int S_AdjustSoundParams(fixed_t x, fixed_t y, int* vol, int* sep)
{
    fixed_t     approx_dist;
    angle_t     angle;
    mobj_t*		listener;
    player_t*	player;
    
    player = &players[consoleplayer];
    
    listener = player->cameratarget;
    
    // calculate the distance to sound origin
    //  and clip it if necessary
    
    // From _GG1_ p.428. Appox. eucledian distance fast.
    approx_dist = P_AproxDistance(listener->x - x, listener->y - y);
    
    if(approx_dist > S_CLIPPING_DIST)
        return 0;

    if(listener->x != x || listener->y != y)
    {
        // angle of source to listener
        angle = R_PointToAngle2(listener->x, listener->y, x, y);
    
        if(angle <= listener->angle)
            angle += 0xffffffff;
        angle -= listener->angle;
    
        // stereo separation
        *sep = (NORM_VOLUME + 1) - (FixedMul(S_STEREO_SWING, dsin(angle)) >> FRACBITS);
    }
    else
        *sep = NORM_SEP;
    
    // volume calculation
    if (approx_dist < S_CLOSE_DIST)
        *vol = NORM_VOLUME;
    else
    {
        // distance effect
        approx_dist >>= FRACBITS;
        *vol = (((-approx_dist << 7) + (approx_dist)) + S_MAX_DIST) / S_ATTENUATOR;
    }
    
    return (*vol > 0);
}




