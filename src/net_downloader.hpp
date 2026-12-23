#pragma once

#include "types.hpp"
#include <curl/curl.h>
#include <psp2/kernel/threadmgr.h>
#include <string>
#include <vector>

class NetDownloader {
public:
    NetDownloader();
    ~NetDownloader();

    void initNet();
    void termNet();

    void startDownloadAssets(const std::string &game_id, const std::string &base_url, OperationProgress *progress);
    void startDownloadMissingBatch(const std::vector<std::string> &game_ids, const std::string &base_url, OperationProgress *progress);
    bool pollFinished(bool &out_success);
    bool isBusy() const;

private:
    static int workerEntry(SceSize args, void *argp);
    static int curlXferInfoCb(void *clientp, curl_off_t dltotal, curl_off_t dlnow, curl_off_t ultotal, curl_off_t ulnow);
    static size_t curlWriteCb(void *ptr, size_t size, size_t nmemb, void *userdata);
    void runDownload();
    bool downloadToMemory(const std::string &url, std::vector<uint8_t> &out);

    bool net_inited_ = false;
    std::vector<uint8_t> net_mem_;
    SceUID mutex_ = -1;
    SceUID thread_ = -1;
    std::string game_id_;
    std::string base_url_;
    bool batch_mode_ = false;
    std::vector<std::string> batch_ids_;
    OperationProgress *progress_ = nullptr;
    bool done_flag_ = false;
    bool success_flag_ = false;
    int file_step_ = 0;
    int file_total_ = 2;
};
