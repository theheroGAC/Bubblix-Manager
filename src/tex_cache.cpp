#include "tex_cache.hpp"
#include "game_parser.hpp"
#include "image_utils.hpp"

TextureCache::TextureCache() {
    mutex_ = sceKernelCreateMutex("bubblix_tex_mtx", 0, 0, nullptr);
    sema_ = sceKernelCreateSema("bubblix_tex_sem", 0, 0, 256, nullptr);
}

TextureCache::~TextureCache() {
    stop();
    if (sema_ >= 0) {
        sceKernelDeleteSema(sema_);
        sema_ = -1;
    }
    if (mutex_ >= 0) {
        sceKernelDeleteMutex(mutex_);
        mutex_ = -1;
    }
}

void TextureCache::start() {
    if (running_) return;
    running_ = true;
    TextureCache *self = this;
    thread_ = sceKernelCreateThread("bubblix_texdec", workerEntry, 0x10000100, 0x40000, 0, 0, nullptr);
    if (thread_ >= 0) {
        sceKernelStartThread(thread_, sizeof(self), &self);
    }
}

void TextureCache::stop() {
    if (running_) {
        running_ = false;
        if (sema_ >= 0) sceKernelSignalSema(sema_, 1);
        if (thread_ >= 0) {
            sceKernelWaitThreadEnd(thread_, nullptr, nullptr);
            sceKernelDeleteThread(thread_);
            thread_ = -1;
        }
    }
    for (auto &node : lru_list_) {
        if (node.tex_id != 0) {
            glDeleteTextures(1, &node.tex_id);
        }
    }
    lru_list_.clear();
    lru_map_.clear();
    req_queue_.clear();
    ready_queue_.clear();
    pending_keys_.clear();
}

GLuint TextureCache::getOrRequest(const std::string &key,
                                  const std::string &game_path,
                                  GameType type,
                                  const std::string &game_id,
                                  int asset_kind,
                                  int bg_color,
                                  const std::string &custom_path,
                                  const std::string &custom_bg_path,
                                  int icon_frame) {
    auto it = lru_map_.find(key);
    if (it != lru_map_.end()) {
        GLuint tid = it->second->tex_id;
        touchLru(key);
        return tid;
    }

    sceKernelLockMutex(mutex_, 1, nullptr);
    bool already = (pending_keys_.find(key) != pending_keys_.end());
    if (!already && req_queue_.size() < 64) {
        pending_keys_[key] = true;
        req_queue_.push_back({key, game_path, type, game_id, asset_kind, bg_color, custom_path, custom_bg_path, icon_frame});
        sceKernelSignalSema(sema_, 1);
    }
    sceKernelUnlockMutex(mutex_, 1);
    return 0;
}

void TextureCache::invalidate(const std::string &prefix) {
    for (auto it = lru_list_.begin(); it != lru_list_.end();) {
        if (it->key.compare(0, prefix.size(), prefix) == 0) {
            if (it->tex_id != 0) {
                glDeleteTextures(1, &it->tex_id);
            }
            lru_map_.erase(it->key);
            it = lru_list_.erase(it);
        } else {
            ++it;
        }
    }
    sceKernelLockMutex(mutex_, 1, nullptr);
    for (auto it = pending_keys_.begin(); it != pending_keys_.end();) {
        if (it->first.compare(0, prefix.size(), prefix) == 0) {
            it = pending_keys_.erase(it);
        } else {
            ++it;
        }
    }
    sceKernelUnlockMutex(mutex_, 1);
}

void TextureCache::touchLru(const std::string &key) {
    auto it = lru_map_.find(key);
    if (it != lru_map_.end() && it->second != lru_list_.begin()) {
        lru_list_.splice(lru_list_.begin(), lru_list_, it->second);
    }
}

