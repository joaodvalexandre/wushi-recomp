#pragma once

// The HD pack's cache (Packs\replacements.cache): every picture of the pack made ready for the GPU once, when the pack is
// installed, so the game reads it instead of decoding a PNG and making its mipmaps while it runs. Each picture is
// decoded, given its full chain of mipmaps (each level the average of 2x2 of the one before) and compressed to BC7;
// the file's format is the runtime's (GSTextureCache, gs_texture_cache.h), which reads it.

#include <atomic>
#include <cstdint>
#include <filesystem>
#include <string>
#include <vector>

namespace hdcache
{
    enum class State
    {
        NoPack,  // no pictures in the folder
        Missing, // no cache
        Stale,   // made from another state of the pack (the game decodes the PNGs)
        Ready,
    };

    // Whether the pack folder's cache is there and made from the pack as it is.
    State check(const std::filesystem::path &packFolder);

    struct Progress
    {
        std::atomic<uint64_t> done{0}, total{0}, failed{0};
        std::atomic<uint64_t> bytes{0}; // the cache's size so far
        std::atomic<bool> cancel{false};
    };

    // Makes the cache of a pack folder (into a temporary file, renamed when complete). `threads` 0: all but one of the
    // processor's. Pictures that fail to decode are left out (the game decodes them itself). False on cancel or error.
    bool build(const std::filesystem::path &packFolder, Progress &progress, std::string &error, unsigned threads = 0);

    // The mip chain of an RGBA8 picture, level 0 first, each level the average of 2x2 texels of the one before (edges
    // clamped), down to 1x1.
    std::vector<std::vector<uint8_t>> mipChain(const uint8_t *rgba, uint32_t width, uint32_t height);

    // An RGBA8 picture as BC7 blocks (row by row of 4x4 blocks, the edges padded with the last row and column).
    void compressBc7(const uint8_t *rgba, uint32_t width, uint32_t height, uint8_t *out);
}
