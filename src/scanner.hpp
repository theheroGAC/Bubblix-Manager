#pragma once

#include "types.hpp"
#include <psp2/kernel/threadmgr.h>
#include <string>
#include <vector>

class LibraryScanner {
public:
    LibraryScanner();
    ~LibraryScanner();

    bool loadCache(std::vector<GameEntry> &out_games);
    bool saveCache(const std::vector<GameEntry> &games);
    void linkExistingBubbles(std::vector<GameEntry> &games);

    void startAsyncScan(bool full_rescan, OperationProgress *progress, bool show_modal = true);
    bool pollScanResult(std::vector<GameEntry> &out_games);
    bool isScanning() const;

private:
    static int scanThreadEntry(SceSize args, void *argp);
    void runScan();

    SceUID mutex_ = -1;
    SceUID thread_ = -1;
    bool full_rescan_ = false;
    OperationProgress *progress_ = nullptr;
    bool has_result_ = false;
    std::vector<GameEntry> pending_games_;
};
