#include "selection.h"

#include <cmath>
#include <numeric>
#include <unordered_map>

namespace avi {
namespace {

constexpr size_t kMaxSteps = 100;

int findRoot(std::vector<int>& parent, int x) {
    while (parent[x] != x) { parent[x] = parent[parent[x]]; x = parent[x]; }
    return x;
}

// Triangles that share a UV coordinate inside the same submesh form one part, as in Avi Tools. A mesh without UVs
// falls back to shared vertices, so it still splits into its connected pieces.
std::vector<int> computeIslands(const MeshGeometry& g) {
    int n = g.triangleCount;
    std::vector<int> parent(n);
    std::iota(parent.begin(), parent.end(), 0);
    auto unite = [&](int a, int b) {
        int ra = findRoot(parent, a), rb = findRoot(parent, b);
        if (ra != rb) parent[ra] = rb;
    };

    int submeshes = g.submeshStart ? g.submeshCount : 1;
    std::unordered_map<uint64_t, int> first;
    first.reserve(size_t(n) * 2);
    for (int s = 0; s < submeshes; s++) {
        first.clear();
        int begin = g.submeshStart ? g.submeshStart[s] : 0;
        int end = g.submeshStart ? g.submeshStart[s + 1] : n;
        for (int t = begin; t < end && t < n; t++) {
            for (int k = 0; k < 3; k++) {
                uint32_t v = g.indices[t * 3 + k];
                uint64_t key;
                if (g.uvs) {
                    // Same 1/262144 rounding as Avi Tools, so seams split exactly where they do there.
                    auto q = [](float f) { return uint64_t(uint32_t(int32_t(std::lround(double(f) * 262144.0)))); };
                    key = (q(g.uvs[v * 2]) << 32) | q(g.uvs[v * 2 + 1]);
                } else {
                    key = v;
                }
                auto it = first.find(key);
                if (it == first.end()) first.emplace(key, t);
                else unite(t, it->second);
            }
        }
    }
    std::vector<int> islands(n);
    for (int t = 0; t < n; t++) islands[t] = findRoot(parent, t);
    return islands;
}

}  // namespace

void Selection::reset(const std::vector<MeshGeometry>& meshes) {
    std::lock_guard<std::recursive_mutex> l(mutex_);
    meshes_ = meshes;
    islands_.assign(meshes.size(), {});
    state_.meshSelected.assign(meshes.size(), 0);
    state_.meshHidden.assign(meshes.size(), 0);
    state_.polygons.assign(meshes.size(), {});
    undo_.clear();
    redo_.clear();
    group_ = 0;
    version_++;
}

template <class F>
void Selection::change(F&& f) {
    std::lock_guard<std::recursive_mutex> l(mutex_);
    State before = state_;
    f();
    if (state_ == before) return;
    version_++;
    if (group_ > 0) return;  // endGroup records the whole group
    undo_.push_back({std::move(before), state_});
    if (undo_.size() > kMaxSteps) undo_.erase(undo_.begin());
    redo_.clear();
}

void Selection::beginGroup() {
    std::lock_guard<std::recursive_mutex> l(mutex_);
    if (group_++ == 0) groupBefore_ = state_;
}

void Selection::endGroup() {
    std::lock_guard<std::recursive_mutex> l(mutex_);
    if (group_ == 0 || --group_ > 0) return;
    if (groupBefore_ == state_) return;
    undo_.push_back({std::move(groupBefore_), state_});
    if (undo_.size() > kMaxSteps) undo_.erase(undo_.begin());
    redo_.clear();
}

bool Selection::canUndo() const { std::lock_guard<std::recursive_mutex> l(mutex_); return !undo_.empty(); }
bool Selection::canRedo() const { std::lock_guard<std::recursive_mutex> l(mutex_); return !redo_.empty(); }

void Selection::undo() {
    std::lock_guard<std::recursive_mutex> l(mutex_);
    if (undo_.empty() || group_ > 0) return;
    Step s = std::move(undo_.back());
    undo_.pop_back();
    state_ = s.before;
    redo_.push_back(std::move(s));
    version_++;
}

void Selection::redo() {
    std::lock_guard<std::recursive_mutex> l(mutex_);
    if (redo_.empty() || group_ > 0) return;
    Step s = std::move(redo_.back());
    redo_.pop_back();
    state_ = s.after;
    undo_.push_back(std::move(s));
    version_++;
}

uint64_t Selection::version() const { std::lock_guard<std::recursive_mutex> l(mutex_); return version_; }

// ------------------------------------------------------------------ meshes

bool Selection::meshSelected(int m) const {
    std::lock_guard<std::recursive_mutex> l(mutex_);
    return validMesh(m) && state_.meshSelected[m];
}

bool Selection::meshHidden(int m) const {
    std::lock_guard<std::recursive_mutex> l(mutex_);
    return validMesh(m) && state_.meshHidden[m];
}

bool Selection::anyMeshSelected() const {
    std::lock_guard<std::recursive_mutex> l(mutex_);
    for (auto v : state_.meshSelected) if (v) return true;
    return false;
}

bool Selection::anyMeshHidden() const {
    std::lock_guard<std::recursive_mutex> l(mutex_);
    for (auto v : state_.meshHidden) if (v) return true;
    return false;
}

void Selection::selectOnlyMesh(int m) {
    change([&] {
        for (auto& v : state_.meshSelected) v = 0;
        if (validMesh(m) && !state_.meshHidden[m]) state_.meshSelected[m] = 1;
    });
}

void Selection::setMesh(int m, bool select) {
    if (!validMesh(m)) return;
    change([&] { state_.meshSelected[m] = select && !state_.meshHidden[m] ? 1 : 0; });
}

void Selection::clearMeshes() {
    change([&] { for (auto& v : state_.meshSelected) v = 0; });
}

void Selection::hideSelectedMeshes() {
    change([&] {
        for (size_t i = 0; i < state_.meshSelected.size(); i++) {
            if (!state_.meshSelected[i]) continue;
            state_.meshHidden[i] = 1;
            state_.meshSelected[i] = 0;
            state_.polygons[i].clear();  // like Avi Tools, hidden polygons never stay selected
        }
    });
}

void Selection::unhideAllMeshes() {
    change([&] { for (auto& v : state_.meshHidden) v = 0; });
}

// ------------------------------------------------------------------ polygons

const std::vector<int>& Selection::islands(int m) {
    auto& is = islands_[m];
    if (is.empty() && meshes_[m].triangleCount > 0) is = computeIslands(meshes_[m]);
    return is;
}

int Selection::islandOf(int m, int t) {
    std::lock_guard<std::recursive_mutex> l(mutex_);
    if (!validMesh(m) || t < 0 || t >= meshes_[m].triangleCount) return -1;
    return islands(m)[t];
}

std::vector<uint8_t>& Selection::writable(int m) {
    auto& p = state_.polygons[m];
    if (p.empty()) p.assign(size_t(meshes_[m].triangleCount), 0);
    return p;
}

bool Selection::triangleSelected(int m, int t) const {
    std::lock_guard<std::recursive_mutex> l(mutex_);
    if (!validMesh(m)) return false;
    auto& p = state_.polygons[m];
    return t >= 0 && t < int(p.size()) && p[t];
}

bool Selection::anyPolygonSelected() const {
    std::lock_guard<std::recursive_mutex> l(mutex_);
    for (auto& p : state_.polygons)
        for (auto v : p) if (v) return true;
    return false;
}

std::vector<uint8_t> Selection::polygonMask(int m) const {
    std::lock_guard<std::recursive_mutex> l(mutex_);
    if (!validMesh(m)) return {};
    for (auto v : state_.polygons[m]) if (v) return state_.polygons[m];
    return {};
}

void Selection::setIsland(int m, int t, bool select) {
    std::lock_guard<std::recursive_mutex> l(mutex_);
    if (!validMesh(m) || t < 0 || t >= meshes_[m].triangleCount) return;
    if (select && state_.meshHidden[m]) return;
    const auto& is = islands(m);
    int id = is[t];
    change([&] {
        auto& p = writable(m);
        for (size_t i = 0; i < p.size(); i++) if (is[i] == id) p[i] = select ? 1 : 0;
        bool any = false;
        for (auto v : p) if (v) { any = true; break; }
        if (!any) p.clear();  // keep "nothing selected" in one shape, so undo compares equal
    });
}

void Selection::clearPolygons() {
    change([&] { for (auto& p : state_.polygons) p.clear(); });
}

void Selection::selectAllPolygons() {
    change([&] {
        for (size_t m = 0; m < meshes_.size(); m++) {
            if (state_.meshHidden[m] || meshes_[m].triangleCount == 0) { state_.polygons[m].clear(); continue; }
            state_.polygons[m].assign(size_t(meshes_[m].triangleCount), 1);
        }
    });
}

void Selection::invertPolygons() {
    change([&] {
        for (size_t m = 0; m < meshes_.size(); m++) {
            if (state_.meshHidden[m]) continue;
            auto& p = writable(int(m));
            bool any = false;
            for (auto& v : p) { v = v ? 0 : 1; any |= v != 0; }
            if (!any) p.clear();
        }
    });
}

}  // namespace avi
