#include "net_downloader.hpp"
#include "i18n.hpp"
#include "image_utils.hpp"
#include <cstdlib>
#include <cstring>
#include <curl/curl.h>
#include <psp2/io/fcntl.h>
#include <psp2/io/stat.h>
#include <psp2/net/net.h>
#include <psp2/net/netctl.h>
#include <psp2/sysmodule.h>

namespace {

struct VpkWriteCtx {
    SceUID fd = -1;
    uint64_t written = 0;
    bool ok = true;
    uint8_t hdr[4] = {};
};

bool endsWithCi(const std::string &s, const char *suffix) {
    size_t sl = std::strlen(suffix);
    if (s.size() < sl) return false;
    return strncasecmp(s.c_str() + s.size() - sl, suffix, sl) == 0;
}

bool extractJsonStringAt(const std::string &json, const char *key, size_t start_pos, std::string &out, size_t *out_end = nullptr) {
    std::string pat = std::string("\"") + key + "\"";
    size_t pos = start_pos;
    while (pos < json.size()) {
        size_t found = json.find(pat, pos);
        if (found == std::string::npos) return false;
        size_t p = found + pat.size();
        while (p < json.size() && (json[p] == ' ' || json[p] == '\t' || json[p] == '\r' || json[p] == '\n')) p++;
        if (p >= json.size() || json[p] != ':') {
            pos = found + pat.size();
            continue;
        }
        p++;
        while (p < json.size() && (json[p] == ' ' || json[p] == '\t' || json[p] == '\r' || json[p] == '\n')) p++;
        if (p >= json.size() || json[p] != '"') {
            pos = p;
            continue;
        }
        p++;
        out.clear();
        while (p < json.size()) {
            char c = json[p++];
            if (c == '"') {
                if (out_end) *out_end = p;
                return true;
            }
            if (c == '\\' && p < json.size()) {
                char e = json[p++];
                if (e == '"' || e == '\\' || e == '/') out.push_back(e);
                else if (e == 'n') out.push_back('\n');
                else if (e == 'r') {}
                else if (e == 't') out.push_back('\t');
                else if (e == 'u' && p + 4 <= json.size()) {
                    p += 4;
                } else {
                    out.push_back(e);
                }
            } else {
                out.push_back(c);
            }
        }
        return false;
    }
    return false;
}

std::string extractVpkAssetUrl(const std::string &json) {
    size_t apos = json.find("\"assets\"");
    if (apos == std::string::npos) apos = 0;
    size_t pos = apos;
    std::string url;
    size_t end_p = 0;
    while (extractJsonStringAt(json, "browser_download_url", pos, url, &end_p)) {
        if (endsWithCi(url, ".vpk")) {
            return url;
        }
        pos = end_p;
    }
    return "";
}

void parseVersionTuple(const std::string &ver, int &out_a, int &out_b, int &out_c) {
    out_a = 0;
    out_b = 0;
    out_c = 0;
    size_t i = 0;
    while (i < ver.size() && (ver[i] < '0' || ver[i] > '9')) i++;
    std::vector<std::string> segs;
    while (i < ver.size() && segs.size() < 3) {
        size_t j = i;
        while (j < ver.size() && ver[j] >= '0' && ver[j] <= '9') j++;
        if (j == i) break;
        segs.push_back(ver.substr(i, j - i));
        if (j >= ver.size() || ver[j] != '.') break;
        i = j + 1;
    }
    if (segs.empty()) return;
    out_a = std::atoi(segs[0].c_str());
    if (segs.size() == 2) {
        if (segs[1].size() >= 2 && segs[1][0] == '0') {
            out_b = 0;
            out_c = std::atoi(segs[1].c_str());
        } else {
            out_b = std::atoi(segs[1].c_str());
            out_c = 0;
        }
    } else if (segs.size() >= 3) {
        out_b = std::atoi(segs[1].c_str());
        out_c = std::atoi(segs[2].c_str());
    }
}

bool isRemoteVersionNewer(const std::string &remote_ver, const std::string &local_ver) {
    int ra = 0, rb = 0, rc = 0;
    int la = 0, lb = 0, lc = 0;
    parseVersionTuple(remote_ver, ra, rb, rc);
    parseVersionTuple(local_ver, la, lb, lc);
    if (ra != la) return ra > la;
    if (rb != lb) return rb > lb;
    return rc > lc;
}

}

