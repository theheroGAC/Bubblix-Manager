#pragma once

#include "types.hpp"

class TaihenSetup {
public:
    static TaihenStatus checkAndInstall(bool auto_install_abm = true);
    static TaihenStatus applyAction(AdrPatchAction action);
};
