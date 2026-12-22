// Shared ViceHook bone-override slot allocator with dynamic activity-ranked LOD multiplexing.
// Upstream ViceHook (src/pose.cpp) caps simultaneous active (ped, boneTag) entries at 64 globally.
// VicePeds defaults to kDefaultManaged = 56 (configurable up to kHardCap = 256 for custom ViceHook builds),
// prioritizing: 0 = Player Jiggle, 1 = Player Facial, 2 = Nearby NPC Facial, 3 = Nearby NPC Jiggle,
// and ranking within each tier by camera distance + motion activity score so visibly moving chains win slots.
#pragma once

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <vector>

#include "vh_ext.h"

namespace bone_budget {

constexpr int kMaxManaged = 56;
constexpr int kHardCap = 256;

enum class Priority : int {
    PlayerJiggle = 0,
    PlayerFacial = 1,
    NpcFacial = 2,
    NpcJiggle = 3,
};

struct Request {
    Ped ped{};
    int boneTag = 0;
    Priority priority = Priority::NpcJiggle;
    float distanceSq = 0.0f;
    float activityScore = 0.0f;  // higher = more visibly active (used to rank bones when slots are saturated)
    bool hasRot = false;
    float rx = 0.0f, ry = 0.0f, rz = 0.0f;
    bool hasXform = false;
    float tx = 0.0f, ty = 0.0f, tz = 0.0f;
    float sx = 1.0f, sy = 1.0f, sz = 1.0f;
};

struct ActiveSlot {
    Ped ped{};
    int boneTag = 0;
    bool hasRot = false;
    bool hasXform = false;
};

// Frame-buffered priority scheduler: collect all bone override requests from jiggle + facial
// during a tick, sort by priority + camera distance + motion activity, evict dropped slots cleanly,
// and commit up to maxSlots overrides.
class Allocator {
public:
    void beginFrame() {
        pending_.clear();
        submittedCount_ = 0;
    }

    void submit(const Request& r) {
        if (!r.ped.valid() || r.boneTag == 0 || (!r.hasRot && !r.hasXform)) return;
        ++submittedCount_;
        const float act = r.activityScore > 0.0f
            ? r.activityScore
            : (std::fabs(r.rx) + std::fabs(r.ry) + std::fabs(r.rz) + (std::fabs(r.tx) + std::fabs(r.ty) + std::fabs(r.tz)) * 120.0f);
        // Merge multiple requests touching the same (ped, boneTag) (e.g. rotation + transform).
        for (Request& ex : pending_) {
            if (ex.ped == r.ped && ex.boneTag == r.boneTag) {
                if (static_cast<int>(r.priority) < static_cast<int>(ex.priority)) ex.priority = r.priority;
                ex.activityScore = std::max(ex.activityScore, act);
                if (r.hasRot) ex.hasRot = true, ex.rx += r.rx, ex.ry += r.ry, ex.rz += r.rz;
                if (r.hasXform) {
                    ex.hasXform = true;
                    ex.tx += r.tx, ex.ty += r.ty, ex.tz += r.tz;
                    ex.sx *= r.sx, ex.sy *= r.sy, ex.sz *= r.sz;
                }
                return;
            }
        }
        Request copy = r;
        copy.activityScore = act;
        pending_.push_back(copy);
    }

    template <typename SetRotFn, typename ClrRotFn, typename SetXformFn, typename ClrXformFn>
    int commit(int maxSlots, SetRotFn setRot, ClrRotFn clrRot, SetXformFn setXform, ClrXformFn clrXform) {
        const int cap = std::clamp(maxSlots, 0, kHardCap);
        std::stable_sort(pending_.begin(), pending_.end(), [](const Request& a, const Request& b) {
            if (a.priority != b.priority) return static_cast<int>(a.priority) < static_cast<int>(b.priority);
            // Quantize distanceSq into 0.25 m^2 buckets (strict weak ordering); same-ped bones share a bucket
            // and rank cleanly by motion activity score so visibly moving chains win slots.
            const int bucketA = static_cast<int>(std::max(0.0f, a.distanceSq) * 4.0f);
            const int bucketB = static_cast<int>(std::max(0.0f, b.distanceSq) * 4.0f);
            if (bucketA != bucketB) return bucketA < bucketB;
            return a.activityScore > b.activityScore;
        });
        if (static_cast<int>(pending_.size()) > cap) pending_.resize(static_cast<size_t>(cap));

        // Clear previously active entries that are no longer requested (or lost rot/xform).
        for (const ActiveSlot& old : active_) {
            const Request* now = findPending(old.ped, old.boneTag);
            if (!now || !now->hasRot) {
                if (old.hasRot) clrRot(old.ped, old.boneTag);
            }
            if (!now || !now->hasXform) {
                if (old.hasXform) clrXform(old.ped, old.boneTag);
            }
        }

        active_.clear();
        for (const Request& r : pending_) {
            bool okRot = false, okXform = false;
            if (r.hasRot) okRot = setRot(r.ped, r.boneTag, r.rx, r.ry, r.rz);
            if (r.hasXform) {
                const float tx = std::clamp(r.tx, -0.95f, 0.95f);
                const float ty = std::clamp(r.ty, -0.95f, 0.95f);
                const float tz = std::clamp(r.tz, -0.95f, 0.95f);
                const float sx = std::clamp(r.sx, 0.15f, 3.5f);
                const float sy = std::clamp(r.sy, 0.15f, 3.5f);
                const float sz = std::clamp(r.sz, 0.15f, 3.5f);
                okXform = setXform(r.ped, r.boneTag, tx, ty, tz, sx, sy, sz);
            }
            if (okRot || okXform) active_.push_back({r.ped, r.boneTag, okRot, okXform});
        }
        return static_cast<int>(active_.size());
    }

    template <typename ClrRotFn, typename ClrXformFn>
    void clearAll(ClrRotFn clrRot, ClrXformFn clrXform) {
        std::vector<Ped> peds;
        for (const ActiveSlot& s : active_) {
            if (std::find(peds.begin(), peds.end(), s.ped) == peds.end()) peds.push_back(s.ped);
        }
        for (const Ped& p : peds) {
            clrRot(p, 0);
            clrXform(p, 0);
        }
        active_.clear();
        pending_.clear();
        submittedCount_ = 0;
    }

    int activeCount() const { return static_cast<int>(active_.size()); }
    int submittedCount() const { return submittedCount_; }

private:
    const Request* findPending(Ped ped, int tag) const {
        for (const Request& r : pending_)
            if (r.ped == ped && r.boneTag == tag) return &r;
        return nullptr;
    }

    std::vector<Request> pending_;
    std::vector<ActiveSlot> active_;
    int submittedCount_ = 0;
};

inline Allocator& shared() {
    static Allocator a;
    return a;
}

}  // namespace bone_budget
