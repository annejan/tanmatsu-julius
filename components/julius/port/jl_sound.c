// SPDX-FileCopyrightText: 2026 Anne Jan Brouwer
// SPDX-License-Identifier: AGPL-3.0-only
//
// Julius' sound/device.h for the Tanmatsu, in place of platform/
// sound_device.c and SDL_mixer.
//
// Caesar III's sounds are WAV files of 8-bit PCM at 22050 Hz, 428 of the 437
// mono. SDL_mixer turns each into 16-bit stereo when it loads it, four times
// the size. Here they stay as they are in the file, and the mixer widens
// them:
//  - effects and city sounds (channels 1 and up): loaded whole at the first
//    play and kept, up to CACHE_BUDGET bytes;
//  - speech (channel 0, up to 5 MB) and music (up to 19 MB): read from the
//    card by a task of their own, through a ring;
//  - a video's sound: written by the game task into a ring.
// The mixer runs at 22050 Hz in tpk_audio's task, which plays 44100 Hz: each
// frame goes out twice, the first time as the mean with the one before.
//
// Locks: stream_lock guards the two files and is held during a read from
// the card; mix_lock guards everything the audio task reads and is held for
// copies only. Order: stream_lock, then mix_lock.

#include <stdatomic.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "core/log.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "game/settings.h"
#include "jl_sound.h"
#include "platform/file_manager.h"
#include "sound/device.h"
#include "tpk_audio.h"

static const char TAG[] = "jl-sound";

_Static_assert(TPK_AUDIO_SAMPLE_RATE == 44100, "the mixer doubles 22050 Hz");

#define MIX_RATE     22050
#define MAX_CHANNELS 150
#define MIX_FRAMES   256                 // per pass, at MIX_RATE
#define CACHE_BUDGET (1536 * 1024)       // loaded effects, bytes
#define RING_SIZE    (64 * 1024)         // a stream's bytes ahead of the mixer
#define READ_SIZE    (8 * 1024)          // one read from the card

// How the samples of a source are laid out.
typedef struct {
    uint8_t  bytes;        // per sample: 1 (unsigned) or 2 (signed, little endian)
    uint8_t  channels;     // 1 or 2
    uint32_t step;         // source frames per mixer frame, 16.16
} format_t;

// A sound that is in memory whole.
typedef struct {
    const char* filename;  // the engine's name, or NULL
    uint8_t*    data;      // the sample bytes
    uint32_t    frames;
    format_t    format;
    uint32_t    position;  // frame
    uint32_t    fraction;  // 16.16
    int         volume_left, volume_right;  // 0 to 256
    bool        playing;
    uint32_t    used;      // a counter: the oldest goes first when the budget is full
} chunk_t;

// A sound that arrives in pieces.
typedef struct {
    uint8_t* data;
    uint32_t size;         // a power of two
    uint32_t read, write;  // free-running
    format_t format;
    uint32_t fraction;
    int16_t  left, right;  // the frame that is playing
    int      volume;       // 0 to 256
    bool     active;       // the mixer plays it
    bool     ended;        // nothing more will be written
} ring_t;

// A file that feeds a ring.
typedef struct {
    FILE*    file;
    long     data_start;
    uint32_t data_bytes;
    uint32_t left;         // bytes of this pass
    bool     loop;
    int      failures;     // reads that gave nothing, one after the other
} stream_t;

static bool              opened;
static SemaphoreHandle_t mix_lock, stream_lock;
static chunk_t           chunks[MAX_CHANNELS];
static int               num_chunks;
static uint32_t          cache_bytes, use_counter;
static ring_t            speech_ring, music_ring, video_ring;
static stream_t          speech_stream, music_stream;
static TaskHandle_t      loader_handle;
static atomic_bool       loader_stop;

unsigned long long jl_sound_mix_us;

// ---------------------------------------------------------------- WAV files

static uint32_t le32(const uint8_t* p) {
    return p[0] | p[1] << 8 | p[2] << 16 | (uint32_t)p[3] << 24;
}

