/*
 * Cone Zone - WAV reader for impulse responses.
 *
 * Reads RIFF/WAVE files: PCM 8/16/24/32-bit, IEEE float 32/64-bit and
 * WAVE_FORMAT_EXTENSIBLE, mono or stereo (files with more channels use the
 * first two). Everything is de-interleaved into up to two float vectors.
 *
 * Copyright (C) 2026 Dataforte
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#pragma once

#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

namespace cz {

struct AudioFile {
    int sampleRate = 0;
    int channels = 0;
    long frames = 0;
    std::vector<float> data[2];
};

namespace wav {

inline uint32_t le32(const uint8_t* p) noexcept
{
    return uint32_t(p[0]) | (uint32_t(p[1]) << 8) | (uint32_t(p[2]) << 16) | (uint32_t(p[3]) << 24);
}
inline uint16_t le16(const uint8_t* p) noexcept
{
    return uint16_t(p[0] | (p[1] << 8));
}

// Decode one sample of `bytes` width into float.
inline float decode(const uint8_t* p, const int bytes, const bool isFloat, const bool isExtensibleFloat) noexcept
{
    if (isFloat || isExtensibleFloat) {
        if (bytes == 4) {
            float v;
            std::memcpy(&v, p, 4);
            return v;
        }
        if (bytes == 8) {
            double v;
            std::memcpy(&v, p, 8);
            return float(v);
        }
        return 0.0f;
    }
    switch (bytes) {
    case 1:
        return (float(p[0]) - 128.0f) * (1.0f / 128.0f);
    case 2: {
        const int16_t v = int16_t(le16(p));
        return float(v) * (1.0f / 32768.0f);
    }
    case 3: {
        int32_t v = int32_t(uint32_t(p[0]) << 8 | uint32_t(p[1]) << 16 | uint32_t(p[2]) << 24);
        v >>= 8;   // sign-extended 24-bit
        return float(v) * (1.0f / 8388608.0f);
    }
    case 4: {
        const int32_t v = int32_t(le32(p));
        return float(double(v) * (1.0 / 2147483648.0));
    }
    default:
        return 0.0f;
    }
}

inline bool load(const char* const path, AudioFile& out, std::string& err)
{
    out = AudioFile();

    std::FILE* fh = std::fopen(path, "rb");
    if (fh == nullptr) {
        err = "cannot open file";
        return false;
    }
    std::fseek(fh, 0, SEEK_END);
    const long size = std::ftell(fh);
    std::fseek(fh, 0, SEEK_SET);
    if (size < 12 || size > (64L << 20)) {
        std::fclose(fh);
        err = "not a WAV file (or larger than 64 MB)";
        return false;
    }
    std::vector<uint8_t> buf(static_cast<size_t>(size));
    const size_t got = std::fread(buf.data(), 1, buf.size(), fh);
    std::fclose(fh);
    if (got != buf.size()) {
        err = "short read";
        return false;
    }

    if (std::memcmp(buf.data(), "RIFF", 4) != 0 || std::memcmp(buf.data() + 8, "WAVE", 4) != 0) {
        err = "not a RIFF/WAVE file";
        return false;
    }

    int format = 0, channels = 0, bits = 0, bytes = 0;
    long sampleRate = 0;
    const uint8_t* data = nullptr;
    long dataSize = 0;

    size_t pos = 12;
    while (pos + 8 <= buf.size()) {
        const uint8_t* const hdr = buf.data() + pos;
        const long chunkSize = long(le32(hdr + 4));
        const size_t body = pos + 8;
        if (chunkSize < 0 || body + size_t(chunkSize) > buf.size()) {
            if (std::memcmp(hdr, "data", 4) == 0) {
                // truncated data chunk: take what is there
                data = buf.data() + body;
                dataSize = long(buf.size() - body);
            }
            break;
        }
        if (std::memcmp(hdr, "fmt ", 4) == 0 && chunkSize >= 16) {
            format = int(le16(buf.data() + body));
            channels = int(le16(buf.data() + body + 2));
            sampleRate = long(le32(buf.data() + body + 4));
            bits = int(le16(buf.data() + body + 14));
            if (format == 0xfffe && chunkSize >= 40) {
                // WAVE_FORMAT_EXTENSIBLE: the sub-format GUID starts with the
                // plain format tag
                format = int(le16(buf.data() + body + 24));
            }
        } else if (std::memcmp(hdr, "data", 4) == 0) {
            data = buf.data() + body;
            dataSize = chunkSize;
        }
        pos = body + size_t(chunkSize) + (size_t(chunkSize) & 1u);
    }

    if (data == nullptr || dataSize <= 0) {
        err = "no audio data";
        return false;
    }
    if (channels < 1 || channels > 32) {
        err = "unsupported channel count";
        return false;
    }
    if (sampleRate < 8000 || sampleRate > 384000) {
        err = "unsupported sample rate";
        return false;
    }
    if (bits < 8 || bits > 64 || (bits & 7) != 0) {
        err = "unsupported bit depth";
        return false;
    }
    if (format != 1 && format != 3) {
        err = "unsupported WAV encoding (only PCM and IEEE float)";
        return false;
    }
    if (format == 3 && bits != 32 && bits != 64) {
        err = "unsupported float bit depth";
        return false;
    }

    bytes = bits / 8;
    const int frameBytes = bytes * channels;
    const long frames = dataSize / frameBytes;
    if (frames <= 0) {
        err = "empty audio data";
        return false;
    }

    const int used = channels > 2 ? 2 : channels;
    out.sampleRate = int(sampleRate);
    out.channels = used;
    out.frames = frames;
    for (int c = 0; c < used; ++c)
        out.data[c].resize(static_cast<size_t>(frames));

    for (long i = 0; i < frames; ++i) {
        const uint8_t* const frame = data + size_t(i) * size_t(frameBytes);
        for (int c = 0; c < used; ++c)
            out.data[c][static_cast<size_t>(i)] = decode(frame + c * bytes, bytes, format == 3, false);
    }
    return true;
}

} // namespace wav
} // namespace cz
