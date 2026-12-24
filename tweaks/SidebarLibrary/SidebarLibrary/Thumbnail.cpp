#include "Library.h"
#include "../Common/ImageLoader.h"
#include "../Common/Platform.h"
#include "../Common/ThreadPool.h"

#include <map>
#include <mutex>
#include <vector>

namespace SL {
namespace {

using ThumbCb = std::function<void(int w, int h, std::vector<uint8_t> bgra)>;

struct CachedThumb {
    int w = 0;
    int h = 0;
    std::vector<uint8_t> bgra;
};

std::mutex g_thumbMx;
std::map<std::wstring, CachedThumb> g_thumbCache;
std::map<std::wstring, std::vector<ThumbCb>> g_thumbInFlight;

} // namespace

void LoadThumbnailAsync(const std::wstring& path, int maxDim,
                        std::function<void(int w, int h, std::vector<uint8_t> bgra)> cb) {
    if (!cb || path.empty()) return;
    std::wstring key = path + L"|" + std::to_wstring(maxDim);
    {
        std::lock_guard<std::mutex> lk(g_thumbMx);
        auto it = g_thumbCache.find(key);
        if (it != g_thumbCache.end()) {
            if (it->second.w > 0) cb(it->second.w, it->second.h, it->second.bgra);
            return;
        }
        auto inf = g_thumbInFlight.find(key);
        if (inf != g_thumbInFlight.end()) {
            inf->second.push_back(std::move(cb));
            return;
        }
        g_thumbInFlight[key].push_back(std::move(cb));
    }

    PostWork([path, maxDim, key]() {
        CachedThumb thumb;
        std::wstring ext = ExtensionLower(path);
        bool isVideo = IsMovieExtension(ext);
        bool ok = false;
        if (!isVideo) {
            ok = DecodeImageFile(path, maxDim, thumb.w, thumb.h, thumb.bgra);
        }
        if (!ok) {
            ok = ShellThumbnailBgra(path, maxDim, isVideo, thumb.w, thumb.h, thumb.bgra);
        }
        if (!ok) {
            ok = ShellThumbnailBgra(path, maxDim, false, thumb.w, thumb.h, thumb.bgra);
        }
        std::vector<ThumbCb> callbacks;
        {
            std::lock_guard<std::mutex> lk(g_thumbMx);
            if (ok && thumb.w > 0 && !thumb.bgra.empty()) {
                if (g_thumbCache.size() > 256) g_thumbCache.clear();
                g_thumbCache[key] = thumb;
            }
            auto it = g_thumbInFlight.find(key);
            if (it != g_thumbInFlight.end()) {
                callbacks = std::move(it->second);
                g_thumbInFlight.erase(it);
            }
        }
        if (ok && thumb.w > 0 && !thumb.bgra.empty()) {
            for (auto& fn : callbacks) {
                fn(thumb.w, thumb.h, thumb.bgra);
            }
        }
    });
}

} // namespace SL
