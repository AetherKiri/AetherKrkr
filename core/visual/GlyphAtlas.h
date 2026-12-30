#pragma once

#include "RenderManager.h"
#include <algorithm>
#include <cstring>
#include <string>
#include <unordered_map>
#include <utility>

namespace TVPLayerInternal {

// One small RGBA page shared by the script thread's immediate and deferred
// text paths. Keys include the clipped, colored pixels, never a transient
// glyph pointer. Ignore row padding, which belongs to the scratch bitmap.
class GlyphAtlas {
public:
    GlyphAtlas() = default;
    ~GlyphAtlas() { Clear(); }
    GlyphAtlas(const GlyphAtlas &) = delete;
    GlyphAtlas &operator=(const GlyphAtlas &) = delete;

    void Clear() {
        if(page) {
            page->Release();
            page = nullptr;
        }
        slots.clear();
        owner = nullptr;
        x = y = rowHeight = 0;
    }

    iTVPTexture2D *Resolve(iTVPRenderManager *manager, const void *bits,
                           int pitch, int width, int height, tTVPRect &source) {
        if(!manager || !bits || width <= 0 || height <= 0 ||
           width > 64 || height > 64 ||
           pitch < width * 4)
            return nullptr;
        if(owner != manager)
            Clear();
        if(!page) {
            page = manager->CreateTexture2D(nullptr, 0, side, side,
                                             TVPTextureFormat::RGBA);
            if(!page)
                return nullptr;
            owner = manager;
        }

        const size_t stride = width * 4;
        std::string key(2 + stride * height, '\0');
        key[0] = static_cast<char>(width);
        key[1] = static_cast<char>(height);
        for(int i = 0; i < height; ++i)
            std::memcpy(key.data() + 2 + stride * i,
                        static_cast<const unsigned char *>(bits) + pitch * i, stride);
        auto hit = slots.find(key);
        if(hit != slots.end()) {
            source = hit->second;
            return page;
        }

        if(x + width > side) {
            x = 0;
            y += rowHeight;
            rowHeight = 0;
        }
        if(y + height > side || slots.size() >= 256) {
            slots.clear();
            x = y = rowHeight = 0;
        }
        source = tTVPRect(x, y, x + width, y + height);
        page->Update(bits, TVPTextureFormat::RGBA, pitch, source);
        slots.emplace(std::move(key), source);
        x += width;
        rowHeight = std::max(rowHeight, height);
        return page;
    }

private:
    static constexpr int side = 512;
    iTVPRenderManager *owner = nullptr;
    iTVPTexture2D *page = nullptr;
    std::unordered_map<std::string, tTVPRect> slots;
    int x = 0, y = 0, rowHeight = 0;
};

} // namespace TVPLayerInternal
