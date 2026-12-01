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
#define MUS_RATE        32728       // native DSP rate, no resampling needed
#define MUS_BLOCK       1024        // samples per ndsp buffer (~31 ms)
#define MUS_NBUF        12
#define MUS_STEP        64          // time resolution of events (~2 ms)
#define MUS_STACK       (64 * 1024)
// Overall music gain. The pieces are quiet (peaks mostly 10-35% of full scale even with the
// volume slider at 100%), so the gain is above 1; MusLimit keeps the loud parts from clipping.
#define MUS_GAIN        1.6f

extern int SoundReady(void);        // n3ds_snd.c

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
static volatile int     dbg_submitted = 0;
static volatile int     dbg_peak = 0;
static volatile int     dbg_songs = 0;
static volatile int     dbg_restarts = 0;
static volatile int     dbg_dcmax = 0;      // largest DC offset of a buffer in the last second (x1000)
static volatile unsigned long long dbg_render_tk = 0;
static volatile int     dbg_render_n = 0;
static volatile int     dbg_render_max = 0;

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
static double dc_sum = 0.0;             // sum of the mix before the filter, per buffer
static int runaway = 0;                 // a sample was outside the sane range

static void MusStartSong(tml_message* m)
{
    int ch;

    tsf_reset(sf);
    dc_x[0] = dc_x[1] = dc_y[0] = dc_y[1] = 0.0f;

    for(ch = 0; ch < 16; ch++)
        tsf_channel_set_presetnumber(sf, ch, 0, 0);

    if(song_first)
        tml_free(song_first);

    dbg_songs++;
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

        dc_sum += x;

        y = x - dc_x[c] + 0.998f * dc_y[c];
        dc_x[c] = x;
        dc_y[c] = y;

        y = MusLimit(y);
        out[i] = (s16)(y * 32767.0f);
    }
}

static void MusRender(s16* out, int frames)
{
    const int total = frames;
    float dc;

    dc_sum = 0.0;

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
            song_msec += n * 1000.0 / MUS_RATE;

        out += n * 2;
        frames -= n;
    }

    // Offset of this buffer (largest value of the last second goes to the log)
    dc = (float)(dc_sum / (total * 2));

    if(fabsf(dc) * 1000.0f > (float)dbg_dcmax)
        dbg_dcmax = (int)(fabsf(dc) * 1000.0f);

    // Stop everything if a sample was out of range
    if(runaway)
    {
        int i;

        I_Log("Music: mix out of range, all voices stopped");

        for(i = 0; i < sf->voiceNum; i++)
            sf->voices[i].playingPreset = -1;

        dc_x[0] = dc_x[1] = dc_y[0] = dc_y[1] = 0.0f;
        runaway = 0;
    }
}

static void MusSetupChannel(void)
{
    ndspChnReset(MUS_CHANNEL);
    ndspChnSetInterp(MUS_CHANNEL, NDSP_INTERP_LINEAR);
    ndspChnSetFormat(MUS_CHANNEL, NDSP_FORMAT_STEREO_PCM16);
    ndspChnSetRate(MUS_CHANNEL, (float)MUS_RATE);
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
        APT_SetAppCpuTimeLimit(I_IsNew3DS() ? 30 : 60);
        suspended = 0;
    }
}

static void MusThread(void* arg)
{
    unsigned long long hb = 0;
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

        // Once per second: take over the render statistics for the developer
        // stats and start a new measuring window. Every 5th second also a log line.
        if(I_GetSysTick() - hb > 268111ULL * 1000)
        {
            static int seconds = 0;

            hb = I_GetSysTick();
            mus_avg_us = dbg_render_n ? (int)(dbg_render_tk / 268ULL / dbg_render_n) : 0;
            mus_max_us = dbg_render_max;
            mus_voices = tsf_active_voice_count(sf);
            dbg_render_tk = 0; dbg_render_n = 0; dbg_render_max = 0;

            if(++seconds % 5 == 0)
                I_Log("Music: buffers %i, peak %i, dc %i, voices %i, songs %i, restarts %i | render per buffer %i us (max %i us, budget 31000)",
                    dbg_submitted, dbg_peak, dbg_dcmax, mus_voices, dbg_songs, dbg_restarts, mus_avg_us, mus_max_us);

            dbg_peak = 0;
            dbg_dcmax = 0;
        }

        if(pending_set)
        {
            LightLock_Lock(&lock);
            MusStartSong(pending);
            pending = NULL;
            pending_set = 0;
            LightLock_Unlock(&lock);
        }

        tsf_set_volume(sf, MUS_GAIN);

        while(slot_state[render_idx] == SLOT_EMPTY)
        {
            s16* out = pcm + render_idx * MUS_BLOCK * 2;
            int k;

            {
                unsigned long long r0 = I_GetSysTick();
                int us;

                if(song_first)
                    MusRender(out, MUS_BLOCK);
                else
                    memset(out, 0, MUS_BLOCK * 4);

                r0 = I_GetSysTick() - r0;
                dbg_render_tk += r0;
                dbg_render_n++;
                us = (int)(r0 / 268ULL);
                if(us > dbg_render_max) dbg_render_max = us;
            }

            for(k = 0; k < MUS_BLOCK * 2; k += 16)
            {
                int v = out[k] < 0 ? -out[k] : out[k];
                if(v > dbg_peak) dbg_peak = v;
            }

            __sync_synchronize();
            slot_state[render_idx] = SLOT_READY;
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
        if(dbg_submitted > 0)
            dbg_restarts++;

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
        dbg_submitted++;
    }
}

void I_MusicInit(void)
{
    sfstream_t ss;
    struct tsf_stream stream;
    unsigned long long t0;
    int i;

    LightLock_Init(&lock);

    if(!SoundReady())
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

    {
        struct mallinfo mi = mallinfo();
        I_Log("Music: heap used %i KB, loading SoundFont ...", (int)(mi.uordblks / 1024));
    }

    t0 = I_GetSysTick();
    {
        int before = (int)mallinfo().uordblks;

        sf = tsf_load(&stream);

        // Not enough memory (Old 3DS): give up the RAM copy of the WAD and try again
        if(!sf)
        {
            W_DropRamCache();
            fseek(ss.f, 0, SEEK_SET);

            // the freed WAD copy must not count as memory of the SoundFont
            before = (int)mallinfo().uordblks;
            sf = tsf_load(&stream);
        }

        mus_sf2_kb = ((int)mallinfo().uordblks - before) / 1024;
    }
    fclose(ss.f);

    if(!sf)
    {
        I_Log("Music: could not load SoundFont (memory?)");
        I_SetNotice(NOTICE_MUSIC, "No music: out of memory");
        return;
    }

    I_Log("Music: SoundFont loaded (%i presets, %i ms)", tsf_get_presetcount(sf),
        (int)((I_GetSysTick() - t0) / 268111ULL));

    tsf_set_output(sf, TSF_STEREO_INTERLEAVED, MUS_RATE, 0.0f);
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
    // Allows core 1 (syscore) for threads. An Old 3DS has no core 2: the music thread shares
    // core 1 with the system and gets only this share of its time. With 30% the intro (12-14
    // voices, about 2 ms per voice and buffer) needed up to 36 ms per buffer (budget 31 ms)
    // and restarted over 200 times, so an Old 3DS gets 60%. The share goes to the music
    // thread, so the system is slower to respond while the game runs.
    APT_SetAppCpuTimeLimit(I_IsNew3DS() ? 30 : 60);
    I_Log("Music: CPU time limit on core 1: %i%%", I_IsNew3DS() ? 30 : 60);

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