NetDownloader::NetDownloader() {
    mutex_ = sceKernelCreateMutex("bubblix_net_mtx", 0, 0, nullptr);
    upd_mutex_ = sceKernelCreateMutex("bubblix_upd_mtx", 0, 0, nullptr);
}

NetDownloader::~NetDownloader() {
    if (thread_ >= 0) {
        sceKernelWaitThreadEnd(thread_, nullptr, nullptr);
        sceKernelDeleteThread(thread_);
        thread_ = -1;
    }
    if (upd_thread_ >= 0) {
        sceKernelWaitThreadEnd(upd_thread_, nullptr, nullptr);
        sceKernelDeleteThread(upd_thread_);
        upd_thread_ = -1;
    }
    termNet();
    if (upd_mutex_ >= 0) {
        sceKernelDeleteMutex(upd_mutex_);
        upd_mutex_ = -1;
    }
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

void NetDownloader::startDownloadAssets(const std::string &game_id, GameType type, const std::string &base_url, OperationProgress *progress) {
    if (isBusy() || game_id.empty()) return;
    if (thread_ >= 0) {
        sceKernelWaitThreadEnd(thread_, nullptr, nullptr);
        sceKernelDeleteThread(thread_);
        thread_ = -1;
    }
    initNet();
    busy_flag_ = true;
    job_kind_ = JobKind::ASSETS_ONE;
    batch_targets_.clear();
    game_id_ = game_id;
    game_type_ = type;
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
    if (thread_ >= 0) {
        sceKernelStartThread(thread_, sizeof(self), &self);
    } else {
        busy_flag_ = false;
        if (progress_) {
            progress_->active = false;
            progress_->finished = true;
            progress_->success = false;
        }
    }
}

void NetDownloader::startDownloadMissingBatch(const std::vector<CoverTarget> &targets, const std::string &base_url, OperationProgress *progress) {
    if (isBusy() || targets.empty()) return;
    if (thread_ >= 0) {
        sceKernelWaitThreadEnd(thread_, nullptr, nullptr);
        sceKernelDeleteThread(thread_);
        thread_ = -1;
    }
    initNet();
    busy_flag_ = true;
    job_kind_ = JobKind::ASSETS_BATCH;
    batch_targets_ = targets;
    game_id_.clear();
    base_url_ = base_url;
    progress_ = progress;
    if (progress_) {
        progress_->show_modal = true;
        progress_->active = true;
        progress_->finished = false;
        progress_->success = true;
        progress_->current = 0;
        progress_->total = static_cast<int>(batch_targets_.size());
        progress_->fraction = 0.0f;
        progress_->op_title = I18n::tr(StrKey::OP_DOWNLOADING_HD);
        progress_->current_item = batch_targets_[0].game_id;
        progress_->status_msg.clear();
    }
    NetDownloader *self = this;
    thread_ = sceKernelCreateThread("bubblix_net", workerEntry, 0x10000100, 0x40000, 0, 0, nullptr);
    if (thread_ >= 0) {
        sceKernelStartThread(thread_, sizeof(self), &self);
    } else {
        busy_flag_ = false;
        if (progress_) {
            progress_->active = false;
            progress_->finished = true;
            progress_->success = false;
        }
    }
}

void NetDownloader::startDownloadUpdateVpk(const std::string &vpk_url, const std::string &dst_path, OperationProgress *progress) {
    if (isBusy() || vpk_url.empty() || dst_path.empty()) return;
    if (thread_ >= 0) {
        sceKernelWaitThreadEnd(thread_, nullptr, nullptr);
        sceKernelDeleteThread(thread_);
        thread_ = -1;
    }
    initNet();
    busy_flag_ = true;
    job_kind_ = JobKind::UPDATE_VPK;
    vpk_url_ = vpk_url;
    vpk_dst_path_ = dst_path;
    file_step_ = 0;
    file_total_ = 1;
    progress_ = progress;
    if (progress_) {
        progress_->show_modal = true;
        progress_->active = true;
        progress_->finished = false;
        progress_->success = true;
        progress_->current = 0;
        progress_->total = 1;
        progress_->fraction = 0.0f;
        progress_->op_title = I18n::tr(StrKey::UPDATE_DOWNLOAD_VPK);
        progress_->current_item = dst_path;
        progress_->status_msg.clear();
    }
    NetDownloader *self = this;
    thread_ = sceKernelCreateThread("bubblix_net", workerEntry, 0x10000100, 0x40000, 0, 0, nullptr);
    if (thread_ >= 0) {
        sceKernelStartThread(thread_, sizeof(self), &self);
    } else {
        busy_flag_ = false;
        if (progress_) {
            progress_->active = false;
            progress_->finished = true;
            progress_->success = false;
        }
    }
}

void NetDownloader::startCheckUpdate(const std::string &current_ver, const std::string &api_url, bool silent, OperationProgress *progress) {
    if (isCheckingUpdate() || api_url.empty()) return;
    if (upd_thread_ >= 0) {
        sceKernelWaitThreadEnd(upd_thread_, nullptr, nullptr);
        sceKernelDeleteThread(upd_thread_);
        upd_thread_ = -1;
    }
    initNet();
    upd_busy_ = true;
    upd_cur_ver_ = current_ver;
    upd_api_url_ = api_url;
    upd_silent_ = silent;
    upd_progress_ = silent ? nullptr : progress;
    if (upd_progress_) {
        upd_progress_->show_modal = true;
        upd_progress_->active = true;
        upd_progress_->finished = false;
        upd_progress_->success = true;
        upd_progress_->current = 0;
        upd_progress_->total = 1;
        upd_progress_->fraction = 0.35f;
        upd_progress_->op_title = I18n::tr(StrKey::BTN_CHECK_UPDATE);
        upd_progress_->current_item = "GitHub Releases";
        upd_progress_->status_msg.clear();
    }
    NetDownloader *self = this;
    upd_thread_ = sceKernelCreateThread("bubblix_upd", updateWorkerEntry, 0x10000100, 0x20000, 0, 0, nullptr);
    if (upd_thread_ >= 0) {
        sceKernelStartThread(upd_thread_, sizeof(self), &self);
    } else {
        upd_busy_ = false;
        if (upd_progress_) {
            upd_progress_->active = false;
            upd_progress_->finished = true;
            upd_progress_->success = false;
        }
    }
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

bool NetDownloader::pollUpdateResult(AppUpdateInfo &out_info) {
    bool done = false;
    sceKernelLockMutex(upd_mutex_, 1, nullptr);
    if (upd_done_) {
        done = true;
        out_info = upd_result_;
        upd_done_ = false;
    }
    sceKernelUnlockMutex(upd_mutex_, 1);
    return done;
}

bool NetDownloader::isBusy() const {
    return busy_flag_.load() || (progress_ && progress_->active.load());
}

bool NetDownloader::isCheckingUpdate() const {
    return upd_busy_.load();
}

int NetDownloader::workerEntry(SceSize, void *argp) {
    NetDownloader *self = *static_cast<NetDownloader **>(argp);
    self->runDownload();
    return 0;
}

int NetDownloader::updateWorkerEntry(SceSize, void *argp) {
    NetDownloader *self = *static_cast<NetDownloader **>(argp);
    self->runUpdateCheck();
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

size_t NetDownloader::curlWriteFileCb(void *ptr, size_t size, size_t nmemb, void *userdata) {
    auto *ctx = static_cast<VpkWriteCtx *>(userdata);
    size_t bytes = size * nmemb;
    if (!ctx || ctx->fd < 0 || !ctx->ok || ctx->written + bytes > 64ULL * 1024ULL * 1024ULL) {
        if (ctx) ctx->ok = false;
        return 0;
    }
    const uint8_t *p = static_cast<const uint8_t *>(ptr);
    for (size_t i = 0; i < bytes && ctx->written + i < 4; i++) {
        ctx->hdr[ctx->written + i] = p[i];
    }
    SceSSize wr = sceIoWrite(ctx->fd, ptr, static_cast<SceSize>(bytes));
    if (wr != static_cast<SceSSize>(bytes)) {
        ctx->ok = false;
        return 0;
    }
    ctx->written += bytes;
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

bool NetDownloader::downloadToMemory(const std::string &url, std::vector<uint8_t> &out, long *out_http, int *out_curl) {
    out.clear();
    if (out_http) *out_http = 0;
    if (out_curl) *out_curl = 0;
    CURL *curl = curl_easy_init();
    if (!curl) return false;

    struct curl_slist *hdrs = nullptr;
    if (url.find("api.github.com") != std::string::npos) {
        hdrs = curl_slist_append(hdrs, "Accept: application/vnd.github+json");
        curl_easy_setopt(curl, CURLOPT_HTTPHEADER, hdrs);
    }

    curl_easy_setopt(curl, CURLOPT_URL, url.c_str());
    curl_easy_setopt(curl, CURLOPT_USERAGENT, "BubblixManager/1.03");
    curl_easy_setopt(curl, CURLOPT_SSL_VERIFYPEER, 0L);
    curl_easy_setopt(curl, CURLOPT_SSL_VERIFYHOST, 0L);
    curl_easy_setopt(curl, CURLOPT_SSLVERSION, CURL_SSLVERSION_TLSv1_2);
    curl_easy_setopt(curl, CURLOPT_FOLLOWLOCATION, 1L);
    curl_easy_setopt(curl, CURLOPT_CONNECTTIMEOUT, 10L);
    curl_easy_setopt(curl, CURLOPT_TIMEOUT, 20L);
    curl_easy_setopt(curl, CURLOPT_WRITEFUNCTION, curlWriteCb);
    curl_easy_setopt(curl, CURLOPT_WRITEDATA, &out);
    if (url.find("api.github.com") == std::string::npos) {
        curl_easy_setopt(curl, CURLOPT_NOPROGRESS, 0L);
        curl_easy_setopt(curl, CURLOPT_XFERINFOFUNCTION, curlXferInfoCb);
        curl_easy_setopt(curl, CURLOPT_XFERINFODATA, this);
    }

    CURLcode res = curl_easy_perform(curl);
    long code = 0;
    curl_easy_getinfo(curl, CURLINFO_RESPONSE_CODE, &code);
    if (out_http) *out_http = code;
    if (out_curl) *out_curl = static_cast<int>(res);
    if (hdrs) curl_slist_free_all(hdrs);
    curl_easy_cleanup(curl);
    return res == CURLE_OK && code >= 200 && code < 300 && !out.empty();
}

bool NetDownloader::downloadToFile(const std::string &url, const std::string &dst_path) {
    sceIoMkdir("ux0:data", 0777);
    sceIoMkdir("ux0:data/Bubblix", 0777);
    std::string tmp_path = dst_path + ".tmp";
    sceIoRemove(tmp_path.c_str());

    VpkWriteCtx ctx;
    ctx.fd = sceIoOpen(tmp_path.c_str(), SCE_O_WRONLY | SCE_O_CREAT | SCE_O_TRUNC, 0777);
    if (ctx.fd < 0) return false;

    CURL *curl = curl_easy_init();
    if (!curl) {
        sceIoClose(ctx.fd);
        sceIoRemove(tmp_path.c_str());
        return false;
    }

    curl_easy_setopt(curl, CURLOPT_URL, url.c_str());
    curl_easy_setopt(curl, CURLOPT_USERAGENT, "BubblixManager/1.03");
    curl_easy_setopt(curl, CURLOPT_SSL_VERIFYPEER, 0L);
    curl_easy_setopt(curl, CURLOPT_SSL_VERIFYHOST, 0L);
    curl_easy_setopt(curl, CURLOPT_SSLVERSION, CURL_SSLVERSION_TLSv1_2);
    curl_easy_setopt(curl, CURLOPT_FOLLOWLOCATION, 1L);
    curl_easy_setopt(curl, CURLOPT_CONNECTTIMEOUT, 12L);
    curl_easy_setopt(curl, CURLOPT_TIMEOUT, 180L);
    curl_easy_setopt(curl, CURLOPT_WRITEFUNCTION, curlWriteFileCb);
    curl_easy_setopt(curl, CURLOPT_WRITEDATA, &ctx);
    curl_easy_setopt(curl, CURLOPT_NOPROGRESS, 0L);
    curl_easy_setopt(curl, CURLOPT_XFERINFOFUNCTION, curlXferInfoCb);
    curl_easy_setopt(curl, CURLOPT_XFERINFODATA, this);

    CURLcode res = curl_easy_perform(curl);
    long code = 0;
    curl_easy_getinfo(curl, CURLINFO_RESPONSE_CODE, &code);
    curl_easy_cleanup(curl);
    sceIoClose(ctx.fd);

    bool valid = (res == CURLE_OK && code >= 200 && code < 300 && ctx.ok &&
                  ctx.written > 65536ULL &&
                  ctx.hdr[0] == 0x50 && ctx.hdr[1] == 0x4B && ctx.hdr[2] == 0x03 && ctx.hdr[3] == 0x04);
    if (!valid) {
        sceIoRemove(tmp_path.c_str());
        return false;
    }
    sceIoRemove(dst_path.c_str());
    if (sceIoRename(tmp_path.c_str(), dst_path.c_str()) < 0) {
        sceIoRemove(tmp_path.c_str());
        return false;
    }
    return true;
}

void NetDownloader::runUpdateCheck() {
    std::vector<uint8_t> raw;
    AppUpdateInfo info;
    info.checked = true;
    if (downloadToMemory(upd_api_url_, raw)) {
        std::string json(reinterpret_cast<const char *>(raw.data()), raw.size());
        std::string tag;
        if (extractJsonStringAt(json, "tag_name", 0, tag) && !tag.empty()) {
            info.check_ok = true;
            info.latest_version = tag;
            extractJsonStringAt(json, "name", 0, info.release_name);
            extractJsonStringAt(json, "body", 0, info.changelog);
            info.vpk_url = extractVpkAssetUrl(json);
            info.update_available = isRemoteVersionNewer(tag, upd_cur_ver_);
        } else {
            info.error_msg = I18n::tr(StrKey::OP_FAILED);
        }
    } else {
        info.error_msg = I18n::tr(StrKey::OP_FAILED);
    }

    sceKernelLockMutex(upd_mutex_, 1, nullptr);
    upd_result_ = info;
    upd_done_ = true;
    if (upd_progress_) {
        upd_progress_->current = 1;
        upd_progress_->fraction = 1.0f;
        upd_progress_->active = false;
        upd_progress_->success = info.check_ok;
        if (info.check_ok && info.update_available) {
            upd_progress_->show_modal = false;
            upd_progress_->finished = false;
        } else {
            upd_progress_->finished = true;
            upd_progress_->status_msg = info.check_ok ? I18n::tr(StrKey::UPDATE_UP_TO_DATE) : info.error_msg;
        }
    }
    upd_busy_ = false;
    sceKernelUnlockMutex(upd_mutex_, 1);
}

void NetDownloader::runDownload() {
    if (job_kind_ == JobKind::UPDATE_VPK) {
        bool ok = downloadToFile(vpk_url_, vpk_dst_path_);
        sceKernelLockMutex(mutex_, 1, nullptr);
        done_flag_ = true;
        success_flag_ = ok;
        if (progress_) {
            progress_->active = false;
            progress_->finished = true;
            progress_->success = ok;
            progress_->current = ok ? 1 : 0;
            progress_->fraction = 1.0f;
            progress_->status_msg = ok ? (std::string(I18n::tr(StrKey::OP_DONE)) + " -> " + vpk_dst_path_) : I18n::tr(StrKey::OP_FAILED);
        }
        busy_flag_ = false;
        sceKernelUnlockMutex(mutex_, 1);
        return;
    }

    std::string base = base_url_;
    while (!base.empty() && base.back() == '/') base.pop_back();

    sceIoMkdir("ux0:data", 0777);
    sceIoMkdir("ux0:data/Bubblix", 0777);
    sceIoMkdir("ux0:data/Bubblix/hd_cache", 0777);

    auto existsNonEmpty = [](const std::string &p) -> bool {
        SceIoStat st;
        return sceIoGetstat(p.c_str(), &st) >= 0 && st.st_size > 0;
    };

    auto normalizeId = [](const std::string &raw) -> std::string {
        std::string out;
        for (char c : raw) {
            if (c >= 'a' && c <= 'z') c = static_cast<char>(c - 'a' + 'A');
            if ((c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9')) out.push_back(c);
        }
        return out.empty() ? raw : out;
    };

    int net_state = 0;
    bool net_connected = (sceNetCtlInetGetState(&net_state) >= 0 && net_state == SCE_NETCTL_STATE_CONNECTED);

    auto tryDownloadIcon = [&](const std::string &gid, GameType gtype, const std::string &dst_icon,
                               long &last_http, int &last_curl) -> bool {
        std::string nid = normalizeId(gid);
        std::vector<std::string> urls;
        auto pushUnique = [&](const std::string &u) {
            for (const auto &e : urls) {
                if (e == u) return;
            }
            urls.push_back(u);
        };
        if (gtype == GameType::PS1_PBP) {
            pushUnique(base + "/PS1/" + nid + ".png");
            pushUnique(base + "/PSX/" + nid + ".png");
            if (gid != nid) pushUnique(base + "/PS1/" + gid + ".png");
        } else {
            pushUnique(base + "/PSP/" + nid + ".png");
            if (gid != nid) pushUnique(base + "/PSP/" + gid + ".png");
        }
        pushUnique(base + "/" + nid + "/icon0.png");
        pushUnique(base + "/" + nid + "_icon0.png");
        if (gid != nid) {
            pushUnique(base + "/" + gid + "/icon0.png");
            pushUnique(base + "/" + gid + "_icon0.png");
        }
        std::vector<uint8_t> buf;
        for (const auto &u : urls) {
            long hc = 0;
            int cc = 0;
            if (downloadToMemory(u, buf, &hc, &cc)) {
                if (ImageUtils::convertBoxartToIcon(buf.data(), buf.size(), dst_icon)) {
                    return true;
                }
            } else {
                if (cc != 0) last_curl = cc;
                if (hc != 0) last_http = hc;
            }
        }
        return false;
    };

    auto tryDownloadBg = [&](const std::string &gid, const std::string &dst_bg) -> bool {
        std::string nid = normalizeId(gid);
        std::vector<std::string> urls = {
            base + "/" + nid + "/bg.png",
            base + "/" + nid + "/pic1.png",
            base + "/" + nid + "_bg.png"
        };
        if (gid != nid) {
            urls.push_back(base + "/" + gid + "/bg.png");
            urls.push_back(base + "/" + gid + "/pic1.png");
        }
        std::vector<uint8_t> buf;
        for (const auto &u : urls) {
            if (downloadToMemory(u, buf)) {
                if (ImageUtils::convertAndSaveLiveAreaAsset(buf.data(), buf.size(), dst_bg, 840, 500, true)) {
                    return true;
                }
            }
        }
        return false;
    };

    if (job_kind_ == JobKind::ASSETS_BATCH) {
        int tot = static_cast<int>(batch_targets_.size());
        file_total_ = tot * 2;
        int ok_cnt = 0;
        for (int i = 0; i < tot; i++) {
            const std::string &gid = batch_targets_[i].game_id;
            GameType gtype = batch_targets_[i].type;
            std::string cache_dir = std::string("ux0:data/Bubblix/hd_cache/") + gid;
            sceIoMkdir(cache_dir.c_str(), 0777);
            if (progress_) {
                sceKernelLockMutex(mutex_, 1, nullptr);
                progress_->current = i + 1;
                progress_->current_item = gid;
                sceKernelUnlockMutex(mutex_, 1);
            }
            bool got_any = false;
            long lh = 0;
            int lc = 0;
            file_step_ = i * 2;
            if (!existsNonEmpty(cache_dir + "/icon0.png")) {
                if (tryDownloadIcon(gid, gtype, cache_dir + "/icon0.png", lh, lc)) {
                    got_any = true;
                }
            } else {
                got_any = true;
            }
            file_step_ = i * 2 + 1;
            if (!existsNonEmpty(cache_dir + "/bg.png")) {
                if (tryDownloadBg(gid, cache_dir + "/bg.png")) {
                    got_any = true;
                }
            }
            if (got_any) ok_cnt++;
            if (progress_) {
                progress_->fraction = static_cast<float>(i + 1) / static_cast<float>(tot);
            }
        }
        sceKernelLockMutex(mutex_, 1, nullptr);
        done_flag_ = true;
        success_flag_ = net_connected && (ok_cnt > 0 || tot == 0);
        if (progress_) {
            progress_->active = false;
            progress_->finished = true;
            progress_->success = success_flag_;
            progress_->fraction = 1.0f;
            if (!net_connected) {
                progress_->status_msg = std::string(I18n::tr(StrKey::OP_FAILED)) + " (No Wi-Fi)";
            } else {
                progress_->status_msg = std::string(I18n::tr(StrKey::OP_DONE)) + " (" + std::to_string(ok_cnt) + "/" + std::to_string(tot) + ")";
            }
        }
        busy_flag_ = false;
        sceKernelUnlockMutex(mutex_, 1);
        return;
    }

    std::string cache_dir = std::string("ux0:data/Bubblix/hd_cache/") + game_id_;
    sceIoMkdir(cache_dir.c_str(), 0777);

    bool any_ok = false;
    long last_http = 0;
    int last_curl = 0;

    file_step_ = 0;
    file_total_ = 2;
    if (progress_) {
        sceKernelLockMutex(mutex_, 1, nullptr);
        progress_->current = 1;
        progress_->current_item = game_id_ + " cover";
        sceKernelUnlockMutex(mutex_, 1);
    }
    if (tryDownloadIcon(game_id_, game_type_, cache_dir + "/icon0.png", last_http, last_curl)) {
        any_ok = true;
    }

    file_step_ = 1;
    if (progress_) {
        sceKernelLockMutex(mutex_, 1, nullptr);
        progress_->current = 2;
        progress_->current_item = game_id_ + " bg";
        sceKernelUnlockMutex(mutex_, 1);
    }
    if (tryDownloadBg(game_id_, cache_dir + "/bg.png")) {
        any_ok = true;
    }

    sceKernelLockMutex(mutex_, 1, nullptr);
    done_flag_ = true;
    success_flag_ = any_ok;
    if (progress_) {
        progress_->active = false;
        progress_->finished = true;
        progress_->success = any_ok;
        progress_->fraction = 1.0f;
        if (any_ok) {
            progress_->status_msg = I18n::tr(StrKey::OP_DONE);
        } else if (!net_connected) {
            progress_->status_msg = std::string(I18n::tr(StrKey::OP_FAILED)) + " (No Wi-Fi)";
        } else if (last_curl != 0) {
            progress_->status_msg = std::string(I18n::tr(StrKey::OP_FAILED)) + " (CURL " + std::to_string(last_curl) + ")";
        } else if (last_http > 0) {
            progress_->status_msg = std::string(I18n::tr(StrKey::OP_FAILED)) + " (HTTP " + std::to_string(last_http) + ")";
        } else {
            progress_->status_msg = I18n::tr(StrKey::OP_FAILED);
        }
    }
    busy_flag_ = false;
    sceKernelUnlockMutex(mutex_, 1);
}
