#include "core/Edges.h"

namespace mm {

PointD moveWithEdges(PointD from, PointD to, const std::vector<RectI>& rects, const EdgeSettings& edges, double scale,
                     EdgeState& st, uint64_t now) {
    if (rects.empty()) return to;
    int target = findContaining(to, rects);
    switch (edges.mode) {
        case EdgeMode::Wrap: {
            if (target >= 0) return to;
            RectI box = unionRect(rects);
            PointD w = to;
            bool wrapped = false;
            if (to.x < box.left) {
                w.x = to.x + box.width();
                wrapped = true;
            } else if (to.x >= box.right) {
                w.x = to.x - box.width();
                wrapped = true;
            }
            if (to.y < box.top) {
                w.y = to.y + box.height();
                wrapped = true;
            } else if (to.y >= box.bottom) {
                w.y = to.y - box.height();
                wrapped = true;
            }
            if (!wrapped) return confinePoint(from, to, rects);  // a gap between displays
            // Irregular layouts: the nearest point that exists on the other side.
            return confinePoint(w, w, rects);
        }
        case EdgeMode::Sticky: {
            int source = findContaining(from, rects);
            if (now - st.lastTick > 500) st.push = 0.0;
            if (source >= 0 && target >= 0 && target != source) {
                const RectI& r = rects[static_cast<size_t>(source)];
                st.push += distanceToRect(to, r);
                st.lastTick = now;
                double need = edges.stickyDistance * (scale > 0.0 ? scale : 1.0);
                if (st.push >= need) {
                    st.push = 0.0;
                    return to;
                }
                return clampToRect(to, r);
            }
            return confinePoint(from, to, rects);
        }
        case EdgeMode::Normal:
            break;
    }
    return confinePoint(from, to, rects);
}

}  // namespace mm
