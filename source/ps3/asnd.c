/*
 * libogc's ASND on the PS3. See compat/asndlib.h.
 *
 * Every ASND voice is mixed in software into a 48 kHz stereo stream on an audio port, a few blocks ahead of the one
 * being played. The mixing runs on its own thread, so the voice callbacks (which queue the next buffer) run there
 * too, and the players' "interrupts off" sections (_CPU_ISR_Disable) take its lock.
 */
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <audio/audio.h>
#include <sys/thread.h>

#include "system.h"
#include "asndlib.h"

#define RATE   48000
#define BLOCKS 8 /* in the port's ring */
#define AHEAD  4 /* blocks kept ready after the one playing */
#define CHUNK  AUDIO_BLOCK_SAMPLES


typedef struct {
    int state; /* SND_UNUSED / SND_WORKING */
    bool paused, infinite, starved;
    int format;
    uint32_t step; /* source frames per output frame, 16.16 */
    uint64_t pos;  /* in the current buffer, 16.16 frames */
    const uint8_t *buf;
    uint32_t frames;
    const uint8_t *next;
    uint32_t next_frames;
    int vol_l, vol_r; /* 0 .. 256 */
    int out;          /* ASND_OUT_* */
    ASNDVoiceCallback cb;
} voice_t;

static voice_t v[MAX_SND_VOICES];
static sys_lock lock;
static bool inited, paused_all;
static volatile bool running;
static sys_ppu_thread_t thread;
static u32 port;
static audioPortConfig cfg;
static uint32_t next_block;
static int32_t mixbuf[CHUNK * 2];

void gmu_audio_lock(void)
{
    if (inited) sys_lock_take(&lock);
}
void gmu_audio_unlock(void)
{
    if (inited) sys_lock_give(&lock);
}

static int frame_bytes(int fmt)
{
    switch (fmt) {
    case VOICE_MONO_8BIT:
    case VOICE_MONO_8BIT_U:
        return 1;
    case VOICE_MONO_16BIT:
    case VOICE_MONO_16BIT_LE:
    case VOICE_STEREO_8BIT:
    case VOICE_STEREO_8BIT_U:
        return 2;
    default:
        return 4;
    }
}

static inline int16_t s16_le(const uint8_t *p)
{
    return (int16_t)(p[0] | p[1] << 8);
}

static inline void sample(const voice_t *vc, uint32_t i, int *l, int *r)
{
    const uint8_t *p = vc->buf + i * frame_bytes(vc->format);
    switch (vc->format) {
    case VOICE_MONO_8BIT:
        *l = *r = (int8_t)p[0] << 8;
        break;
    case VOICE_MONO_8BIT_U:
        *l = *r = ((int)p[0] - 128) << 8;
        break;
    case VOICE_MONO_16BIT:
        *l = *r = *(const int16_t *)p;
        break;
    case VOICE_MONO_16BIT_LE:
        *l = *r = s16_le(p);
        break;
    case VOICE_STEREO_8BIT:
        *l = (int8_t)p[0] << 8;
        *r = (int8_t)p[1] << 8;
        break;
    case VOICE_STEREO_8BIT_U:
        *l = ((int)p[0] - 128) << 8;
        *r = ((int)p[1] - 128) << 8;
        break;
    case VOICE_STEREO_16BIT:
        *l = ((const int16_t *)p)[0];
        *r = ((const int16_t *)p)[1];
        break;
    case VOICE_STEREO_16BIT_LE:
        *l = s16_le(p);
        *r = s16_le(p + 2);
        break;
    }
}

/* The current buffer ran out: move to the queued one, loop, or wait for the callback to queue one. */
static void advance(int n)
{
    voice_t *vc = &v[n];
    if (vc->infinite) {
        vc->pos = 0;
        return;
    }
    if (vc->next) {
        vc->buf = vc->next;
        vc->frames = vc->next_frames;
        vc->next = NULL;
        vc->pos = 0;
        vc->starved = false;
        if (vc->cb) vc->cb(n);
        return;
    }
    if (vc->cb) {
        vc->starved = true; /* plays silence and asks again every chunk */
        vc->buf = NULL;
        vc->pos = 0;
        vc->cb(n);
        return;
    }
    vc->state = SND_UNUSED;
    vc->buf = NULL;
}

