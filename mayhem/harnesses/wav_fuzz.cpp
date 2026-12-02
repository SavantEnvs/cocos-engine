// libFuzzer harness for the engine's WAV reader, native/cocos/audio/common/utils/tinysndfile.cpp
// (what AudioDecoderWav uses to decode .wav sound assets): RIFF/WAVE chunk parsing in
// sf_open_read, then sample conversion in sf_readf_short. The input is served through the
// reader's own snd_callbacks interface from memory, as AudioDecoderWav serves it from a
// file. No state is kept across inputs.
#include "audio/common/utils/include/tinysndfile.h"

#include <stdint.h>
#include <stdio.h>
#include <string.h>

namespace {
struct Cursor {
    const uint8_t *data;
    size_t size;
    size_t pos;
};

void *mopen(const char *path, void *user) {
    (void)path;
    return user;
}
size_t mread(void *ptr, size_t size, size_t nmemb, void *src) {
    Cursor *c = static_cast<Cursor *>(src);
    if (size == 0) return 0;
    size_t want = size * nmemb;
    size_t left = c->size - c->pos;
    size_t n = want < left ? want : left;
    n -= n % size;
    memcpy(ptr, c->data + c->pos, n);
    c->pos += n;
    return n / size;
}
int mseek(void *src, long offset, int whence) {  // NOLINT(google-runtime-int)
    Cursor *c = static_cast<Cursor *>(src);
    long base = whence == SEEK_SET ? 0 : whence == SEEK_CUR ? (long)c->pos : (long)c->size;
    long to = base + offset;
    if (to < 0 || to > (long)c->size) return -1;
    c->pos = (size_t)to;
    return 0;
}
int mclose(void *src) {
    (void)src;
    return 0;
}
long mtell(void *src) { return (long)static_cast<Cursor *>(src)->pos; }  // NOLINT
}  // namespace

extern "C" int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size) {
    Cursor cur{data, size, 0};
    sf::snd_callbacks cb{mopen, mread, mseek, mclose, mtell};
    sf::SF_INFO info;
    memset(&info, 0, sizeof info);
    sf::SNDFILE *f = sf::sf_open_read("input.wav", &info, &cb, &cur);
    if (f == nullptr) return 0;
    int16_t buf[4096];
    int channels = info.channels > 0 ? info.channels : 1;
    sf::sf_count_t frames = (sf::sf_count_t)(sizeof(buf) / sizeof(buf[0]) / (size_t)channels);
    for (int i = 0; i < 64; i++) {
        if (frames <= 0 || sf::sf_readf_short(f, buf, frames) <= 0) break;
    }
    sf::sf_close(f);
    return 0;
}
