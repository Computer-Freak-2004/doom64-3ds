//
// n3ds_mus.c - music: MIDI lumps from the WAD, rendered with TinySoundFont
//
// The notes (MUSAMB01.. etc.) are standard MIDI in the WAD. The sounds come
// from sdmc:/3ds/doom64/doomsnd.sf2 (Doom 64 SoundFont). A separate thread
// (New 3DS: core 2) renders stereo PCM and feeds an ndsp channel.
//
// If the SoundFont is missing, the music stays silent; the game runs normally.
//

#include <3ds.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <malloc.h>
#include <math.h>

#define TSF_IMPLEMENTATION
#include "tsf.h"
#define TML_IMPLEMENTATION
#include "tml.h"

#include "n3ds.h"
#include "w_file.h"

#define MUS_CHANNEL     20          // ndsp channel (effects use 0..15)
#define MUS_RATE_NEW    32728       // New 3DS: native DSP rate, no resampling needed
#define MUS_RATE_OLD    27273       // Old 3DS: 5/6 of the rate, see I_MusicInit
#define MUS_BLOCK       1024        // samples per ndsp buffer (~31 ms, Old 3DS ~38 ms)

static int mus_rate = MUS_RATE_NEW; // output rate of the music
#define MUS_NBUF        12
#define MUS_STEP        64          // time resolution of events (~2 ms)
#define MUS_STACK       (64 * 1024)
// Overall music gain. Many pieces are quiet (peaks mostly 10-35% of full scale even with the
// volume slider at 100%), so the gain is above 1; MusLimit keeps the loud parts from clipping.
// 1.6 kept dense pieces in the limiter almost all the time (sounded pressed), so 1.25.
#define MUS_GAIN        1.25f

// System ticks (268.11 MHz) per millisecond and per microsecond, for the time measurements
#define TICKS_PER_MS    (SYSCLOCK_ARM11 / 1000)
#define TICKS_PER_US    (SYSCLOCK_ARM11 / 1000000)

static tsf*             sf = NULL;
static ndspWaveBuf      wbuf[MUS_NBUF];
static s16*             pcm = NULL;
static Thread           thread = NULL;
static volatile int     running = 0;
static LightLock        lock;

static tml_message*     song_first = NULL;      // current piece
static tml_message*     song_next = NULL;
static double           song_msec = 0.0;
static tml_message*     pending = NULL;         // new piece, from the main thread
static volatile int     pending_set = 0;
static volatile float   music_volume = 0.62f;
static volatile int     volume_dirty = 1;

// Render time of the current second, see MusUpdateStats
static volatile unsigned long long render_ticks = 0;
static volatile int     render_count = 0;
static volatile int     render_max_us = 0;

// Values of the last second for the developer stats (see I_MusicStats)
static volatile int     mus_avg_us = 0;     // render time per buffer, average
static volatile int     mus_max_us = 0;     // render time per buffer, worst case
static volatile int     mus_voices = 0;     // sounding voices
static int              mus_sf2_kb = 0;     // heap taken by the loaded SoundFont

typedef struct { FILE* f; } sfstream_t;

static int sf_read(void* data, void* ptr, unsigned int size)
{
    return (int)fread(ptr, 1, size, ((sfstream_t*)data)->f);
}

static int sf_skip(void* data, unsigned int count)
{
    return fseek(((sfstream_t*)data)->f, (long)count, SEEK_CUR) == 0;
}

static void MusApply(tml_message* m)
{
    switch(m->type)
    {
    case TML_PROGRAM_CHANGE:
        tsf_channel_set_presetnumber(sf, m->channel, m->program, 0);
        break;
    case TML_NOTE_ON:
        tsf_channel_note_on(sf, m->channel, m->key, m->velocity / 127.0f);
        break;
    case TML_NOTE_OFF:
        tsf_channel_note_off(sf, m->channel, m->key);
        break;
    case TML_PITCH_BEND:
        tsf_channel_set_pitchwheel(sf, m->channel, m->pitch_bend);
        break;
    case TML_CONTROL_CHANGE:
        tsf_channel_midi_control(sf, m->channel, m->control, m->control_value);
        break;
    default:
        break;
    }
}