static void mix_chunk(float *out, int count)
{
    memset(mixbuf, 0, count * 2 * sizeof(int32_t));
    if (!paused_all) {
        for (int n = 0; n < MAX_SND_VOICES; n++) {
            voice_t *vc = &v[n];
            if (vc->state != SND_WORKING || vc->paused) continue;
            if (vc->starved && !vc->buf) {
                if (vc->cb) vc->cb(n);
                if (!vc->buf) continue;
            }
            for (int i = 0; i < count && vc->state == SND_WORKING && vc->buf; i++) {
                uint32_t f = (uint32_t)(vc->pos >> 16);
                if (f >= vc->frames) {
                    advance(n);
                    if (vc->state != SND_WORKING || !vc->buf) break;
                    f = 0;
                }
                int l = 0, r = 0;
                sample(vc, f, &l, &r);
                l = l * vc->vol_l >> 8;
                r = r * vc->vol_r >> 8;
                mixbuf[i * 2] += l;
                mixbuf[i * 2 + 1] += r;
                vc->pos += vc->step;
            }
        }
    }
    for (int i = 0; i < count * 2; i++) {
        int32_t x = mixbuf[i];
        out[i] = (x > 32767 ? 32767 : x < -32768 ? -32768 : x) / 32768.0f;
    }
}

static void fill(void)
{
    uint32_t play = (uint32_t)(*(volatile u64 *)(uintptr_t)cfg.readIndex) % BLOCKS;
    uint32_t ahead = (next_block + BLOCKS - play) % BLOCKS;
    if (ahead == 0 || ahead > AHEAD + 1) { /* fell behind (a long stall): start again just ahead */
        next_block = (play + 1) % BLOCKS;
        ahead = 1;
    }
    for (; ahead <= AHEAD; ahead++) {
        mix_chunk((float *)(uintptr_t)cfg.audioDataStart + next_block * CHUNK * 2, CHUNK);
        next_block = (next_block + 1) % BLOCKS;
    }
}

static void mixer_thread(void *arg)
{
    (void)arg;
    while (running) {
        sys_lock_take(&lock);
        fill();
        sys_lock_give(&lock);
        usleep(3000);
    }
    sysThreadExit(0);
}

static bool port_start(void)
{
    audioPortParam p;
    memset(&p, 0, sizeof(p));
    p.numChannels = AUDIO_PORT_2CH;
    p.numBlocks = AUDIO_BLOCK_8;
    p.level = 1.0f;
    if (audioInit() != 0) return false;
    if (audioPortOpen(&p, &port) != 0) {
        audioQuit();
        return false;
    }
    if (audioGetPortConfig(port, &cfg) != 0 || audioPortStart(port) != 0) {
        audioPortClose(port);
        audioQuit();
        return false;
    }
    return true;
}

void ASND_Init(void)
{
    if (inited) return;
    if (!lock.id) sys_lock_init(&lock);
    memset(v, 0, sizeof(v));
    if (!port_start()) return;
    running = true;
    static char name[] = "GodModePS3 audio";
    if (sysThreadCreate(&thread, mixer_thread, NULL, 500, 0x10000, THREAD_JOINABLE, name) != 0) {
        running = false;
        audioPortStop(port);
        audioPortClose(port);
        audioQuit();
        return;
    }
    inited = true;
}

/* Before the program ends: the port is the system's. */
void gmu_audio_shutdown(void)
{
    if (!inited) return;
    u64 r;
    running = false;
    sysThreadJoin(thread, &r);
    inited = false;
    audioPortStop(port);
    audioPortClose(port);
    audioQuit();
}

/* The output stays up for the rest of the run (several players share it); this only stops the voices. */
void ASND_End(void)
{
    if (!inited) return;
    sys_lock_take(&lock);
    for (int n = 0; n < MAX_SND_VOICES; n++)
        v[n].state = SND_UNUSED;
    sys_lock_give(&lock);
}

void ASND_Pause(int32_t paused)
{
    if (!inited) return;
    sys_lock_take(&lock);
    paused_all = paused != 0;
    sys_lock_give(&lock);
}

int32_t ASND_Is_Paused(void)
{
    return paused_all;
}

int32_t ASND_GetFirstUnusedVoice(void)
{
    for (int n = 1; n < MAX_SND_VOICES; n++)
        if (v[n].state == SND_UNUSED) return n;
    return v[0].state == SND_UNUSED ? 0 : SND_INVALID;
}

static int32_t set_voice(int32_t n, int32_t format, int32_t pitch, void *snd, int32_t size, int32_t vl, int32_t vr,
                         ASNDVoiceCallback cb, bool infinite)
{
    if (n < 0 || n >= MAX_SND_VOICES || !snd || format < 0 || format > 7 || size < frame_bytes(format))
        return SND_INVALID;
    if (!inited) ASND_Init();
    if (!inited) return SND_INVALID;
    sys_lock_take(&lock);
    voice_t *vc = &v[n];
    memset(vc, 0, sizeof(*vc));
    vc->format = format;
    vc->step = (uint32_t)(((uint64_t)(pitch > 0 ? pitch : RATE) << 16) / RATE);
    vc->buf = snd;
    vc->frames = size / frame_bytes(format);
    vc->vol_l = vl < 0 ? 0 : vl > 255 ? 256 : vl;
    vc->vol_r = vr < 0 ? 0 : vr > 255 ? 256 : vr;
    vc->out = ASND_OUT_BOTH;
    vc->cb = cb;
    vc->infinite = infinite;
    vc->state = SND_WORKING;
    sys_lock_give(&lock);
    return SND_OK;
}

