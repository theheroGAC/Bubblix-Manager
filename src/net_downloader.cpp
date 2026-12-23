#include "net_downloader.hpp"
#include "i18n.hpp"
#include "image_utils.hpp"
#include <curl/curl.h>
#include <psp2/io/stat.h>
#include <psp2/net/net.h>
#include <psp2/net/netctl.h>
#include <psp2/sysmodule.h>

NetDownloader::NetDownloader() {
    mutex_ = sceKernelCreateMutex("bubblix_net_mtx", 0, 0, nullptr);
}

NetDownloader::~NetDownloader() {
    if (thread_ >= 0) {
        sceKernelWaitThreadEnd(thread_, nullptr, nullptr);
        sceKernelDeleteThread(thread_);
        thread_ = -1;
    }
    termNet();
    if (mutex_ >= 0) {
        sceKernelDeleteMutex(mutex_);
        mutex_ = -1;
    }
}

void NetDownloader::initNet() {
    if (net_inited_) return;
    sceSysmoduleLoadModule(SCE_SYSMODULE_NET);
    net_mem_.resize(1024 * 1024);
    SceNetInitParam param{};
    param.memory = net_mem_.data();
    param.size = static_cast<int>(net_mem_.size());
    param.flags = 0;
    sceNetInit(&param);
    sceNetCtlInit();
    curl_global_init(CURL_GLOBAL_DEFAULT);
    net_inited_ = true;
}

void NetDownloader::termNet() {
    if (!net_inited_) return;
    curl_global_cleanup();
    sceNetCtlTerm();
    sceNetTerm();
    sceSysmoduleUnloadModule(SCE_SYSMODULE_NET);
    net_mem_.clear();
    net_inited_ = false;
}

void NetDownloader::startDownloadAssets(const std::string &game_id, const std::string &base_url, OperationProgress *progress) {
    if (isBusy() || game_id.empty()) return;
    if (thread_ >= 0) {
        sceKernelWaitThreadEnd(thread_, nullptr, nullptr);
        sceKernelDeleteThread(thread_);
        thread_ = -1;
    }
    initNet();
    batch_mode_ = false;
    batch_ids_.clear();
    game_id_ = game_id;
    base_url_ = base_url;
    progress_ = progress;
    if (progress_) {
        progress_->show_modal = true;
        progress_->active = true;
        progress_->finished = false;
        progress_->success = true;
        progress_->current = 0;
        progress_->total = 2;
        progress_->fraction = 0.0f;
        progress_->op_title = I18n::tr(StrKey::OP_DOWNLOADING_HD);
        progress_->current_item = game_id;
        progress_->status_msg.clear();
    }
    NetDownloader *self = this;
    thread_ = sceKernelCreateThread("bubblix_net", workerEntry, 0x10000100, 0x40000, 0, 0, nullptr);
    if (thread_ >= 0) sceKernelStartThread(thread_, sizeof(self), &self);
}

void NetDownloader::startDownloadMissingBatch(const std::vector<std::string> &game_ids, const std::string &base_url, OperationProgress *progress) {
    if (isBusy() || game_ids.empty()) return;
    if (thread_ >= 0) {
        sceKernelWaitThreadEnd(thread_, nullptr, nullptr);
        sceKernelDeleteThread(thread_);
        thread_ = -1;
    }
    initNet();
    batch_mode_ = true;
    batch_ids_ = game_ids;
    game_id_.clear();
    base_url_ = base_url;
    progress_ = progress;
    if (progress_) {
        progress_->show_modal = true;
        progress_->active = true;
        progress_->finished = false;
        progress_->success = true;
        progress_->current = 0;
        progress_->total = static_cast<int>(batch_ids_.size());
        progress_->fraction = 0.0f;
        progress_->op_title = I18n::tr(StrKey::OP_DOWNLOADING_HD);
        progress_->current_item = batch_ids_[0];
        progress_->status_msg.clear();
    }
    NetDownloader *self = this;
    thread_ = sceKernelCreateThread("bubblix_net", workerEntry, 0x10000100, 0x40000, 0, 0, nullptr);
    if (thread_ >= 0) sceKernelStartThread(thread_, sizeof(self), &self);
}