//
// Converting the mix to 16 bit
//
// The mix is converted here and not by tsf_render_short, so that a DC offset can be
// removed before the limiter. A recording of level 14 showed the music sitting on a
// huge constant offset (-20000 .. -32000 of 32768) with only a small swing on top,
// clamped at the lower limit, until the offset went away again. The high-pass filter
// (about 10 Hz) removes an offset like that without changing the sound. If the mix
// ever leaves the sane range (or is not a number), all voices are stopped.
//

static float mixbuf[MUS_STEP * 2];
static float dc_x[2];                   // high-pass state per channel: last input, last output
static float dc_y[2];
static int runaway = 0;                 // a sample was outside the sane range

static void MusResetFilter(void)
{
    dc_x[0] = dc_x[1] = dc_y[0] = dc_y[1] = 0.0f;
}

// Starts a new piece (m = NULL: silence). Called by the music thread only.
static void MusStartSong(tml_message* m)
{
    int ch;

    tsf_reset(sf);
    MusResetFilter();

    for(ch = 0; ch < 16; ch++)
        tsf_channel_set_presetnumber(sf, ch, 0, 0);

    if(song_first)
        tml_free(song_first);

    song_first = m;
    song_next = m;
    song_msec = 0.0;
}

// Soft limiter: unchanged up to 0.6, above that it bends smoothly towards 1.0 (never reaches it)
static float MusLimit(float y)
{
    float a = y < 0.0f ? -y : y;

    if(a <= 0.6f)
        return y;

    a = 0.6f + 0.4f * tanhf((a - 0.6f) * 2.5f);
    return y < 0.0f ? -a : a;
}

// Renders n frames, removes the DC offset and converts to 16 bit
static void MusMix(s16* out, int n)
{
    int i;

    tsf_render_float(sf, mixbuf, n, 0);

    for(i = 0; i < n * 2; i++)
    {
        int c = i & 1;
        float x = mixbuf[i];
        float y;

        // far outside +-1 (or not a number): something is wrong with a voice
        if(!(x > -64.0f && x < 64.0f))
        {
            runaway = 1;
            x = 0.0f;
        }

        y = x - dc_x[c] + 0.998f * dc_y[c];
        dc_x[c] = x;
        dc_y[c] = y;

        y = MusLimit(y);
        out[i] = (s16)(y * 32767.0f);
    }
}

static void MusRender(s16* out, int frames)
{
    while(frames > 0)
    {
        int n = frames > MUS_STEP ? MUS_STEP : frames;

        while(song_next && song_next->time <= (unsigned)song_msec)
        {
            MusApply(song_next);
            song_next = song_next->next;
        }

        if(song_first && !song_next)
        {
            // End reached: start over (music loops)
            tsf_note_off_all(sf);
            song_next = song_first;
            song_msec = 0.0;
        }

        MusMix(out, n);

        if(song_first)
            song_msec += n * 1000.0 / mus_rate;

        out += n * 2;
        frames -= n;
    }

    // Stop everything if a sample was out of range
    if(runaway)
    {
        int i;

        I_Log("Music: mix out of range, all voices stopped");

        for(i = 0; i < sf->voiceNum; i++)
            sf->voices[i].playingPreset = -1;

        MusResetFilter();
        runaway = 0;
    }
}

static void MusSetupChannel(void)
{
    ndspChnReset(MUS_CHANNEL);
    ndspChnSetInterp(MUS_CHANNEL, NDSP_INTERP_LINEAR);
    ndspChnSetFormat(MUS_CHANNEL, NDSP_FORMAT_STEREO_PCM16);
    ndspChnSetRate(MUS_CHANNEL, (float)mus_rate);
    volume_dirty = 1;
}