int32_t ASND_SetVoice(int32_t voice, int32_t format, int32_t pitch, int32_t delay, void *snd, int32_t size_snd,
                      int32_t volume_l, int32_t volume_r, ASNDVoiceCallback callback)
{
    (void)delay;
    return set_voice(voice, format, pitch, snd, size_snd, volume_l, volume_r, callback, false);
}

int32_t ASND_SetInfiniteVoice(int32_t voice, int32_t format, int32_t pitch, int32_t delay, void *snd, int32_t size_snd,
                              int32_t volume_l, int32_t volume_r)
{
    (void)delay;
    return set_voice(voice, format, pitch, snd, size_snd, volume_l, volume_r, NULL, true);
}

/* Called from the voice callback (on the mixer thread, which holds the lock: it is recursive)
 * or from a player. */
int32_t ASND_AddVoice(int32_t n, void *snd, int32_t size)
{
    if (n < 0 || n >= MAX_SND_VOICES || !snd || size <= 0 || !inited) return SND_INVALID;
    sys_lock_take(&lock);
    voice_t *vc = &v[n];
    if (size < frame_bytes(vc->format)) {
        sys_lock_give(&lock);
        return SND_INVALID;
    }
    int32_t r = SND_OK;
    uint32_t frames = size / frame_bytes(vc->format);
    if (vc->state != SND_WORKING) {
        r = SND_INVALID;
    } else if (vc->starved && !vc->buf) {
        vc->buf = snd;
        vc->frames = frames;
        vc->pos = 0;
        vc->starved = false;
    } else if (vc->next) {
        r = SND_BUSY;
    } else {
        vc->next = snd;
        vc->next_frames = frames;
    }
    sys_lock_give(&lock);
    return r;
}

int32_t ASND_StopVoice(int32_t n)
{
    if (n < 0 || n >= MAX_SND_VOICES) return SND_INVALID;
    if (!inited) return SND_OK;
    sys_lock_take(&lock);
    v[n].state = SND_UNUSED;
    v[n].buf = v[n].next = NULL;
    sys_lock_give(&lock);
    return SND_OK;
}

int32_t ASND_PauseVoice(int32_t n, int32_t pause)
{
    if (n < 0 || n >= MAX_SND_VOICES) return SND_INVALID;
    if (!inited) return SND_OK;
    sys_lock_take(&lock);
    v[n].paused = pause != 0;
    sys_lock_give(&lock);
    return SND_OK;
}

int32_t ASND_StatusVoice(int32_t n)
{
    if (n < 0 || n >= MAX_SND_VOICES) return SND_INVALID;
    if (v[n].state != SND_WORKING) return SND_UNUSED;
    return v[n].paused ? SND_WAITING : SND_WORKING;
}

int32_t ASND_ChangeVolumeVoice(int32_t n, int32_t vl, int32_t vr)
{
    if (n < 0 || n >= MAX_SND_VOICES || !inited) return SND_INVALID;
    sys_lock_take(&lock);
    v[n].vol_l = vl < 0 ? 0 : vl > 255 ? 256 : vl;
    v[n].vol_r = vr < 0 ? 0 : vr > 255 ? 256 : vr;
    sys_lock_give(&lock);
    return SND_OK;
}

int32_t ASND_ChangePitchVoice(int32_t n, int32_t pitch)
{
    if (n < 0 || n >= MAX_SND_VOICES || pitch <= 0 || !inited) return SND_INVALID;
    sys_lock_take(&lock);
    v[n].step = (uint32_t)(((uint64_t)pitch << 16) / RATE);
    sys_lock_give(&lock);
    return SND_OK;
}

int32_t ASND_TestPointer(int32_t n, void *p)
{
    if (n < 0 || n >= MAX_SND_VOICES) return SND_INVALID;
    return v[n].buf == p ? 1 : v[n].next == p ? 2 : 0;
}

int32_t ASND_SetVoiceOutput(int32_t n, int32_t outputs)
{
    if (n < 0 || n >= MAX_SND_VOICES || !inited) return SND_INVALID;
    sys_lock_take(&lock);
    v[n].out = outputs & ASND_OUT_BOTH;
    sys_lock_give(&lock);
    return SND_OK;
}
