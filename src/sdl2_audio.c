/*
 * sdl2_audio.c — SDL2_mixer sound playback and caching.
 *
 * See include/sdl2_audio.h for API documentation.
 * See ADR-010 in docs/DESIGN.md for design rationale.
 */

#include "sdl2_audio.h"
#include "checked_input.h"

#include <dirent.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* =========================================================================
 * Internal data structures
 * ========================================================================= */

struct sdl2_audio_entry
{
    char key[SDL2A_MAX_KEY_LEN + 1];
    Mix_Chunk *chunk;
    bool occupied;
};

struct sdl2_audio
{
    struct sdl2_audio_entry entries[SDL2A_MAX_SOUNDS];
    int count;
    int volume;
    bool muted;
    bool audio_subsystem_owned;
    bool audio_opened;
    bool mixer_initialized;
    /* Always-on call log ring buffer.  log_head points at the next
     * slot to write.  log_count saturates at SDL2A_LOG_CAPACITY once
     * the buffer wraps; oldest entry is at (log_head - log_count).
     * No cached error count — sdl2_audio_log_error_count() iterates
     * the live window so it stays correct across wraps. */
    sdl2_audio_call_t log[SDL2A_LOG_CAPACITY];
    int log_head;
    int log_count;
};

/* =========================================================================
 * FNV-1a hash (same algorithm as sdl2_texture.c)
 * ========================================================================= */

static unsigned int fnv1a_hash(const char *str)
{
    unsigned int hash = 2166136261u;
    for (const char *p = str; *p != '\0'; p++)
    {
        hash ^= (unsigned int)(unsigned char)*p;
        hash *= 16777619u;
    }
    return hash;
}

/* =========================================================================
 * Hash map operations (open addressing, linear probing)
 * ========================================================================= */

static struct sdl2_audio_entry *find_slot(struct sdl2_audio_entry *entries, const char *key)
{
    unsigned int idx = fnv1a_hash(key) % SDL2A_MAX_SOUNDS;

    for (int i = 0; i < SDL2A_MAX_SOUNDS; i++)
    {
        unsigned int probe = (idx + (unsigned int)i) % SDL2A_MAX_SOUNDS;
        struct sdl2_audio_entry *e = &entries[probe];

        if (!e->occupied)
        {
            return e;
        }
        if (strcmp(e->key, key) == 0)
        {
            return e;
        }
    }

    return NULL; /* table full, key not found */
}

static const struct sdl2_audio_entry *find_entry(const struct sdl2_audio_entry *entries,
                                                 const char *key)
{
    unsigned int idx = fnv1a_hash(key) % SDL2A_MAX_SOUNDS;

    for (int i = 0; i < SDL2A_MAX_SOUNDS; i++)
    {
        unsigned int probe = (idx + (unsigned int)i) % SDL2A_MAX_SOUNDS;
        const struct sdl2_audio_entry *e = &entries[probe];

        if (!e->occupied)
        {
            return NULL;
        }
        if (strcmp(e->key, key) == 0)
        {
            return e;
        }
    }

    return NULL;
}

/* =========================================================================
 * File loading
 * ========================================================================= */

static sdl2_audio_status_t insert_sound(sdl2_audio_t *ctx, const char *key, const char *path)
{
    size_t key_len = strlen(key);
    if (key_len > SDL2A_MAX_KEY_LEN)
    {
        return SDL2A_ERR_KEY_TOO_LONG;
    }

    Mix_Chunk *chunk = Mix_LoadWAV(path);
    if (chunk == NULL)
    {
        SDL_LogError(SDL_LOG_CATEGORY_APPLICATION, "sdl2_audio: failed to load '%s': %s", path,
                     Mix_GetError());
        return SDL2A_ERR_LOAD_FAILED;
    }

    struct sdl2_audio_entry *slot = find_slot(ctx->entries, key);
    if (slot == NULL)
    {
        Mix_FreeChunk(chunk);
        return SDL2A_ERR_CACHE_FULL;
    }

    /* If replacing an existing entry, free the old chunk. */
    if (slot->occupied && strcmp(slot->key, key) == 0)
    {
        Mix_FreeChunk(slot->chunk);
        ctx->count--;
    }

    memset(slot->key, 0, sizeof(slot->key));
    memcpy(slot->key, key, key_len);
    slot->chunk = chunk;
    slot->occupied = true;
    ctx->count++;

    return SDL2A_OK;
}

