#pragma once

#include <string>

class tTVPLayerManager;

struct TVPLayerA11yOptions {
    bool includeHidden = true;
};

// Builds a JSON snapshot of the live primary layer subtree.
std::string TVPBuildLayerAccessibilityTreeJson(tTVPLayerManager *manager);
std::string TVPBuildLayerAccessibilityTreeJson(
    tTVPLayerManager *manager, const TVPLayerA11yOptions &options);

bool TVPPerformLayerA11yAction(tTVPLayerManager *manager,
                               const std::string &nodeId,
                               const std::string &action,
                               const std::string &arg,
                               std::string &errorOut);
