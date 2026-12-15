#pragma once

#include <string>

class tTVPLayerManager;

// Builds a JSON snapshot of the live primary layer subtree.
std::string TVPBuildLayerAccessibilityTreeJson(tTVPLayerManager *manager);
