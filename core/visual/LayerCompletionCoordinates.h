#ifndef LayerCompletionCoordinatesH
#define LayerCompletionCoordinatesH

#include "ComplexRect.h"
#include <array>
#include <cstdint>

namespace TVPLayerInternal {

// Copy the disjoint regions before drawing: a draw can invalidate a layer.
// Cap tree walks and only split when the bounding box wastes most of a
// substantial update. Dense animations still get one traversal.
struct SparseGpuUpdates {
    std::array<tTVPRect, 8> rects;
    size_t count = 0;

    bool Collect(const tTVPComplexRect &region) {
        count = 0;
        if(region.GetCount() < 2 || region.GetCount() > int(rects.size()))
            return false;
        const auto area = [](const tTVPRect &r) {
            return int64_t(r.get_width()) * r.get_height();
        };
        const auto bounds = area(region.GetBound());
        if(bounds < 256 * 256)
            return false;
        int64_t dirty = 0;
        auto it = region.GetIterator();
        while(it.Step()) {
            dirty += area(*it);
            if(dirty > bounds / 4)
                return false;
            rects[count++] = *it;
        }
        return true;
    }
};


struct GpuCompletionCoordinates {
    int destinationX;
    int destinationY;
    int parentLeft;
    int parentTop;
    int parentRight;
    int parentBottom;
};

inline GpuCompletionCoordinates ResolveGpuCompletionCoordinates(
    int updateLeft, int updateTop, int updateRight, int updateBottom,
    int layerLeft, int layerTop, bool localDestination) {
    const int parentLeft = updateLeft + layerLeft;
    const int parentTop = updateTop + layerTop;
    return {localDestination ? updateLeft : parentLeft,
            localDestination ? updateTop : parentTop,
            parentLeft,
            parentTop,
            updateRight + layerLeft,
            updateBottom + layerTop};
}

} // namespace TVPLayerInternal

#endif