/* =========================================================================
 * Directory scanning
 * ========================================================================= */

static bool has_wav_extension(const char *name)
{
    size_t len = strlen(name);
    if (len < 4)
    {
        return false;
    }
    return strcmp(name + len - 4, ".wav") == 0;
}

/*
 * Derive a cache key from a filename by stripping the .wav extension.
 * Returns false if the key would be too long.
 */
static bool derive_key(const char *filename, char *key_buf)
{
    size_t len = strlen(filename);
    if (len < 4)
    {
        return false;
    }
    size_t key_len = len - 4; /* strip ".wav" */
    if (key_len > SDL2A_MAX_KEY_LEN)
    {
        return false;
    }

    memcpy(key_buf, filename, key_len);
    key_buf[key_len] = '\0';
    return true;
}

/*
 * Scan a flat directory for .wav files and load each into the cache.
 * Returns -1 if the directory cannot be opened, or the number of
 * files that failed to load (0 on complete success).
 */
static int scan_sound_dir(sdl2_audio_t *ctx, const char *dir_path)
{
    char checked[1024];
    if (!checked_path_copy(checked, sizeof(checked), dir_path))
        return -1;
    DIR *dir = opendir(checked);
    if (dir == NULL)
    {
        return -1;
    }

    int failures = 0;
    const struct dirent *entry;

    while ((entry = readdir(dir)) != NULL)
    {
        if (!has_wav_extension(entry->d_name))
        {
            continue;
        }

        char key_buf[SDL2A_MAX_KEY_LEN + 1];
        if (!derive_key(entry->d_name, key_buf))
        {
            failures++;
            continue;
        }

        char full_path[1024];
        if (!checked_child_path(full_path, sizeof(full_path), checked, entry->d_name))
        {
            failures++;
            continue;
        }

        sdl2_audio_status_t st = insert_sound(ctx, key_buf, full_path);
        if (st != SDL2A_OK)
        {
            failures++;
        }
    }

    closedir(dir);
    return failures;
}

/* =========================================================================
 * Public API
 * ========================================================================= */

sdl2_audio_config_t sdl2_audio_config_defaults(void)
{
    sdl2_audio_config_t cfg;
    memset(&cfg, 0, sizeof(cfg));
    cfg.sound_dir = SDL2A_DEFAULT_SOUND_DIR;
    cfg.frequency = 44100;
    cfg.channels = 16;
    cfg.chunk_size = 2048;
    cfg.volume = MIX_MAX_VOLUME;
    return cfg;
}

