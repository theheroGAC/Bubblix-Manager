#pragma once

#include "types.hpp"
#include <psp2/kernel/threadmgr.h>
#include <string>
#include <vector>

class BubbleManager {
public:
    BubbleManager();
    ~BubbleManager();

    bool initPromoter();
    void shutdownPromoter();

    void startCreateOrUpdate(const GameEntry &game, const BubbleConfig &cfg, OperationProgress *progress);
    void startBatchCreate(const std::vector<GameEntry> &targets, OperationProgress *progress);
    void startUninstall(const std::string &title_id, OperationProgress *progress);
    void startBackup(OperationProgress *progress);
    void startRestore(OperationProgress *progress);

    bool pollFinished(bool &out_changed);
    bool isBusy() const;
    static bool launchBubble(const std::string &title_id);
    static bool writeBubbleConfigFile(const BubbleConfig &cfg);
    static bool writeBootBinFile(const std::string &path, const BubbleConfig &cfg);
    static bool readBubbleConfigFile(const std::string &path, BubbleConfig &out_cfg);

private:
    enum class JobType {
        NONE = 0,
        CREATE_ONE,
        BATCH_CREATE,
        UNINSTALL,
        BACKUP,
        RESTORE
    };

    static int workerEntry(SceSize args, void *argp);
    void runWorker();

    std::string allocateNextTitleId();
    bool buildAndPromoteBubble(const GameEntry &game, BubbleConfig &cfg, bool is_update);
    bool writeBubbleDataDirectory(const GameEntry &game, const BubbleConfig &cfg, const std::string &app_root_dir);
    bool updateLiveAreaAssets(const BubbleConfig &cfg, const GameEntry &game);
    bool prepareAssetsDirectory(const GameEntry &game, const BubbleConfig &cfg, const std::string &sce_sys_dir);
    bool makeHeadBin(const std::string &stage_dir, const std::string &title_id);
    bool promotePackageDir(const std::string &stage_dir, const std::string &title_id);
    bool deletePackage(const std::string &title_id);
    void setLastError(const char *stage, int code);

    SceUID mutex_ = -1;
    SceUID thread_ = -1;
    bool paf_loaded_ = false;
    bool promoter_loaded_ = false;
    bool promoter_inited_ = false;

    JobType job_type_ = JobType::NONE;
    GameEntry single_game_;
    BubbleConfig single_cfg_;
    std::vector<GameEntry> batch_games_;
    std::string target_title_id_;
    std::string last_error_;
    OperationProgress *progress_ = nullptr;
    bool done_flag_ = false;
    bool changed_flag_ = false;
};
