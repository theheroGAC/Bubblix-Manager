#pragma once

#include "types.hpp"
#include <atomic>
#include <curl/curl.h>
#include <psp2/kernel/threadmgr.h>
#include <string>
#include <vector>

struct CoverTarget {
    std::string game_id;
    GameType type = GameType::PSP_ISO;
};

class NetDownloader {
public:
    NetDownloader();
    ~NetDownloader();

    void initNet();
    void termNet();

    void startDownloadAssets(const std::string &game_id, GameType type, const std::string &base_url, OperationProgress *progress);
    void startDownloadMissingBatch(const std::vector<CoverTarget> &targets, const std::string &base_url, OperationProgress *progress);
    void startDownloadUpdateVpk(const std::string &vpk_url, const std::string &dst_path, OperationProgress *progress);
    void startCheckUpdate(const std::string &current_ver, const std::string &api_url, bool silent, OperationProgress *progress);
    bool pollFinished(bool &out_success);
    bool pollUpdateResult(AppUpdateInfo &out_info);
    bool isBusy() const;
    bool isCheckingUpdate() const;

private:
    enum class JobKind {
        NONE = 0,
        ASSETS_ONE,
        ASSETS_BATCH,
        UPDATE_VPK
    };

    static int workerEntry(SceSize args, void *argp);
    static int updateWorkerEntry(SceSize args, void *argp);
    static int curlXferInfoCb(void *clientp, curl_off_t dltotal, curl_off_t dlnow, curl_off_t ultotal, curl_off_t ulnow);
    static size_t curlWriteCb(void *ptr, size_t size, size_t nmemb, void *userdata);
    static size_t curlWriteFileCb(void *ptr, size_t size, size_t nmemb, void *userdata);
    void runDownload();
    void runUpdateCheck();
    bool downloadToMemory(const std::string &url, std::vector<uint8_t> &out, long *out_http = nullptr, int *out_curl = nullptr);
    bool downloadToFile(const std::string &url, const std::string &dst_path);

    bool net_inited_ = false;
    std::vector<uint8_t> net_mem_;
    SceUID mutex_ = -1;
    SceUID thread_ = -1;
    std::atomic<bool> busy_flag_{false};
    JobKind job_kind_ = JobKind::NONE;
    std::string game_id_;
    GameType game_type_ = GameType::PSP_ISO;
    std::string base_url_;
    std::vector<CoverTarget> batch_targets_;
    std::string vpk_url_;
    std::string vpk_dst_path_;
    OperationProgress *progress_ = nullptr;
    bool done_flag_ = false;
    bool success_flag_ = false;
    int file_step_ = 0;
    int file_total_ = 2;

    SceUID upd_mutex_ = -1;
    SceUID upd_thread_ = -1;
    std::atomic<bool> upd_busy_{false};
    bool upd_done_ = false;
    bool upd_silent_ = true;
    std::string upd_cur_ver_;
    std::string upd_api_url_;
    AppUpdateInfo upd_result_;
    OperationProgress *upd_progress_ = nullptr;
};