sdl2_audio_t *sdl2_audio_create(const sdl2_audio_config_t *config, sdl2_audio_status_t *status)
{
    if (config == NULL)
    {
        if (status != NULL)
        {
            *status = SDL2A_ERR_NULL_ARG;
        }
        return NULL;
    }

    sdl2_audio_t *ctx = calloc(1, sizeof(*ctx));
    if (ctx == NULL)
    {
        if (status != NULL)
        {
            *status = SDL2A_ERR_INIT_FAILED;
        }
        return NULL;
    }

    ctx->count = 0;
    ctx->volume = config->volume;
    ctx->audio_subsystem_owned = false;
    ctx->audio_opened = false;
    ctx->mixer_initialized = false;

    /* Initialize SDL audio subsystem if not already active. */
    if (!(SDL_WasInit(0) & SDL_INIT_AUDIO))
    {
        if (SDL_InitSubSystem(SDL_INIT_AUDIO) != 0)
        {
            SDL_LogError(SDL_LOG_CATEGORY_APPLICATION, "sdl2_audio: SDL_InitSubSystem(AUDIO): %s",
                         SDL_GetError());
            free(ctx);
            if (status != NULL)
            {
                *status = SDL2A_ERR_INIT_FAILED;
            }
            return NULL;
        }
        ctx->audio_subsystem_owned = true;
    }

    /* Open the audio device via SDL_mixer. */
    if (Mix_OpenAudio(config->frequency, MIX_DEFAULT_FORMAT, 2, config->chunk_size) != 0)
    {
        SDL_LogError(SDL_LOG_CATEGORY_APPLICATION, "sdl2_audio: Mix_OpenAudio: %s", Mix_GetError());
        if (ctx->audio_subsystem_owned)
        {
            SDL_QuitSubSystem(SDL_INIT_AUDIO);
        }
        free(ctx);
        if (status != NULL)
        {
            *status = SDL2A_ERR_INIT_FAILED;
        }
        return NULL;
    }
    ctx->audio_opened = true;
    ctx->mixer_initialized = true;

    /* Allocate playback channels. */
    Mix_AllocateChannels(config->channels);

    /* Set initial volume on all channels. */
    Mix_Volume(-1, ctx->volume);

    /* Scan the sound directory. */
    const char *sound_dir = config->sound_dir != NULL ? config->sound_dir : SDL2A_DEFAULT_SOUND_DIR;

    int failures = scan_sound_dir(ctx, sound_dir);
    if (failures < 0)
    {
        SDL_LogError(SDL_LOG_CATEGORY_APPLICATION, "sdl2_audio: cannot open directory '%s'",
                     sound_dir);
        sdl2_audio_destroy(ctx);
        if (status != NULL)
        {
            *status = SDL2A_ERR_SCAN_FAILED;
        }
        return NULL;
    }

    if (failures > 0)
    {
        SDL_LogWarn(SDL_LOG_CATEGORY_APPLICATION, "sdl2_audio: %d file(s) failed to load from '%s'",
                    failures, sound_dir);
    }

    if (status != NULL)
    {
        *status = SDL2A_OK;
    }
    return ctx;
}

void sdl2_audio_destroy(sdl2_audio_t *ctx)
{
    if (ctx == NULL)
    {
        return;
    }

    for (int i = 0; i < SDL2A_MAX_SOUNDS; i++)
    {
        if (ctx->entries[i].occupied && ctx->entries[i].chunk != NULL)
        {
            Mix_FreeChunk(ctx->entries[i].chunk);
        }
    }

    if (ctx->audio_opened)
    {
        Mix_CloseAudio();
    }

    if (ctx->mixer_initialized)
    {
        /* Clean up SDL_mixer internal state. Mix_Init is not required for WAV files. */
        Mix_Quit();
    }

    if (ctx->audio_subsystem_owned)
    {
        SDL_QuitSubSystem(SDL_INIT_AUDIO);
    }

    free(ctx);
}

static void log_append(sdl2_audio_t *ctx, const char *name, sdl2_audio_status_t status)
{
    sdl2_audio_call_t *slot = &ctx->log[ctx->log_head];
    size_t name_len = strlen(name);
    if (name_len > SDL2A_MAX_KEY_LEN)
    {
        name_len = SDL2A_MAX_KEY_LEN;
    }
    memcpy(slot->name, name, name_len);
    slot->name[name_len] = '\0';
    slot->status = status;

    ctx->log_head = (ctx->log_head + 1) % SDL2A_LOG_CAPACITY;
    if (ctx->log_count < SDL2A_LOG_CAPACITY)
    {
        ctx->log_count++;
    }
}