bool NetDownloader::pollFinished(bool &out_success) {
    bool done = false;
    sceKernelLockMutex(mutex_, 1, nullptr);
    if (done_flag_) {
        done = true;
        out_success = success_flag_;
        done_flag_ = false;
        success_flag_ = false;
    }
    sceKernelUnlockMutex(mutex_, 1);
    return done;
}

bool NetDownloader::isBusy() const {
    return progress_ && progress_->active.load();
}

int NetDownloader::workerEntry(SceSize, void *argp) {
    NetDownloader *self = *static_cast<NetDownloader **>(argp);
    self->runDownload();
    return 0;
}

size_t NetDownloader::curlWriteCb(void *ptr, size_t size, size_t nmemb, void *userdata) {
    auto *vec = static_cast<std::vector<uint8_t> *>(userdata);
    size_t bytes = size * nmemb;
    if (vec->size() + bytes > 8 * 1024 * 1024) return 0;
    const uint8_t *p = static_cast<const uint8_t *>(ptr);
    vec->insert(vec->end(), p, p + bytes);
    return bytes;
}

int NetDownloader::curlXferInfoCb(void *clientp, curl_off_t dltotal, curl_off_t dlnow, curl_off_t, curl_off_t) {
    auto *self = static_cast<NetDownloader *>(clientp);
    if (self && self->progress_) {
        float sub = (dltotal > 0) ? static_cast<float>(static_cast<double>(dlnow) / static_cast<double>(dltotal)) : 0.0f;
        if (sub > 1.0f) sub = 1.0f;
        float overall = (static_cast<float>(self->file_step_) + sub) / static_cast<float>(self->file_total_);
        self->progress_->fraction = overall;
    }
    return 0;
}

bool NetDownloader::downloadToMemory(const std::string &url, std::vector<uint8_t> &out) {
    out.clear();
    CURL *curl = curl_easy_init();
    if (!curl) return false;

    curl_easy_setopt(curl, CURLOPT_URL, url.c_str());
    curl_easy_setopt(curl, CURLOPT_USERAGENT, "BubblixManager/1.0");
    curl_easy_setopt(curl, CURLOPT_SSL_VERIFYPEER, 0L);
    curl_easy_setopt(curl, CURLOPT_SSL_VERIFYHOST, 0L);
    curl_easy_setopt(curl, CURLOPT_SSLVERSION, CURL_SSLVERSION_TLSv1_2);
    curl_easy_setopt(curl, CURLOPT_FOLLOWLOCATION, 1L);
    curl_easy_setopt(curl, CURLOPT_CONNECTTIMEOUT, 10L);
    curl_easy_setopt(curl, CURLOPT_TIMEOUT, 20L);
    curl_easy_setopt(curl, CURLOPT_WRITEFUNCTION, curlWriteCb);
    curl_easy_setopt(curl, CURLOPT_WRITEDATA, &out);
    curl_easy_setopt(curl, CURLOPT_NOPROGRESS, 0L);
    curl_easy_setopt(curl, CURLOPT_XFERINFOFUNCTION, curlXferInfoCb);
    curl_easy_setopt(curl, CURLOPT_XFERINFODATA, this);

    CURLcode res = curl_easy_perform(curl);
    long code = 0;
    curl_easy_getinfo(curl, CURLINFO_RESPONSE_CODE, &code);
    curl_easy_cleanup(curl);
    return res == CURLE_OK && code >= 200 && code < 300 && !out.empty();
}

