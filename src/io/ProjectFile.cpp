#include "ProjectFile.h"
#include "furniture/Layout.h"

#include <QDateTime>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QSaveFile>
#include <algorithm>
#include <iterator>
#include <set>

namespace f3d {

namespace {

// форма детали: {"corners":[{"k":"radius","a":50}, …], "bulge":[0,0,30,0]}
QJsonObject contourJson(const PartContour& c) {
    static const char* kinds[] = {"square", "radius", "chamfer", "notch"};
    QJsonArray cs;
    for (const auto& k : c.corners) {
        QJsonObject o{{"k", kinds[int(k.kind)]}};
        if (k.a != 0) o["a"] = k.a;
        if (k.b != 0) o["b"] = k.b;
        cs.append(o);
    }
    QJsonArray bs;
    for (double b : c.bulge) bs.append(b);
    return QJsonObject{{"corners", cs}, {"bulge", bs}};
}
PartContour contourFrom(const QJsonObject& o) {
    PartContour c;
    const QJsonArray cs = o["corners"].toArray();
    for (int i = 0; i < 4 && i < cs.size(); ++i) {
        const QJsonObject x = cs[i].toObject();
        const QString k = x["k"].toString();
        auto& d = c.corners[size_t(i)];
        d.kind = k == "radius" ? CornerShape::Radius : k == "chamfer" ? CornerShape::Chamfer : k == "notch" ? CornerShape::Notch : CornerShape::Square;
        d.a = x["a"].toDouble(); d.b = x["b"].toDouble();
    }
    const QJsonArray bs = o["bulge"].toArray();
    for (int i = 0; i < 4 && i < bs.size(); ++i) c.bulge[size_t(i)] = bs[i].toDouble();
    return c;
}

QString qs(const std::string& s) { return QString::fromStdString(s); }
std::string ss(const QJsonValue& v) { return v.toString().toStdString(); }

const char* kindKey(MaterialKind k) {
    switch (k) {
        case MaterialKind::Chipboard: return "chipboard";
        case MaterialKind::MDF: return "mdf";
        case MaterialKind::HDF: return "hdf";
        case MaterialKind::Plywood: return "plywood";
        case MaterialKind::Solid: return "solid";
        case MaterialKind::HPL: return "hpl";
        case MaterialKind::Veneer: return "veneer";
        case MaterialKind::Glass: return "glass";
        case MaterialKind::Metal: return "metal";
        case MaterialKind::Plastic: return "plastic";
    }
    return "chipboard";
}
MaterialKind kindFromKey(const std::string& s) {
    for (int i = 0; i <= int(MaterialKind::Plastic); ++i)
        if (s == kindKey(MaterialKind(i))) return MaterialKind(i);
    return MaterialKind::Chipboard;
}

QJsonObject placementToJson(const Placement& p) {
    return {{"x", p.x}, {"y", p.y}, {"z", p.z}, {"rotZ", p.rotZ}};
}
Placement placementFromJson(const QJsonObject& o) {
    Placement p;
    p.x = o["x"].toDouble(); p.y = o["y"].toDouble(); p.z = o["z"].toDouble(); p.rotZ = o["rotZ"].toDouble();
    return p;
}
QJsonObject mapToJson(const std::map<std::string, Id>& m) {
    QJsonObject o;
    for (const auto& [k, v] : m) o[qs(k)] = qs(v);
    return o;
}
std::map<std::string, Id> mapFromJson(const QJsonObject& o) {
    std::map<std::string, Id> m;
    for (auto it = o.begin(); it != o.end(); ++it) m[it.key().toStdString()] = it.value().toString().toStdString();
    return m;
}

// FNV-1a 64 по каноническому JSON (без блока integrity) — для обнаружения повреждений.
// ---- чертежи ----
QJsonArray columnsToJson(const std::vector<TableColumn>& cols) {
    QJsonArray a;
    for (const auto& c : cols)
        a.append(QJsonObject{{"key", qs(c.key)}, {"title", qs(c.title)}, {"width", c.width}, {"align", c.align}, {"visible", c.visible}});
    return a;
}
std::vector<TableColumn> columnsFromJson(const QJsonArray& a, const std::vector<TableColumn>& def) {
    if (a.isEmpty()) return def;
    std::vector<TableColumn> out;
    for (const auto& v : a) {
        const QJsonObject o = v.toObject();
        out.push_back({ss(o["key"]), ss(o["title"]), o["width"].toDouble(20), o["align"].toInt(0), o["visible"].toBool(true)});
    }
    return out;
}
const char* paperKey(PaperSize p) {
    switch (p) {
        case PaperSize::A4: return "A4"; case PaperSize::A3: return "A3"; case PaperSize::A2: return "A2";
        case PaperSize::A1: return "A1"; case PaperSize::A0: return "A0"; case PaperSize::Custom: return "custom";
    }
    return "A3";
}
PaperSize paperFromKey(const QString& k) {
    if (k == "A4") return PaperSize::A4;
    if (k == "A2") return PaperSize::A2;
    if (k == "A1") return PaperSize::A1;
    if (k == "A0") return PaperSize::A0;
    if (k == "custom") return PaperSize::Custom;
    return PaperSize::A3;
}
QJsonObject drawingStyleToJson(const DrawingStyle& st) {
    QJsonArray tf;
    for (const auto& f : st.titleFields) tf.append(QJsonObject{{"label", qs(f.label)}, {"value", qs(f.value)}});
    return QJsonObject{{"marginLeft", st.marginLeft}, {"margin", st.margin}, {"fontText", st.fontText}, {"fontTable", st.fontTable},
                       {"fontTitle", st.fontTitle}, {"rowHeight", st.rowHeight}, {"titleWidth", st.titleWidth},
                       {"titleRowHeight", st.titleRowHeight}, {"designer", qs(st.designer)}, {"titleFields", tf},
                       {"specColumns", columnsToJson(st.specColumns)}, {"hardwareColumns", columnsToJson(st.hardwareColumns)}};
}
DrawingStyle drawingStyleFromJson(const QJsonObject& o) {
    DrawingStyle st = defaultDrawingStyle();
    if (o.isEmpty()) return st;
    st.marginLeft = o["marginLeft"].toDouble(st.marginLeft); st.margin = o["margin"].toDouble(st.margin);
    st.fontText = o["fontText"].toDouble(st.fontText); st.fontTable = o["fontTable"].toDouble(st.fontTable);
    st.fontTitle = o["fontTitle"].toDouble(st.fontTitle); st.rowHeight = o["rowHeight"].toDouble(st.rowHeight);
    st.titleWidth = o["titleWidth"].toDouble(st.titleWidth); st.titleRowHeight = o["titleRowHeight"].toDouble(st.titleRowHeight);
    st.designer = ss(o["designer"]);
    if (const QJsonArray tf = o["titleFields"].toArray(); !tf.isEmpty()) {
        st.titleFields.clear();
        for (const auto& v : tf) st.titleFields.push_back({ss(v.toObject()["label"]), ss(v.toObject()["value"])});
    }
    st.specColumns = columnsFromJson(o["specColumns"].toArray(), st.specColumns);
    st.hardwareColumns = columnsFromJson(o["hardwareColumns"].toArray(), st.hardwareColumns);
    return st;
}
QJsonObject sheetToJson(const DrawingSheetDef& d) {
    QJsonObject tv, ov;
    for (const auto& [k, v] : d.titleValues) tv[qs(k)] = qs(v);
    for (const auto& [k, o] : d.overrides) {
        QJsonObject x{{"dx", o.dx}, {"dy", o.dy}};
        if (o.hidden) x["hidden"] = true;
        if (o.hasText) x["text"] = qs(o.text);
        ov[qs(k)] = x;
    }
    static const char* content[] = {"views", "spec", "blank"};
    return QJsonObject{{"id", qs(d.id)}, {"name", qs(d.name)}, {"assembly", qs(d.assemblyId)}, {"content", content[int(d.content)]},
                       {"paper", paperKey(d.paper)}, {"landscape", d.landscape}, {"customW", d.customW}, {"customH", d.customH},
                       {"scale", d.scaleDen}, {"views", int(d.views)}, {"spec", d.showSpec}, {"hardware", d.showHardware},
                       {"titleValues", tv}, {"overrides", ov}};
}
DrawingSheetDef sheetFromJson(const QJsonObject& o) {
    DrawingSheetDef d;
    d.id = ss(o["id"]); d.name = ss(o["name"]); d.assemblyId = ss(o["assembly"]);
    const QString c = o["content"].toString("views");
    d.content = c == "spec" ? SheetContent::Specification : c == "blank" ? SheetContent::Blank : SheetContent::AssemblyViews;
    d.paper = paperFromKey(o["paper"].toString("A3")); d.landscape = o["landscape"].toBool(true);
    d.customW = o["customW"].toDouble(420); d.customH = o["customH"].toDouble(297);
    d.scaleDen = o["scale"].toInt(0); d.views = unsigned(o["views"].toInt(15));
    d.showSpec = o["spec"].toBool(true); d.showHardware = o["hardware"].toBool(true);
    const QJsonObject tv = o["titleValues"].toObject();
    for (auto it = tv.begin(); it != tv.end(); ++it) d.titleValues[it.key().toStdString()] = it.value().toString().toStdString();
    const QJsonObject ov = o["overrides"].toObject();
    for (auto it = ov.begin(); it != ov.end(); ++it) {
        const QJsonObject x = it.value().toObject();
        ItemOverride io;
        io.dx = x["dx"].toDouble(); io.dy = x["dy"].toDouble(); io.hidden = x["hidden"].toBool(false);
        io.hasText = x.contains("text"); io.text = ss(x["text"]);
        d.overrides[it.key().toStdString()] = io;
    }
    return d;
}

QString checksum(QJsonObject root) {
    root.remove("integrity");
    const QByteArray data = QJsonDocument(root).toJson(QJsonDocument::Compact);
    quint64 h = 1469598103934665603ULL;
    for (char c : data) { h ^= quint8(c); h *= 1099511628211ULL; }
    return QString::number(h, 16).rightJustified(16, '0');
}

}  // namespace


// ---- компоненты: роли деталей, выбор фурнитуры ----
static const char* const kRoleKeys[] = {"side", "top", "bottom", "partition", "shelf", "divider", "back", "plinth", "door",
                                        "drawerFront", "drawerSide", "drawerBack", "drawerBottom", "glass", "rail", "countertop",
                                        "wallPanel", "filler", "appliance", "panel"};
static PartRole roleFromKey(const QString& k) {
    for (int i = 0; i < int(std::size(kRoleKeys)); ++i) if (k == kRoleKeys[i]) return PartRole(i);
    return PartRole::Divider;
}
static const char* const kMotionKeys[] = {"none", "slide", "hingeLeft", "hingeRight", "flapUp", "flapDown"};
static void putChoice(QJsonObject& o, const std::map<std::string, Id>& m) {
    if (!m.empty()) o["hwChoice"] = mapToJson(m);
}

// открытые параметры и смещение вставки компонента
static void putUse(QJsonObject& o, const std::map<std::string, std::string>& params, const std::array<double, 3>* off) {
    if (!params.empty()) {
        QJsonObject p;
        for (const auto& [k, v] : params) p[qs(k)] = qs(v);
        o["cmpParams"] = p;
    }
    if (off && ((*off)[0] != 0 || (*off)[1] != 0 || (*off)[2] != 0)) o["cmpOffset"] = QJsonArray{(*off)[0], (*off)[1], (*off)[2]};
}
static void getUse(const QJsonObject& o, std::map<std::string, std::string>& params, std::array<double, 3>* off) {
    const QJsonObject p = o["cmpParams"].toObject();
    for (auto it = p.begin(); it != p.end(); ++it) params[it.key().toStdString()] = it.value().toString().toStdString();
    if (off) {
        const QJsonArray a = o["cmpOffset"].toArray();
        for (int i = 0; i < 3 && i < a.size(); ++i) (*off)[size_t(i)] = a[i].toDouble();
    }
}

// ---- операции (ручные отверстия) ----
QJsonObject opToJson(const Operation& o) {
    static const char* faces[] = {"A", "B", "UMin", "UMax", "VMin", "VMax"};
    QJsonObject j{{"id", qs(o.id)}, {"type", o.type == OpType::Hole ? "hole" : "groove"}, {"face", faces[int(o.face)]},
                  {"p1", o.p1}, {"p2", o.p2}, {"diameter", o.diameter}, {"depth", o.depth}, {"purpose", qs(o.purpose)}};
    if (o.through) j["through"] = true;
    if (o.type == OpType::Groove)
        for (auto [k, v] : {std::pair<const char*, double>{"offset", o.offset}, {"width", o.width}, {"start", o.start}, {"end", o.end}}) j[k] = v;
    if (o.type == OpType::Groove) j["alongU"] = o.alongU;
    return j;
}
Operation opFromJson(const QJsonObject& j) {
    static const char* faces[] = {"A", "B", "UMin", "UMax", "VMin", "VMax"};
    Operation o;
    o.id = ss(j["id"]);
    o.type = j["type"].toString() == "groove" ? OpType::Groove : OpType::Hole;
    const QString f = j["face"].toString("A");
    for (int k = 0; k < 6; ++k) if (f == faces[k]) o.face = PartFace(k);
    o.p1 = j["p1"].toDouble(); o.p2 = j["p2"].toDouble(); o.diameter = j["diameter"].toDouble(5); o.depth = j["depth"].toDouble(10);
    o.through = j["through"].toBool(false); o.purpose = ss(j["purpose"]);
    o.offset = j["offset"].toDouble(); o.width = j["width"].toDouble(); o.start = j["start"].toDouble(); o.end = j["end"].toDouble();
    o.alongU = j["alongU"].toBool(true);
    return o;
}

QJsonObject zoneToJson(const Zone& z) {
    QJsonObject o{{"id", qs(z.id)}};
    static const char* fills[] = {"empty", "drawer", "rod", "component"};
    if (z.leaf()) {
        if (z.fill != ZoneFill::Empty) o["fill"] = fills[int(z.fill)];
        if (z.fill == ZoneFill::Component) o["component"] = qs(z.componentId);
        putChoice(o, z.hwChoice);
        putUse(o, z.cmpParams, &z.cmpOffset);
        return o;
    }
    o["split"] = z.split == SplitAxis::X ? "x" : "z";
    QJsonArray kids, sizes, divs;
    static const char* kinds[] = {"rest", "mm", "percent"};
    for (const auto& k : z.kids) kids.append(zoneToJson(k));
    for (const auto& sz : z.sizes) sizes.append(QJsonObject{{"kind", kinds[int(sz.kind)]}, {"value", sz.value}});
    for (const auto& d : z.dividers) divs.append(QJsonObject{{"panel", d.panel}, {"adjustable", d.adjustable}});
    o["kids"] = kids; o["sizes"] = sizes; o["dividers"] = divs;
    return o;
}

bool zoneFromJson(const QJsonObject& o, Zone& z, int depth) {
    if (depth > 32) return false;
    z.id = ss(o["id"]);
    if (z.id.empty()) return false;
    const QString f = o["fill"].toString();
    z.fill = f == "drawer" ? ZoneFill::Drawer : f == "rod" ? ZoneFill::Rod : f == "component" ? ZoneFill::Component : ZoneFill::Empty;
    z.componentId = ss(o["component"]);
    z.hwChoice = mapFromJson(o["hwChoice"].toObject());
    getUse(o, z.cmpParams, &z.cmpOffset);
    const QString sp = o["split"].toString();
    if (sp.isEmpty()) return true;
    z.split = sp == "x" ? SplitAxis::X : SplitAxis::Z;
    const QJsonArray kids = o["kids"].toArray(), sizes = o["sizes"].toArray(), divs = o["dividers"].toArray();
    if (kids.size() < 2 || sizes.size() != kids.size() || divs.size() != kids.size() - 1) return false;
    for (const auto& k : kids) {
        Zone c;
        if (!zoneFromJson(k.toObject(), c, depth + 1)) return false;
        z.kids.push_back(c);
    }
    for (const auto& sv : sizes) {
        const QJsonObject x = sv.toObject();
        const QString k = x["kind"].toString();
        z.sizes.push_back({k == "mm" ? ZoneSize::Kind::Mm : k == "percent" ? ZoneSize::Kind::Percent : ZoneSize::Kind::Rest, x["value"].toDouble()});
    }
    for (const auto& dv : divs) {
        const QJsonObject x = dv.toObject();
        z.dividers.push_back({x["panel"].toBool(true), x["adjustable"].toBool(false)});
    }
    return true;
}

QJsonObject methodToJson(const ConstructionMethod& m) {
    return QJsonObject{{"id", qs(m.id)}, {"name", qs(m.name)},
                       {"top", m.top == ConstructionMethod::Mount::Over ? "over" : m.top == ConstructionMethod::Mount::Rails ? "rails" : "between"},
                       {"bottom", m.bottom == ConstructionMethod::Mount::Over ? "under" : "between"},
                       {"back", m.back == ConstructionMethod::Back::Groove ? "groove" : m.back == ConstructionMethod::Back::None ? "none" : "overlay"},
                       {"backInset", m.backInset}, {"backGrooveOffset", m.backGrooveOffset}, {"backGrooveDepth", m.backGrooveDepth},
                       {"backSplit", m.backSplit}, {"backJointGap", m.backJointGap},
                       {"plinth", m.plinth == ConstructionMethod::Plinth::Legs ? "legs" : m.plinth == ConstructionMethod::Plinth::None ? "none" : "panel"},
                       {"plinthHeight", m.plinthHeight}, {"plinthInset", m.plinthInset},
                       {"fronts", m.fronts == ConstructionMethod::Fronts::Inset ? "inset" : "overlay"},
                       {"doorGap", m.doorGap}, {"edgeGap", m.edgeGap}, {"insetReveal", m.insetReveal}, {"doorMaxWidth", m.doorMaxWidth},
                       {"dividerSetback", m.dividerSetback}, {"shelfSetback", m.shelfSetback}, {"shelfSideGap", m.shelfSideGap},
                       {"shelfPitch", m.shelfPitch}, {"drawerHeight", m.drawerHeight}, {"runnerGap", m.runnerGap},
                       {"drawerBoxReduce", m.drawerBoxReduce}, {"drawerGrooveOffset", m.drawerGrooveOffset},
                       {"drawerGrooveWidth", m.drawerGrooveWidth}, {"drawerGrooveDepth", m.drawerGrooveDepth}, {"minZone", m.minZone},
                       {"hardware", mapToJson(m.hardware)}, {"edges", mapToJson(m.edges)}, {"camOutside", m.camOutside}};
}

ConstructionMethod methodFromJson(const QJsonObject& o) {
    ConstructionMethod m;
    auto num = [&](const char* k, double& v) { if (o.contains(k)) v = o[k].toDouble(v); };
    m.id = ss(o["id"]); m.name = ss(o["name"]);
    m.top = o["top"].toString() == "over" ? ConstructionMethod::Mount::Over
          : o["top"].toString() == "rails" ? ConstructionMethod::Mount::Rails : ConstructionMethod::Mount::Between;
    m.bottom = o["bottom"].toString() == "under" ? ConstructionMethod::Mount::Over : ConstructionMethod::Mount::Between;
    const QString b = o["back"].toString(), pl = o["plinth"].toString();
    m.back = b == "groove" ? ConstructionMethod::Back::Groove : b == "none" ? ConstructionMethod::Back::None : ConstructionMethod::Back::Overlay;
    m.plinth = pl == "legs" ? ConstructionMethod::Plinth::Legs : pl == "none" ? ConstructionMethod::Plinth::None : ConstructionMethod::Plinth::Panel;
    m.fronts = o["fronts"].toString() == "inset" ? ConstructionMethod::Fronts::Inset : ConstructionMethod::Fronts::Overlay;
    m.backSplit = o["backSplit"].toBool(true);
    m.camOutside = o["camOutside"].toBool(false);
    num("backInset", m.backInset); num("backGrooveOffset", m.backGrooveOffset); num("backGrooveDepth", m.backGrooveDepth);
    num("backJointGap", m.backJointGap); num("plinthHeight", m.plinthHeight); num("plinthInset", m.plinthInset);
    num("doorGap", m.doorGap); num("edgeGap", m.edgeGap); num("insetReveal", m.insetReveal); num("doorMaxWidth", m.doorMaxWidth);
    num("dividerSetback", m.dividerSetback); num("shelfSetback", m.shelfSetback); num("shelfSideGap", m.shelfSideGap);
    num("shelfPitch", m.shelfPitch); num("drawerHeight", m.drawerHeight); num("runnerGap", m.runnerGap);
    num("drawerBoxReduce", m.drawerBoxReduce); num("drawerGrooveOffset", m.drawerGrooveOffset);
    num("drawerGrooveWidth", m.drawerGrooveWidth); num("drawerGrooveDepth", m.drawerGrooveDepth); num("minZone", m.minZone);
    m.hardware = mapFromJson(o["hardware"].toObject());
    m.edges = mapFromJson(o["edges"].toObject());
    for (const auto& [slot, id] : defaultHardwareSlots())
        if (!m.hardware.count(slot)) m.hardware[slot] = id;
    return m;
}

QJsonObject assemblyToJson(const Assembly& a) {
    QJsonArray params;
    for (const auto& pr : a.params.all()) {
        QJsonObject po{{"name", qs(pr.name)}, {"formula", qs(pr.formula)}, {"unit", qs(pr.unit)},
                       {"label", qs(pr.label)}, {"min", pr.minValue}, {"max", pr.maxValue}};
        if (pr.exposed) po["exposed"] = true;
        if (!pr.category.empty()) po["category"] = qs(pr.category);
        params.append(po);
    }
    QJsonObject ao{{"id", qs(a.id)}, {"name", qs(a.name)}, {"type", a.type == AssemblyType::KitchenRow ? "kitchenRow" : "cabinet"},
                   {"placement", placementToJson(a.placement)}, {"params", params},
                   {"materialSlots", mapToJson(a.materialSlots)}, {"edgeSlots", mapToJson(a.edgeSlots)},
                   {"visible", a.visible}, {"locked", a.locked}, {"mirrored", a.mirrored}};
    if (!a.hiddenParts.empty()) {
        QJsonArray hp;
        for (const auto& h : a.hiddenParts) hp.append(qs(h));
        ao["hiddenParts"] = hp;
    }
    auto edgesJson = [](const std::array<Id, 4>& e) { return QJsonArray{qs(e[0]), qs(e[1]), qs(e[2]), qs(e[3])}; };
    ao["root"] = zoneToJson(a.root);
    {
        QJsonArray fr;
        static const char* kinds[] = {"door", "doorPair", "flap", "drawer", "fixed"};
        static const char* hinges[] = {"auto", "left", "right", "top"};
        for (const auto& f : a.fronts) {
            QJsonArray zs;
            for (const auto& z : f.zones) zs.append(qs(z));
            const FrontLook& L = f.look;
            static const char* ovs[] = {"method", "full", "half", "inset"};
            static const char* ops[] = {"handle", "push", "gola"};
            static const char* ors[] = {"auto", "vertical", "horizontal"};
            static const char* sts[] = {"flat", "milled", "frameGlass", "glass"};
            QJsonObject lo{{"overlay", ovs[int(L.overlay)]}, {"gap", L.gap}, {"edgeGap", L.edgeGap}, {"opening", ops[int(L.opening)]},
                           {"handle", qs(L.handleId)}, {"orient", ors[int(L.orient)]}, {"handleEdge", L.handleEdge},
                           {"handleHeight", L.handleHeight}, {"style", sts[int(L.style)]}, {"material", qs(L.materialId)},
                           {"frame", L.frame}, {"glass", qs(L.glassId)}, {"lift", qs(L.liftId)}};
            if (!L.componentId.empty()) lo["component"] = qs(L.componentId);
            if (!L.hingeId.empty()) lo["hinges"] = qs(L.hingeId);
            putChoice(lo, L.hwChoice);
            putUse(lo, L.cmpParams, nullptr);
            QJsonObject fo{{"id", qs(f.id)}, {"kind", kinds[int(f.kind)]}, {"hinge", hinges[int(f.hinge)]}, {"zones", zs}, {"look", lo}};
            if (f.kind == FrontKind::Drawer) {
                QJsonObject d{{"runner", qs(f.drawer.runnerId)}, {"length", f.drawer.length},
                              {"boxHeight", f.drawer.boxHeight}, {"load", f.drawer.load}};
                if (!f.drawer.componentId.empty()) d["component"] = qs(f.drawer.componentId);
                putChoice(d, f.drawer.hwChoice);
                putUse(d, f.drawer.cmpParams, &f.drawer.cmpOffset);
                fo["drawer"] = d;
            }
            fr.append(fo);
        }
        ao["fronts"] = fr;
    }
    if (!a.methodId.empty()) ao["method"] = qs(a.methodId);
    if (a.module != KitchenModule::None) {
        static const char* mods[] = {"none", "base", "baseDrawers", "sink", "oven", "dishwasher", "corner", "wall", "wallDryer",
                                     "wallHood", "wallCorner", "tall", "fridge", "filler"};
        ao["kitchenModule"] = mods[int(a.module)];
        if (!a.kitchenRow.empty()) ao["kitchenRow"] = qs(a.kitchenRow);
        if (a.moduleH > 0) ao["moduleH"] = a.moduleH;
        if (a.moduleD > 0) ao["moduleD"] = a.moduleD;
    }
    if (a.type == AssemblyType::KitchenRow) {
        QJsonArray b, w;
        for (const auto& id : a.row.base) b.append(qs(id));
        for (const auto& id : a.row.wall) w.append(qs(id));
        ao["row"] = QJsonObject{{"standard", qs(a.row.standardId)}, {"base", b}, {"wall", w}, {"wallStart", a.row.wallStart},
                                {"baseStart", a.row.baseStart}, {"length", a.row.length}, {"countertop", a.row.countertop},
                                {"plinth", a.row.plinth}, {"wallPanel", a.row.wallPanel}, {"counterMaterial", qs(a.row.counterMaterial)}};
    }
    if (!a.carpentry.empty()) {
        static const char* kinds[] = {"butt", "miter", "halfLap", "tenon"};
        QJsonArray cj;
        for (const auto& j : a.carpentry) {
            QJsonObject o{{"id", qs(j.id)}, {"kind", kinds[int(j.kind)]}, {"a", qs(j.a)}, {"b", qs(j.b)}};
            if (j.gap != 0) o["gap"] = j.gap;
            if (j.count != 2) o["count"] = j.count;
            if (j.length != 0) o["length"] = j.length;
            if (j.tenonT != 0) o["tenonT"] = j.tenonT;
            if (j.toolR != 3) o["toolR"] = j.toolR;
            if (j.noTrim) o["noTrim"] = true;
            cj.append(o);
        }
        ao["carpentry"] = cj;
    }
    if (!a.overrides.empty()) {
        QJsonObject pe;
        for (const auto& [k, e] : a.overrides) {
            if (e.empty()) continue;
            QJsonObject o;
            if (!e.materialId.empty()) o["material"] = qs(e.materialId);
            if (e.edgesSet) o["edges"] = edgesJson(e.edges);
            if (e.contourSet) o["contour"] = contourJson(e.contour);
            if (!e.opsAdded.empty()) {
                QJsonArray ops;
                for (const auto& op : e.opsAdded) ops.append(opToJson(op));
                o["opsAdded"] = ops;
            }
            if (!e.opsRemoved.empty()) {
                QJsonArray rem;
                for (const auto& id : e.opsRemoved) rem.append(qs(id));
                o["opsRemoved"] = rem;
            }
            pe[qs(k)] = o;
        }
        ao["overrides"] = pe;
    }
    if (!a.hardwareSlots.empty()) ao["hardwareSlots"] = mapToJson(a.hardwareSlots);
    if (!a.customParts.empty()) {
        static const char* orients[] = {"horizontal", "frontal", "vertical"};
        QJsonArray cp;
        for (const auto& c : a.customParts) {
            QJsonObject x{{"id", qs(c.id)}, {"name", qs(c.name)}, {"orient", orients[int(c.orient)]},
                          {"pos", QJsonArray{c.x0, c.y0, c.z0}}, {"length", c.length}, {"width", c.width},
                          {"material", qs(c.materialId)}, {"edges", edgesJson(c.edges)}};
            if (!c.contour.empty()) x["contour"] = contourJson(c.contour);
            if (c.hasFormula()) {
                QJsonArray f;
                for (const auto& s : c.formula) f.append(qs(s));
                x["formulas"] = f;   // длина, ширина, X, Y, Z
            }
            if (c.roleSet) x["role"] = kRoleKeys[int(c.role)];
            if (c.edgesAuto) x["edgesAuto"] = true;
            if (c.motion != PartMotion::None) x["motion"] = kMotionKeys[int(c.motion)];
            cp.append(x);
        }
        ao["customParts"] = cp;
    }
    if (!a.mates.empty()) {
        QJsonArray ms;
        auto arr = [](const std::array<double, 3>& v) { return QJsonArray{v[0], v[1], v[2]}; };
        for (const auto& m : a.mates)
            ms.append(QJsonObject{{"id", qs(m.id)}, {"part", qs(m.part)}, {"target", qs(m.target)},
                                  {"partPoint", arr(m.pf)}, {"targetPoint", arr(m.tf)}, {"offset", arr(m.off)}});
        ao["mates"] = ms;
    }
    if (a.freeform) {
        QJsonArray hs;
        for (const auto& h : a.hwSlots)
            hs.append(QJsonObject{{"key", qs(h.key)}, {"name", qs(h.name)}, {"category", hwCategoryKey(h.category)}, {"type", h.type},
                                  {"quantity", qs(h.quantity)}, {"default", qs(h.defaultId)}, {"host", qs(h.host)}});
        ao["freeform"] = QJsonObject{{"mount", componentMountKey(a.mount)}, {"design", QJsonArray{a.design[0], a.design[1], a.design[2]}},
                                     {"hardware", hs}};
        putChoice(ao, a.hwChoice);
    }
    if (!a.editsComponent.empty()) ao["editsComponent"] = qs(a.editsComponent);
    if (!a.linkDef.empty()) { ao["linkDef"] = qs(a.linkDef); ao["linkSig"] = qs(a.linkSig); }
    if (!a.jointOverrides.empty()) {
        QJsonObject jo;
        for (const auto& [k, o] : a.jointOverrides) {
            if (o.empty()) continue;
            QJsonObject x{{"type", o.type}, {"def", qs(o.defId)}, {"count", o.count}, {"housing", o.housing}};
            QJsonArray rm;
            for (int r : o.removed) rm.append(r);
            if (!rm.isEmpty()) x["removed"] = rm;
            jo[qs(k)] = x;
        }
        ao["jointOverrides"] = jo;
    }
    return ao;
}

Assembly assemblyFromJson(const QJsonObject& o, Diagnostics& diag) {
    Assembly a;
    a.id = ss(o["id"]); a.name = ss(o["name"]);
    if (o["type"].toString() == "kitchenRow") a.type = AssemblyType::KitchenRow;
    else if (o["type"].toString() != "cabinet")
        diag.add(Severity::Warning, "file.asmType", "Неизвестный тип изделия «" + ss(o["type"]) + "» — открыт как шкаф", a.id);
    a.placement = placementFromJson(o["placement"].toObject());
    for (const auto& pv : o["params"].toArray()) {
        const QJsonObject po = pv.toObject();
        Parameter pr;
        pr.name = ss(po["name"]); pr.formula = ss(po["formula"]); pr.unit = ss(po["unit"]); pr.label = ss(po["label"]);
        pr.minValue = po["min"].toDouble(-1e12); pr.maxValue = po["max"].toDouble(1e12);
        pr.exposed = po["exposed"].toBool(false); pr.category = ss(po["category"]);
        a.params.add(pr);
    }
    a.materialSlots = mapFromJson(o["materialSlots"].toObject());
    a.edgeSlots = mapFromJson(o["edgeSlots"].toObject());
    a.visible = o["visible"].toBool(true); a.locked = o["locked"].toBool(false);
    for (const auto& h : o["hiddenParts"].toArray()) a.hiddenParts.insert(ss(h));
    a.mirrored = o["mirrored"].toBool(false);
    a.hardwareSlots = mapFromJson(o["hardwareSlots"].toObject());   // замены фурнитуры метода
    auto edgesFrom = [](const QJsonArray& e) {
        std::array<Id, 4> r;
        for (int i = 0; i < 4 && i < e.size(); ++i) r[size_t(i)] = ss(e[i]);
        return r;
    };
    if (!o.contains("root")) {
        diag.add(Severity::Error, "file.oldFormat", "Изделие «" + a.name + "» сохранено старой версией (без ниш) — такие файлы не поддерживаются", a.id);
        a.root.id = newId();
    } else if (!zoneFromJson(o["root"].toObject(), a.root, 0)) {
        diag.add(Severity::Error, "file.zone", "Изделие «" + a.name + "»: повреждено дерево ниш — изделие открыто пустым", a.id);
        a.root = Zone{};
        a.root.id = newId();
    }
    for (const auto& fv : o["fronts"].toArray()) {
        const QJsonObject x = fv.toObject();
        Front f;
        f.id = ss(x["id"]);
        const QString k = x["kind"].toString(), h = x["hinge"].toString();
        f.kind = k == "doorPair" ? FrontKind::DoorPair : k == "flap" ? FrontKind::Flap : k == "drawer" ? FrontKind::Drawer : k == "fixed" ? FrontKind::Fixed : FrontKind::Door;
        f.hinge = h == "left" ? HingeSide::Left : h == "right" ? HingeSide::Right : h == "top" ? HingeSide::Top : HingeSide::Auto;
        for (const auto& z : x["zones"].toArray()) f.zones.push_back(ss(z));
        if (x.contains("drawer")) {
            const QJsonObject d = x["drawer"].toObject();
            f.drawer.runnerId = ss(d["runner"]);
            f.drawer.length = d["length"].toDouble(-1);
            f.drawer.boxHeight = d["boxHeight"].toDouble(-1);
            f.drawer.load = d["load"].toDouble(-1);
            f.drawer.componentId = ss(d["component"]);
            f.drawer.hwChoice = mapFromJson(d["hwChoice"].toObject());
            getUse(d, f.drawer.cmpParams, &f.drawer.cmpOffset);
        }
        if (x.contains("look")) {
            const QJsonObject lo = x["look"].toObject();
            FrontLook& L = f.look;
            auto idx = [&](const char* key, std::initializer_list<const char*> names) {
                const QString v = lo[key].toString();
                int i = 0;
                for (const char* n : names) { if (v == n) return i; ++i; }
                return 0;
            };
            L.overlay = FrontLook::Overlay(idx("overlay", {"method", "full", "half", "inset"}));
            L.opening = FrontLook::Opening(idx("opening", {"handle", "push", "gola"}));
            L.orient = FrontLook::Orient(idx("orient", {"auto", "vertical", "horizontal"}));
            L.style = FrontLook::Style(idx("style", {"flat", "milled", "frameGlass", "glass"}));
            L.gap = lo["gap"].toDouble(-1); L.edgeGap = lo["edgeGap"].toDouble(-1);
            L.handleEdge = lo["handleEdge"].toDouble(-1); L.handleHeight = lo["handleHeight"].toDouble(-1);
            L.frame = lo["frame"].toDouble(70);
            L.handleId = ss(lo["handle"]); L.materialId = ss(lo["material"]); L.glassId = ss(lo["glass"]); L.liftId = ss(lo["lift"]);
            L.componentId = ss(lo["component"]);
            L.hingeId = ss(lo["hinges"]);
            L.hwChoice = mapFromJson(lo["hwChoice"].toObject());
            getUse(lo, L.cmpParams, nullptr);
        }
        if (f.id.empty() || f.zones.empty()) { diag.add(Severity::Warning, "file.front", "Повреждённый фасад пропущен", a.id); continue; }
        a.fronts.push_back(f);
    }
    pruneFronts(a);
    a.methodId = ss(o["method"]);
    if (o.contains("kitchenModule")) {
        static const char* mods[] = {"none", "base", "baseDrawers", "sink", "oven", "dishwasher", "corner", "wall", "wallDryer",
                                     "wallHood", "wallCorner", "tall", "fridge", "filler"};
        const QString km = o["kitchenModule"].toString();
        for (int i = 0; i < 14; ++i) if (km == mods[i]) a.module = KitchenModule(i);
        a.kitchenRow = ss(o["kitchenRow"]);
        a.moduleH = o["moduleH"].toDouble(0);
        a.moduleD = o["moduleD"].toDouble(0);
    }
    if (a.type == AssemblyType::KitchenRow) {
        const QJsonObject r = o["row"].toObject();
        a.row.standardId = ss(r["standard"]);
        for (const auto& v : r["base"].toArray()) a.row.base.push_back(ss(v));
        for (const auto& v : r["wall"].toArray()) a.row.wall.push_back(ss(v));
        a.row.wallStart = r["wallStart"].toDouble(0); a.row.baseStart = r["baseStart"].toDouble(0); a.row.length = r["length"].toDouble(0);
        a.row.countertop = r["countertop"].toBool(true); a.row.plinth = r["plinth"].toBool(true); a.row.wallPanel = r["wallPanel"].toBool(true);
        a.row.counterMaterial = ss(r["counterMaterial"]);
    }
    for (const auto& v : o["carpentry"].toArray()) {
        const QJsonObject x = v.toObject();
        CarpentryJoint j;
        j.id = ss(x["id"]);
        if (j.id.empty()) j.id = newId();
        const QString k = x["kind"].toString();
        j.kind = k == "miter" ? CarpentryJoint::Miter : k == "halfLap" ? CarpentryJoint::HalfLap : k == "tenon" ? CarpentryJoint::Tenon : CarpentryJoint::Butt;
        j.a = ss(x["a"]); j.b = ss(x["b"]);
        j.gap = x["gap"].toDouble(0);
        j.count = x["count"].toInt(2);
        j.length = x["length"].toDouble(0);
        j.tenonT = x["tenonT"].toDouble(0);
        j.toolR = x["toolR"].toDouble(3);
        j.noTrim = x["noTrim"].toBool(false);
        a.carpentry.push_back(j);
    }
    const QJsonObject pe = o["overrides"].toObject();
    for (auto it = pe.begin(); it != pe.end(); ++it) {
        const QJsonObject x = it.value().toObject();
        PartOverride e;
        e.materialId = ss(x["material"]);
        e.edgesSet = x.contains("edges");
        if (e.edgesSet) e.edges = edgesFrom(x["edges"].toArray());
        e.contourSet = x.contains("contour");
        if (e.contourSet) e.contour = contourFrom(x["contour"].toObject());
        for (const auto& v : x["opsAdded"].toArray()) e.opsAdded.push_back(opFromJson(v.toObject()));
        for (const auto& v : x["opsRemoved"].toArray()) e.opsRemoved.push_back(ss(v));
        a.overrides[it.key().toStdString()] = e;
    }
    for (const auto& cv : o["customParts"].toArray()) {
        const QJsonObject x = cv.toObject();
        CustomPart c;
        c.id = ss(x["id"]); c.name = ss(x["name"]);
        const QString orr = x["orient"].toString("horizontal");
        c.orient = orr == "vertical" ? PanelOrient::Vertical : orr == "frontal" ? PanelOrient::Frontal : PanelOrient::Horizontal;
        const QJsonArray ps = x["pos"].toArray();
        if (ps.size() == 3) { c.x0 = ps[0].toDouble(); c.y0 = ps[1].toDouble(); c.z0 = ps[2].toDouble(); }
        c.length = x["length"].toDouble(500); c.width = x["width"].toDouble(300);
        c.materialId = ss(x["material"]);
        c.edges = edgesFrom(x["edges"].toArray());
        if (x.contains("contour")) c.contour = contourFrom(x["contour"].toObject());
        const QJsonArray fs = x["formulas"].toArray();
        for (int i = 0; i < 5 && i < fs.size(); ++i) c.formula[size_t(i)] = ss(fs[i]);
        if (x.contains("role")) { c.roleSet = true; c.role = roleFromKey(x["role"].toString()); }
        c.edgesAuto = x["edgesAuto"].toBool(false);
        for (int i = 0; i < 6; ++i) if (x["motion"].toString() == kMotionKeys[i]) c.motion = PartMotion(i);
        a.customParts.push_back(c);
    }
    for (const auto& mv : o["mates"].toArray()) {
        const QJsonObject x = mv.toObject();
        PartMate m;
        m.id = ss(x["id"]); m.part = ss(x["part"]); m.target = ss(x["target"]);
        auto rd = [&](const char* k, std::array<double, 3>& v, bool frac) {
            const QJsonArray q = x[k].toArray();
            if (q.size() != 3) return false;
            for (int i = 0; i < 3; ++i) {
                v[i] = q[i].toDouble();
                if (frac) v[i] = std::clamp(v[i], 0.0, 1.0);
            }
            return true;
        };
        if (m.id.empty() || m.part.empty() || m.target.empty() || !rd("partPoint", m.pf, true) || !rd("targetPoint", m.tf, true)) {
            diag.add(Severity::Warning, "file.mate", "Повреждённая связь «точка к точке» в изделии «" + a.name + "» пропущена", a.id);
            continue;
        }
        rd("offset", m.off, false);
        a.mates.push_back(m);
    }
    if (o.contains("freeform")) {
        const QJsonObject ff = o["freeform"].toObject();
        a.freeform = true;
        a.mount = componentMountFromKey(ss(ff["mount"]));
        const QJsonArray d = ff["design"].toArray();
        for (int i = 0; i < 3 && i < d.size(); ++i) a.design[size_t(i)] = std::max(0.0, d[i].toDouble());
        for (const auto& hv : ff["hardware"].toArray()) {
            const QJsonObject x = hv.toObject();
            HardwareSlot h;
            h.key = ss(x["key"]); h.name = ss(x["name"]); h.category = hwCategoryFromKey(ss(x["category"]));
            h.type = x["type"].toInt(-1); h.quantity = ss(x["quantity"]); h.defaultId = ss(x["default"]); h.host = ss(x["host"]);
            if (h.quantity.empty()) h.quantity = "1";
            if (!h.key.empty()) a.hwSlots.push_back(h);
        }
        a.hwChoice = mapFromJson(o["hwChoice"].toObject());
    }
    a.editsComponent = ss(o["editsComponent"]);
    a.linkDef = ss(o["linkDef"]);
    a.linkSig = ss(o["linkSig"]);
    const QJsonObject jo = o["jointOverrides"].toObject();
    for (auto it = jo.begin(); it != jo.end(); ++it) {
        const QJsonObject x = it.value().toObject();
        JointOverride v;
        v.type = x["type"].toInt(-1); v.defId = ss(x["def"]); v.count = std::max(0, x["count"].toInt(0)); v.housing = x["housing"].toInt(-1);
        for (const auto& r : x["removed"].toArray()) v.removed.insert(r.toInt());
        if (!v.empty()) a.jointOverrides[it.key().toStdString()] = v;
    }
    return a;
}

QJsonObject projectToJson(const Project& p) {
    QJsonObject root;
    root["format"] = kFormatName;
    root["schemaVersion"] = kSchemaVersion;
    root["app"] = "Furni3D 0.1.0";

    QJsonObject info{{"id", qs(p.info.id)}, {"name", qs(p.info.name)}, {"customer", qs(p.info.customer)},
                     {"author", qs(p.info.author)}, {"created", qs(p.info.created)}, {"modified", qs(p.info.modified)},
                     {"units", qs(p.info.units)}};
    root["info"] = info;

    QJsonArray mats;
    for (const auto& m : p.materials)
        mats.append(QJsonObject{{"id", qs(m.id)}, {"name", qs(m.name)}, {"kind", kindKey(m.kind)}, {"thickness", m.thickness},
                                {"decor", qs(m.decor)}, {"color", qs(m.color)}, {"roughness", m.roughness},
                                {"metallic", m.metallic}, {"hasGrain", m.hasGrain}, {"density", m.density},
                                {"pricePerM2", m.pricePerM2}, {"sheetLength", m.sheetLength}, {"sheetWidth", m.sheetWidth}});
    root["materials"] = mats;

    QJsonArray edges;
    static const char* edgeKinds[] = {"pvc", "abs", "melamine", "veneer", "aluminium"};
    for (const auto& e : p.edges)
        edges.append(QJsonObject{{"id", qs(e.id)}, {"name", qs(e.name)}, {"thickness", e.thickness}, {"width", e.width},
                                 {"pricePerM", e.pricePerM}, {"kind", edgeKinds[int(e.kind)]}, {"color", qs(e.color)},
                                 {"premill", e.premill}, {"lengthAllowance", e.lengthAllowance}});
    root["edges"] = edges;

    QJsonArray hw;
    for (const auto& h : p.hardware) {
        QJsonObject prm;
        for (const auto& [k, v] : h.params) prm[qs(k)] = v;
        hw.append(QJsonObject{{"id", qs(h.id)}, {"category", hwCategoryKey(h.category)}, {"brand", qs(h.brand)}, {"series", qs(h.series)},
                              {"article", qs(h.article)}, {"name", qs(h.name)}, {"price", h.price}, {"unit", qs(h.unit)},
                              {"params", prm}, {"lengths", qs(h.lengths)}, {"note", qs(h.note)}, {"verified", h.verified}});
    }
    root["hardware"] = hw;
    QJsonArray methods;
    for (const auto& m : p.methods) methods.append(methodToJson(m));
    root["methods"] = methods;
    QJsonArray ks;
    for (const auto& k : p.kitchenStandards)
        ks.append(QJsonObject{{"id", qs(k.id)}, {"name", qs(k.name)}, {"counterTop", k.counterTop}, {"counterThickness", k.counterThickness},
                              {"counterOverhang", k.counterOverhang}, {"baseDepth", k.baseDepth}, {"plinth", k.plinth},
                              {"plinthInset", k.plinthInset}, {"wallBottom", k.wallBottom}, {"wallHeight", k.wallHeight},
                              {"wallDepth", k.wallDepth}, {"tallHeight", k.tallHeight}, {"wallPanel", k.wallPanel},
                              {"hoodClearance", k.hoodClearance}});
    root["kitchenStandards"] = ks;

    QJsonObject rules;
    for (const auto& [k, r] : p.rules)
        rules[qs(k)] = QJsonObject{{"value", r.value}, {"unit", qs(r.unit)}, {"group", qs(r.group)}, {"description", qs(r.description)}};
    root["rules"] = rules;

    QJsonArray asms;
    for (const auto& a : p.assemblies) asms.append(assemblyToJson(a));
    root["assemblies"] = asms;

    QJsonArray imp;
    for (const auto& o : p.imported)
        imp.append(QJsonObject{{"id", qs(o.id)}, {"name", qs(o.name)}, {"sourceFile", qs(o.sourceFile)},
                               {"placement", placementToJson(o.placement)}, {"color", qs(o.color)}, {"visible", o.visible},
                               {"locked", o.locked}, {"brep", qs(o.brepData)}});
    root["imported"] = imp;

    QJsonArray cams;
    for (const auto& c : p.cameras)
        cams.append(QJsonObject{{"name", qs(c.name)},
                                {"eye", QJsonArray{c.eye[0], c.eye[1], c.eye[2]}},
                                {"center", QJsonArray{c.center[0], c.center[1], c.center[2]}},
                                {"up", QJsonArray{c.up[0], c.up[1], c.up[2]}},
                                {"fov", c.fovDeg}, {"perspective", c.perspective}});
    root["cameras"] = cams;
    if (!p.underlays.empty()) {
        static const char* planes[] = {"floor", "front", "side"};
        QJsonArray us;
        for (const auto& u : p.underlays)
            us.append(QJsonObject{{"id", qs(u.id)}, {"name", qs(u.name)}, {"plane", planes[int(u.plane)]},
                                  {"pos", QJsonArray{u.x, u.y, u.z}}, {"width", u.width}, {"rot", u.rotDeg},
                                  {"opacity", u.opacity}, {"visible", u.visible}, {"px", QJsonArray{u.pxW, u.pxH}},
                                  {"image", QString::fromLatin1(QByteArray(u.image.data(), qsizetype(u.image.size())).toBase64())}});
        root["underlays"] = us;
    }
    QJsonArray guides;
    static const char* planes[] = {"XY", "XZ", "YZ"};
    for (const auto& g : p.guides)
        guides.append(QJsonObject{{"id", qs(g.id)}, {"plane", planes[int(g.plane)]},
                                  {"p", QJsonArray{g.px, g.py, g.pz}}, {"d", QJsonArray{g.dx, g.dy, g.dz}}});
    root["guides"] = guides;
    QJsonArray rooms;
    for (const auto& r : p.rooms) {
        QJsonArray pts;
        for (const auto& q : r.points) pts.append(QJsonArray{q[0], q[1]});
        QJsonArray ops, cols;
        static const char* kinds[] = {"window", "door", "passage"};
        for (const auto& o : r.openings)
            ops.append(QJsonObject{{"id", qs(o.id)}, {"kind", kinds[int(o.kind)]}, {"wall", o.wall}, {"offset", o.offset},
                                   {"width", o.width}, {"height", o.height}, {"sill", o.sill}});
        for (const auto& c : r.columns)
            cols.append(QJsonObject{{"id", qs(c.id)}, {"name", qs(c.name)}, {"x", c.x}, {"y", c.y}, {"w", c.w}, {"d", c.d}});
        rooms.append(QJsonObject{{"id", qs(r.id)}, {"name", qs(r.name)}, {"points", pts}, {"height", r.height},
                                 {"thickness", r.thickness}, {"visible", r.visible}, {"locked", r.locked},
                                 {"openings", ops}, {"columns", cols}});
    }
    root["rooms"] = rooms;
    if (!p.dims.empty()) {
        auto anc = [](const DimAnchor& a) {
            return a.partId.empty() ? QJsonObject{{"world", QJsonArray{a.x, a.y, a.z}}}
                                    : QJsonObject{{"part", qs(a.partId)}, {"f", QJsonArray{a.fx, a.fy, a.fz}}};
        };
        QJsonArray dm;
        for (const auto& d : p.dims) dm.append(QJsonObject{{"id", qs(d.id)}, {"a", anc(d.a)}, {"b", anc(d.b)}, {"axis", d.axis}});
        root["dims"] = dm;
    }
    if (!p.components.empty()) {
        QJsonArray cs;
        for (const auto& c : p.components) {
            QJsonObject o{{"id", qs(c.id)}, {"libFile", qs(c.libFile)}, {"group", qs(c.group)},
                          {"description", qs(c.description)}, {"body", assemblyToJson(c.body)}};
            if (c.linked) o["linked"] = true;
            cs.append(o);
        }
        root["components"] = cs;
    }
    if (!p.drawings.empty()) {
        QJsonArray dr;
        for (const auto& d : p.drawings) dr.append(sheetToJson(d));
        root["drawings"] = dr;
    }
    root["drawingStyle"] = drawingStyleToJson(p.drawingStyle);
    root["render"] = QJsonObject{{"quality", p.render.quality}, {"exposure", p.render.exposure},
                                 {"shadows", p.render.shadows}, {"width", p.render.outWidth}, {"height", p.render.outHeight}};

    root["integrity"] = QJsonObject{{"assemblies", int(p.assemblies.size())}, {"checksum", checksum(root)}};
    return root;
}

bool migrateProjectJson(QJsonObject& root, Diagnostics& diag) {
    int v = root.contains("schemaVersion") ? root["schemaVersion"].toInt() : 0;
    if (v > kSchemaVersion) {
        diag.add(Severity::Error, "file.newer",
                 "Файл создан более новой версией программы (схема " + std::to_string(v) + ", поддерживается до " +
                     std::to_string(kSchemaVersion) + ")");
        return false;
    }
    // Схема 2 — изделия на дереве ниш. Файлы схем 0–1 (жёсткий шаблон секций) не поддерживаются.
    if (v < 2) {
        diag.add(Severity::Error, "file.oldFormat",
                 "Файл сохранён старой версией Furni3D (схема " + std::to_string(v) +
                     "): изделия в нём построены по шаблону секций, а не по нишам. Такие файлы не открываются — создайте проект заново");
        return false;
    }
    // Схема 0 — формат первого черновика: параметры сборки — объект «имя: значение»,
    // правила — «имя: число», нет блока integrity.
    if (v == 0) {
        QJsonArray asms = root["assemblies"].toArray();
        for (int i = 0; i < asms.size(); ++i) {
            QJsonObject a = asms[i].toObject();
            if (a["params"].isObject()) {
                QJsonArray params;
                const QJsonObject po = a["params"].toObject();
                for (auto it = po.begin(); it != po.end(); ++it)
                    params.append(QJsonObject{{"name", it.key()},
                                              {"formula", it.value().isString() ? it.value().toString()
                                                                                : QString::number(it.value().toDouble(), 'g', 12)},
                                              {"unit", ""}, {"label", it.key()}, {"min", -1e12}, {"max", 1e12}});
                a["params"] = params;
            }
            if (!a.contains("type")) a["type"] = "cabinet";
            asms[i] = a;
        }
        root["assemblies"] = asms;
        QJsonObject rules = root["rules"].toObject();
        for (auto it = rules.begin(); it != rules.end(); ++it)
            if (it.value().isDouble()) it.value() = QJsonObject{{"value", it.value().toDouble()}};
        root["rules"] = rules;
        root["schemaVersion"] = 1;
        diag.add(Severity::Info, "file.migrated", "Проект преобразован из схемы 0 в схему 1");
        v = 1;
    }
    return true;
}

bool projectFromJson(QJsonObject root, Project& out, Diagnostics& diag) {
    if (root["format"].toString() != kFormatName && root.contains("format")) {
        diag.add(Severity::Error, "file.format", "Это не файл проекта Furni3D");
        return false;
    }
    if (root.contains("integrity")) {
        const QString stored = root["integrity"].toObject()["checksum"].toString();
        if (!stored.isEmpty() && stored != checksum(root))
            diag.add(Severity::Warning, "file.checksum",
                     "Контрольная сумма не совпадает: файл изменён вне программы или повреждён. Проверьте проект.");
    }
    if (!migrateProjectJson(root, diag)) return false;

    Project p;
    const QJsonObject info = root["info"].toObject();
    p.info.id = ss(info["id"]); p.info.name = ss(info["name"]); p.info.customer = ss(info["customer"]);
    p.info.author = ss(info["author"]); p.info.created = ss(info["created"]); p.info.modified = ss(info["modified"]);
    p.info.units = info.contains("units") ? ss(info["units"]) : "mm";
    if (p.info.id.empty()) p.info.id = newId();

    for (const auto& v : root["materials"].toArray()) {
        const QJsonObject o = v.toObject();
        Material m;
        m.id = ss(o["id"]); m.name = ss(o["name"]); m.kind = kindFromKey(ss(o["kind"]));
        m.thickness = o["thickness"].toDouble(16); m.decor = ss(o["decor"]); m.color = o["color"].toString("#d8d4cc").toStdString();
        m.roughness = o["roughness"].toDouble(0.6); m.metallic = o["metallic"].toDouble(0); m.hasGrain = o["hasGrain"].toBool();
        m.density = o["density"].toDouble(650); m.pricePerM2 = o["pricePerM2"].toDouble();
        m.sheetLength = o["sheetLength"].toDouble(2800); m.sheetWidth = o["sheetWidth"].toDouble(2070);
        p.materials.push_back(m);
    }
    for (const auto& v : root["edges"].toArray()) {
        const QJsonObject o = v.toObject();
        EdgeBand e;
        e.id = ss(o["id"]); e.name = ss(o["name"]); e.thickness = o["thickness"].toDouble(); e.width = o["width"].toDouble(22);
        e.pricePerM = o["pricePerM"].toDouble();
        const QString k = o["kind"].toString();
        e.kind = k == "abs" ? EdgeKind::ABS : k == "melamine" ? EdgeKind::Melamine : k == "veneer" ? EdgeKind::Veneer
               : k == "aluminium" ? EdgeKind::Aluminium : EdgeKind::PVC;
        if (o.contains("color")) e.color = ss(o["color"]);
        e.premill = o["premill"].toDouble(0);
        e.lengthAllowance = o["lengthAllowance"].toDouble(30);
        p.edges.push_back(e);
    }
    if (root.contains("hardware")) {
        for (const auto& v : root["hardware"].toArray()) {
            const QJsonObject o = v.toObject();
            HardwareDef h;
            h.id = ss(o["id"]); h.category = hwCategoryFromKey(ss(o["category"])); h.brand = ss(o["brand"]); h.series = ss(o["series"]);
            h.article = ss(o["article"]); h.name = ss(o["name"]); h.price = o["price"].toDouble(); h.unit = o["unit"].toString("шт").toStdString();
            const QJsonObject prm = o["params"].toObject();
            for (auto it = prm.begin(); it != prm.end(); ++it) h.params[it.key().toStdString()] = it.value().toDouble();
            h.lengths = ss(o["lengths"]); h.note = ss(o["note"]); h.verified = o["verified"].toBool(false);
            p.hardware.push_back(h);
        }
    } else {
        p.hardware = defaultHardwareCatalog();  // проект до каталога фурнитуры
        diag.add(Severity::Info, "file.migrate", "Добавлен стартовый каталог фурнитуры и крепежа");
    }
    p.kitchenStandards.clear();
    for (const auto& v : root["kitchenStandards"].toArray()) {
        const QJsonObject o = v.toObject();
        KitchenStandard k;
        auto num = [&](const char* key, double& x) { if (o.contains(key)) x = o[key].toDouble(x); };
        k.id = ss(o["id"]); k.name = ss(o["name"]);
        num("counterTop", k.counterTop); num("counterThickness", k.counterThickness); num("counterOverhang", k.counterOverhang);
        num("baseDepth", k.baseDepth); num("plinth", k.plinth); num("plinthInset", k.plinthInset); num("wallBottom", k.wallBottom);
        num("wallHeight", k.wallHeight); num("wallDepth", k.wallDepth); num("tallHeight", k.tallHeight); num("wallPanel", k.wallPanel);
        num("hoodClearance", k.hoodClearance);
        if (!k.id.empty()) p.kitchenStandards.push_back(k);
    }
    if (p.kitchenStandards.empty()) p.kitchenStandards.push_back(defaultKitchenStandard());
    p.methods.clear();
    for (const auto& v : root["methods"].toArray()) p.methods.push_back(methodFromJson(v.toObject()));
    if (p.methods.empty()) p.methods.push_back(defaultMethod());
    // Правила: значения по умолчанию + сохранённые (новые правила программы добавляются при открытии старых проектов)
    p.rules = defaultRules();
    const QJsonObject rules = root["rules"].toObject();
    for (auto it = rules.begin(); it != rules.end(); ++it) {
        const QJsonObject o = it.value().toObject();
        Rule& r = p.rules[it.key().toStdString()];
        r.value = o["value"].toDouble();
        if (o.contains("unit")) r.unit = ss(o["unit"]);
        if (o.contains("group")) r.group = ss(o["group"]);
        if (o.contains("description")) r.description = ss(o["description"]);
    }
    for (const auto& v : root["assemblies"].toArray()) p.assemblies.push_back(assemblyFromJson(v.toObject(), diag));
    for (const auto& v : root["imported"].toArray()) {
        const QJsonObject o = v.toObject();
        ImportedObject io;
        io.id = ss(o["id"]); io.name = ss(o["name"]); io.sourceFile = ss(o["sourceFile"]);
        io.placement = placementFromJson(o["placement"].toObject()); io.color = o["color"].toString("#9aa3ad").toStdString();
        io.visible = o["visible"].toBool(true); io.locked = o["locked"].toBool(false); io.brepData = ss(o["brep"]);
        p.imported.push_back(std::move(io));
    }
    for (const auto& v : root["cameras"].toArray()) {
        const QJsonObject o = v.toObject();
        CameraView c;
        c.name = ss(o["name"]);
        auto arr = [](const QJsonValue& x, std::array<double, 3>& t) {
            const QJsonArray a = x.toArray();
            for (int i = 0; i < 3 && i < a.size(); ++i) t[i] = a[i].toDouble();
        };
        arr(o["eye"], c.eye); arr(o["center"], c.center); arr(o["up"], c.up);
        c.fovDeg = o["fov"].toDouble(45); c.perspective = o["perspective"].toBool(true);
        p.cameras.push_back(c);
    }
    for (const auto& v : root["underlays"].toArray()) {
        const QJsonObject o = v.toObject();
        Underlay u;
        u.id = ss(o["id"]);
        if (u.id.empty()) u.id = newId();
        u.name = ss(o["name"]);
        const QString pl = o["plane"].toString();
        u.plane = pl == "floor" ? Underlay::Floor : pl == "side" ? Underlay::Side : Underlay::Front;
        const QJsonArray pos = o["pos"].toArray();
        if (pos.size() == 3) { u.x = pos[0].toDouble(); u.y = pos[1].toDouble(); u.z = pos[2].toDouble(); }
        u.width = o["width"].toDouble(1000);
        u.rotDeg = o["rot"].toDouble(0);
        u.opacity = o["opacity"].toDouble(0.5);
        u.visible = o["visible"].toBool(true);
        const QJsonArray px = o["px"].toArray();
        if (px.size() == 2) { u.pxW = px[0].toInt(); u.pxH = px[1].toInt(); }
        const QByteArray img = QByteArray::fromBase64(o["image"].toString().toLatin1());
        u.image.assign(img.constData(), size_t(img.size()));
        p.underlays.push_back(u);
    }
    for (const auto& v : root["guides"].toArray()) {
        const QJsonObject o = v.toObject();
        GuideLine g;
        g.id = ss(o["id"]);
        const QString pl = o["plane"].toString("XY");
        g.plane = pl == "XZ" ? GuidePlane::XZ : pl == "YZ" ? GuidePlane::YZ : GuidePlane::XY;
        const QJsonArray pp = o["p"].toArray(), dd = o["d"].toArray();
        if (pp.size() == 3) { g.px = pp[0].toDouble(); g.py = pp[1].toDouble(); g.pz = pp[2].toDouble(); }
        if (dd.size() == 3) { g.dx = dd[0].toDouble(); g.dy = dd[1].toDouble(); g.dz = dd[2].toDouble(); }
        p.guides.push_back(g);
    }
    for (const auto& v : root["rooms"].toArray()) {
        const QJsonObject o = v.toObject();
        Room rm;
        rm.id = ss(o["id"]); rm.name = ss(o["name"]);
        for (const auto& pv : o["points"].toArray()) {
            const QJsonArray a = pv.toArray();
            if (a.size() == 2) rm.points.push_back({a[0].toDouble(), a[1].toDouble()});
        }
        rm.height = o["height"].toDouble(2700); rm.thickness = o["thickness"].toDouble(120);
        rm.visible = o["visible"].toBool(true); rm.locked = o["locked"].toBool(true);
        for (const auto& ov : o["openings"].toArray()) {
            const QJsonObject q = ov.toObject();
            RoomOpening op;
            op.id = ss(q["id"]);
            const QString k = q["kind"].toString("window");
            op.kind = k == "door" ? OpeningKind::Door : k == "passage" ? OpeningKind::Passage : OpeningKind::Window;
            op.wall = q["wall"].toInt(); op.offset = q["offset"].toDouble(); op.width = q["width"].toDouble(1200);
            op.height = q["height"].toDouble(1400); op.sill = q["sill"].toDouble(900);
            rm.openings.push_back(op);
        }
        for (const auto& cv : o["columns"].toArray()) {
            const QJsonObject q = cv.toObject();
            RoomColumn c;
            c.id = ss(q["id"]); c.name = q["name"].toString("Колонна").toStdString();
            c.x = q["x"].toDouble(); c.y = q["y"].toDouble(); c.w = q["w"].toDouble(400); c.d = q["d"].toDouble(400);
            rm.columns.push_back(c);
        }
        p.rooms.push_back(rm);
    }
    for (const auto& v : root["dims"].toArray()) {
        const QJsonObject o = v.toObject();
        auto anc = [](const QJsonObject& x) {
            DimAnchor a;
            a.partId = ss(x["part"]);
            const QJsonArray f = x["f"].toArray(), w = x["world"].toArray();
            if (f.size() == 3) { a.fx = f[0].toDouble(); a.fy = f[1].toDouble(); a.fz = f[2].toDouble(); }
            if (w.size() == 3) { a.x = w[0].toDouble(); a.y = w[1].toDouble(); a.z = w[2].toDouble(); }
            return a;
        };
        ModelDim d;
        d.id = ss(o["id"]); d.a = anc(o["a"].toObject()); d.b = anc(o["b"].toObject()); d.axis = o["axis"].toInt(-1);
        p.dims.push_back(d);
    }
    for (const auto& v : root["drawings"].toArray()) p.drawings.push_back(sheetFromJson(v.toObject()));
    p.components.clear();
    for (const auto& v : root["components"].toArray()) {
        const QJsonObject o = v.toObject();
        ComponentDef c;
        c.id = ss(o["id"]); c.libFile = ss(o["libFile"]); c.group = ss(o["group"]); c.description = ss(o["description"]);
        c.body = assemblyFromJson(o["body"].toObject(), diag);
        c.linked = o["linked"].toBool(false);
        if (!c.linked) c.body.freeform = true;
        if (c.id.empty()) { diag.add(Severity::Warning, "file.component", "Повреждённый компонент пропущен", ""); continue; }
        p.components.push_back(c);
    }
    p.drawingStyle = drawingStyleFromJson(root["drawingStyle"].toObject());
    const QJsonObject r = root["render"].toObject();
    p.render.quality = r["quality"].toInt(1); p.render.exposure = r["exposure"].toDouble(0);
    p.render.shadows = r["shadows"].toBool(true); p.render.outWidth = r["width"].toInt(1920); p.render.outHeight = r["height"].toInt(1080);

    validateProject(p, diag);
    out = std::move(p);
    return !diag.hasErrors();
}

void validateProject(const Project& p, Diagnostics& diag) {
    std::set<Id> ids;
    auto uniq = [&](const Id& id, const std::string& what) {
        if (!isValidId(id)) diag.add(Severity::Error, "file.badId", what + ": неверный ID «" + id + "»", id);
        else if (!ids.insert(id).second) diag.add(Severity::Error, "file.dupId", what + ": повторяющийся ID " + id, id);
    };
    for (const auto& m : p.materials) uniq(m.id, "Материал «" + m.name + "»");
    for (const auto& e : p.edges) uniq(e.id, "Кромка «" + e.name + "»");
    for (const auto& a : p.assemblies) {
        uniq(a.id, "Изделие «" + a.name + "»");
        for (const auto& [slot, mid] : a.materialSlots)
            if (!p.material(mid))
                diag.add(Severity::Error, "file.ref", "Изделие «" + a.name + "»: материал «" + slot + "» ссылается на отсутствующий объект", a.id);
        for (const auto& [slot, eid] : a.edgeSlots)
            if (!eid.empty() && !p.edge(eid))
                diag.add(Severity::Error, "file.ref", "Изделие «" + a.name + "»: кромка «" + slot + "» ссылается на отсутствующий объект", a.id);
    }
    for (const auto& a : p.assemblies)
        for (const auto& c : a.customParts) {
            uniq(c.id, "Своя деталь «" + c.name + "»");
            if (!c.materialId.empty() && !p.material(c.materialId))
                diag.add(Severity::Error, "file.ref", "Своя деталь «" + c.name + "»: материал ссылается на отсутствующий объект", c.id);
        }
    for (const auto& h : p.hardware) uniq(h.id, "Фурнитура «" + h.name + "»");
    for (const auto& a : p.assemblies)
        for (const auto& [slot, id] : a.hardwareSlots)
            if (!id.empty() && !p.hardwareDef(id))
                diag.add(Severity::Warning, "file.ref", "Изделие «" + a.name + "»: фурнитура «" + hwSlotName(slot) +
                                                        "» не найдена в каталоге — будут размеры из правил", a.id);
    for (const auto& o : p.imported) uniq(o.id, "Объект «" + o.name + "»");
    for (const auto& g : p.guides) uniq(g.id, "Вспомогательная линия");
    for (const auto& r : p.rooms) {
        uniq(r.id, "Помещение «" + r.name + "»");
        if (r.points.size() < 3) diag.add(Severity::Error, "file.room", "Помещение «" + r.name + "»: в контуре меньше 3 точек", r.id);
        for (const auto& o : r.openings) uniq(o.id, "Проём помещения «" + r.name + "»");
        for (const auto& c : r.columns) uniq(c.id, "Колонна помещения «" + r.name + "»");
    }
    for (const auto& d : p.dims) uniq(d.id, "Размер");
    for (const auto& d : p.drawings) {
        uniq(d.id, "Лист чертежа «" + d.name + "»");
        if (d.content != SheetContent::Blank && !p.assembly(d.assemblyId))
            diag.add(Severity::Warning, "file.drawing", "Лист «" + d.name + "»: изделие удалено — лист будет пустым", d.id);
    }
}

QByteArray serializeProject(const Project& p, bool compact) {
    return QJsonDocument(projectToJson(p)).toJson(compact ? QJsonDocument::Compact : QJsonDocument::Indented);
}

bool deserializeProject(const QByteArray& data, Project& out, Diagnostics& diag) {
    QJsonParseError err{};
    const QJsonDocument doc = QJsonDocument::fromJson(data, &err);
    if (err.error != QJsonParseError::NoError || !doc.isObject()) {
        diag.add(Severity::Error, "file.json", "Файл повреждён: " + err.errorString().toStdString());
        return false;
    }
    return projectFromJson(doc.object(), out, diag);
}

bool saveProject(const Project& p0, const QString& path, QString* error) {
    Project p = p0;
    p.info.modified = QDateTime::currentDateTimeUtc().toString(Qt::ISODate).toStdString();
    if (p.info.created.empty()) p.info.created = p.info.modified;
    QSaveFile f(path);  // атомарная запись: при сбое старый файл не портится
    if (!f.open(QIODevice::WriteOnly)) {
        if (error) *error = f.errorString();
        return false;
    }
    f.write(serializeProject(p));
    if (!f.commit()) {
        if (error) *error = f.errorString();
        return false;
    }
    return true;
}

bool loadProject(const QString& path, Project& out, Diagnostics& diag, QString* error) {
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly)) {
        if (error) *error = f.errorString();
        return false;
    }
    return deserializeProject(f.readAll(), out, diag);
}