// The thread only renders into slots. All ndsp calls are made by I_MusicPump()
// in the main thread (the ndsp functions are not thread-safe; effects
// run in the main thread as well).
#define SLOT_EMPTY  0
#define SLOT_READY  1
#define SLOT_QUEUED 2

static volatile int slot_state[MUS_NBUF];

// While the HOME menu or the sleep mode is active, aptMainLoop() stops the game, but this
// thread would go on rendering with its share of core 1 and slow the system down. The
// hook stops the rendering until the game is back.
static volatile int suspended = 0;
static aptHookCookie apt_cookie;
static int apt_hooked = 0;

static void MusAptHook(APT_HookType hook, void* param)
{
    (void)param;

    if(hook == APTHOOK_ONSUSPEND || hook == APTHOOK_ONSLEEP)
    {
        suspended = 1;
        APT_SetAppCpuTimeLimit(30);     // back to the normal share for the system
    }
    else if(hook == APTHOOK_ONRESTORE || hook == APTHOOK_ONWAKEUP)
    {
        APT_SetAppCpuTimeLimit(I_IsNew3DS() ? 30 : 40);
        suspended = 0;
    }
}

// Once per second: takes over the render statistics for the developer stats
// (I_MusicStats) and starts a new measuring window
static void MusUpdateStats(void)
{
    static unsigned long long last_tick = 0;

    if(I_GetSysTick() - last_tick <= TICKS_PER_MS * 1000ULL)
        return;

    last_tick = I_GetSysTick();
    mus_avg_us = render_count ? (int)(render_ticks / TICKS_PER_US / render_count) : 0;
    mus_max_us = render_max_us;
    mus_voices = tsf_active_voice_count(sf);
    render_ticks = 0;
    render_count = 0;
    render_max_us = 0;
}

// Renders one buffer into the slot (silence if no piece is playing) and measures the time
static void MusFillSlot(int slot)
{
    s16* out = pcm + slot * MUS_BLOCK * 2;
    unsigned long long start = I_GetSysTick();
    unsigned long long ticks;
    int us;

    if(song_first)
        MusRender(out, MUS_BLOCK);
    else
        memset(out, 0, MUS_BLOCK * 4);

    ticks = I_GetSysTick() - start;
    render_ticks += ticks;
    render_count++;
    us = (int)(ticks / TICKS_PER_US);

    if(us > render_max_us)
        render_max_us = us;

    __sync_synchronize();
    slot_state[slot] = SLOT_READY;
}

static void MusThread(void* arg)
{
    int render_idx = 0;

    (void)arg;
    I_Log("Music: thread running on core %i", (int)svcGetProcessorID());

    while(running)
    {
        int filled = 0;

        if(suspended)
        {
            svcSleepThread(20 * 1000000LL);
            continue;
        }

        MusUpdateStats();

        // a new piece (or the stop) from the main thread
        if(pending_set)
        {
            LightLock_Lock(&lock);
            MusStartSong(pending);
            pending = NULL;
            pending_set = 0;
            LightLock_Unlock(&lock);
        }

        // fill all free slots in order; I_MusicPump hands them to ndsp
        while(slot_state[render_idx] == SLOT_EMPTY)
        {
            MusFillSlot(render_idx);
            render_idx = (render_idx + 1) % MUS_NBUF;
            filled++;
        }

        if(!filled)
            svcSleepThread(4000000LL);      // 4 ms
    }
}

// For the developer stats: render time per buffer (average and worst case
// of the last second, in microseconds), sounding voices, SoundFont size in RAM.
void I_MusicStats(int* avg_us, int* max_us, int* voices, int* sf2_kb)
{
    *avg_us = mus_avg_us;
    *max_us = mus_max_us;
    *voices = mus_voices;
    *sf2_kb = mus_sf2_kb;
}

