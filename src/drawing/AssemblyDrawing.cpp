#include "drawing/AssemblyDrawing.h"

#include "drawing/SheetPen.h"
#include "furniture/CabinetGenerator.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <map>
#include <set>
#include <tuple>

namespace f3d {

namespace {

std::string fmt(double v) {
    char b[32];
    if (std::fabs(v - std::round(v)) < 0.05) std::snprintf(b, sizeof b, "%.0f", v);
    else std::snprintf(b, sizeof b, "%.1f", v);
    std::string s = b;
    for (auto& c : s) if (c == '.') c = ',';
    return s;
}

int roleOrder(PartRole r) {
    switch (r) {
        case PartRole::Side: return 0;
        case PartRole::Top: return 1;
        case PartRole::Bottom: return 2;
        case PartRole::Partition: return 3;
        case PartRole::Shelf: return 4;
        case PartRole::Divider: return 5;
        case PartRole::Plinth: return 6;
        case PartRole::Back: return 7;
        case PartRole::Door: return 8;
        case PartRole::DrawerFront: return 9;
        case PartRole::DrawerSide: return 10;
        case PartRole::DrawerBack: return 11;
        case PartRole::DrawerBottom: return 12;
    }
    return 20;
}

std::string replaceAll(std::string s, const std::string& a, const std::string& b) {
    for (size_t p = s.find(a); p != std::string::npos; p = s.find(a, p + b.size())) s.replace(p, a.size(), b);
    return s;
}

// обрезка строки UTF-8 до n символов с «…»
std::string clip(const std::string& v, size_t n) {
    size_t chars = 0, i = 0;
    while (i < v.size() && chars < n) { i += (v[i] & 0x80) ? ((v[i] & 0xE0) == 0xC0 ? 2 : 3) : 1; ++chars; }
    if (i >= v.size()) return v;
    size_t cut = 0, k = 0;
    while (k + 1 < n && cut < v.size()) { cut += (v[cut] & 0x80) ? ((v[cut] & 0xE0) == 0xC0 ? 2 : 3) : 1; ++k; }
    return v.substr(0, cut) + "…";
}

}  // namespace

std::string selectUnit(const std::string& key) {
    if (key.rfind("table.", 0) == 0 || key.rfind("title", 0) == 0) return groupOf(key);
    return key;
}

// ---------------- спецификация ----------------

std::vector<DrawSpecRow> specification(const Project& prj, const GeneratedAssembly& g) {
    std::vector<const Part*> parts;
    for (const auto& p : g.parts) parts.push_back(&p);
    std::stable_sort(parts.begin(), parts.end(), [](const Part* a, const Part* b) { return roleOrder(a->role) < roleOrder(b->role); });
    std::vector<DrawSpecRow> rows;
    auto edgeText = [&](const Part& p) {
        std::map<double, int> byT;
        for (const auto& e : p.edges)
            if (!e.empty()) {
                const EdgeBand* eb = prj.edge(e);
                ++byT[eb ? eb->thickness : 0];
            }
        std::string s;
        for (auto& [t, n] : byT) s += (s.empty() ? "" : ", ") + fmt(t) + " мм × " + std::to_string(n);
        return s.empty() ? std::string("—") : s;
    };
    for (const Part* p : parts) {
        const std::string size = fmt(p->length) + "×" + fmt(p->width) + "×" + fmt(p->thickness);
        const Material* m = prj.material(p->materialId);
        const std::string mat = m ? m->name : "—";
        const std::string edge = edgeText(*p);
        DrawSpecRow* row = nullptr;
        for (auto& r : rows)
            if (r.role == p->role && r.size == size && r.material == mat && r.edge == edge) { row = &r; break; }
        if (!row) {
            rows.push_back({});
            row = &rows.back();
            row->name = p->name;
            row->size = size;
            row->material = mat;
            row->edge = edge;
            row->role = p->role;
        } else if (row->name != p->name) {
            row->name = roleName(p->role);  // разные названия одинаковых деталей — общее имя по роли
        }
        row->parts.push_back(p);
        ++row->qty;
    }
    for (size_t i = 0; i < rows.size(); ++i) rows[i].pos = int(i) + 1;
    return rows;
}

std::vector<DrawHardwareRow> hardwareList(const GeneratedAssembly& g) {
    std::vector<DrawHardwareRow> rows;
    for (const auto& h : g.hardware) {
        const std::string note = h.length > 0 ? "L = " + fmt(h.length) + " мм" : std::string();
        auto it = std::find_if(rows.begin(), rows.end(), [&](const DrawHardwareRow& r) {
            return r.name == h.name && r.article == h.article && r.note == note;
        });
        if (it == rows.end()) rows.push_back({0, h.name, h.article, note, h.quantity});
        else it->qty += h.quantity;
    }
    for (size_t i = 0; i < rows.size(); ++i) rows[i].pos = int(i) + 1;
    return rows;
}

// ---------------- виды ----------------

Rect2 projectPart(const Part& p, ViewDir dir, double* nearDepth) {
    const auto e = p.extent();
    const double x0 = p.x0, y0 = p.y0, z0 = p.z0, x1 = p.x0 + e[0], y1 = p.y0 + e[1], z1 = p.z0 + e[2];
    switch (dir) {
        case ViewDir::Front:  // взгляд спереди (с −Y): вправо X, вверх Z
            if (nearDepth) *nearDepth = y0;
            return {x0, z0, x1, z1};
        case ViewDir::Side:   // вид слева (с −X), перед изделия — слева, к главному виду
            if (nearDepth) *nearDepth = x0;
            return {y0, z0, y1, z1};
        case ViewDir::Top:    // вид сверху, перед — вверху, к главному виду
            if (nearDepth) *nearDepth = -z1;
            return {x0, -y1, x1, -y0};
    }
    return {};
}

std::vector<Seg2> visibleOutline(const std::vector<const Part*>& parts, ViewDir dir, Rect2* bounds) {
    struct R { Rect2 r; double near; const Part* p; };
    std::vector<R> rs;
    Rect2 b{1e18, 1e18, -1e18, -1e18};
    for (const Part* p : parts) {
        R r;
        r.p = p;
        r.r = projectPart(*p, dir, &r.near);
        if (r.r.h1 - r.r.h0 < 1e-6 || r.r.v1 - r.r.v0 < 1e-6) continue;
        rs.push_back(r);
        b.h0 = std::min(b.h0, r.r.h0); b.v0 = std::min(b.v0, r.r.v0);
        b.h1 = std::max(b.h1, r.r.h1); b.v1 = std::max(b.v1, r.r.v1);
    }
    if (bounds) *bounds = rs.empty() ? Rect2{} : b;
    const double eps = 0.01;
    std::vector<Seg2> out;
    // отрезок [a, b] на линии c (горизонтальный, если horiz) минус открытые интервалы закрывающих прямоугольников
    auto clipSeg = [&](size_t self, bool horiz, double c, double a, double bb) {
        std::vector<std::pair<double, double>> hidden;
        for (size_t k = 0; k < rs.size(); ++k) {
            if (k == self || !(rs[k].near < rs[self].near - eps)) continue;  // закрывает только то, что ближе
            const Rect2& o = rs[k].r;
            if (horiz) {
                if (c > o.v0 + eps && c < o.v1 - eps) hidden.push_back({o.h0, o.h1});
            } else {
                if (c > o.h0 + eps && c < o.h1 - eps) hidden.push_back({o.v0, o.v1});
            }
        }
        std::sort(hidden.begin(), hidden.end());
        double cur = a;
        auto emit = [&](double s, double e) {
            if (e - s < 0.05) return;
            out.push_back(horiz ? Seg2{s, c, e, c, rs[self].p} : Seg2{c, s, c, e, rs[self].p});
        };
        for (auto [h0, h1] : hidden) {
            if (h1 <= cur + eps) continue;
            if (h0 >= bb) break;
            if (h0 > cur) emit(cur, std::min(h0, bb));
            cur = std::max(cur, h1);
            if (cur >= bb) break;
        }
        if (cur < bb) emit(cur, bb);
    };
    for (size_t i = 0; i < rs.size(); ++i) {
        const Rect2& r = rs[i].r;
        clipSeg(i, true, r.v0, r.h0, r.h1);
        clipSeg(i, true, r.v1, r.h0, r.h1);
        clipSeg(i, false, r.h0, r.v0, r.v1);
        clipSeg(i, false, r.h1, r.v0, r.v1);
    }
    return out;
}

// ---------------- лист ----------------

namespace {

struct ViewPlan {
    unsigned flag;
    ViewDir dir;
    bool doors;          // показывать двери и фасады ящиков
    std::string key;     // «view.front»
    std::string title;
    std::vector<const Part*> parts;
    Rect2 b;             // габарит в мм модели
    // поля под размеры и позиции (мм бумаги)
    double padL = 16, padR = 16, padT = 14, padB = 16;
    double x = 0, y = 0;  // левый нижний угол габарита вида на бумаге
    double w(double s) const { return (b.h1 - b.h0) * s + padL + padR; }
    double h(double s) const { return (b.v1 - b.v0) * s + padT + padB; }
};

struct Box { double x0, y0, x1, y1; };
bool overlap(const Box& a, const Box& b) { return a.x0 < b.x1 && b.x0 < a.x1 && a.y0 < b.y1 && b.y0 < a.y1; }

}  // namespace

BuiltSheet buildDrawingSheet(const Project& prj, const std::vector<GeneratedAssembly>& gen, const DrawingSheetDef& def,
                             const SheetContext& ctx) {
    BuiltSheet out;
    const DrawingStyle& st = prj.drawingStyle;
    Sheet& sh = out.sheet;
    paperDims(def.paper, def.landscape, def.customW, def.customH, sh.width, sh.height);
    const double W = sh.width, H = sh.height;
    const double fx0 = st.marginLeft, fy0 = st.margin, fx1 = W - st.margin, fy1 = H - st.margin;
    Pen pen{sh};
    pen.dimFont = st.fontText;

    const GeneratedAssembly* g = nullptr;
    for (const auto& x : gen) if (x.assemblyId == def.assemblyId) g = &x;
    const Assembly* a = prj.assembly(def.assemblyId);

    // ---- рамка и штамп ----
    pen.key.clear();
    pen.rect(fx0, fy0, fx1, fy1, LineStyle::Frame);
    const int nFields = int(st.titleFields.size());
    const double tw = std::min(st.titleWidth, fx1 - fx0), rh = st.titleRowHeight, nameH = st.fontTitle + 5;
    const double titleH = nameH + rh * nFields;
    const Box titleBox{fx1 - tw, fy0, fx1, fy0 + titleH};
    {
        pen.key = "title";
        pen.rect(titleBox.x0, titleBox.y0, titleBox.x1, titleBox.y1, LineStyle::Frame);
        const double yName = titleBox.y1 - nameH;
        pen.line(titleBox.x0, yName, titleBox.x1, yName, LineStyle::Contour);
        auto val = [&](const TitleField& f) {
            if (auto it = def.titleValues.find(f.label); it != def.titleValues.end()) return it->second;
            std::string v = f.value;
            v = replaceAll(v, "{project}", prj.info.name);
            v = replaceAll(v, "{assembly}", a ? a->name : std::string("—"));
            v = replaceAll(v, "{sheet}", std::to_string(ctx.sheetNo));
            v = replaceAll(v, "{sheets}", std::to_string(ctx.sheetCount));
            v = replaceAll(v, "{date}", ctx.date);
            v = replaceAll(v, "{designer}", st.designer.empty() ? std::string("—") : st.designer);
            v = replaceAll(v, "{format}", std::string(paperName(def.paper)));
            return v;  // {scale} — после выбора масштаба
        };
        pen.key = "title/name";
        pen.text(titleBox.x0 + 3, yName + nameH / 2, st.fontTitle, def.name, 0, 1);
        const double labelW = 34;
        for (int i = 0; i < nFields; ++i) {
            const double y = yName - rh * (i + 1);
            pen.key = "title";
            if (i + 1 < nFields) pen.line(titleBox.x0, y, titleBox.x1, y, LineStyle::Thin);
            pen.text(titleBox.x0 + 2, y + rh / 2, std::min(st.fontTable, rh * 0.55), st.titleFields[size_t(i)].label, 0, 1);
            pen.key = "title/f" + std::to_string(i);
            pen.text(titleBox.x0 + labelW + 2, y + rh / 2, std::min(st.fontTable + 0.5, rh * 0.6), val(st.titleFields[size_t(i)]), 0, 1);
        }
        pen.key = "title";
        pen.line(titleBox.x0 + labelW, titleBox.y0, titleBox.x0 + labelW, yName, LineStyle::Thin);
    }
    auto fixScaleText = [&](int den) {
        for (auto& t : sh.texts)
            if (t.key.rfind("title/f", 0) == 0) t.text = replaceAll(t.text, "{scale}", std::to_string(den));
    };

    if (!g || !a) {
        if (def.content != SheetContent::Blank) out.warnings.push_back("Изделие для листа не найдено (удалено?)");
        fixScaleText(1);
        out.scaleDen = 1;
    } else if (def.content == SheetContent::AssemblyViews) {
        // ---- план видов ----
        std::vector<ViewPlan> views;
        auto addView = [&](unsigned flag, ViewDir dir, bool doors, const char* key, const char* title) {
            if (!(def.views & flag)) return;
            ViewPlan v;
            v.flag = flag; v.dir = dir; v.doors = doors; v.key = key; v.title = title;
            for (const auto& p : g->parts)
                if (doors || (p.role != PartRole::Door && p.role != PartRole::DrawerFront)) v.parts.push_back(&p);
            visibleOutline(v.parts, dir, &v.b);
            if (dir == ViewDir::Front) { v.padR = 30; v.padL = 30 + st.fontText * 1.6; }  // по бокам — размеры и позиции
            views.push_back(v);
        };
        addView(ViewFrontNoDoors, ViewDir::Front, false, "view.front", "Вид спереди (двери и фасады не показаны)");
        addView(ViewSide, ViewDir::Side, true, "view.side", "Вид слева");
        addView(ViewFrontDoors, ViewDir::Front, true, "view.frontDoors", "Вид спереди");
        addView(ViewTop, ViewDir::Top, true, "view.top", "Вид сверху");

        // раскладка: верхний ряд — главный вид, вид слева, вид с дверями; под главным — вид сверху
        const Box area{fx0 + 4, fy0 + 4, fx1 - 4, fy1 - 4};
        auto layout = [&](double s) -> bool {
            const double gap = 6;
            double x = area.x0, rowTop = area.y1, row1H = 0;
            std::vector<ViewPlan*> row1;
            ViewPlan* top = nullptr;
            for (auto& v : views) {
                if (v.flag == ViewTop) top = &v;
                else row1.push_back(&v);
            }
            for (auto* v : row1) row1H = std::max(row1H, v->h(s) + st.fontText + 3);
            for (auto* v : row1) {
                v->x = x + v->padL;
                v->y = rowTop - st.fontText - 3 - v->padT - (v->b.v1 - v->b.v0) * s;
                x += v->w(s) + gap;
            }
            if (top) {
                ViewPlan* under = row1.empty() ? nullptr : row1.front();
                top->x = (under ? under->x : area.x0 + top->padL);
                top->y = rowTop - row1H - gap - st.fontText - 3 - top->padT - (top->b.v1 - top->b.v0) * s;
            }
            for (size_t i = 0; i < views.size(); ++i) {
                const ViewPlan& v = views[i];
                const Box bx{v.x - v.padL, v.y - v.padB, v.x + (v.b.h1 - v.b.h0) * s + v.padR,
                             v.y + (v.b.v1 - v.b.v0) * s + v.padT + st.fontText + 3};
                if (bx.x0 < area.x0 - 0.01 || bx.x1 > area.x1 + 0.01 || bx.y0 < area.y0 - 0.01 || bx.y1 > area.y1 + 0.01) return false;
                if (overlap(bx, titleBox)) return false;
            }
            return true;
        };
        const double stdScales[] = {1, 2, 2.5, 4, 5, 10, 15, 20, 25, 40, 50, 75, 100, 200};
        double s = 0;
        if (def.scaleDen > 0) {
            s = 1.0 / def.scaleDen;
            if (!layout(s)) out.warnings.push_back("Виды в масштабе 1:" + std::to_string(def.scaleDen) + " не помещаются на лист " +
                                                   paperName(def.paper) + " — выберите формат больше или масштаб мельче");
        } else {
            for (double k : stdScales) if (layout(1.0 / k)) { s = 1.0 / k; break; }
            if (s == 0) {
                s = 1.0 / 200;
                layout(s);
                out.warnings.push_back(std::string("Виды не помещаются на лист ") + paperName(def.paper) + " — выберите формат больше");
            }
        }
        out.scaleDen = int(std::lround(1.0 / s));
        fixScaleText(out.scaleDen);

        // ---- спецификация: позиции ----
        const auto spec = specification(prj, *g);
        std::map<const Part*, int> posOf;
        for (const auto& r : spec) for (const Part* p : r.parts) posOf[p] = r.pos;

        for (auto& v : views) {
            auto X = [&](double h) { return v.x + (h - v.b.h0) * s; };
            auto Y = [&](double vv) { return v.y + (vv - v.b.v0) * s; };
            const auto ov = def.overrides.find(v.key);
            const std::vector<Seg2> segs = visibleOutline(v.parts, v.dir);
            pen.key = v.key;
            for (const auto& sg : segs) pen.line(X(sg.x1), Y(sg.y1), X(sg.x2), Y(sg.y2), LineStyle::Contour);
            pen.key = v.key + "/title";
            pen.text(X(v.b.h0), Y(v.b.v1) + v.padT, st.fontText, v.title, 0, 0);
            (void)ov;

            // размеры
            const double bw = v.b.h1 - v.b.h0, bh = v.b.v1 - v.b.v0;
            if (v.dir == ViewDir::Front) {
                pen.key = v.key + "/dim.W";
                pen.dimH(X(v.b.h0), X(v.b.h1), Y(v.b.v0), Y(v.b.v0) - 10, fmt(bw));
                pen.key = v.key + "/dim.H";
                pen.dimV(Y(v.b.v0), Y(v.b.v1), X(v.b.h0), X(v.b.h0) - 10, fmt(bh));
                if (!v.doors) {
                    // цоколь — справа; внутренние ширины секций — цепочкой сверху
                    for (const Part* p : v.parts)
                        if (p->role == PartRole::Plinth) {
                            const Rect2 r = projectPart(*p, v.dir);
                            pen.key = v.key + "/dim.plinth";
                            pen.dimV(Y(v.b.v0), Y(r.v1), X(v.b.h1), X(v.b.h1) + 8, fmt(r.v1 - v.b.v0));
                            break;
                        }
                    std::vector<std::pair<double, double>> verts;  // вертикальные стойки по X
                    for (const Part* p : v.parts)
                        if (p->role == PartRole::Side || p->role == PartRole::Partition) {
                            const Rect2 r = projectPart(*p, v.dir);
                            verts.push_back({r.h0, r.h1});
                        }
                    std::sort(verts.begin(), verts.end());
                    for (size_t i = 0; i + 1 < verts.size(); ++i) {
                        const double a0 = verts[i].second, a1 = verts[i + 1].first;
                        if (a1 - a0 < 1) continue;
                        pen.key = v.key + "/dim.sec" + std::to_string(i + 1);
                        pen.dimH(X(a0), X(a1), Y(v.b.v1), Y(v.b.v1) + 7, fmt(a1 - a0));
                    }
                }
            } else if (v.dir == ViewDir::Side) {
                pen.key = v.key + "/dim.D";
                pen.dimH(X(v.b.h0), X(v.b.h1), Y(v.b.v0), Y(v.b.v0) - 10, fmt(bw));
                pen.key = v.key + "/dim.H";
                pen.dimV(Y(v.b.v0), Y(v.b.v1), X(v.b.h1), X(v.b.h1) + 10, fmt(bh));
            } else {
                pen.key = v.key + "/dim.D";
                pen.dimV(Y(v.b.v0), Y(v.b.v1), X(v.b.h1), X(v.b.h1) + 10, fmt(bh));
            }

            // позиции — на видах спереди: без дверей — корпус и ящики, с дверями — фасады
            if (v.dir != ViewDir::Front) continue;
            struct Anchor { int pos; double x, y; };
            std::vector<Anchor> anchors;
            // точка выноски — видимая точка внутри детали (не закрытая более близкими деталями),
            // ближе к центру детали; из всех одинаковых деталей позиции — самая «открытая»
            std::vector<std::pair<Rect2, double>> rects;  // все детали вида: прямоугольник, глубина
            for (const Part* p : v.parts) { double nd; Rect2 r = projectPart(*p, v.dir, &nd); rects.push_back({r, nd}); }
            auto covered = [&](double h, double vv, double nd) {
                for (const auto& [r, d2] : rects)
                    if (d2 < nd - 0.01 && h > r.h0 + 0.01 && h < r.h1 - 0.01 && vv > r.v0 + 0.01 && vv < r.v1 - 0.01) return true;
                return false;
            };
            std::map<int, std::tuple<double, double, double>> best;  // поз → (оценка, h, v)
            for (size_t pi = 0; pi < v.parts.size(); ++pi) {
                const Part* p = v.parts[pi];
                const auto it = posOf.find(p);
                if (it == posOf.end()) continue;
                const bool facade = p->role == PartRole::Door || p->role == PartRole::DrawerFront;
                if (v.doors != facade) continue;
                const auto& [r, nd] = rects[pi];
                const double cx = (r.h0 + r.h1) / 2, cy = (r.v0 + r.v1) / 2;
                const int N = 9;
                for (int i = 0; i < N; ++i)
                    for (int j = 0; j < N; ++j) {
                        const double h = r.h0 + (r.h1 - r.h0) * (i + 0.5) / N, vv = r.v0 + (r.v1 - r.v0) * (j + 0.5) / N;
                        if (covered(h, vv, nd)) continue;
                        const double score = std::hypot((h - cx) / (r.h1 - r.h0), (vv - cy) / (r.v1 - r.v0));
                        auto b = best.find(it->second);
                        if (b == best.end() || score < std::get<0>(b->second)) best[it->second] = {score, h, vv};
                    }
            }
            for (auto& [pos, b] : best) anchors.push_back({pos, X(std::get<1>(b)), Y(std::get<2>(b))});
            // выноски — двумя столбиками: слева и справа от вида, без наложений и в пределах высоты вида
            const double r = std::max(3.0, st.fontText * 0.95), step = 2 * r + 1.5;
            const double midX = (X(v.b.h0) + X(v.b.h1)) / 2;
            const double yTopLim = Y(v.b.v1) - r, yBotLim = Y(v.b.v0) + r;
            for (int side = 0; side < 2; ++side) {
                std::vector<Anchor> col;
                for (const auto& an : anchors) if ((an.x >= midX) == (side == 1)) col.push_back(an);
                std::sort(col.begin(), col.end(), [](const Anchor& p, const Anchor& q) { return p.y > q.y; });
                std::vector<double> ys;
                for (const auto& an : col) ys.push_back(std::clamp(an.y, yBotLim, yTopLim));
                for (size_t i = 1; i < ys.size(); ++i) ys[i] = std::min(ys[i], ys[i - 1] - step);
                if (!ys.empty() && ys.back() < yBotLim) {  // не влезли вниз — поднимаем снизу вверх
                    ys.back() = yBotLim;
                    for (size_t i = ys.size() - 1; i-- > 0;) ys[i] = std::max(ys[i], ys[i + 1] + step);
                }
                const double bx = side == 1 ? X(v.b.h1) + 22 : X(v.b.h0) - 22 - st.fontText * 1.6;
                for (size_t i = 0; i < col.size(); ++i) {
                    const std::string key = v.key + "/pos." + std::to_string(col[i].pos);
                    double cx = bx, cy = ys[i];
                    if (auto o = def.overrides.find(key); o != def.overrides.end()) {
                        if (o->second.hidden) continue;
                        cx += o->second.dx;
                        cy += o->second.dy;
                    }
                    pen.key = key;
                    const double ax = col[i].x, ay = col[i].y;
                    const double d = std::hypot(cx - ax, cy - ay);
                    pen.circle(ax, ay, 0.6, LineStyle::Contour);
                    if (d > r) pen.line(ax, ay, cx - (cx - ax) / d * r, cy - (cy - ay) / d * r, LineStyle::Thin);
                    pen.circle(cx, cy, r, LineStyle::Thin);
                    pen.text(cx, cy, st.fontText, std::to_string(col[i].pos), 1, 1);
                }
            }
        }
    } else if (def.content == SheetContent::Specification) {
        out.scaleDen = 1;
        fixScaleText(1);
        const double tx0 = fx0 + 5;
        double y = fy1 - 6;
        auto table = [&](const std::string& tkey, const std::vector<TableColumn>& cols,
                         const std::vector<std::vector<std::string>>& rows, double& yTop) {
            std::vector<const TableColumn*> vis;
            for (const auto& c : cols) if (c.visible) vis.push_back(&c);
            double tw2 = 0;
            for (auto* c : vis) tw2 += c->width;
            const double maxW = fx1 - 5 - tx0;
            const double k = tw2 > maxW ? maxW / tw2 : 1.0;  // не шире листа
            const double rH = st.rowHeight, hdrH = rH * 1.3;
            const int n = int(rows.size());
            // строки, которые не помещаются над штампом/рамкой — предупреждение
            const double bottomLimit = (tx0 + tw2 * k > titleBox.x0) ? titleBox.y1 + 3 : fy0 + 3;
            int fit = n;
            while (fit > 0 && yTop - hdrH - rH * fit < bottomLimit) --fit;
            if (fit < n) out.warnings.push_back("Таблица не помещается на лист: показано " + std::to_string(fit) + " строк из " +
                                                std::to_string(n) + " — выберите формат больше");
            const double y0 = yTop - hdrH - rH * fit;
            pen.key = tkey;
            pen.rect(tx0, y0, tx0 + tw2 * k, yTop, LineStyle::Contour);
            pen.line(tx0, yTop - hdrH, tx0 + tw2 * k, yTop - hdrH, LineStyle::Contour);
            double cx = tx0;
            for (size_t c = 0; c < vis.size(); ++c) {
                const double cw = vis[c]->width * k;
                if (c > 0) pen.line(cx, y0, cx, yTop, LineStyle::Contour);
                pen.key = tkey + "/h" + std::to_string(c);
                pen.text(cx + cw / 2, yTop - hdrH / 2, st.fontTable, clip(vis[c]->title, size_t(cw / (st.fontTable * 0.78))), 1, 1);
                pen.key = tkey;
                cx += cw;
            }
            for (int r = 0; r < fit; ++r) {
                const double yy = yTop - hdrH - rH * (r + 1);
                pen.key = tkey;
                if (r + 1 < fit) pen.line(tx0, yy, tx0 + tw2 * k, yy, LineStyle::Thin);
                cx = tx0;
                for (size_t c = 0; c < vis.size(); ++c) {
                    const double cw = vis[c]->width * k;
                    const auto& row = rows[size_t(r)];
                    const auto ci = size_t(std::find_if(cols.begin(), cols.end(), [&](const TableColumn& q) { return &q == vis[c]; }) - cols.begin());
                    const std::string cell = ci < row.size() ? row[ci] : std::string();
                    pen.key = tkey + "/r" + std::to_string(r) + "c" + std::to_string(c);
                    const int al = vis[c]->align;
                    const double tx = al == 0 ? cx + 1.5 : al == 1 ? cx + cw / 2 : cx + cw - 1.5;
                    pen.text(tx, yy + rH / 2, st.fontTable, clip(cell, size_t(std::max(1.0, (cw - 2) / (st.fontTable * 0.78)))), al, 1);
                    cx += cw;
                }
            }
            yTop = y0 - 8;
        };
        if (def.showSpec) {
            pen.key = "spec.heading";
            pen.text(tx0, y, st.fontTitle, "Спецификация — " + a->name, 0, 2);
            y -= st.fontTitle + 4;
            std::vector<std::vector<std::string>> rows;
            for (const auto& r : specification(prj, *g)) {
                std::vector<std::string> row;
                for (const auto& c : st.specColumns) {
                    if (c.key == "pos") row.push_back(std::to_string(r.pos));
                    else if (c.key == "name") row.push_back(r.name);
                    else if (c.key == "size") row.push_back(r.size);
                    else if (c.key == "qty") row.push_back(std::to_string(r.qty));
                    else if (c.key == "material") row.push_back(r.material);
                    else if (c.key == "edge") row.push_back(r.edge);
                    else row.push_back(r.note);
                }
                rows.push_back(row);
            }
            table("table.spec", st.specColumns, rows, y);
        }
        if (def.showHardware) {
            const auto hw = hardwareList(*g);
            pen.key = "hw.heading";
            pen.text(tx0, y, st.fontTitle, "Фурнитура и крепёж", 0, 2);
            y -= st.fontTitle + 4;
            std::vector<std::vector<std::string>> rows;
            for (const auto& r : hw) {
                std::vector<std::string> row;
                for (const auto& c : st.hardwareColumns) {
                    if (c.key == "pos") row.push_back(std::to_string(r.pos));
                    else if (c.key == "name") row.push_back(r.name);
                    else if (c.key == "article") row.push_back(r.article);
                    else if (c.key == "qty") row.push_back(std::to_string(r.qty));
                    else row.push_back(r.note);
                }
                rows.push_back(row);
            }
            if (rows.empty()) { pen.key = "hw.heading"; pen.text(tx0, y, st.fontText, "нет", 0, 2); }
            else table("table.hw", st.hardwareColumns, rows, y);
        }
    } else {
        out.scaleDen = 1;
        fixScaleText(1);
    }

    // ---- ручные правки: сдвиг группы и элемента, скрытие, свой текст ----
    auto shift = [&](const std::string& key, double& dx, double& dy, bool& hidden) {
        dx = dy = 0;
        hidden = false;
        if (key.empty() || key.find("/pos.") != std::string::npos) return;  // выноски уже учтены при построении
        const std::string grp = groupOf(key);
        if (auto o = def.overrides.find(grp); o != def.overrides.end()) { dx += o->second.dx; dy += o->second.dy; hidden |= o->second.hidden; }
        if (grp != key)
            if (auto o = def.overrides.find(key); o != def.overrides.end()) { dx += o->second.dx; dy += o->second.dy; hidden |= o->second.hidden; }
    };
    if (!def.overrides.empty()) {
        // выноски: смещение их вида тоже переносит выноску целиком
        auto viewShift = [&](const std::string& key, double& dx, double& dy, bool& hidden) {
            const std::string grp = groupOf(key);
            if (auto o = def.overrides.find(grp); o != def.overrides.end()) { dx = o->second.dx; dy = o->second.dy; hidden = o->second.hidden; }
        };
        std::vector<DLine> lines;
        for (auto l : sh.lines) {
            double dx = 0, dy = 0;
            bool hid = false;
            if (l.key.find("/pos.") != std::string::npos) viewShift(l.key, dx, dy, hid);
            else shift(l.key, dx, dy, hid);
            if (hid) continue;
            l.x1 += dx; l.x2 += dx; l.y1 += dy; l.y2 += dy;
            lines.push_back(l);
        }
        sh.lines.swap(lines);
        std::vector<DCircle> circles;
        for (auto c : sh.circles) {
            double dx = 0, dy = 0;
            bool hid = false;
            if (c.key.find("/pos.") != std::string::npos) viewShift(c.key, dx, dy, hid);
            else shift(c.key, dx, dy, hid);
            if (hid) continue;
            c.cx += dx; c.cy += dy;
            circles.push_back(c);
        }
        sh.circles.swap(circles);
        std::vector<DText> texts;
        for (auto t : sh.texts) {
            double dx = 0, dy = 0;
            bool hid = false;
            if (t.key.find("/pos.") != std::string::npos) viewShift(t.key, dx, dy, hid);
            else shift(t.key, dx, dy, hid);
            if (hid) continue;
            t.x += dx; t.y += dy;
            if (auto o = def.overrides.find(t.key); o != def.overrides.end() && o->second.hasText) t.text = o->second.text;
            texts.push_back(t);
        }
        sh.texts.swap(texts);
    }
    return out;
}

}  // namespace f3d
