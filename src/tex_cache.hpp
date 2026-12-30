#pragma once

#include "types.hpp"
#include <list>
#include <psp2/kernel/threadmgr.h>
#include <string>
#include <unordered_map>
#include <vector>
#include <vitaGL.h>

class TextureCache {
public:
    TextureCache();
    ~TextureCache();

    void start();
    void stop();

    GLuint getOrRequest(const std::string &key,
                        const std::string &game_path,
                        GameType type,
                        const std::string &game_id,
                        int asset_kind,
                        int bg_color = 0,
                        const std::string &custom_path = "",
                        const std::string &custom_bg_path = "",
                        int icon_frame = 0);
    void invalidate(const std::string &key);
    void processUploads();

private:
    struct Request {
        std::string key;
        std::string game_path;
        GameType type;
        std::string game_id;
        int asset_kind = 0;
        int bg_color = 0;
        std::string custom_path;
        std::string custom_bg_path;
        int icon_frame = 0;
    };

    struct DecodedReady {
        std::string key;
        int width = 0;
        int height = 0;
        std::vector<uint8_t> pixels;
    };

    struct CacheNode {
        std::string key;
        GLuint tex_id = 0;
    };

    static int workerEntry(SceSize args, void *argp);
    void runWorker();
    void touchLru(const std::string &key);
    void insertTexture(const std::string &key, int w, int h, const uint8_t *pixels);

    static constexpr size_t kMaxVramTextures = 24;

    SceUID mutex_ = -1;
    SceUID sema_ = -1;
    SceUID thread_ = -1;
    volatile bool running_ = false;

    std::list<CacheNode> lru_list_;
    std::unordered_map<std::string, std::list<CacheNode>::iterator> lru_map_;
    std::unordered_map<std::string, bool> pending_keys_;
    std::vector<Request> req_queue_;
    std::vector<DecodedReady> ready_queue_;
};