void TextureCache::insertTexture(const std::string &key, int w, int h, const uint8_t *pixels) {
    auto existing = lru_map_.find(key);
    if (existing != lru_map_.end()) {
        if (existing->second->tex_id != 0) {
            glDeleteTextures(1, &existing->second->tex_id);
        }
        lru_list_.erase(existing->second);
        lru_map_.erase(existing);
    }

    while (lru_list_.size() >= kMaxVramTextures) {
        auto &back = lru_list_.back();
        if (back.tex_id != 0) {
            glDeleteTextures(1, &back.tex_id);
        }
        lru_map_.erase(back.key);
        lru_list_.pop_back();
    }

    GLuint tid = 0;
    glGenTextures(1, &tid);
    if (tid == 0) return;
    glBindTexture(GL_TEXTURE_2D, tid);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, w, h, 0, GL_RGBA, GL_UNSIGNED_BYTE, pixels);

    lru_list_.push_front({key, tid});
    lru_map_[key] = lru_list_.begin();
}

void TextureCache::processUploads() {
    std::vector<DecodedReady> batch;
    sceKernelLockMutex(mutex_, 1, nullptr);
    int limit = 2;
    while (!ready_queue_.empty() && limit > 0) {
        batch.push_back(std::move(ready_queue_.front()));
        ready_queue_.erase(ready_queue_.begin());
        limit--;
    }
    sceKernelUnlockMutex(mutex_, 1);

    for (const auto &item : batch) {
        insertTexture(item.key, item.width, item.height, item.pixels.data());
    }
}

int TextureCache::workerEntry(SceSize, void *argp) {
    TextureCache *self = *static_cast<TextureCache **>(argp);
    self->runWorker();
    return 0;
}