// Leaves the file at its first sample. False for a file that is not PCM.
static bool wav_open(FILE* f, format_t* format, uint32_t* data_bytes) {
    uint8_t head[12];
    if (fread(head, 1, 12, f) != 12 || memcmp(head, "RIFF", 4) != 0 || memcmp(head + 8, "WAVE", 4) != 0) {
        return false;
    }
    bool have_format = false;
    for (;;) {
        uint8_t chunk[8];
        if (fread(chunk, 1, 8, f) != 8) {
            return false;
        }
        const uint32_t size = le32(chunk + 4);
        if (memcmp(chunk, "fmt ", 4) == 0) {
            uint8_t fmt[16];
            if (size < 16 || fread(fmt, 1, 16, f) != 16) {
                return false;
            }
            const int      tag      = fmt[0] | fmt[1] << 8;
            const int      channels = fmt[2] | fmt[3] << 8;
            const uint32_t rate     = le32(fmt + 4);
            const int      bits     = fmt[14] | fmt[15] << 8;
            if (tag != 1 || (channels != 1 && channels != 2) || (bits != 8 && bits != 16) || rate == 0) {
                return false;
            }
            format->bytes    = bits / 8;
            format->channels = channels;
            format->step     = (uint32_t)(((uint64_t)rate << 16) / MIX_RATE);
            have_format      = true;
            fseek(f, (long)(size - 16 + (size & 1)), SEEK_CUR);
        } else if (memcmp(chunk, "data", 4) == 0) {
            *data_bytes = size;
            return have_format;
        } else {
            fseek(f, (long)(size + (size & 1)), SEEK_CUR);
        }
    }
}

static inline int frame_bytes(const format_t* format) {
    return format->bytes * format->channels;
}

// One frame at p as 16-bit left and right.
static inline void decode(const uint8_t* p, const format_t* format, int* left, int* right) {
    if (format->bytes == 1) {
        *left  = (p[0] - 128) << 8;
        *right = format->channels == 2 ? (p[1] - 128) << 8 : *left;
    } else {
        *left  = (int16_t)(p[0] | p[1] << 8);
        *right = format->channels == 2 ? (int16_t)(p[2] | p[3] << 8) : *left;
    }
}

static int percent_to_volume(int percent) {
    return percent <= 0 ? 0 : percent >= 100 ? 256 : percent * 256 / 100;
}

// ---------------------------------------------------------------- the mixer

static void mix_chunk(chunk_t* c, int32_t* out, int frames) {
    for (int i = 0; i < frames; i++) {
        if (c->position >= c->frames) {
            c->playing = false;
            return;
        }
        int left, right;
        decode(c->data + (size_t)c->position * frame_bytes(&c->format), &c->format, &left, &right);
        out[2 * i]     += left * c->volume_left >> 8;
        out[2 * i + 1] += right * c->volume_right >> 8;
        c->fraction    += c->format.step;
        c->position    += c->fraction >> 16;
        c->fraction    &= 0xffff;
    }
}

static void mix_ring(ring_t* r, int32_t* out, int frames) {
    const int      size = frame_bytes(&r->format);
    const uint32_t mask = r->size - 1;
    for (int i = 0; i < frames; i++) {
        r->fraction += r->format.step;
        while (r->fraction >= 0x10000) {
            if (r->write - r->read < (uint32_t)size) {
                if (r->ended) {
                    r->active = false;
                    return;
                }
                // The card is late: hold the last frame.
                r->fraction = 0x10000;
                break;
            }
            uint8_t frame[4];
            for (int b = 0; b < size; b++) {
                frame[b] = r->data[(r->read + b) & mask];
            }
            r->read += size;
            int left, right;
            decode(frame, &r->format, &left, &right);
            r->left      = (int16_t)left;
            r->right     = (int16_t)right;
            r->fraction -= 0x10000;
        }
        out[2 * i]     += r->left * r->volume >> 8;
        out[2 * i + 1] += r->right * r->volume >> 8;
    }
}

static inline int16_t clip(int32_t v) {
    return v > 32767 ? 32767 : v < -32768 ? -32768 : (int16_t)v;
}

