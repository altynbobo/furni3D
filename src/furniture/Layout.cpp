#include "Layout.h"

#include <algorithm>
#include <cmath>
#include <set>

namespace f3d {

static Zone leafZone() {
    Zone z;
    z.id = newId();
    return z;
}

bool splitZone(Zone& root, const Id& zid, SplitAxis axis, int parts, double at, bool adjustable) {
    Zone* z = root.find(zid);
    if (!z || !z->leaf() || axis == SplitAxis::None || parts < 2) return false;
    const ZoneFill was = z->fill;
    z->split = axis;
    z->fill = ZoneFill::Empty;
    z->kids.clear();
    z->sizes.clear();
    z->dividers.clear();
    for (int i = 0; i < parts; ++i) {
        z->kids.push_back(leafZone());
        z->sizes.push_back({});
        if (i) z->dividers.push_back({true, axis == SplitAxis::Z && adjustable});
    }
    if (at > 0 && parts == 2) z->sizes[0] = {ZoneSize::Kind::Mm, at};
    if (was == ZoneFill::Rod) z->kids.back().fill = ZoneFill::Rod;   // штанга остаётся в верхней части
    return true;
}

bool makeShelves(Zone& root, const Id& zid, int count, bool adjustable) {
    if (count < 1) return false;
    return splitZone(root, zid, SplitAxis::Z, count + 1, -1, adjustable);
}

bool makeDrawers(Zone& root, const Id& zid, int count) {
    Zone* z = root.find(zid);
    if (!z || !z->leaf() || count < 1) return false;
    if (count == 1) { z->fill = ZoneFill::Drawer; return true; }
    splitZone(root, zid, SplitAxis::Z, count);
    for (auto& d : z->dividers) d.panel = false;
    for (auto& k : z->kids) k.fill = ZoneFill::Drawer;
    return true;
}

bool setFill(Zone& root, const Id& zid, ZoneFill fill) {
    Zone* z = root.find(zid);
    if (!z || !z->leaf()) return false;
    z->fill = fill;
    return true;
}

bool clearZone(Zone& root, const Id& zid) {
    Zone* z = root.find(zid);
    if (!z) return false;
    z->split = SplitAxis::None;
    z->kids.clear();
    z->sizes.clear();
    z->dividers.clear();
    z->fill = ZoneFill::Empty;
    return true;
}

static bool isEmptyLeaf(const Zone& z) { return z.leaf() && z.fill == ZoneFill::Empty; }

bool removeDivider(Zone& root, const Id& zid, int k, std::string* why) {
    Zone* z = root.find(zid);
    if (!z || z->leaf() || k < 0 || k + 1 >= int(z->kids.size())) return false;
    Zone& a = z->kids[k];
    Zone& b = z->kids[k + 1];
    const bool sameFill = a.leaf() && b.leaf() && a.fill == b.fill;
    if (!isEmptyLeaf(a) && !isEmptyLeaf(b) && !sameFill) {
        if (why) *why = "Обе соседние ниши заполнены — сначала очистите одну из них";
        return false;
    }
    // остаётся заполненная (или первая), размеры складываются в «остаток»
    const int keep = isEmptyLeaf(a) && !isEmptyLeaf(b) ? k + 1 : k;
    Zone kept = z->kids[keep];
    z->kids[k] = kept;
    z->kids.erase(z->kids.begin() + k + 1);
    z->sizes[k] = {};
    z->sizes.erase(z->sizes.begin() + k + 1);
    z->dividers.erase(z->dividers.begin() + k);
    if (z->kids.size() == 1) {   // деление исчезло — ниша снова лист (или берёт деление единственного ребёнка)
        Zone only = z->kids.front();
        const Id keepId = z->id;
        *z = only;
        z->id = keepId;
    }
    return true;
}

bool setZoneSize(Zone& root, const Id& childId, ZoneSize sz) {
    int idx = -1;
    Zone* p = root.parentOf(childId, &idx);
    if (!p || idx < 0) return false;
    if (sz.kind != ZoneSize::Kind::Rest && sz.value <= 0) return false;
    p->sizes[idx] = sz;
    // хотя бы один участок должен остаться «остатком», иначе сумма не сойдётся с габаритом
    bool anyRest = false;
    for (const auto& s : p->sizes) anyRest |= s.kind == ZoneSize::Kind::Rest;
    if (!anyRest) p->sizes[(idx + 1) % p->sizes.size()] = {};
    return true;
}

bool setDivider(Zone& root, const Id& zid, int k, const Divider& d) {
    Zone* z = root.find(zid);
    if (!z || k < 0 || k >= int(z->dividers.size())) return false;
    z->dividers[k] = d;
    return true;
}

std::vector<Id> zoneIds(const Zone& z) {
    std::vector<Id> out{z.id};
    for (const auto& k : z.kids) {
        auto v = zoneIds(k);
        out.insert(out.end(), v.begin(), v.end());
    }
    return out;
}

void pruneFronts(Assembly& a) {
    const auto ids = zoneIds(a.root);
    const std::set<Id> have(ids.begin(), ids.end());
    for (auto& f : a.fronts)
        f.zones.erase(std::remove_if(f.zones.begin(), f.zones.end(), [&](const Id& z) { return !have.count(z); }), f.zones.end());
    // фасад ящика живёт, пока в нише ящик
    for (auto& f : a.fronts)
        if (f.kind == FrontKind::Drawer && !f.zones.empty()) {
            const Zone* z = a.root.find(f.zones.front());
            if (!z || !z->leaf() || z->fill != ZoneFill::Drawer) f.zones.clear();
        }
    a.fronts.erase(std::remove_if(a.fronts.begin(), a.fronts.end(), [](const Front& f) { return f.zones.empty(); }), a.fronts.end());
}

const Front* frontOf(const Assembly& a, const Id& zid) {
    for (const auto& f : a.fronts)
        if (f.kind != FrontKind::Drawer && std::find(f.zones.begin(), f.zones.end(), zid) != f.zones.end()) return &f;
    return nullptr;
}

const Front* drawerFrontOf(const Assembly& a, const Id& zid) {
    for (const auto& f : a.fronts)
        if (f.kind == FrontKind::Drawer && !f.zones.empty() && f.zones.front() == zid) return &f;
    return nullptr;
}

bool coveredByDoor(const Assembly& a, const Id& zid) {
    for (const auto& f : a.fronts) {
        if (f.kind == FrontKind::Drawer) continue;
        for (const auto& z : f.zones)
            if (const Zone* fz = a.root.find(z); fz && fz->find(zid)) return true;
    }
    return false;
}

std::vector<double> resolveSizes(const std::vector<ZoneSize>& sizes, double avail, std::string* why) {
    std::vector<double> out(sizes.size(), 0);
    double fixed = 0;
    int rest = 0;
    for (size_t i = 0; i < sizes.size(); ++i) {
        switch (sizes[i].kind) {
            case ZoneSize::Kind::Mm: out[i] = sizes[i].value; break;
            case ZoneSize::Kind::Percent: out[i] = avail * sizes[i].value / 100.0; break;
            case ZoneSize::Kind::Rest: ++rest; continue;
        }
        fixed += out[i];
    }
    const double left = avail - fixed;
    if (rest == 0) {
        // все участки заданы — расхождение раскладываем на последний участок
        if (!out.empty()) out.back() += left;
    } else {
        for (size_t i = 0; i < sizes.size(); ++i)
            if (sizes[i].kind == ZoneSize::Kind::Rest) out[i] = left / rest;
    }
    if (why) {
        for (double v : out)
            if (v <= 0) { *why = "Заданные размеры ниш больше доступного места"; break; }
    }
    return out;
}

}  // namespace f3d
