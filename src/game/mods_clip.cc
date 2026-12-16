#include "game/mods_clip.h"

#include <stdlib.h>
#include <string.h>

#include <SDL.h>

#include <brotli/decode.h>

#include "game/game_trace.h"
#include "game/mods_clip_data.h"

namespace fallout {

// --- THE FILMS ------------------------------------------------------------------------------------------------
//
// mods_clip_blob (mods_clip_data.h Brotli-packed, made by pack-clips.js out of the `clip` recordings of the self-played tests):
//   "RTCB", u32 count, then per film: char key[24], u16 width, u16 height, u16 pictures, u16 ms per picture,
//   u32 offset of its pictures in the blob. A picture = u32 runs, then per run: u16 pixels kept from the picture
//   before, u16 pixels new, the new pixels (8-bit, the game's own palette). The first picture of a film starts from
//   black, so it is whole. Little else changes from one picture to the next: the films stay small enough for the exe.

#define CLIP_KEY_LEN 24
#define CLIP_ENTRY_LEN (CLIP_KEY_LEN + 12)
#define CLIP_HOLD_MS 900 // the last picture stands this long before the film starts again

static const unsigned char* clip_entry = NULL; // the film on screen
static unsigned char* clip_pixels = NULL;
static int clip_pixels_size = 0;
static int clip_picture = -1; // the one in clip_pixels
static size_t clip_next = 0; // where the next picture starts in the blob
static Uint32 clip_shown_at = 0;

static unsigned int clip_u16(const unsigned char* p)
{
    return p[0] | (p[1] << 8);
}

static unsigned int clip_u32(const unsigned char* p)
{
    return p[0] | (p[1] << 8) | (p[2] << 16) | ((unsigned int)p[3] << 24);
}

// The blob comes Brotli-packed in the exe (mods_clip_br, about a sixth of its size): unpacked here the first time a
// film is wanted, then kept while the game runs.
static unsigned char* mods_clip_blob = NULL;
static size_t mods_clip_blob_size = 0;

static bool clip_unpack()
{
    static bool failed = false;
    if (mods_clip_blob != NULL) {
        return true;
    }
    if (failed) {
        return false;
    }
    unsigned char* out = (unsigned char*)malloc(mods_clip_raw_size);
    size_t size = mods_clip_raw_size;
    if (out == NULL
        || BrotliDecoderDecompress(mods_clip_br_size, mods_clip_br, &size, out) != BROTLI_DECODER_RESULT_SUCCESS
        || size != mods_clip_raw_size) {
        free(out);
        failed = true;
        trace_event(TRACE_FLOW, "mods-clip", "unpack failed packed=%d", (int)mods_clip_br_size);
        return false;
    }
    mods_clip_blob = out;
    mods_clip_blob_size = size;
    trace_event(TRACE_FLOW, "mods-clip", "unpacked %d -> %d bytes", (int)mods_clip_br_size, (int)size);
    return true;
}

static const unsigned char* clip_find(const char* key)
{
    if (key == NULL || !clip_unpack() || mods_clip_blob_size < 8 || memcmp(mods_clip_blob, "RTCB", 4) != 0) {
        return NULL;
    }
    unsigned int count = clip_u32(mods_clip_blob + 4);
    for (unsigned int i = 0; i < count; i++) {
        const unsigned char* entry = mods_clip_blob + 8 + i * CLIP_ENTRY_LEN;
        if (entry + CLIP_ENTRY_LEN > mods_clip_blob + mods_clip_blob_size) {
            return NULL;
        }
        if (strncmp((const char*)entry, key, CLIP_KEY_LEN) == 0) {
            return entry;
        }
    }
    return NULL;
}

bool mods_clip_has(const char* key)
{
    return clip_find(key) != NULL;
}

bool mods_clip_size(const char* key, int* width, int* height)
{
    const unsigned char* entry = clip_find(key);
    if (entry == NULL) {
        return false;
    }
    *width = (int)clip_u16(entry + CLIP_KEY_LEN);
    *height = (int)clip_u16(entry + CLIP_KEY_LEN + 2);
    return true;
}

// The next picture over the one in clip_pixels. False = the blob is cut short.
static bool clip_step()
{
    int size = clip_pixels_size;
    if (clip_next + 4 > mods_clip_blob_size) {
        return false;
    }
    unsigned int runs = clip_u32(mods_clip_blob + clip_next);
    size_t at = clip_next + 4;
    int pixel = 0;
    for (unsigned int i = 0; i < runs; i++) {
        if (at + 4 > mods_clip_blob_size) {
            return false;
        }
        int keep = (int)clip_u16(mods_clip_blob + at);
        int fresh = (int)clip_u16(mods_clip_blob + at + 2);
        at += 4;
        pixel += keep;
        if (pixel + fresh > size || at + fresh > mods_clip_blob_size) {
            return false;
        }
        memcpy(clip_pixels + pixel, mods_clip_blob + at, fresh);
        pixel += fresh;
        at += fresh;
    }
    clip_next = at;
    clip_picture++;
    return true;
}

static void clip_rewind()
{
    memset(clip_pixels, 0, clip_pixels_size);
    clip_next = clip_u32(clip_entry + CLIP_KEY_LEN + 8);
    clip_picture = -1;
    if (!clip_step()) {
        clip_entry = NULL;
    }
    clip_shown_at = SDL_GetTicks();
}

static void clip_start(const unsigned char* entry)
{
    clip_entry = entry;
    int size = (int)(clip_u16(entry + CLIP_KEY_LEN) * clip_u16(entry + CLIP_KEY_LEN + 2));
    if (size > clip_pixels_size) {
        unsigned char* pixels = (unsigned char*)realloc(clip_pixels, size);
        if (pixels == NULL) {
            clip_entry = NULL;
            return;
        }
        clip_pixels = pixels;
    }
    clip_pixels_size = size;
    clip_rewind();
    trace_event(TRACE_FLOW, "mods-clip", "key=%.24s pictures=%u", (const char*)entry,
        clip_u16(entry + CLIP_KEY_LEN + 4));
}

void mods_clip_draw(const char* key, unsigned char* buf, int pitch, int x, int y, int frameColor)
{
    const unsigned char* entry = clip_find(key);
    if (entry == NULL) {
        clip_entry = NULL;
        return;
    }
    if (entry != clip_entry) {
        clip_start(entry);
        if (clip_entry == NULL) {
            return;
        }
    }

    int width = (int)clip_u16(entry + CLIP_KEY_LEN);
    int height = (int)clip_u16(entry + CLIP_KEY_LEN + 2);
    // A frame, a black line, the picture.
    for (int row = 0; row < height + 4; row++) {
        unsigned char* line = buf + (y + row) * pitch + x;
        if (row == 0 || row == height + 3) {
            memset(line, frameColor, width + 4);
            continue;
        }
        line[0] = (unsigned char)frameColor;
        line[width + 3] = (unsigned char)frameColor;
        line[1] = 0;
        line[width + 2] = 0;
        if (row == 1 || row == height + 2) {
            memset(line + 1, 0, width + 2);
        } else {
            memcpy(line + 2, clip_pixels + (row - 2) * width, width);
        }
    }
}

void mods_clip_stop()
{
    clip_entry = NULL;
}

bool mods_clip_tick()
{
    if (clip_entry == NULL) {
        return false;
    }
    unsigned int pictures = clip_u16(clip_entry + CLIP_KEY_LEN + 4);
    unsigned int every = clip_u16(clip_entry + CLIP_KEY_LEN + 6);
    Uint32 now = SDL_GetTicks();
    bool last = clip_picture + 1 >= (int)pictures;
    if (now - clip_shown_at < (last ? CLIP_HOLD_MS : every)) {
        return false;
    }
    if (last) {
        clip_rewind();
    } else if (clip_step()) {
        clip_shown_at = now;
    } else {
        clip_rewind();
    }
    return clip_entry != NULL;
}

} // namespace fallout