// main thread, once per frame
void I_MusicPump(void)
{
    int i, inflight = 0;
    static int submit_idx = 0;

    if(!sf || !running)
        return;

    for(i = 0; i < MUS_NBUF; i++)
    {
        if(slot_state[i] == SLOT_QUEUED)
        {
            if(wbuf[i].status == NDSP_WBUF_DONE)
            {
                __sync_synchronize();
                slot_state[i] = SLOT_EMPTY;
            }
            else
                inflight++;
        }
    }

    if(inflight == 0 && slot_state[submit_idx] == SLOT_READY)
    {
        // nothing left in the queue (start or underrun): set up the channel afresh
        MusSetupChannel();
        memset(wbuf, 0, sizeof(wbuf));
    }

    if(volume_dirty)
    {
        float mix[12];
        memset(mix, 0, sizeof(mix));
        mix[0] = mix[1] = music_volume;
        ndspChnSetMix(MUS_CHANNEL, mix);
        volume_dirty = 0;
    }

    for(i = 0; i < MUS_NBUF; i++)
    {
        int idx = submit_idx;

        if(slot_state[idx] != SLOT_READY)
            break;

        if(wbuf[idx].status != NDSP_WBUF_DONE && wbuf[idx].status != NDSP_WBUF_FREE)
            break;

        __sync_synchronize();
        DSP_FlushDataCache(pcm + idx * MUS_BLOCK * 2, MUS_BLOCK * 4);
        wbuf[idx].data_pcm16 = pcm + idx * MUS_BLOCK * 2;
        wbuf[idx].nsamples = MUS_BLOCK;
        wbuf[idx].looping = false;
        ndspChnWaveBufAdd(MUS_CHANNEL, &wbuf[idx]);
        slot_state[idx] = SLOT_QUEUED;
        submit_idx = (submit_idx + 1) % MUS_NBUF;
    }
}

// Used heap in KB (mallinfo)
static int HeapUsedKB(void)
{
    return (int)(mallinfo().uordblks / 1024);
}

