// Shared ViceHook bone-override slot allocator.
// Upstream ViceHook (src/pose.cpp) caps simultaneous active (ped, boneTag) entries at 64 globally.
// We reserve up to kMaxManaged = 56 slots so other plugins retain headroom, prioritizing:
//   0 = Player Jiggle, 1 = Player Facial, 2 = Nearby NPC Facial, 3 = Nearby NPC Jiggle.
#pragma once

#include <algorithm>
#include <cstdint>
#include <vector>

#include "vh_ext.h"

namespace bone_budget {

constexpr int kMaxManaged = 56;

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
// during a tick, sort by priority + camera distance, evict dropped slots cleanly, and commit up to
// kMaxManaged overrides.
class Allocator {
public:
    void beginFrame() { pending_.clear(); }

    void submit(const Request& r) {
        if (!r.ped.valid() || r.boneTag == 0 || (!r.hasRot && !r.hasXform)) return;
        // Merge multiple requests touching the same (ped, boneTag) (e.g. rotation + transform).
        for (Request& ex : pending_) {
            if (ex.ped == r.ped && ex.boneTag == r.boneTag) {
                if (static_cast<int>(r.priority) < static_cast<int>(ex.priority)) ex.priority = r.priority;
                if (r.hasRot) ex.hasRot = true, ex.rx += r.rx, ex.ry += r.ry, ex.rz += r.rz;
                if (r.hasXform) {
                    ex.hasXform = true;
                    ex.tx += r.tx, ex.ty += r.ty, ex.tz += r.tz;
                    ex.sx *= r.sx, ex.sy *= r.sy, ex.sz *= r.sz;
                }
                return;
            }
        }
        pending_.push_back(r);
    }

    template <typename SetRotFn, typename ClrRotFn, typename SetXformFn, typename ClrXformFn>
    int commit(int maxSlots, SetRotFn setRot, ClrRotFn clrRot, SetXformFn setXform, ClrXformFn clrXform) {
        const int cap = std::clamp(maxSlots, 0, kMaxManaged);
        std::stable_sort(pending_.begin(), pending_.end(), [](const Request& a, const Request& b) {
            if (a.priority != b.priority) return static_cast<int>(a.priority) < static_cast<int>(b.priority);
            return a.distanceSq < b.distanceSq;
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
    }

    int activeCount() const { return static_cast<int>(active_.size()); }

private:
    const Request* findPending(Ped ped, int tag) const {
        for (const Request& r : pending_)
            if (r.ped == ped && r.boneTag == tag) return &r;
        return nullptr;
    }

    std::vector<Request> pending_;
    std::vector<ActiveSlot> active_;
};

inline Allocator& shared() {
    static Allocator a;
    return a;
}

}  // namespace bone_budget