std::vector<std::string> compareProjects(const Project& a, const Project& b) {
    std::vector<std::string> out;
    std::map<Id, const Assembly*> am;
    for (const auto& x : a.assemblies) am[x.id] = &x;
    for (const auto& y : b.assemblies) {
        auto it = am.find(y.id);
        if (it == am.end()) { out.push_back("Добавлено изделие «" + y.name + "»"); continue; }
        const Assembly& x = *it->second;
        if (x.name != y.name) out.push_back("Изделие «" + x.name + "» переименовано в «" + y.name + "»");
        for (const auto& py : y.params.all()) {
            const Parameter* px = x.params.find(py.name);
            if (!px) out.push_back("«" + y.name + "»: добавлен параметр " + py.name + " = " + py.formula);
            else if (px->formula != py.formula)
                out.push_back("«" + y.name + "»: " + py.name + " " + px->formula + " → " + py.formula);
        }
        {
            size_t ex = 0, ey = 0;
            for (const auto& [k, e] : x.overrides) ex += !e.empty();
            for (const auto& [k, e] : y.overrides) ey += !e.empty();
            if (ex != ey) out.push_back("«" + y.name + "»: деталей со своими свойствами " + std::to_string(ex) + " → " + std::to_string(ey));
            if (zoneIds(x.root).size() != zoneIds(y.root).size())
                out.push_back("«" + y.name + "»: ниш " + std::to_string(zoneIds(x.root).size()) + " → " + std::to_string(zoneIds(y.root).size()));
            if (x.fronts.size() != y.fronts.size())
                out.push_back("«" + y.name + "»: фасадов " + std::to_string(x.fronts.size()) + " → " + std::to_string(y.fronts.size()));
            if (x.customParts.size() != y.customParts.size())
                out.push_back("«" + y.name + "»: своих деталей " + std::to_string(x.customParts.size()) + " → " + std::to_string(y.customParts.size()));
        }
        if (x.mirrored != y.mirrored) out.push_back("«" + y.name + "»: " + (y.mirrored ? "зеркальное исполнение" : "обычное исполнение"));
        if (x.materialSlots != y.materialSlots) out.push_back("«" + y.name + "»: изменены материалы");
        if (x.edgeSlots != y.edgeSlots) out.push_back("«" + y.name + "»: изменены кромки");
        if (x.placement.x != y.placement.x || x.placement.y != y.placement.y || x.placement.z != y.placement.z ||
            x.placement.rotZ != y.placement.rotZ)
            out.push_back("«" + y.name + "»: перемещено");
        am.erase(it);
    }
    for (const auto& [id, x] : am) out.push_back("Удалено изделие «" + x->name + "»");
    for (const auto& [k, r] : b.rules) {
        auto it = a.rules.find(k);
        if (it == a.rules.end()) out.push_back("Добавлено правило " + k);
        else if (it->second.value != r.value)
            out.push_back("Правило " + k + ": " + std::to_string(it->second.value) + " → " + std::to_string(r.value));
    }
    if (a.materials.size() != b.materials.size()) out.push_back("Изменена библиотека материалов");
    if (a.imported.size() != b.imported.size()) out.push_back("Изменены импортированные объекты");
    {
        std::map<Id, const Room*> ra;
        for (const auto& r : a.rooms) ra[r.id] = &r;
        for (const auto& r : b.rooms) {
            auto it = ra.find(r.id);
            if (it == ra.end()) out.push_back("Добавлено помещение «" + r.name + "»");
            else if (it->second->points != r.points || it->second->height != r.height || it->second->thickness != r.thickness ||
                     it->second->openings.size() != r.openings.size() || it->second->columns.size() != r.columns.size())
                out.push_back("Помещение «" + r.name + "» изменено");
            if (it != ra.end()) ra.erase(it);
        }
        for (const auto& [id, r] : ra) out.push_back("Удалено помещение «" + r->name + "»");
    }
    if (a.guides.size() != b.guides.size())
        out.push_back("Вспомогательные линии: " + std::to_string(a.guides.size()) + " → " + std::to_string(b.guides.size()));
    return out;
}

// ---------- History ----------

void History::reset(const Project& p) {
    states_.clear();
    states_.push_back({serializeProject(p, true), "Открытие"});
    pos_ = 0;
    savedPos_ = 0;
}

void History::commit(const Project& p, const std::string& label) {
    QByteArray data = serializeProject(p, true);
    if (pos_ >= 0 && states_[pos_].data == data) return;  // ничего не изменилось
    states_.resize(pos_ + 1);
    states_.push_back({std::move(data), label});
    ++pos_;
    if (int(states_.size()) > limit_) {
        states_.erase(states_.begin());
        --pos_;
        --savedPos_;
    }
}

bool History::undo(Project& p) {
    if (!canUndo()) return false;
    Diagnostics d;
    --pos_;
    return deserializeProject(states_[pos_].data, p, d);
}

bool History::redo(Project& p) {
    if (!canRedo()) return false;
    Diagnostics d;
    ++pos_;
    return deserializeProject(states_[pos_].data, p, d);
}

std::string History::undoLabel() const { return canUndo() ? states_[pos_].label : ""; }
std::string History::redoLabel() const { return canRedo() ? states_[pos_ + 1].label : ""; }

}  // namespace f3d