// cppcheck-suppress constParameterPointer
sdl2_audio_status_t sdl2_audio_play(sdl2_audio_t *ctx, const char *name)
{
    if (ctx == NULL || name == NULL)
    {
        return SDL2A_ERR_NULL_ARG;
    }
    if (ctx->muted)
    {
        log_append(ctx, name, SDL2A_OK);
        return SDL2A_OK;
    }

    const struct sdl2_audio_entry *e = find_entry(ctx->entries, name);
    if (e == NULL)
    {
        log_append(ctx, name, SDL2A_ERR_NOT_FOUND);
        return SDL2A_ERR_NOT_FOUND;
    }

    /* Reserve an available channel first, set its volume, then start
     * playback on that explicit channel.  If we used the more common
     * Mix_PlayChannel(-1, ...) here, SDL_mixer would start the play
     * using the channel's current volume — which could be a stale
     * per-call attenuation left by a prior sdl2_audio_play_at_percent()
     * — and only switch to ctx->volume after the play started, giving
     * an audible volume jump on the first samples. */
    int channel = Mix_GroupAvailable(-1);
    if (channel == -1)
    {
        SDL_LogWarn(SDL_LOG_CATEGORY_APPLICATION, "sdl2_audio: no free channel for '%s'", name);
        log_append(ctx, name, SDL2A_ERR_PLAY_FAILED);
        return SDL2A_ERR_PLAY_FAILED;
    }
    Mix_Volume(channel, ctx->volume);
    if (Mix_PlayChannel(channel, e->chunk, 0) == -1)
    {
        SDL_LogWarn(SDL_LOG_CATEGORY_APPLICATION, "sdl2_audio: Mix_PlayChannel('%s'): %s", name,
                    Mix_GetError());
        log_append(ctx, name, SDL2A_ERR_PLAY_FAILED);
        return SDL2A_ERR_PLAY_FAILED;
    }

    log_append(ctx, name, SDL2A_OK);
    return SDL2A_OK;
}

sdl2_audio_status_t sdl2_audio_play_at_percent(sdl2_audio_t *ctx, const char *name, int percent)
{
    if (ctx == NULL || name == NULL)
    {
        return SDL2A_ERR_NULL_ARG;
    }
    if (ctx->muted)
    {
        log_append(ctx, name, SDL2A_OK);
        return SDL2A_OK;
    }

    const struct sdl2_audio_entry *e = find_entry(ctx->entries, name);
    if (e == NULL)
    {
        log_append(ctx, name, SDL2A_ERR_NOT_FOUND);
        return SDL2A_ERR_NOT_FOUND;
    }

    if (percent < 0)
        percent = 0;
    if (percent > 100)
        percent = 100;
    /* Percent is relative to the configured master volume — matches
     * the Sun backend's setNewVolume() which scaled by the system's
     * maxVolume rather than an absolute device max.  At percent=100
     * a per-call play is exactly as loud as sdl2_audio_play(); at
     * percent=50 it is half-master; etc.  Round (rather than truncate
     * toward zero) so a low master volume isn't silenced by small
     * percent values — e.g. ctx->volume=1 + percent=50 stays audible.
     * Matches the rounding pattern in percent_to_sdl(). */
    int sdl_vol = (ctx->volume * percent + 50) / 100;

    /* Reserve a free channel first, set its volume, then start the play
     * on that explicit channel.  Setting the volume after Mix_PlayChannel
     * would let the first samples come out at the recycled channel's
     * prior volume before switching to sdl_vol.  Using per-channel volume
     * (rather than Mix_VolumeChunk) keeps concurrent plays of the same
     * chunk on different channels independent. */
    int channel = Mix_GroupAvailable(-1);
    if (channel == -1)
    {
        SDL_LogWarn(SDL_LOG_CATEGORY_APPLICATION, "sdl2_audio: no free channel for '%s'", name);
        log_append(ctx, name, SDL2A_ERR_PLAY_FAILED);
        return SDL2A_ERR_PLAY_FAILED;
    }
    Mix_Volume(channel, sdl_vol);
    if (Mix_PlayChannel(channel, e->chunk, 0) == -1)
    {
        SDL_LogWarn(SDL_LOG_CATEGORY_APPLICATION, "sdl2_audio: Mix_PlayChannel('%s'): %s", name,
                    Mix_GetError());
        log_append(ctx, name, SDL2A_ERR_PLAY_FAILED);
        return SDL2A_ERR_PLAY_FAILED;
    }

    log_append(ctx, name, SDL2A_OK);
    return SDL2A_OK;
}