// tpk_audio's task: frames at 44100 Hz, stereo.
static void fill(int16_t* samples, int frames) {
    static int32_t mix[MIX_FRAMES * 2];
    static int16_t last_left, last_right;
    const int64_t  start = esp_timer_get_time();
    while (frames > 0) {
        const int n = frames / 2 > MIX_FRAMES ? MIX_FRAMES : frames / 2;
        if (n == 0) {
            samples[0] = last_left;
            samples[1] = last_right;
            break;
        }
        memset(mix, 0, sizeof(int32_t) * 2 * n);
        if (xSemaphoreTake(mix_lock, pdMS_TO_TICKS(20)) == pdTRUE) {
            for (int c = 0; c < num_chunks; c++) {
                if (chunks[c].playing) {
                    mix_chunk(&chunks[c], mix, n);
                }
            }
            if (speech_ring.active) {
                mix_ring(&speech_ring, mix, n);
            }
            if (video_ring.active) {
                mix_ring(&video_ring, mix, n);
            } else if (music_ring.active) {
                mix_ring(&music_ring, mix, n);
            }
            xSemaphoreGive(mix_lock);
        }
        for (int i = 0; i < n; i++) {
            const int16_t left  = clip(mix[2 * i]);
            const int16_t right = clip(mix[2 * i + 1]);
            samples[0]          = (int16_t)((left + last_left) / 2);
            samples[1]          = (int16_t)((right + last_right) / 2);
            samples[2]          = left;
            samples[3]          = right;
            samples            += 4;
            last_left           = left;
            last_right          = right;
        }
        frames -= 2 * n;
    }
    jl_sound_mix_us += (unsigned long long)(esp_timer_get_time() - start);
}

// ---------------------------------------------------------------- streams

