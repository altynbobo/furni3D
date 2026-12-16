#include "furniture/Hardware.h"

#include <algorithm>
#include <cstdlib>
#include <sstream>

namespace f3d {

const char* hwCategoryName(HwCategory c) {
    switch (c) {
        case HwCategory::Hinge: return "Петли";
        case HwCategory::Runner: return "Направляющие";
        case HwCategory::Lift: return "Подъёмники";
        case HwCategory::Handle: return "Ручки";
        case HwCategory::Confirmat: return "Конфирматы";
        case HwCategory::Dowel: return "Шканты";
        case HwCategory::Cam: return "Эксцентрики";
        case HwCategory::ShelfPin: return "Полкодержатели";
        case HwCategory::Leg: return "Опоры";
        case HwCategory::Other: return "Прочее";
    }
    return "";
}

const char* hwCategoryKey(HwCategory c) {
    switch (c) {
        case HwCategory::Hinge: return "hinge";
        case HwCategory::Runner: return "runner";
        case HwCategory::Lift: return "lift";
        case HwCategory::Handle: return "handle";
        case HwCategory::Confirmat: return "confirmat";
        case HwCategory::Dowel: return "dowel";
        case HwCategory::Cam: return "cam";
        case HwCategory::ShelfPin: return "shelfPin";
        case HwCategory::Leg: return "leg";
        case HwCategory::Other: return "other";
    }
    return "other";
}

std::vector<HwCategory> allHwCategories() {
    return {HwCategory::Hinge, HwCategory::Runner, HwCategory::Lift, HwCategory::Handle, HwCategory::Confirmat,
            HwCategory::Dowel, HwCategory::Cam, HwCategory::ShelfPin, HwCategory::Leg, HwCategory::Other};
}

HwCategory hwCategoryFromKey(const std::string& k) {
    for (auto c : allHwCategories())
        if (k == hwCategoryKey(c) || k == hwCategoryName(c)) return c;
    return HwCategory::Other;
}

const std::vector<HwParamInfo>& hwParamSchema(HwCategory c) {
    static const std::map<HwCategory, std::vector<HwParamInfo>> s = {
        {HwCategory::Hinge,
         {{"cupDiameter", "Диаметр чашки", 35, "мм"},
          {"cupDepth", "Глубина чашки", 12.5, "мм"},
          {"cupOffset", "От края фасада до центра чашки", 22.5, "мм"},
          {"openAngle", "Угол открывания", 110, "°"},
          {"overlay", "Тип: 0 накладная, 1 полунакладная, 2 вкладная", 0, ""},
          {"plateOffset", "Планка: от переднего края стенки", 37, "мм"},
          {"plateSpacing", "Планка: между отверстиями", 32, "мм"},
          {"plateHoleDiameter", "Планка: диаметр отверстий", 5, "мм"},
          {"plateHoleDepth", "Планка: глубина отверстий", 12, "мм"},
          {"softClose", "Доводчик (1 — есть)", 1, ""}}},
        {HwCategory::Runner,
         {{"type", "Тип: 0 шариковые, 1 скрытого монтажа, 2 металлобокс, 3 роликовые", 0, ""},
          {"sideGap", "Зазор под направляющую с каждой стороны", 13, "мм"},
          {"minClearance", "Запас глубины корпуса за направляющей", 10, "мм"},
          {"holeDiameter", "Диаметр отверстий крепления", 5, "мм"},
          {"holeDepth", "Глубина отверстий крепления", 12, "мм"},
          {"holeFront", "Первое отверстие от переднего края", 37, "мм"},
          {"holeBack", "Последнее отверстие от конца направляющей", 37, "мм"},
          {"fullExtension", "Полное выдвижение (1 — да)", 1, ""},
          {"maxLoad", "Нагрузка", 30, "кг"},
          {"holeHeight", "Ось отверстий от низа короба (−1 — середина короба)", -1, "мм"},
          {"bottomRecess", "Скрытого монтажа: дно выше низа боковин", 13, "мм"},
          {"sideHeight", "Металлобокс: высота боковины", 86, "мм"},
          {"bottomDeductW", "Металлобокс: дно уже ниши в свету на", 75, "мм"},
          {"bottomDeductL", "Металлобокс: дно короче направляющей на", 24, "мм"},
          {"backDeductW", "Металлобокс: задняя стенка уже ниши на", 87, "мм"},
          {"backHeight", "Металлобокс: высота задней стенки", 68, "мм"}}},
        {HwCategory::Lift,
         {{"type", "Тип: 0 газлифт, 1 подъёмный механизм", 0, ""},
          {"force", "Усилие", 80, "Н"},
          {"minHeight", "Мин. высота фасада", 200, "мм"},
          {"maxHeight", "Макс. высота фасада", 600, "мм"}}},
        {HwCategory::Handle,
         {{"centers", "Межосевое расстояние", 128, "мм"},
          {"length", "Длина ручки", 140, "мм"},
          {"holeDiameter", "Диаметр отверстий", 5, "мм"},
          {"edgeOffset", "От края фасада до оси ручки", 40, "мм"}}},
        {HwCategory::Confirmat,
         {{"faceDiameter", "Отверстие в пласти: диаметр (насквозь)", 7, "мм"},
          {"edgeDiameter", "Отверстие в торце: диаметр", 5, "мм"},
          {"edgeDepth", "Отверстие в торце: глубина", 50, "мм"},
          {"edgeOffset", "Отступ крайнего от края", 50, "мм"},
          {"pitch", "Максимальный шаг", 300, "мм"}}},
        {HwCategory::Dowel,
         {{"diameter", "Диаметр", 8, "мм"},
          {"faceDepth", "Глубина в пласти", 12, "мм"},
          {"edgeDepth", "Глубина в торце", 20, "мм"},
          {"edgeOffset", "Отступ крайнего от края", 32, "мм"},
          {"pitch", "Максимальный шаг", 160, "мм"}}},
        {HwCategory::Cam,
         {{"housingDiameter", "Корпус: диаметр", 15, "мм"},
          {"housingDepth", "Корпус: глубина", 13, "мм"},
          {"housingOffset", "Корпус: от торца до центра", 34, "мм"},
          {"edgeDiameter", "Стержень: отверстие в торце, диаметр", 8, "мм"},
          {"edgeDepth", "Стержень: отверстие в торце, глубина", 34, "мм"},
          {"boltDiameter", "Стержень: отверстие в пласти стенки, диаметр", 5, "мм"},
          {"boltDepth", "Стержень: отверстие в пласти стенки, глубина", 11, "мм"},
          {"edgeOffset", "Отступ крайнего от края", 50, "мм"},
          {"pitch", "Максимальный шаг", 400, "мм"}}},
        {HwCategory::ShelfPin, {{"diameter", "Диаметр", 5, "мм"}, {"depth", "Глубина", 10, "мм"}}},
        {HwCategory::Leg, {{"height", "Высота", 100, "мм"}, {"adjust", "Регулировка", 20, "мм"}}},
        {HwCategory::Other, {}},
    };
    return s.at(c);
}

double HardwareDef::p(const std::string& key) const {
    if (auto it = params.find(key); it != params.end()) return it->second;
    for (const auto& i : hwParamSchema(category))
        if (i.key == key) return i.def;
    return 0;
}

std::vector<double> HardwareDef::lengthList() const {
    std::vector<double> out;
    std::stringstream ss(lengths);
    std::string t;
    while (std::getline(ss, t, ',')) {
        const double v = std::atof(t.c_str());
        if (v > 0) out.push_back(v);
    }
    std::sort(out.begin(), out.end());
    return out;
}

Id builtinHardwareId(const std::string& key) { return derivedId("00000000-0000-4000-8000-0000000000f3", "hw." + key); }

std::vector<HardwareDef> defaultHardwareCatalog() {
    std::vector<HardwareDef> v;
    auto add = [&](const std::string& key, HwCategory c, const std::string& brand, const std::string& series, const std::string& name,
                   std::map<std::string, double> params, const std::string& lengths = {}, double price = 0) {
        HardwareDef d;
        d.id = builtinHardwareId(key);
        d.category = c;
        d.brand = brand;
        d.series = series;
        d.name = name;
        d.params = std::move(params);
        d.lengths = lengths;
        d.price = price;
        d.verified = false;
        d.note = brand == "Типовая" ? "Типовые размеры" : "Типовые размеры серии — перед производством сверьте с каталогом производителя "
                                                         "и укажите артикул";
        v.push_back(d);
    };
    // ---- типовая фурнитура ----
    add("generic.hinge.overlay", HwCategory::Hinge, "Типовая", "", "Петля накладная 110° с доводчиком", {{"overlay", 0}});
    add("generic.hinge.half", HwCategory::Hinge, "Типовая", "", "Петля полунакладная 110° с доводчиком", {{"overlay", 1}});
    add("generic.hinge.inset", HwCategory::Hinge, "Типовая", "", "Петля вкладная 110° с доводчиком", {{"overlay", 2}});
    add("generic.runner.ball", HwCategory::Runner, "Типовая", "", "Направляющие шариковые полного выдвижения (пара)",
        {{"type", 0}, {"sideGap", 13}}, "250,300,350,400,450,500,550,600,650");
    add("generic.runner.roller", HwCategory::Runner, "Типовая", "", "Направляющие роликовые (пара)",
        {{"type", 3}, {"sideGap", 13}, {"fullExtension", 0}, {"maxLoad", 20}}, "250,300,350,400,450,500,550,600");
    add("generic.runner.hidden", HwCategory::Runner, "Типовая", "", "Направляющие скрытого монтажа с доводчиком (пара)",
        {{"type", 1}, {"sideGap", 5}, {"maxLoad", 30}, {"holeHeight", 9}, {"bottomRecess", 13}}, "250,300,350,400,450,500,550");
    for (int h : {86, 118, 150, 186})
        add("generic.runner.metabox." + std::to_string(h), HwCategory::Runner, "Типовая", "",
            "Метабокс H" + std::to_string(h) + " (комплект боковин с направляющими)",
            {{"type", 2}, {"sideGap", 13}, {"maxLoad", 25}, {"holeHeight", 37}, {"sideHeight", h}, {"backHeight", h - 18}},
            "270,300,350,400,450,500");
    for (int f : {50, 80, 100, 120, 150})
        add(f == 80 ? "generic.lift.gas" : "generic.lift.gas." + std::to_string(f), HwCategory::Lift, "Типовая", "",
            "Газлифт " + std::to_string(f) + " Н", {{"force", f}, {"minHeight", 200}, {"maxHeight", 600}});
    for (int c : {96, 128, 160, 192, 256, 320})
        add("generic.handle." + std::to_string(c), HwCategory::Handle, "Типовая", "",
            "Ручка-скоба " + std::to_string(c) + " мм", {{"centers", c}, {"length", c + 12}});
    add("generic.confirmat.50", HwCategory::Confirmat, "Типовая", "", "Конфирмат 7×50", {});
    add("generic.confirmat.70", HwCategory::Confirmat, "Типовая", "", "Конфирмат 7×70", {{"edgeDepth", 65}});
    add("generic.dowel.8x30", HwCategory::Dowel, "Типовая", "", "Шкант 8×30", {});
    add("generic.cam.15", HwCategory::Cam, "Типовая", "", "Эксцентриковая стяжка (минификс) Ø15", {});
    add("generic.shelfpin.5", HwCategory::ShelfPin, "Типовая", "", "Полкодержатель 5 мм", {});
    add("generic.leg.100", HwCategory::Leg, "Типовая", "", "Опора регулируемая 100 мм", {});
    // ---- серии производителей (без артикулов; размеры типовые) ----
    add("blum.hinge.cliptop", HwCategory::Hinge, "Blum", "CLIP top BLUMOTION", "Blum CLIP top BLUMOTION 110° накладная",
        {{"cupDepth", 13}, {"cupOffset", 21.5}});
    add("blum.runner.tandem", HwCategory::Runner, "Blum", "TANDEM", "Blum TANDEM скрытого монтажа (пара)",
        {{"type", 1}, {"sideGap", 5}, {"holeHeight", 9}}, "270,300,350,400,450,500,550,600");
    add("blum.runner.movento", HwCategory::Runner, "Blum", "MOVENTO", "Blum MOVENTO скрытого монтажа (пара)",
        {{"type", 1}, {"sideGap", 5}, {"maxLoad", 40}, {"holeHeight", 9}}, "270,300,350,400,450,500,550,600");
    add("blum.runner.tandembox", HwCategory::Runner, "Blum", "TANDEMBOX antaro", "Blum TANDEMBOX antaro N (комплект)",
        {{"type", 2}, {"sideGap", 0}, {"maxLoad", 30}, {"holeHeight", 37}, {"sideHeight", 83}, {"bottomDeductW", 75},
         {"bottomDeductL", 24}, {"backDeductW", 87}, {"backHeight", 68}}, "270,300,350,400,450,500,550,600");
    add("blum.lift.aventos", HwCategory::Lift, "Blum", "AVENTOS", "Blum AVENTOS подъёмный механизм", {{"type", 1}});
    add("hettich.hinge.sensys", HwCategory::Hinge, "Hettich", "Sensys", "Hettich Sensys 110° накладная", {{"cupDepth", 13.5}});
    add("hettich.runner.quadro", HwCategory::Runner, "Hettich", "Quadro", "Hettich Quadro скрытого монтажа (пара)",
        {{"type", 1}, {"sideGap", 5}, {"holeHeight", 9}}, "250,300,350,400,450,500,550,600");
    add("hettich.runner.atira", HwCategory::Runner, "Hettich", "InnoTech Atira", "Hettich InnoTech Atira (металлобокс)",
        {{"type", 2}, {"sideGap", 0}, {"holeHeight", 37}, {"sideHeight", 70}, {"backHeight", 70}}, "270,300,350,400,450,500,550");
    add("boyard.hinge.overlay", HwCategory::Hinge, "Boyard", "", "Boyard петля накладная 110° с доводчиком", {});
    add("boyard.runner.ball", HwCategory::Runner, "Boyard", "", "Boyard направляющие шариковые (пара)",
        {{"type", 0}, {"sideGap", 13}}, "250,300,350,400,450,500,550,600");
    add("boyard.runner.metabox", HwCategory::Runner, "Boyard", "", "Boyard метабокс H86",
        {{"type", 2}, {"sideGap", 13}, {"holeHeight", 37}, {"sideHeight", 86}, {"backHeight", 68}},
        "270,300,350,400,450,500");
    return v;
}

const char* hwSlotName(const std::string& s) {
    if (s == "hinge") return "Петли";
    if (s == "runner") return "Направляющие";
    if (s == "handle") return "Ручки";
    if (s == "confirmat") return "Крепёж корпуса";
    if (s == "dowel") return "Шканты к эксцентрикам";
    if (s == "shelfPin") return "Полкодержатели";
    return "?";
}

HwCategory hwSlotCategory(const std::string& s) {
    if (s == "hinge") return HwCategory::Hinge;
    if (s == "runner") return HwCategory::Runner;
    if (s == "handle") return HwCategory::Handle;
    if (s == "confirmat") return HwCategory::Confirmat;
    if (s == "dowel") return HwCategory::Dowel;
    if (s == "shelfPin") return HwCategory::ShelfPin;
    return HwCategory::Other;
}

bool hwSlotAccepts(const std::string& s, HwCategory c) {
    if (s == "confirmat") return c == HwCategory::Confirmat || c == HwCategory::Cam || c == HwCategory::Dowel;
    return hwSlotCategory(s) == c;
}

std::map<std::string, Id> defaultHardwareSlots() {
    return {{"hinge", builtinHardwareId("generic.hinge.overlay")},
            {"runner", builtinHardwareId("generic.runner.ball")},
            {"handle", builtinHardwareId("generic.handle.128")},
            {"confirmat", builtinHardwareId("generic.confirmat.50")},
            {"dowel", builtinHardwareId("generic.dowel.8x30")},
            {"shelfPin", builtinHardwareId("generic.shelfpin.5")}};
}

// ---------- CSV ----------

namespace {
std::string num(double v) {
    std::ostringstream o;
    o << v;
    std::string s = o.str();
    for (auto& c : s) if (c == '.') c = ',';
    return s;
}
double parseNum(std::string s) {
    for (auto& c : s) if (c == ',') c = '.';
    return std::atof(s.c_str());
}
std::string esc(const std::string& s) {
    if (s.find_first_of(";\"\n") == std::string::npos) return s;
    std::string o = "\"";
    for (char c : s) { if (c == '"') o += '"'; o += c; }
    return o + "\"";
}
std::vector<std::string> splitCsvLine(const std::string& line, char sep) {
    std::vector<std::string> out;
    std::string cur;
    bool q = false;
    for (size_t i = 0; i < line.size(); ++i) {
        const char c = line[i];
        if (q) {
            if (c == '"' && i + 1 < line.size() && line[i + 1] == '"') { cur += '"'; ++i; }
            else if (c == '"') q = false;
            else cur += c;
        } else if (c == '"') q = true;
        else if (c == sep) { out.push_back(cur); cur.clear(); }
        else if (c != '\r') cur += c;
    }
    out.push_back(cur);
    return out;
}
std::string trim(std::string s) {
    while (!s.empty() && (s.back() == ' ' || s.back() == '\t')) s.pop_back();
    size_t i = 0;
    while (i < s.size() && (s[i] == ' ' || s[i] == '\t')) ++i;
    return s.substr(i);
}
}  // namespace

std::string hardwareCatalogCsv(const std::vector<HardwareDef>& lib) {
    std::string out = "Категория;Бренд;Серия;Артикул;Название;Цена;Ед.;Длины;Параметры;Примечание\n";
    for (const auto& d : lib) {
        std::string params;
        for (const auto& [k, v] : d.params) params += (params.empty() ? "" : ", ") + k + "=" + num(v);
        // длины через «/», чтобы не путать с запятой параметров
        std::string lens = d.lengths;
        for (auto& c : lens) if (c == ',') c = '/';
        out += esc(hwCategoryName(d.category)) + ";" + esc(d.brand) + ";" + esc(d.series) + ";" + esc(d.article) + ";" + esc(d.name) + ";" +
               num(d.price) + ";" + esc(d.unit) + ";" + esc(lens) + ";" + esc(params) + ";" + esc(d.note) + "\n";
    }
    return out;
}

HwImportResult importHardwareCsv(const std::string& csv0, std::vector<HardwareDef>& lib) {
    HwImportResult r;
    std::string csv = csv0;
    if (csv.size() >= 3 && (unsigned char)csv[0] == 0xEF && (unsigned char)csv[1] == 0xBB && (unsigned char)csv[2] == 0xBF) csv = csv.substr(3);
    std::stringstream ss(csv);
    std::string line;
    int lineNo = 0;
    char sep = ';';
    while (std::getline(ss, line)) {
        ++lineNo;
        if (trim(line).empty()) continue;
        if (lineNo == 1) {
            if (line.find(';') == std::string::npos && line.find('\t') != std::string::npos) sep = '\t';
            if (line.find("Категория") != std::string::npos || line.find("Название") != std::string::npos) continue;  // заголовок
        }
        auto f = splitCsvLine(line, sep);
        f.resize(10);
        for (auto& x : f) x = trim(x);
        if (f[4].empty()) {
            ++r.skipped;
            r.errors.push_back("строка " + std::to_string(lineNo) + ": нет названия");
            continue;
        }
        HardwareDef d;
        d.category = hwCategoryFromKey(f[0]);
        d.brand = f[1];
        d.series = f[2];
        d.article = f[3];
        d.name = f[4];
        d.price = parseNum(f[5]);
        d.unit = f[6].empty() ? "шт" : f[6];
        d.lengths = f[7];
        for (auto& c : d.lengths) if (c == '/' || c == ';' || c == ' ') c = ',';
        std::stringstream ps(f[8]);
        std::string kv;
        while (std::getline(ps, kv, ',')) {
            // «ключ=значение»; значения с десятичной запятой: «cupDepth=12,5» разбивается — склеиваем
            const auto eq = kv.find('=');
            if (eq == std::string::npos) {
                if (!d.params.empty() && !trim(kv).empty() && std::isdigit((unsigned char)trim(kv)[0])) {
                    auto& last = std::prev(d.params.end())->second;
                    last = parseNum(num(last) + "," + trim(kv));
                }
                continue;
            }
            const std::string k = trim(kv.substr(0, eq));
            bool known = false;
            for (const auto& i : hwParamSchema(d.category)) known |= i.key == k;
            if (!known) r.errors.push_back("строка " + std::to_string(lineNo) + ": неизвестный параметр «" + k + "» для категории «" +
                                           hwCategoryName(d.category) + "» — пропущен");
            else d.params[k] = parseNum(trim(kv.substr(eq + 1)));
        }
        d.note = f[9];
        d.verified = true;  // данные загружены пользователем из каталога
        auto it = std::find_if(lib.begin(), lib.end(), [&](const HardwareDef& x) {
            return x.brand == d.brand && x.article == d.article && x.name == d.name;
        });
        if (it != lib.end()) {
            d.id = it->id;
            *it = d;
            ++r.updated;
        } else {
            d.id = newId();
            lib.push_back(d);
            ++r.added;
        }
    }
    return r;
}

}  // namespace f3d