int sdl2_audio_log_snapshot(const sdl2_audio_t *ctx, sdl2_audio_call_t *out, int out_capacity)
{
    if (ctx == NULL || out == NULL || out_capacity <= 0)
    {
        return 0;
    }
    int n = ctx->log_count;
    if (n > out_capacity)
    {
        n = out_capacity;
    }
    /* Oldest entry sits `log_count` slots behind log_head (mod cap).
     * When n == out_capacity < log_count we still start from the
     * oldest copyable slot so the caller sees a contiguous tail. */
    int start = (ctx->log_head - n + SDL2A_LOG_CAPACITY) % SDL2A_LOG_CAPACITY;
    for (int i = 0; i < n; i++)
    {
        out[i] = ctx->log[(start + i) % SDL2A_LOG_CAPACITY];
    }
    return n;
}

void sdl2_audio_log_clear(sdl2_audio_t *ctx)
{
    if (ctx == NULL)
    {
        return;
    }
    ctx->log_head = 0;
    ctx->log_count = 0;
}

int sdl2_audio_log_error_count(const sdl2_audio_t *ctx)
{
    if (ctx == NULL)
    {
        return 0;
    }
    /* Iterate only the live window so the count stays accurate after
     * the ring buffer wraps and overwrites older entries.  A cached
     * counter would have to decrement on overwrite, which is a third
     * source of truth and easy to get wrong; iteration over at most
     * SDL2A_LOG_CAPACITY slots is trivial. */
    int errors = 0;
    int start = (ctx->log_head - ctx->log_count + SDL2A_LOG_CAPACITY) % SDL2A_LOG_CAPACITY;
    for (int i = 0; i < ctx->log_count; i++)
    {
        if (ctx->log[(start + i) % SDL2A_LOG_CAPACITY].status != SDL2A_OK)
        {
            errors++;
        }
    }
    return errors;
}

void sdl2_audio_set_volume(sdl2_audio_t *ctx, int volume)
{
    if (ctx == NULL)
    {
        return;
    }

    if (volume < 0)
    {
        volume = 0;
    }
    if (volume > MIX_MAX_VOLUME)
    {
        volume = MIX_MAX_VOLUME;
    }

    ctx->volume = volume;
    Mix_Volume(-1, volume);
}

int sdl2_audio_get_volume(const sdl2_audio_t *ctx)
{
    if (ctx == NULL)
    {
        return 0;
    }
    return ctx->volume;
}

/* =========================================================================
 * Volume percentage API
 * ========================================================================= */

/*
 * Convert a percentage (0-100) to SDL2_mixer volume (0-128).
 * Uses integer rounding: (percent * 128 + 50) / 100.
 */
static int percent_to_sdl(int percent)
{
    if (percent <= 0)
    {
        return 0;
    }
    if (percent >= SDL2A_VOLUME_PERCENT_MAX)
    {
        return MIX_MAX_VOLUME;
    }
    return (percent * MIX_MAX_VOLUME + 50) / SDL2A_VOLUME_PERCENT_MAX;
}

/*
 * Convert SDL2_mixer volume (0-128) to a percentage (0-100).
 * Inverse of percent_to_sdl with rounding.
 */
static int sdl_to_percent(int volume)
{
    if (volume <= 0)
    {
        return 0;
    }
    if (volume >= MIX_MAX_VOLUME)
    {
        return SDL2A_VOLUME_PERCENT_MAX;
    }
    return (volume * SDL2A_VOLUME_PERCENT_MAX + MIX_MAX_VOLUME / 2) / MIX_MAX_VOLUME;
}