void NetDownloader::runDownload() {
    std::string base = base_url_;
    while (!base.empty() && base.back() == '/') base.pop_back();

    sceIoMkdir("ux0:data", 0777);
    sceIoMkdir("ux0:data/Bubblix", 0777);
    sceIoMkdir("ux0:data/Bubblix/hd_cache", 0777);

    auto existsNonEmpty = [](const std::string &p) -> bool {
        SceIoStat st;
        return sceIoGetstat(p.c_str(), &st) >= 0 && st.st_size > 0;
    };

    if (batch_mode_) {
        int tot = static_cast<int>(batch_ids_.size());
        file_total_ = tot * 2;
        int ok_cnt = 0;
        std::vector<uint8_t> raw;
        for (int i = 0; i < tot; i++) {
            const std::string &gid = batch_ids_[i];
            std::string cache_dir = std::string("ux0:data/Bubblix/hd_cache/") + gid;
            sceIoMkdir(cache_dir.c_str(), 0777);
            if (progress_) {
                sceKernelLockMutex(mutex_, 1, nullptr);
                progress_->current = i + 1;
                progress_->current_item = gid;
                sceKernelUnlockMutex(mutex_, 1);
            }
            bool got_any = false;
            file_step_ = i * 2;
            if (!existsNonEmpty(cache_dir + "/icon0.png")) {
                if (downloadToMemory(base + "/" + gid + "/icon0.png", raw) ||
                    downloadToMemory(base + "/" + gid + "_icon0.png", raw)) {
                    if (ImageUtils::convertAndSaveLiveAreaAsset(raw.data(), raw.size(), cache_dir + "/icon0.png", 128, 128, true)) {
                        got_any = true;
                    }
                }
            }
            file_step_ = i * 2 + 1;
            if (!existsNonEmpty(cache_dir + "/bg.png")) {
                if (downloadToMemory(base + "/" + gid + "/bg.png", raw) ||
                    downloadToMemory(base + "/" + gid + "/pic1.png", raw) ||
                    downloadToMemory(base + "/" + gid + "_bg.png", raw)) {
                    if (ImageUtils::convertAndSaveLiveAreaAsset(raw.data(), raw.size(), cache_dir + "/bg.png", 840, 500, true)) {
                        got_any = true;
                    }
                }
            }
            if (got_any) ok_cnt++;
            if (progress_) {
                progress_->fraction = static_cast<float>(i + 1) / static_cast<float>(tot);
            }
        }
        sceKernelLockMutex(mutex_, 1, nullptr);
        done_flag_ = true;
        success_flag_ = true;
        if (progress_) {
            progress_->active = false;
            progress_->finished = true;
            progress_->success = true;
            progress_->fraction = 1.0f;
            progress_->status_msg = std::string(I18n::tr(StrKey::OP_DONE)) + " (" + std::to_string(ok_cnt) + "/" + std::to_string(tot) + ")";
        }
        sceKernelUnlockMutex(mutex_, 1);
        return;
    }

    std::string cache_dir = std::string("ux0:data/Bubblix/hd_cache/") + game_id_;
    sceIoMkdir(cache_dir.c_str(), 0777);

    bool any_ok = false;
    std::vector<uint8_t> raw;

    file_step_ = 0;
    file_total_ = 2;
    if (progress_) {
        sceKernelLockMutex(mutex_, 1, nullptr);
        progress_->current = 1;
        progress_->current_item = game_id_ + "/icon0.png";
        sceKernelUnlockMutex(mutex_, 1);
    }
    if (downloadToMemory(base + "/" + game_id_ + "/icon0.png", raw) ||
        downloadToMemory(base + "/" + game_id_ + "_icon0.png", raw)) {
        if (ImageUtils::convertAndSaveLiveAreaAsset(raw.data(), raw.size(), cache_dir + "/icon0.png", 128, 128, true)) {
            any_ok = true;
        }
    }

    file_step_ = 1;
    if (progress_) {
        sceKernelLockMutex(mutex_, 1, nullptr);
        progress_->current = 2;
        progress_->current_item = game_id_ + "/bg.png";
        sceKernelUnlockMutex(mutex_, 1);
    }
    if (downloadToMemory(base + "/" + game_id_ + "/bg.png", raw) ||
        downloadToMemory(base + "/" + game_id_ + "/pic1.png", raw) ||
        downloadToMemory(base + "/" + game_id_ + "_bg.png", raw)) {
        if (ImageUtils::convertAndSaveLiveAreaAsset(raw.data(), raw.size(), cache_dir + "/bg.png", 840, 500, true)) {
            any_ok = true;
        }
    }

    sceKernelLockMutex(mutex_, 1, nullptr);
    done_flag_ = true;
    success_flag_ = any_ok;
    if (progress_) {
        progress_->active = false;
        progress_->finished = true;
        progress_->success = any_ok;
        progress_->fraction = 1.0f;
        progress_->status_msg = any_ok ? I18n::tr(StrKey::OP_DONE) : I18n::tr(StrKey::OP_FAILED);
    }
    sceKernelUnlockMutex(mutex_, 1);
}