void TextureCache::runWorker() {
    while (running_) {
        sceKernelWaitSema(sema_, 1, nullptr);
        if (!running_) break;

        Request req;
        bool has_req = false;
        sceKernelLockMutex(mutex_, 1, nullptr);
        if (!req_queue_.empty()) {
            req = std::move(req_queue_.front());
            req_queue_.erase(req_queue_.begin());
            has_req = true;
        }
        sceKernelUnlockMutex(mutex_, 1);

        if (!has_req) continue;

        auto resolveCustom = [](const std::string &p) -> std::string {
            if (p.find(':') != std::string::npos) return p;
            return std::string("ux0:data/Bubblix/custom/") + p;
        };

        RgbaImage img;
        std::vector<uint8_t> bytes;
        std::string hd_ico = std::string("ux0:data/Bubblix/hd_cache/") + req.game_id + "/icon0.png";
        std::string hd_bg = std::string("ux0:data/Bubblix/hd_cache/") + req.game_id + "/bg.png";
        std::string hd_st = std::string("ux0:data/Bubblix/hd_cache/") + req.game_id + "/startup.png";

        bool loaded = false;
        int tw = 128;
        int th = 128;
        if (req.asset_kind == 1) {
            tw = 420;
            th = 250;
        } else if (req.asset_kind == 2) {
            tw = 280;
            th = 158;
        }

        if (req.asset_kind == 2) {
            if (req.custom_path == "@BG") {
                if (!req.custom_bg_path.empty() && ImageUtils::readFileBytes(resolveCustom(req.custom_bg_path), bytes)) {
                    loaded = ImageUtils::decodeImageFromMemory(bytes.data(), bytes.size(), img);
                }
                if (!loaded && req.bg_color >= 1 && req.bg_color <= ImageUtils::getBgColorCount()) {
                    std::string art_seed = !req.game_id.empty() ? req.game_id : req.game_path;
                    img = ImageUtils::generateColorfulArt(art_seed, req.type, 280, 158, false, req.bg_color);
                    loaded = !img.pixels.empty();
                }
                if (!loaded && !req.game_id.empty() && ImageUtils::readFileBytes(hd_bg, bytes)) {
                    loaded = ImageUtils::decodeImageFromMemory(bytes.data(), bytes.size(), img);
                }
                if (!loaded && !req.game_path.empty() && GameParser::extractAsset(req.game_path, req.type, AssetKind::PIC1, bytes)) {
                    loaded = ImageUtils::decodeImageFromMemory(bytes.data(), bytes.size(), img);
                }
                if (!loaded) {
                    std::string art_seed = !req.game_id.empty() ? req.game_id : req.game_path;
                    img = ImageUtils::generateColorfulArt(art_seed, req.type, 280, 158, false, 0);
                    loaded = !img.pixels.empty();
                }
            } else {
                if (!req.custom_path.empty() && ImageUtils::readFileBytes(resolveCustom(req.custom_path), bytes)) {
                    loaded = ImageUtils::decodeImageFromMemory(bytes.data(), bytes.size(), img);
                }
                if (!loaded && req.bg_color == 0 && req.custom_bg_path.empty() && !req.game_id.empty() &&
                    ImageUtils::readFileBytes(hd_st, bytes)) {
                    loaded = ImageUtils::decodeImageFromMemory(bytes.data(), bytes.size(), img);
                }
                if (!loaded) {
                    std::vector<uint8_t> ico_raw;
                    bool has_ico = (!req.game_id.empty() && ImageUtils::readFileBytes(hd_ico, ico_raw));
                    if (!has_ico && !req.game_path.empty()) {
                        has_ico = GameParser::extractAsset(req.game_path, req.type, AssetKind::ICON0, ico_raw);
                    }
                    std::string art_seed = !req.game_id.empty() ? req.game_id : req.game_path;
                    img = ImageUtils::composeStartupCard(
                        art_seed, req.type,
                        has_ico ? ico_raw.data() : nullptr,
                        has_ico ? ico_raw.size() : 0,
                        280, 158, req.custom_bg_path.empty() ? req.bg_color : 0);
                    loaded = !img.pixels.empty();
                }
            }
        } else {
            if (!req.custom_path.empty() && ImageUtils::readFileBytes(resolveCustom(req.custom_path), bytes)) {
                loaded = ImageUtils::decodeImageFromMemory(bytes.data(), bytes.size(), img);
            }
            if (!loaded && req.asset_kind == 1 && req.bg_color >= 1 && req.bg_color <= ImageUtils::getBgColorCount()) {
                std::string art_seed = !req.game_id.empty() ? req.game_id : req.game_path;
                img = ImageUtils::generateColorfulArt(art_seed, req.type, 420, 250, false, req.bg_color);
                loaded = !img.pixels.empty();
            }
            const std::string &hd_p = (req.asset_kind == 1) ? hd_bg : hd_ico;
            if (!loaded && !req.game_id.empty() && ImageUtils::readFileBytes(hd_p, bytes)) {
                loaded = ImageUtils::decodeImageFromMemory(bytes.data(), bytes.size(), img);
            }
            if (!loaded && !req.game_path.empty()) {
                if (req.asset_kind == 1) {
                    if (GameParser::extractAsset(req.game_path, req.type, AssetKind::PIC1, bytes)) {
                        loaded = ImageUtils::decodeImageFromMemory(bytes.data(), bytes.size(), img);
                    }
                } else {
                    if (GameParser::extractAsset(req.game_path, req.type, AssetKind::ICON0, bytes)) {
                        loaded = ImageUtils::decodeImageFromMemory(bytes.data(), bytes.size(), img);
                    }
                }
            }
            if (!loaded) {
                std::string art_seed = !req.game_id.empty() ? req.game_id : req.game_path;
                img = ImageUtils::generateColorfulArt(art_seed, req.type, tw, th, req.asset_kind == 0, req.bg_color);
                loaded = !img.pixels.empty();
            }
        }

        if (loaded) {
            if (img.width != tw || img.height != th) {
                img = ImageUtils::resizeRgba(img, tw, th, true);
            }
            if (req.asset_kind == 0 && req.icon_frame > 0) {
                ImageUtils::applyIconFrame(img, req.icon_frame);
            }
            if (!img.pixels.empty()) {
                DecodedReady ready;
                ready.key = req.key;
                ready.width = img.width;
                ready.height = img.height;
                ready.pixels = std::move(img.pixels);
                sceKernelLockMutex(mutex_, 1, nullptr);
                ready_queue_.push_back(std::move(ready));
                pending_keys_.erase(req.key);
                sceKernelUnlockMutex(mutex_, 1);
                continue;
            }
        }

        sceKernelLockMutex(mutex_, 1, nullptr);
        pending_keys_.erase(req.key);
        sceKernelUnlockMutex(mutex_, 1);
    }
}
