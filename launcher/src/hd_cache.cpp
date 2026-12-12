#include "hd_cache.h"

#include "gs_texture_cache.h"

#include "bc7enc.h"

#define STB_IMAGE_STATIC
#define STB_IMAGE_IMPLEMENTATION
#define STBI_ONLY_PNG
#define STBI_NO_STDIO
#include "stb_image.h"

#include <algorithm>
#include <cstdio>
#include <mutex>
#include <thread>

namespace hdcache
{
    namespace fs = std::filesystem;

    namespace
    {
        // The pictures of a pack the cache can hold: PNG files of a folder (a .dds is the game's to read).
        bool listPack(const fs::path &packFolder, GSTexturePack::PackIndex &index,
                      std::vector<const std::pair<const GSTexturePack::Key, GSTexturePack::Entry> *> &pngs)
        {
            if (!GSTexturePack::scanFolder(packFolder, index))
                return false;
            for (const auto &entry : index.entries)
                if (!entry.second.dds && !entry.second.inZip)
                    pngs.push_back(&entry);
            return !pngs.empty();
        }

        bool readFile(const fs::path &file, std::vector<uint8_t> &data)
        {
            FILE *f = nullptr;
#ifdef _WIN32
            if (_wfopen_s(&f, file.c_str(), L"rb") != 0)
                f = nullptr;
#else
            f = std::fopen(file.c_str(), "rb");
#endif
            if (!f)
                return false;
            std::fseek(f, 0, SEEK_END);
            const long size = std::ftell(f);
            std::fseek(f, 0, SEEK_SET);
            data.resize(size > 0 ? size_t(size) : 0);
            const bool ok = size > 0 && std::fread(data.data(), 1, data.size(), f) == data.size();
            std::fclose(f);
            return ok;
        }
    }

    State check(const fs::path &packFolder)
    {
        GSTexturePack::PackIndex index;
        std::vector<const std::pair<const GSTexturePack::Key, GSTexturePack::Entry> *> pngs;
        if (!listPack(packFolder, index, pngs))
            return State::NoPack;
        const fs::path file = GSTextureCache::pathFor(packFolder);
        std::error_code ec;
        if (!fs::is_regular_file(file, ec))
            return State::Missing;
        GSTextureCache::Reader reader;
        std::string why;
        return reader.open(file, GSTextureCache::fingerprint(index), why) ? State::Ready : State::Stale;
    }

    std::vector<std::vector<uint8_t>> mipChain(const uint8_t *rgba, uint32_t width, uint32_t height)
    {
        std::vector<std::vector<uint8_t>> levels;
        levels.emplace_back(rgba, rgba + size_t(width) * height * 4u);
        uint32_t w = width, h = height;
        while (w > 1 || h > 1)
        {
            const uint32_t nw = std::max<uint32_t>(1u, w / 2), nh = std::max<uint32_t>(1u, h / 2);
            const std::vector<uint8_t> &src = levels.back();
            std::vector<uint8_t> dst(size_t(nw) * nh * 4u);
            for (uint32_t y = 0; y < nh; ++y)
                for (uint32_t x = 0; x < nw; ++x)
                {
                    const uint32_t x0 = std::min(x * 2, w - 1), x1 = std::min(x * 2 + 1, w - 1);
                    const uint32_t y0 = std::min(y * 2, h - 1), y1 = std::min(y * 2 + 1, h - 1);
                    for (uint32_t c = 0; c < 4; ++c)
                    {
                        const uint32_t sum = src[(size_t(y0) * w + x0) * 4 + c] + src[(size_t(y0) * w + x1) * 4 + c] +
                                             src[(size_t(y1) * w + x0) * 4 + c] + src[(size_t(y1) * w + x1) * 4 + c];
                        dst[(size_t(y) * nw + x) * 4 + c] = uint8_t((sum + 2) / 4);
                    }
                }
            levels.push_back(std::move(dst));
            w = nw;
            h = nh;
        }
        return levels;
    }