static bool ring_alloc(ring_t* r, uint32_t size) {
    if (r->data == NULL || r->size != size) {
        heap_caps_free(r->data);
        r->data = heap_caps_malloc(size, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
        r->size = size;
    }
    return r->data != NULL;
}

// With mix_lock held.
static void ring_reset(ring_t* r) {
    r->read = r->write = 0;
    r->fraction        = 0;
    r->left = r->right = 0;
    r->active          = false;
    r->ended           = false;
}

// With stream_lock held.
static void stream_close(stream_t* s, ring_t* r) {
    if (s->file != NULL) {
        platform_file_manager_close_file(s->file);
        s->file = NULL;
    }
    xSemaphoreTake(mix_lock, portMAX_DELAY);
    ring_reset(r);
    xSemaphoreGive(mix_lock);
}

static bool stream_open(stream_t* s, ring_t* r, const char* filename, int volume_percent, bool loop) {
    FILE* f = platform_file_manager_open_file(filename, "rb");
    if (f == NULL) {
        return false;
    }
    format_t format;
    uint32_t bytes;
    if (!wav_open(f, &format, &bytes) || bytes == 0 || !ring_alloc(r, RING_SIZE)) {
        platform_file_manager_close_file(f);
        return false;
    }
    xSemaphoreTake(stream_lock, portMAX_DELAY);
    stream_close(s, r);
    s->file       = f;
    s->data_start = ftell(f);
    s->data_bytes = bytes - bytes % frame_bytes(&format);
    s->left       = s->data_bytes;
    s->loop       = loop;
    s->failures   = 0;
    xSemaphoreTake(mix_lock, portMAX_DELAY);
    r->format = format;
    r->volume = percent_to_volume(volume_percent);
    r->active = true;
    xSemaphoreGive(mix_lock);
    xSemaphoreGive(stream_lock);
    if (loader_handle != NULL) {
        xTaskNotifyGive(loader_handle);
    }
    return true;
}

// Reads one piece of a stream's file into its ring, when the ring has room
// for it. With stream_lock held. True when it read a piece.
static bool stream_feed(stream_t* s, ring_t* r, uint8_t* buffer) {
    if (s->file == NULL || r->ended || r->size - (r->write - r->read) < READ_SIZE) {
        return false;
    }
    if (s->left == 0) {
        if (!s->loop) {
            r->ended = true;
            return false;
        }
        fseek(s->file, s->data_start, SEEK_SET);
        s->left = s->data_bytes;
    }
    const uint32_t want = s->left < READ_SIZE ? s->left : READ_SIZE;
    const uint32_t got  = (uint32_t)fread(buffer, 1, want, s->file);
    if (got == 0) {
        // The card can be busy for seconds with the game's own 12 MB read.
        // Music tries again at the same place; ten times, then it ends.
        if (s->loop && ++s->failures < 10) {
            clearerr(s->file);
            fseek(s->file, s->data_start + (long)(s->data_bytes - s->left), SEEK_SET);
        } else {
            r->ended = true;
        }
        return false;
    }
    s->failures = 0;
    s->left    -= got;
    xSemaphoreTake(mix_lock, portMAX_DELAY);
    const uint32_t mask = r->size - 1;
    const uint32_t at   = r->write & mask;
    const uint32_t head = r->size - at < got ? r->size - at : got;
    memcpy(r->data + at, buffer, head);
    memcpy(r->data, buffer + head, got - head);
    r->write += got;
    xSemaphoreGive(mix_lock);
    return true;
}

static void loader_task(void* arg) {
    (void)arg;
    // Not on this task's stack, and in internal RAM: the SD driver's DMA
    // takes it as it is.
    uint8_t* buffer = heap_caps_aligned_alloc(64, READ_SIZE, MALLOC_CAP_INTERNAL | MALLOC_CAP_DMA);
    if (buffer == NULL) {
        ESP_LOGE(TAG, "No memory for the stream buffer: no speech, no music");
    }
    while (buffer != NULL && !atomic_load(&loader_stop)) {
        // One piece for each lock: the game task waits for this lock when
        // it starts or stops speech or music.
        bool more = true;
        while (more && !atomic_load(&loader_stop)) {
            xSemaphoreTake(stream_lock, portMAX_DELAY);
            more  = stream_feed(&speech_stream, &speech_ring, buffer);
            more |= stream_feed(&music_stream, &music_ring, buffer);
            xSemaphoreGive(stream_lock);
        }
        // 64 KB of ring is 1.5 s of the densest file: look four times in that.
        ulTaskNotifyTake(pdTRUE, pdMS_TO_TICKS(200));
    }
    heap_caps_free(buffer);
    loader_handle = NULL;
    vTaskDelete(NULL);
}

// ---------------------------------------------------------------- chunks

// With mix_lock held.
static void chunk_free(chunk_t* c) {
    c->playing = false;
    if (c->data != NULL) {
        cache_bytes -= c->frames * frame_bytes(&c->format);
        heap_caps_free(c->data);
        c->data = NULL;
    }
}

// Makes room in the budget: the sounds used longest ago go, never one that
// plays.
static void cache_make_room(uint32_t bytes) {
    while (cache_bytes + bytes > CACHE_BUDGET) {
        chunk_t* oldest = NULL;
        for (int i = 0; i < num_chunks; i++) {
            chunk_t* c = &chunks[i];
            if (c->data != NULL && !c->playing && (oldest == NULL || c->used < oldest->used)) {
                oldest = c;
            }
        }
        if (oldest == NULL) {
            return;
        }
        xSemaphoreTake(mix_lock, portMAX_DELAY);
        chunk_free(oldest);
        xSemaphoreGive(mix_lock);
    }
}

static bool chunk_load(chunk_t* c) {
    if (c->data != NULL) {
        return true;
    }
    if (c->filename == NULL || c->filename[0] == '\0') {
        return false;
    }
    FILE* f = platform_file_manager_open_file(c->filename, "rb");
    if (f == NULL) {
        return false;
    }
    format_t format;
    uint32_t bytes;
    uint8_t* data = NULL;
    if (wav_open(f, &format, &bytes) && bytes > 0 && bytes <= CACHE_BUDGET) {
        cache_make_room(bytes);
        data = heap_caps_malloc(bytes, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
        if (data != NULL) {
            bytes = (uint32_t)fread(data, 1, bytes, f);
        }
    }
    platform_file_manager_close_file(f);
    if (data == NULL) {
        ESP_LOGW(TAG, "Could not load %s", c->filename);
        return false;
    }
    xSemaphoreTake(mix_lock, portMAX_DELAY);
    c->data      = data;
    c->format    = format;
    c->frames    = bytes / frame_bytes(&format);
    cache_bytes += c->frames * frame_bytes(&format);
    xSemaphoreGive(mix_lock);
    return true;
}

static void chunk_play(int channel, int volume_percent, int left_percent, int right_percent) {
    if (!opened || channel < 1 || channel >= num_chunks) {
        return;
    }
    chunk_t* c = &chunks[channel];
    if (!chunk_load(c)) {
        return;
    }
    const int volume = percent_to_volume(volume_percent);
    xSemaphoreTake(mix_lock, portMAX_DELAY);
    c->volume_left  = volume * left_percent / 100;
    c->volume_right = volume * right_percent / 100;
    c->position     = 0;
    c->fraction     = 0;
    c->used         = ++use_counter;
    c->playing      = c->frames > 0;
    xSemaphoreGive(mix_lock);
}

// ---------------------------------------------------------------- the device

void sound_device_open(void) {
    if (opened) {
        return;
    }
    mix_lock    = xSemaphoreCreateMutex();
    stream_lock = xSemaphoreCreateMutex();
    if (mix_lock == NULL || stream_lock == NULL) {
        return;
    }
    atomic_store(&loader_stop, false);
    // Core 1, below the audio task (10) and above the heartbeat: it waits
    // on the card most of its time.
    xTaskCreatePinnedToCore(loader_task, "jl-stream", 6144, NULL, 4, &loader_handle, 1);
    tpk_audio_set_volume(jl_sound_volume());
    if (tpk_audio_start(fill) != ESP_OK) {
        ESP_LOGW(TAG, "No sound");
        return;
    }
    opened = true;
}

void sound_device_close(void) {
    if (!opened) {
        return;
    }
    opened = false;
    tpk_audio_stop();
    atomic_store(&loader_stop, true);
    if (loader_handle != NULL) {
        xTaskNotifyGive(loader_handle);
    }
    xSemaphoreTake(stream_lock, portMAX_DELAY);
    stream_close(&speech_stream, &speech_ring);
    stream_close(&music_stream, &music_ring);
    xSemaphoreGive(stream_lock);
    xSemaphoreTake(mix_lock, portMAX_DELAY);
    for (int i = 0; i < num_chunks; i++) {
        chunk_free(&chunks[i]);
    }
    xSemaphoreGive(mix_lock);
}

void jl_sound_shutdown(void) {
    if (opened) {
        // Only the output: the game task may be inside the mixer's data.
        tpk_audio_stop();
    }
}

void sound_device_init_channels(int num_channels, char filenames[][CHANNEL_FILENAME_MAX]) {
    if (!opened) {
        return;
    }
    if (num_channels > MAX_CHANNELS) {
        num_channels = MAX_CHANNELS;
    }
    xSemaphoreTake(mix_lock, portMAX_DELAY);
    for (int i = 0; i < num_chunks; i++) {
        chunk_free(&chunks[i]);
    }
    for (int i = 0; i < num_channels; i++) {
        chunks[i].filename = filenames[i][0] ? filenames[i] : NULL;
    }
    num_chunks = num_channels;
    xSemaphoreGive(mix_lock);
}

int sound_device_is_channel_playing(int channel) {
    if (!opened) {
        return 0;
    }
    if (channel == 0) {
        return speech_ring.active;
    }
    return channel > 0 && channel < num_chunks && chunks[channel].playing;
}

void sound_device_set_music_volume(int volume_pct) {
    if (opened) {
        music_ring.volume = percent_to_volume(volume_pct);
    }
}

void sound_device_set_channel_volume(int channel, int volume_pct) {
    if (!opened) {
        return;
    }
    const int volume = percent_to_volume(volume_pct);
    if (channel == 0) {
        speech_ring.volume = volume;
    } else if (channel > 0 && channel < num_chunks) {
        chunks[channel].volume_left = chunks[channel].volume_right = volume;
    }
}

int sound_device_play_music(const char* filename, int volume_pct) {
    if (!opened) {
        return 0;
    }
    sound_device_stop_music();
    if (filename == NULL) {
        return 0;
    }
    // Only WAV: the engine then tries wavs/ after mp3/ (sound/music.c).
    return stream_open(&music_stream, &music_ring, filename, volume_pct, true);
}

void sound_device_play_file_on_channel(const char* filename, int channel, int volume_pct) {
    if (!opened || channel != 0) {
        return;
    }
    if (!stream_open(&speech_stream, &speech_ring, filename, volume_pct, false)) {
        ESP_LOGW(TAG, "Could not play %s", filename);
    }
}

void sound_device_play_channel(int channel, int volume_pct) {
    chunk_play(channel, volume_pct, 100, 100);
}

void sound_device_play_channel_panned(int channel, int volume_pct, int left_pct, int right_pct) {
    chunk_play(channel, volume_pct, left_pct, right_pct);
}

void sound_device_stop_music(void) {
    if (!opened) {
        return;
    }
    xSemaphoreTake(stream_lock, portMAX_DELAY);
    stream_close(&music_stream, &music_ring);
    xSemaphoreGive(stream_lock);
}

void sound_device_stop_channel(int channel) {
    if (!opened) {
        return;
    }
    if (channel == 0) {
        xSemaphoreTake(stream_lock, portMAX_DELAY);
        stream_close(&speech_stream, &speech_ring);
        xSemaphoreGive(stream_lock);
    } else if (channel > 0 && channel < num_chunks) {
        // Upstream frees the sound here. It stays in the cache.
        xSemaphoreTake(mix_lock, portMAX_DELAY);
        chunks[channel].playing = false;
        xSemaphoreGive(mix_lock);
    }
}

// A video's sound takes the place of the music.
void sound_device_use_custom_music_player(int bitdepth, int num_channels, int rate, const unsigned char* data,
                                          int len) {
    if (!opened || (bitdepth != 8 && bitdepth != 16) || (num_channels != 1 && num_channels != 2) || rate <= 0) {
        return;
    }
    // Two seconds, as upstream keeps, rounded up to a power of two.
    uint32_t size = 4096;
    while (size < (uint32_t)(2 * rate * num_channels * (bitdepth / 8))) {
        size *= 2;
    }
    xSemaphoreTake(mix_lock, portMAX_DELAY);
    if (ring_alloc(&video_ring, size)) {
        ring_reset(&video_ring);
        video_ring.format.bytes    = bitdepth / 8;
        video_ring.format.channels = num_channels;
        video_ring.format.step     = (uint32_t)(((uint64_t)rate << 16) / MIX_RATE);
        video_ring.volume          = percent_to_volume(setting_sound(SOUND_EFFECTS)->volume);
        video_ring.active          = true;
    }
    xSemaphoreGive(mix_lock);
    sound_device_write_custom_music_data(data, len);
}

void sound_device_write_custom_music_data(const unsigned char* data, int len) {
    if (!opened || data == NULL || len <= 0) {
        return;
    }
    xSemaphoreTake(mix_lock, portMAX_DELAY);
    ring_t* r = &video_ring;
    if (r->active && r->data != NULL) {
        uint32_t room = r->size - (r->write - r->read);
        room         -= room % frame_bytes(&r->format);
        uint32_t n    = (uint32_t)len < room ? (uint32_t)len : room;  // a full ring drops the rest
        n            -= n % frame_bytes(&r->format);
        const uint32_t mask = r->size - 1;
        const uint32_t at   = r->write & mask;
        const uint32_t head = r->size - at < n ? r->size - at : n;
        memcpy(r->data + at, data, head);
        memcpy(r->data, data + head, n - head);
        r->write += n;
    }
    xSemaphoreGive(mix_lock);
}

void sound_device_use_default_music_player(void) {
    if (!opened) {
        return;
    }
    xSemaphoreTake(mix_lock, portMAX_DELAY);
    ring_reset(&video_ring);
    xSemaphoreGive(mix_lock);
}