void sdl2_audio_set_volume_percent(sdl2_audio_t *ctx, int percent)
{
    if (ctx == NULL)
    {
        return;
    }

    if (percent < SDL2A_VOLUME_PERCENT_MIN)
    {
        percent = SDL2A_VOLUME_PERCENT_MIN;
    }
    if (percent > SDL2A_VOLUME_PERCENT_MAX)
    {
        percent = SDL2A_VOLUME_PERCENT_MAX;
    }

    int sdl_vol = percent_to_sdl(percent);
    ctx->volume = sdl_vol;
    Mix_Volume(-1, sdl_vol);
}

int sdl2_audio_get_volume_percent(const sdl2_audio_t *ctx)
{
    if (ctx == NULL)
    {
        return 0;
    }
    return sdl_to_percent(ctx->volume);
}

int sdl2_audio_volume_up(sdl2_audio_t *ctx)
{
    if (ctx == NULL)
    {
        return 0;
    }

    int pct = sdl_to_percent(ctx->volume);
    if (pct < SDL2A_VOLUME_PERCENT_MAX)
    {
        pct += SDL2A_VOLUME_STEP;
        sdl2_audio_set_volume_percent(ctx, pct);
    }
    return sdl_to_percent(ctx->volume);
}

int sdl2_audio_volume_down(sdl2_audio_t *ctx)
{
    if (ctx == NULL)
    {
        return 0;
    }

    int pct = sdl_to_percent(ctx->volume);
    if (pct > SDL2A_VOLUME_PERCENT_MIN)
    {
        pct -= SDL2A_VOLUME_STEP;
        sdl2_audio_set_volume_percent(ctx, pct);
    }
    return sdl_to_percent(ctx->volume);
}

// cppcheck-suppress constParameterPointer
void sdl2_audio_halt(sdl2_audio_t *ctx)
{
    if (ctx == NULL)
    {
        return;
    }

    Mix_HaltChannel(-1);
}

// cppcheck-suppress constParameterPointer
void sdl2_audio_wait_all(sdl2_audio_t *ctx, int max_ms)
{
    if (ctx == NULL || !ctx->audio_opened || max_ms <= 0)
    {
        return;
    }

    /* Bound by wall-clock elapsed time, not the sum of intended SDL_Delay
     * durations: SDL_Delay may oversleep, so summing requested steps can
     * let real elapsed time exceed max_ms. */
    const int poll_ms = 10;
    Uint32 start = SDL_GetTicks();
    while (Mix_Playing(-1) > 0)
    {
        int elapsed = (int)(SDL_GetTicks() - start);
        if (elapsed >= max_ms)
        {
            break;
        }
        int remaining = max_ms - elapsed;
        SDL_Delay((Uint32)(remaining < poll_ms ? remaining : poll_ms));
    }
}

int sdl2_audio_count(const sdl2_audio_t *ctx)
{
    if (ctx == NULL)
    {
        return 0;
    }
    return ctx->count;
}

void sdl2_audio_set_muted(sdl2_audio_t *ctx, bool muted)
{
    if (ctx == NULL)
    {
        return;
    }
    ctx->muted = muted;
    if (muted)
    {
        Mix_HaltChannel(-1);
    }
}

bool sdl2_audio_is_muted(const sdl2_audio_t *ctx)
{
    if (ctx == NULL)
    {
        return true;
    }
    return ctx->muted;
}

const char *sdl2_audio_status_string(sdl2_audio_status_t status)
{
    switch (status)
    {
        case SDL2A_OK:
            return "OK";
        case SDL2A_ERR_NULL_ARG:
            return "NULL argument";
        case SDL2A_ERR_INIT_FAILED:
            return "audio initialization failed";
        case SDL2A_ERR_NOT_FOUND:
            return "sound not found";
        case SDL2A_ERR_LOAD_FAILED:
            return "failed to load sound";
        case SDL2A_ERR_CACHE_FULL:
            return "sound cache full";
        case SDL2A_ERR_KEY_TOO_LONG:
            return "key exceeds maximum length";
        case SDL2A_ERR_SCAN_FAILED:
            return "directory scan failed";
        case SDL2A_ERR_PLAY_FAILED:
            return "playback failed (no free channel or Mix_PlayChannel error)";
    }
    return "unknown status";
}