    void compressBc7(const uint8_t *rgba, uint32_t width, uint32_t height, uint8_t *out)
    {
        static std::once_flag once;
        std::call_once(once, [] { bc7enc_compress_block_init(); });
        bc7enc_compress_block_params params;
        bc7enc_compress_block_params_init(&params);
        params.m_uber_level = 0;
        params.m_max_partitions = 16; // fewer partitions tried: several times faster, hardly worse
        uint8_t block[16 * 4];
        for (uint32_t by = 0; by < (height + 3) / 4; ++by)
            for (uint32_t bx = 0; bx < (width + 3) / 4; ++bx)
            {
                for (uint32_t y = 0; y < 4; ++y)
                    for (uint32_t x = 0; x < 4; ++x)
                    {
                        const uint32_t sx = std::min(bx * 4 + x, width - 1), sy = std::min(by * 4 + y, height - 1);
                        std::copy_n(rgba + (size_t(sy) * width + sx) * 4, 4, block + (y * 4 + x) * 4);
                    }
                bc7enc_compress_block(out, block, &params);
                out += 16;
            }
    }

    bool build(const fs::path &packFolder, Progress &progress, std::string &error, unsigned threads)
    {
        GSTexturePack::PackIndex index;
        std::vector<const std::pair<const GSTexturePack::Key, GSTexturePack::Entry> *> pngs;
        if (!listPack(packFolder, index, pngs))
        {
            error = "No pictures in " + packFolder.string() + ".";
            return false;
        }
        progress.total = pngs.size();
        progress.done = progress.failed = progress.bytes = 0;
        const fs::path file = GSTextureCache::pathFor(packFolder);
        fs::path temporary = file;
        temporary += ".part";
        GSTextureCache::Writer writer;
        if (!writer.begin(temporary, GSTextureCache::fingerprint(index), error))
            return false;

        if (!threads)
            threads = std::max(1u, std::thread::hardware_concurrency() - 1u);
        std::atomic<size_t> next{0};
        std::atomic<bool> writeFailed{false};
        auto work = [&]() {
            std::vector<uint8_t> png;
            for (;;)
            {
                const size_t i = next++;
                if (i >= pngs.size() || progress.cancel || writeFailed)
                    return;
                const auto &entry = *pngs[i];
                int w = 0, h = 0, channels = 0;
                stbi_uc *pixels = nullptr;
                if (readFile(packFolder / fs::u8path(entry.second.path), png))
                    pixels = stbi_load_from_memory(png.data(), int(png.size()), &w, &h, &channels, 4);
                if (!pixels || w <= 0 || h <= 0)
                {
                    if (pixels)
                        stbi_image_free(pixels);
                    ++progress.failed;
                    ++progress.done;
                    continue;
                }
                const auto levels = mipChain(pixels, uint32_t(w), uint32_t(h));
                stbi_image_free(pixels);
                std::vector<uint8_t> data(size_t(GSTextureCache::imageBytes(GSTextureCache::BC7, uint32_t(w), uint32_t(h),
                                                                             uint32_t(levels.size()))));
                size_t at = 0;
                for (size_t l = 0; l < levels.size(); ++l)
                {
                    const uint32_t lw = GSTextureCache::levelWidth(uint32_t(w), uint32_t(l));
                    const uint32_t lh = GSTextureCache::levelHeight(uint32_t(h), uint32_t(l));
                    compressBc7(levels[l].data(), lw, lh, data.data() + at);
                    at += size_t(GSTextureCache::levelBytes(GSTextureCache::BC7, lw, lh));
                }
                if (!writer.add(entry.first, GSTextureCache::BC7, uint32_t(w), uint32_t(h), uint32_t(levels.size()), data))
                    writeFailed = true;
                progress.bytes += data.size();
                ++progress.done;
            }
        };
        std::vector<std::thread> pool;
        for (unsigned t = 0; t < threads; ++t)
            pool.emplace_back(work);
        for (std::thread &t : pool)
            t.join();

        std::error_code ec;
        if (progress.cancel || writeFailed)
        {
            std::string ignored;
            writer.finish(ignored);
            fs::remove(temporary, ec);
            error = progress.cancel ? "Cancelled." : "Could not write " + temporary.string() + " (is the drive full?).";
            return false;
        }
        if (!writer.finish(error))
        {
            fs::remove(temporary, ec);
            return false;
        }
        fs::remove(file, ec);
        fs::rename(temporary, file, ec);
        if (ec)
        {
            error = "Could not rename " + temporary.string() + ": " + ec.message();
            return false;
        }
        return true;
    }
}