void I_MusicInit(void)
{
    sfstream_t ss;
    struct tsf_stream stream;
    unsigned long long t0;
    int heap_before;
    int i;

    LightLock_Init(&lock);

    if(!I_SoundReady())
        return;

    ss.f = fopen(I_FilePath("doomsnd.sf2"), "rb");

    if(!ss.f)
    {
        I_Log("Music: sdmc:/3ds/doom64/doomsnd.sf2 not found - no music");
        I_SetNotice(NOTICE_MUSIC, "No music: doomsnd.sf2 missing");
        return;
    }

    setvbuf(ss.f, NULL, _IOFBF, 64 * 1024);

    stream.data = &ss;
    stream.read = sf_read;
    stream.skip = sf_skip;

    I_Log("Music: heap used %i KB, loading SoundFont ...", HeapUsedKB());

    t0 = I_GetSysTick();
    heap_before = HeapUsedKB();
    sf = tsf_load(&stream);

    // Not enough memory (Old 3DS): give up the RAM copy of the WAD and try again
    if(!sf)
    {
        W_DropRamCache();
        fseek(ss.f, 0, SEEK_SET);

        // the freed WAD copy must not count as memory of the SoundFont
        heap_before = HeapUsedKB();
        sf = tsf_load(&stream);
    }

    mus_sf2_kb = HeapUsedKB() - heap_before;
    fclose(ss.f);

    if(!sf)
    {
        I_Log("Music: could not load SoundFont (memory?)");
        I_SetNotice(NOTICE_MUSIC, "No music: out of memory");
        return;
    }

    I_Log("Music: SoundFont loaded (%i presets, %i ms)", tsf_get_presetcount(sf),
        (int)((I_GetSysTick() - t0) / TICKS_PER_MS));

    mus_rate = I_IsNew3DS() ? MUS_RATE_NEW : MUS_RATE_OLD;
    I_Log("Music: %i Hz", mus_rate);

    tsf_set_output(sf, TSF_STEREO_INTERLEAVED, mus_rate, 0.0f);
    tsf_set_volume(sf, MUS_GAIN);
    tsf_set_max_voices(sf, 32);

    pcm = (s16*)linearAlloc(MUS_NBUF * MUS_BLOCK * 4);

    if(!pcm)
    {
        tsf_close(sf);
        sf = NULL;
        return;
    }

    memset(wbuf, 0, sizeof(wbuf));

    for(i = 0; i < MUS_NBUF; i++)
        wbuf[i].status = NDSP_WBUF_FREE;

    MusSetupChannel();

    running = 1;
    // Allows the game to use core 1 (syscore). The New 3DS runs the music on core 2, the
    // Old 3DS has no core 2: there the music thread shares core 1 with the system and may
    // only use this share of it.
    // Old 3DS: 40%. With 30% the music could not keep up (the intro stuttered). More than
    // 40% is not possible: with 50% and 60% the console hung when the Rosalina menu
    // (Luma3DS) was closed. Even with 40% the intro sometimes needed more time than one
    // buffer lasts, so the Old 3DS also renders the music at a lower rate (MUS_RATE_OLD,
    // see above): a buffer then lasts 38 ms instead of 31 ms, and the queue of 12 buffers
    // catches the rare peaks.
    APT_SetAppCpuTimeLimit(I_IsNew3DS() ? 30 : 40);
    I_Log("Music: CPU time limit on core 1: %i%%", I_IsNew3DS() ? 30 : 40);

    thread = threadCreate(MusThread, NULL, MUS_STACK, 0x28, 2, false);
    I_Log("Music: thread on core 2: %s", thread ? "ok" : "not possible");

    if(!thread)
    {
        thread = threadCreate(MusThread, NULL, MUS_STACK, 0x28, 1, false);
        I_Log("Music: thread on core 1: %s", thread ? "ok" : "not possible");
    }

    if(!thread)
        thread = threadCreate(MusThread, NULL, MUS_STACK, 0x28, -1, false);

    if(!thread)
    {
        I_Log("Music: could not start thread");
        running = 0;
    }
    else
    {
        aptHook(&apt_cookie, MusAptHook, NULL);
        apt_hooked = 1;
        I_Log("Music: ready");
    }
}

void I_MusicPlay(const void* midi, int length)
{
    tml_message* m;

    if(!sf || !running)
        return;

    m = tml_load_memory(midi, length);
    I_Log("Music: song requested (%i bytes) -> %s", length, m ? "ok" : "ERROR");

    if(!m)
    {
        I_Log("Music: could not read MIDI");
        return;
    }

    LightLock_Lock(&lock);

    if(pending)
        tml_free(pending);

    pending = m;
    pending_set = 1;
    LightLock_Unlock(&lock);
}

void I_MusicStop(void)
{
    if(!sf || !running)
        return;

    LightLock_Lock(&lock);

    if(pending)
    {
        tml_free(pending);
        pending = NULL;
    }

    pending_set = 1;        // pending == NULL: the thread ends the piece and falls silent
    LightLock_Unlock(&lock);
}

void I_MusicSetVolume(float percent)
{
    if(percent < 0.0f) percent = 0.0f;
    if(percent > 100.0f) percent = 100.0f;
    music_volume = percent / 100.0f;
    volume_dirty = 1;
}

void I_MusicShutdown(void)
{
    if(apt_hooked)
    {
        aptUnhook(&apt_cookie);
        apt_hooked = 0;
    }

    if(thread)
    {
        running = 0;
        threadJoin(thread, 1000000000ULL);
        threadFree(thread);
        thread = NULL;
    }

    if(sf)
    {
        ndspChnReset(MUS_CHANNEL);
        tsf_close(sf);
        sf = NULL;
    }

    if(song_first) { tml_free(song_first); song_first = NULL; }
    if(pcm) { linearFree(pcm); pcm = NULL; }
}
