// Единая модель проекта (ТЗ, разд. 2, 6, 13).
// Исходные данные (Project) хранят то, что задаёт пользователь: материалы,
// кромки, правила, сборки с параметрами, импортированные объекты.
// Детали, операции и фурнитура — производные: их строит генератор по правилам
// (Generated*). 2D, 3D, спецификация, раскрой и рендер читают одну и ту же
// производную модель; копий геометрии между режимами нет.
#pragma once
#include <array>
#include <map>
#include <set>
#include <string>
#include <vector>

#include "core/Diagnostics.h"
#include "core/Id.h"
#include "core/Parameters.h"
#include "drawing/DrawingDoc.h"
#include "furniture/Hardware.h"

namespace f3d {

// ---------- справочники ----------

enum class MaterialKind { Chipboard, MDF, HDF, Plywood, Solid, HPL, Veneer, Glass, Metal, Plastic };
const char* materialKindName(MaterialKind k);

struct Material {
    Id id;
    std::string name;          // «ЛДСП Белый 16»
    MaterialKind kind = MaterialKind::Chipboard;
    double thickness = 16;     // мм
    std::string decor;         // название декора
    std::string color = "#d8d4cc";  // базовый цвет для визуализации (PBR albedo)
    double roughness = 0.6;    // PBR
    double metallic = 0.0;     // PBR
    bool hasGrain = false;     // есть направление текстуры
    double density = 650;      // кг/м³
    double pricePerM2 = 0;     // цена листа за м²
    double sheetLength = 2800; // формат листа, мм
    double sheetWidth = 2070;
};

enum class EdgeKind { PVC, ABS, Melamine, Veneer, Aluminium };
const char* edgeKindName(EdgeKind k);

struct EdgeBand {
    Id id;
    std::string name;          // «ПВХ 2 мм белая»
    EdgeKind kind = EdgeKind::PVC;
    std::string color = "#f2f2f0";   // декор (в 3D)
    double thickness = 2;      // мм — уменьшает заготовку
    double width = 22;         // должна быть больше толщины детали
    double premill = 0;        // предфрезеровка торца перед кромлением, мм на сторону — увеличивает заготовку
    double lengthAllowance = 30;     // припуск длины кромки на торец (свесы, торцовка), мм — в расход
    double pricePerM = 0;
};

// Редактируемые инженерные правила (ТЗ, разд. 7): зазоры, отступы, диаметры,
// глубины, шаги крепежа, схемы петель. Ключ — имя вида «door.gap».
struct Rule {
    double value = 0;
    std::string unit;
    std::string group;
    std::string description;
};
using RuleSet = std::map<std::string, Rule>;
RuleSet defaultRules();

// ---------- исходные объекты ----------

struct Placement {
    double x = 0, y = 0, z = 0;  // мм, мировые координаты левого-переднего-нижнего угла
    double rotZ = 0;             // поворот вокруг вертикали, градусы
};

enum class AssemblyType { Cabinet, KitchenRow };   // KitchenRow — ряд кухни: раскладывает модули, строит столешницу и цоколь

// Ориентация плиты (как в Базисе): горизонтальная, фронтальная, вертикальная.
// Локальные оси детали: u — длина, v — ширина, w — толщина.
enum class PanelOrient { Horizontal, Frontal, Vertical };

enum class PartRole { Side, Top, Bottom, Partition, Shelf, Divider, Back, Plinth, Door,
                      DrawerFront, DrawerSide, DrawerBack, DrawerBottom, Glass,   // Glass — стекло рамочного фасада
                      Rail, Countertop, WallPanel, Filler,                        // царга, столешница, стеновая, доборная
                      Appliance,                                                  // техника — габарит, не в раскрой
                      Panel };   // нарисованная панель, назначение не задано (дно, полка, бок… — выбирает конструктор)
const char* roleName(PartRole r);

// Компонент (как объект библиотеки Базиса): любая модель из панелей, которую цех собирает сам и хранит в библиотеке.
// Место установки решает, куда компонент встаёт и от чего берёт габарит W×H×D:
//   Room — изделие в помещении; Row — модуль в ряду кухни; Niche — наполнение ниши (полки, штанга, перегородки);
//   DrawerBox — короб ящика (габарит — по нише и направляющим, их выбирают при вставке); Front — фасад (габарит — проём).
enum class ComponentMount { Room, Row, Niche, DrawerBox, Front };
const char* componentMountName(ComponentMount m);   // «В помещение», «В ряд кухни» …
const char* componentMountKey(ComponentMount m);
ComponentMount componentMountFromKey(const std::string& k);

// Движение своей панели в анимации: выдвигается (ящик), открывается на петлях, откидывается
enum class PartMotion { None, Slide, HingeLeft, HingeRight, FlapUp, FlapDown };
const char* partMotionName(PartMotion m);

// Фурнитура компонента «по схеме»: в модели задано назначение (категория, при необходимости тип), а конкретную
// позицию каталога выбирают при вставке. Параметры выбранной позиции доступны в формулах: «key.param» (runner.sideGap).
struct HardwareSlot {
    std::string key;               // латиница: runner, hinge, pin …
    std::string name;              // «Направляющие», «Полкодержатели»
    HwCategory category = HwCategory::Other;
    int type = -1;                 // фильтр по параметру type позиции (−1 — любой)
    std::string quantity = "1";    // формула количества
    Id defaultId;                  // позиция по умолчанию (пусто — первая подходящая в каталоге)
    Id host;                       // своя панель, на которую ставится (пусто — без привязки)
};

// Грани детали: A — лицевая пласть (w = T), B — тыльная (w = 0), торцы по u/v.
enum class PartFace { A, B, UMin, UMax, VMin, VMax };
const char* faceName(PartFace f);

enum class OpType { Hole, Groove };

struct Operation {
    Id id;
    OpType type = OpType::Hole;
    PartFace face = PartFace::A;
    // Отверстие: (p1, p2) — координаты центра в системе грани (для пласти: u, v;
    // для торца UMin/UMax: v, w; для VMin/VMax: u, w). diameter, depth, through.
    double p1 = 0, p2 = 0;
    double diameter = 0, depth = 0;
    bool through = false;
    // Паз (на пласти): вдоль оси u (alongU) или v, смещение центра offset,
    // ширина width, глубина depth, от start до end по длине.
    bool alongU = true;
    double offset = 0, width = 0, start = 0, end = 0;
    std::string purpose;  // «конфирмат», «полкодержатель», «чашка петли», «паз под дно»
};

// Ручная правка детали поверх правил (ключ — roleKey детали). Размер и положение хранятся
// как отклонения от правила, поэтому правка переживает пересчёт изделия. base* — значения
// правила на момент правки: если правило их изменило, выдаётся предупреждение (не молча).
// ===================== Единая модель изделия: корпус → дерево ниш =====================
// Ниша — пустое пространство, ограниченное панелями. Деление ниши стойкой (по X) или полкой (по Z)
// даёт дочерние ниши; лист дерева — наполнение (ящик, штанга или пусто). Фасады навешиваются на ниши.
// Метод конструирования решает только, КАК стыкуются детали (крыша/дно, задняя стенка, фасады, зазоры).
// Свойства конкретной детали (материал, кромка, отверстия) — единый слой PartOverride по roleKey.

// Размер участка ниши вдоль оси деления
struct ZoneSize {
    enum class Kind { Rest, Mm, Percent };
    Kind kind = Kind::Rest;   // Rest — остаток делится поровну между «остаточными» участками
    double value = 0;         // мм (в свету) или % от доступного
};

enum class SplitAxis { None, X, Z };      // X — стойки (вертикальные), Z — полки (горизонтальные)
enum class ZoneFill { Empty, Drawer, Rod, Component };   // Component — компонент библиотеки (место «в нишу»)

// Разделитель между соседними нишами
struct Divider {
    bool panel = true;         // false — деление без панели (например, между ящиками)
    bool adjustable = false;   // для полки (Z): съёмная на полкодержателях; иначе — жёсткая на крепеже
};

struct Zone {
    Id id;
    SplitAxis split = SplitAxis::None;
    std::vector<Zone> kids;            // при делении — не меньше двух
    std::vector<ZoneSize> sizes;       // размер каждой дочерней ниши
    std::vector<Divider> dividers;     // kids.size() − 1
    ZoneFill fill = ZoneFill::Empty;   // для листа
    Id componentId;                    // fill = Component: определение компонента проекта
    std::map<std::string, Id> hwChoice;   // выбранная при вставке фурнитура компонента (ключ слота → позиция каталога)
    std::map<std::string, std::string> cmpParams;   // открытые параметры компонента у этой вставки (имя → формула)
    std::array<double, 3> cmpOffset{0, 0, 0};       // смещение компонента в нише по X, Y, Z
    bool leaf() const { return split == SplitAxis::None || kids.empty(); }
    Zone* find(const Id& zid);
    const Zone* find(const Id& zid) const;
    Zone* parentOf(const Id& zid, int* index = nullptr);
};

enum class FrontKind { Door, DoorPair, Flap, Drawer, Fixed };   // дверь, пара, откидной, фасад ящика, глухая панель
enum class HingeSide { Auto, Left, Right, Top };

// Вид и поведение фасада — одинаково для двери, откидного и фасада ящика; всё «по умолчанию» берётся из метода
struct FrontLook {
    enum class Overlay { Method, Full, Half, Inset };   // по методу, накладной, полунакладной, вкладной
    Overlay overlay = Overlay::Method;
    double gap = -1, edgeGap = -1;                      // < 0 — из метода
    enum class Opening { Handle, PushToOpen, Gola };    // ручка, толкатель, профиль Gola (без ручки)
    Opening opening = Opening::Handle;
    Id handleId;                                        // пусто — ручка изделия/метода
    enum class Orient { Auto, Vertical, Horizontal };
    Orient orient = Orient::Auto;                       // авто: дверь — вертикально, ящик/откидной — горизонтально
    double handleEdge = -1;                             // от края фасада до оси ручки (< 0 — по каталогу)
    double handleHeight = -1;                           // ось ручки от низа фасада (< 0 — авто)
    enum class Style { Flat, Milled, FrameGlass, Glass };   // гладкий, фрезерованный, рамка со стеклом, стекло
    Style style = Style::Flat;
    Id materialId;                                      // пусто — слот «facade» (для стекла — стекло библиотеки)
    double frame = 70;                                  // ширина рамки / отступ фрезеровки
    Id glassId;                                         // стекло рамочного фасада (пусто — первое стекло библиотеки)
    Id liftId;                                          // откидной: подъёмник (пусто — подбор по массе и высоте)
    Id hingeId;                                         // петли этого фасада (пусто — по изделию; kNoHardware — без петель)
    Id componentId;                                     // свой фасад из библиотеки (место «фасад»); пусто — по виду style
    std::map<std::string, Id> hwChoice;
    std::map<std::string, std::string> cmpParams;
};
const char* frontStyleName(FrontLook::Style s);

// Ящик: направляющие, длина, высота короба, нагрузка. Тип короба — по направляющим:
// шариковые/роликовые — короб ЛДСП с дном в паз; скрытого монтажа — короб ЛДСП с поднятым дном;
// металлобокс (Tandembox, метабокс) — металлические боковины из комплекта, из плиты дно и задняя стенка.
struct DrawerSpec {
    Id runnerId;             // пусто — направляющие изделия/метода
    double length = -1;      // длина направляющих (< 0 — самая длинная, что помещается)
    double boxHeight = -1;   // высота короба ЛДСП (< 0 — по фасаду); у металлобокса — высота боковины из каталога
    double load = -1;        // ожидаемая нагрузка, кг (< 0 — не задана)
    Id componentId;          // своя конструкция короба из библиотеки (место «короб ящика»); пусто — встроенная по направляющим
    std::map<std::string, Id> hwChoice;
    std::map<std::string, std::string> cmpParams;
    std::array<double, 3> cmpOffset{0, 0, 0};
};
const char* drawerBoxName(int runnerType);

// Фасад на одну или несколько соседних ниш (прямоугольник, охватывающий их). Фасад ящика — на нишу с ящиком.
struct Front {
    Id id;
    FrontKind kind = FrontKind::Door;
    HingeSide hinge = HingeSide::Auto;
    std::vector<Id> zones;
    FrontLook look;
    DrawerSpec drawer;       // для фасада ящика
};

// Метод конструирования (библиотека проекта): как стыкуются детали
struct ConstructionMethod {
    Id id;
    std::string name = "Стандарт";
    bool camOutside = false;   // корпус эксцентрика — на наружной пласти детали (иначе — на обращённой внутрь изделия)
    enum class Mount { Between, Over, Rails };     // между боковинами, на/под боковинами, царги (крыша нижних модулей кухни)
    Mount top = Mount::Between, bottom = Mount::Between;
    enum class Back { Overlay, Groove, None };     // задняя стенка накладная, в паз, без неё
    Back back = Back::Overlay;
    double backInset = 2;          // накладная: меньше корпуса с каждой стороны
    double backGrooveOffset = 10;  // в паз: от заднего края до паза
    double backGrooveDepth = 8;
    bool backSplit = true;         // делить заднюю стенку по стойкам, если больше листа
    double backJointGap = 2;
    enum class Plinth { Panel, Legs, None };
    Plinth plinth = Plinth::Panel;
    double plinthHeight = 80, plinthInset = 50;
    enum class Fronts { Overlay, Inset };          // накладные или вкладные фасады
    Fronts fronts = Fronts::Overlay;
    double doorGap = 3, edgeGap = 1.5, insetReveal = 2;
    double doorMaxWidth = 650;     // шире — пара дверей (при «авто»)
    double dividerSetback = 0;     // стойки и жёсткие полки: отступ от переднего края
    double shelfSetback = 20;      // съёмные полки: отступ от переднего края
    double shelfSideGap = 1;       // съёмные полки: зазор до стенок на сторону
    double shelfPitch = 400;       // шаг для команды «полки с шагом»
    double drawerHeight = 180;     // высота фасада ящика для команды «ящики»
    double runnerGap = 13, drawerBoxReduce = 60;
    double drawerGrooveOffset = 10, drawerGrooveWidth = 4, drawerGrooveDepth = 6;
    double minZone = 100;          // минимальный размер ниши в свету
    std::map<std::string, Id> hardware;   // фурнитура по умолчанию: hinge, runner, handle, confirmat, dowel, shelfPin
    // Правила кромления по видимости торца: front — лицевые (смотрят вперёд), visible — видимые,
    // hidden — скрытые (прижаты к другой детали, к полу, к задней стенке), facade — фасады. Пусто — не кромить.
    std::map<std::string, Id> edges;
};
// классы торцов для правил кромления
inline const char* const kEdgeClasses[] = {"front", "visible", "hidden", "facade"};
const char* edgeClassName(const std::string& cls);
ConstructionMethod defaultMethod();

// ===================== Кухня =====================
// Стандарт кухни (библиотека проекта): размеры, от которых строятся все модули ряда. Свои наборы — для своих кухонь.
// Метод конструирования по-прежнему решает стыки; стандарт — только высоты, глубины и подвес.
struct KitchenStandard {
    Id id;
    std::string name = "Стандарт 850";
    double counterTop = 850;        // верх столешницы от пола
    double counterThickness = 38;
    double counterOverhang = 40;    // свес столешницы спереди от корпуса (над фасадом)
    double baseDepth = 560;         // глубина корпуса нижних модулей
    double plinth = 100;            // высота опор / цоколя
    double plinthInset = 50;        // цоколь от переднего края корпуса
    double wallBottom = 1400;       // низ навесных от пола
    double wallHeight = 720;
    double wallDepth = 300;
    double tallHeight = 2120;       // высота пеналов (обычно = верх навесных)
    double wallPanel = 6;           // стеновая панель между столешницей и навесными (0 — нет)
    double hoodClearance = 650;     // от варочной до низа вытяжки / навесного
};
KitchenStandard defaultKitchenStandard();

// Тип кухонного модуля: задаёт стартовое дерево ниш, технику и линию (нижняя, верхняя, пенал)
enum class KitchenModule { None, Base, BaseDrawers, Sink, Oven, Dishwasher, Corner, Wall, WallDryer, WallHood, WallCorner, Tall, Fridge, Filler };
const char* kitchenModuleName(KitchenModule m);
enum class KitchenLine { Base, Wall, Tall };
KitchenLine kitchenLine(KitchenModule m);

// Ряд кухни (изделие типа KitchenRow): модули по порядку вдоль стены, столешница, цоколь, стеновая панель
struct KitchenRowData {
    Id standardId;                  // пусто — первый стандарт библиотеки
    std::vector<Id> base;           // нижние и пеналы — слева направо
    std::vector<Id> wall;           // навесные — слева направо
    double wallStart = 0;           // отступ навесных от начала ряда
    double length = 0;              // длина места у стены (0 — по модулям); остаток — доборной панелью
    double baseStart = 0;           // отступ нижних от начала ряда (угол: место под соседний ряд)
    bool countertop = true, plinth = true, wallPanel = true;
    Id counterMaterial;             // пусто — «Столешница» из библиотеки
};

// Свойства конкретной детали поверх метода: материал, кромка, отверстия
// Форма детали в плане (u — по длине, v — по ширине): углы и дуги сторон. Пусто — прямоугольник.
// Углы: 0 — (0,0), 1 — (L,0), 2 — (L,W), 3 — (0,W). Стороны — как кромка: 0 — u=0, 1 — u=L, 2 — v=0, 3 — v=W.
struct CornerShape {
    enum Kind { Square, Radius, Chamfer, Notch } kind = Square;
    double a = 0, b = 0;   // радиус; фаска a (по u) × b (по v); вырез a (по u) × b (по v)
};
struct PartContour {
    std::array<CornerShape, 4> corners;
    std::array<double, 4> bulge{0, 0, 0, 0};   // стрела дуги стороны, мм: > 0 — выпуклая наружу, < 0 — вогнутая
    bool empty() const {
        for (const auto& c : corners) if (c.kind != CornerShape::Square) return false;
        for (double b : bulge) if (b != 0) return false;
        return true;
    }
};

// Столярное соединение двух деталей пересечением (без крепежа): a и b — ключи ролей.
// Butt — «a закрывает b»: b обрезается по a (или не обрезается — осознанное перекрытие);
// Miter — ус: торцы обеих скашиваются по диагонали угла; HalfLap — вполдерева (полупаз в каждой);
// Tenon — шип-паз: шипы на торце b, гнёзда в a.
struct CarpentryJoint {
    Id id;
    enum Kind { Butt, Miter, HalfLap, Tenon } kind = Butt;
    std::string a, b;
    double gap = 0;       // ус — внутренний зазор; шип — зазор в гнезде на сторону; «закрывает» — зазор между деталями
    int count = 2;        // шипов
    double length = 0;    // длина шипа (0 — 2/3 толщины a)
    double tenonT = 0;    // толщина шипа (0 — во всю толщину b: шип-прорезь)
    double toolR = 3;     // радиус фрезы: подрезка внутренних углов пазов
    bool noTrim = false;  // «закрывает»: не обрезать — перекрытие допускается
};
const char* carpentryKindName(CarpentryJoint::Kind k);

struct PartOverride {
    Id materialId;                      // пусто — по слоту материала
    bool contourSet = false;            // своя форма детали (углы, дуги) поверх правил
    PartContour contour;
    bool edgesSet = false;
    std::array<Id, 4> edges;
    std::vector<Operation> opsAdded;    // отверстия, добавленные вручную (и изменённые автоматические)
    std::vector<Id> opsRemoved;         // убранные автоматические отверстия (по ID)
    bool hasOps() const { return !opsAdded.empty() || !opsRemoved.empty(); }
    bool empty() const { return materialId.empty() && !edgesSet && !hasOps() && !contourSet; }
};

// «Без фурнитуры» в выборе позиции: петли, подъёмник, ручка, направляющие, полкодержатели не ставятся
inline const char* const kNoHardware = "none";

// Замена крепежа на стыке двух деталей (ключ «joint:<пласть>|<торец>») или полкодержателей полки («pins:<полка>»):
// тип (−1 — как в изделии, 0 — без крепежа, иначе HwCategory), позиция каталога, число штук, сторона корпуса
// эксцентрика (−1 — по методу, 0 — внутрь, 1 — снаружи) и удалённые штуки (номера по шву).
struct JointOverride {
    int type = -1;
    Id defId;
    int count = 0;           // 0 — по шагу правил
    int housing = -1;
    std::set<int> removed;
    bool empty() const { return type < 0 && defId.empty() && count <= 0 && housing < 0 && removed.empty(); }
};

// Своя деталь, добавленная вручную в изделие
struct CustomPart {
    Id id;
    std::string name = "Деталь";
    PanelOrient orient = PanelOrient::Horizontal;
    double x0 = 0, y0 = 0, z0 = 0;      // мин. угол в координатах изделия
    double length = 500, width = 300;
    Id materialId;                      // пусто — материал корпуса
    std::array<Id, 4> edges;
    // Формулы (как в Базисе): длина, ширина, X, Y, Z от параметров изделия W, H, D, толщины T и правил rule.*;
    // пусто — число выше. Модуль из таких панелей пересчитывается при другой ширине/высоте/глубине.
    PartContour contour;                 // форма в плане: скругления, фаски, вырезы углов, дуги сторон
    std::array<std::string, 5> formula;
    PartRole role = PartRole::Divider;  // назначение (спецификация, кромка, проверки); roleSet = false — по ориентации
    bool roleSet = false;
    bool edgesAuto = false;             // кромка по правилам метода (классы торцов), а не заданная вручную
    PartMotion motion = PartMotion::None;
    bool hasFormula() const {
        for (const auto& f : formula) if (!f.empty()) return true;
        return false;
    }
};

// Связь «точка к точке» (как сопряжение в Fusion 360 / Inventor): точка детали part ставится в точку детали target
// со смещением off (мм, в осях изделия). Точки — доли габарита деталей (0…1). Связь держится при пересчёте:
// сдвинулась цель — деталь едет следом.
struct PartMate {
    Id id;
    std::string part, target;                  // roleKey деталей этого изделия
    std::array<double, 3> pf{0, 0, 0}, tf{0, 0, 0};
    std::array<double, 3> off{0, 0, 0};
};
std::string matePointName(const std::array<double, 3>& f);   // «угол», «середина ребра», «центр грани», «центр»

struct Assembly {
    Id id;
    std::string name;
    AssemblyType type = AssemblyType::Cabinet;
    Placement placement;
    ParameterSet params;                       // W, H, D, sections ...
    std::map<std::string, Id> materialSlots;   // body, back, facade, drawerBox, drawerBottom
    std::map<std::string, Id> edgeSlots;       // замена правил кромления метода: front, visible, hidden, facade (пусто — не кромить)
    bool visible = true;
    std::set<Id> hiddenParts;                  // скрытые детали (id детали) — только отображение, в расчётах участвуют
    bool locked = false;
    bool mirrored = false;  // зеркальное исполнение (отражение по ширине): петли, ящики, присадка — с другой стороны
    Zone root;                                  // внутренний объём корпуса — дерево ниш
    std::vector<CarpentryJoint> carpentry;      // столярные соединения деталей (ус, вполдерева, шип-паз, «закрывает»)
    std::vector<Front> fronts;                  // фасады на ниши
    Id methodId;                                // метод конструирования (пусто — первый в библиотеке)
    std::map<std::string, PartOverride> overrides;  // свойства деталей (по roleKey)
    std::vector<CustomPart> customParts;        // свободные детали, не делящие ниш
    std::map<std::string, Id> hardwareSlots;    // замена фурнитуры метода для этого изделия (пусто — как в методе)
    std::vector<PartMate> mates;                // связи «точка к точке» (для свободных деталей)
    std::map<std::string, JointOverride> jointOverrides;   // замены крепежа стыков и полкодержателей
    // кухня: модуль — тип и ряд; ряд — состав и настройки
    KitchenModule module = KitchenModule::None;
    Id kitchenRow;
    double moduleH = 0, moduleD = 0;            // своя высота/глубина модуля в ряду (0 — по стандарту кухни)
    KitchenRowData row;
    // свободная модель (компонент): без корпуса и ниш — только свои панели, связи и фурнитура по слотам.
    // design — габарит, в котором панели нарисованы: при другом W×H×D панели без формул растягиваются по привязкам.
    bool freeform = false;
    ComponentMount mount = ComponentMount::Room;
    std::array<double, 3> design{0, 0, 0};
    std::vector<HardwareSlot> hwSlots;
    std::map<std::string, Id> hwChoice;
    Id editsComponent;                          // временное изделие-редактор определения компонента проекта
    // связанная вставка: изделие — копия определения linkDef; правка любой копии меняет определение и все копии.
    // Своими у копии остаются имя, место, габарит W×H×D, зеркальность, ряд кухни, видимость.
    Id linkDef;
    std::string linkSig;                        // подпись определения на момент последней синхронизации
    const PartMate* mateOf(const std::string& roleKey) const {
        for (const auto& m : mates) if (m.part == roleKey) return &m;
        return nullptr;
    }
};

struct ImportedObject {     // справочная геометрия: техника, мойка, интерьер
    Id id;
    std::string name;
    std::string sourceFile;   // исходный файл (для истории)
    std::string brepData;     // геометрия в формате BREP OCCT (встраивается в проект)
    Placement placement;
    std::string color = "#9aa3ad";
    bool visible = true;
    bool locked = false;
};

// Вспомогательная линия (как в Базисе): бесконечная прямая в плоскости вида, в которой её построили.
enum class GuidePlane { XY, XZ, YZ };   // план (сверху), фронтальная (спереди/сзади), профильная (слева/справа)
struct GuideLine {
    Id id;
    GuidePlane plane = GuidePlane::XY;
    double px = 0, py = 0, pz = 0;      // точка на прямой, мм
    double dx = 1, dy = 0, dz = 0;      // направление (единичное)
};
const char* guidePlaneName(GuidePlane p);
// Ограничение на плане для привязки изделий: axis 0 — линия X = value, 1 — Y = value.
// false — линия не задаёт положение на полу (горизонталь в виде спереди, наклонная и т. п.).
bool guideFloorConstraint(const GuideLine& g, int& axis, double& value);

// Помещение: внутренний контур комнаты, стены наружу от контура (функции — furniture/Room.h)
// Проём в стене помещения
enum class OpeningKind { Window, Door, Passage };
struct RoomOpening {
    Id id;
    OpeningKind kind = OpeningKind::Window;
    int wall = 0;          // номер стены (сторона контура i → i+1)
    double offset = 500;   // от начала стены (внутренний угол) до края проёма, мм
    double width = 1200;
    double height = 1400;
    double sill = 900;     // высота низа проёма от пола (у двери — 0)
};
const char* openingKindName(OpeningKind k);

// Колонна или короб (вентиляция, стояк) — препятствие на всю высоту помещения
struct RoomColumn {
    Id id;
    std::string name = "Колонна";
    double x = 0, y = 0;   // левый передний угол
    double w = 400, d = 400;
};

struct Room {
    Id id;
    std::string name = "Помещение";
    // Внутренний контур (как меряет замерщик), против часовой стрелки при взгляде сверху, мм
    std::vector<std::array<double, 2>> points;
    double height = 2700;     // высота потолка
    double thickness = 120;   // толщина стен (наружу от контура)
    bool visible = true;
    bool locked = true;       // помещение не таскается мышью случайно
    std::vector<RoomOpening> openings;
    std::vector<RoomColumn> columns;
};

struct CameraView {
    std::string name;
    std::array<double, 3> eye{0, 0, 0}, center{0, 0, 0}, up{0, 0, 1};
    double fovDeg = 45;
    bool perspective = true;
};

struct RenderSettings {
    int quality = 1;          // 0 черновой, 1 стандартный, 2 высокий, 3 максимальный
    double exposure = 0;      // EV
    bool shadows = true;
    int outWidth = 1920, outHeight = 1080;
};

struct ProjectInfo {
    Id id;
    std::string name = "Новый проект";
    std::string customer;
    std::string author;
    std::string created;  // ISO 8601
    std::string modified;
    std::string units = "mm";
};

// Ручной размер в модели (линейка → «закрепить»). Каждый конец привязан к детали — точка задана
// долями её габарита (0…1 по X, Y, Z изделия), поэтому размер следует за деталью; без детали — точка в мире.
struct DimAnchor {
    Id partId;                       // пусто — точка в мире
    double fx = 0, fy = 0, fz = 0;   // доли габарита детали
    double x = 0, y = 0, z = 0;      // мировые координаты (если partId пусто)
};
struct ModelDim {
    Id id;
    DimAnchor a, b;
    int axis = -1;                   // −1 — расстояние по прямой; 0/1/2 — только по X/Y/Z
};

// Определение компонента в проекте (ниша, короб ящика, фасад): тело — свободная модель. Все вставки ссылаются
// на одно определение: исправили — обновились все. libFile — файл библиотеки, из которого взят (для обновления).
struct ComponentDef {
    Id id;
    std::string libFile, group, description;
    Assembly body;
    bool linked = false;   // определение связанных вставок изделий (корпус как есть, не свободная модель)
};

// Подложка: фото или эскиз заказчика на плоскости — для обводки и сверки размеров.
// Начало — левый нижний угол картинки; ширина — в мм, высота — по пропорции картинки.
struct Underlay {
    Id id;
    std::string name;
    enum Plane { Floor, Front, Side } plane = Front;   // пол (XY), передняя стена (XZ), боковая стена (YZ)
    double x = 0, y = 0, z = 0;
    double width = 1000;      // мм
    double rotDeg = 0;        // поворот в своей плоскости вокруг начала
    double opacity = 0.5;     // 0 — невидима, 1 — непрозрачна
    bool visible = true;
    std::string image;        // байты картинки (PNG/JPEG)
    int pxW = 0, pxH = 0;     // размер картинки в пикселях
    double height() const { return pxW > 0 ? width * pxH / pxW : width; }
    // точка картинки (s, t — доли ширины и высоты от левого нижнего угла) → координаты
    void at(double s, double t, double out[3]) const;
    // в плоскость картинки: координаты → (s, t)
    void toImage(const double p[3], double& s, double& t) const;
};
// Калибровка: точки a и b на подложке на самом деле в dist мм — масштаб вокруг a
bool calibrateUnderlay(Underlay& u, const double a[3], const double b[3], double dist);

struct Project {
    ProjectInfo info;
    std::vector<Material> materials;
    std::vector<EdgeBand> edges;
    RuleSet rules;
    std::vector<Assembly> assemblies;
    std::vector<ImportedObject> imported;
    std::vector<CameraView> cameras;
    std::vector<Underlay> underlays;          // подложки-картинки
    std::vector<GuideLine> guides;
    std::vector<Room> rooms;
    RenderSettings render;
    std::vector<ModelDim> dims;              // ручные размеры в модели
    std::vector<HardwareDef> hardware;       // каталог фурнитуры и крепежа проекта
    std::vector<ConstructionMethod> methods; // методы конструирования
    std::vector<KitchenStandard> kitchenStandards;   // стандарты кухни
    const KitchenStandard& kitchenStandard(const Id& id) const;
    std::vector<DrawingSheetDef> drawings;   // листы чертежей проекта
    std::vector<ComponentDef> components;    // компоненты, вставленные в ниши, ящики, фасады
    const ComponentDef* component(const Id& id) const;
    ComponentDef* component(const Id& id);
    DrawingStyle drawingStyle = defaultDrawingStyle();

    const Material* material(const Id& id) const;
    Room* room(const Id& id);
    const Room* room(const Id& id) const;
    const EdgeBand* edge(const Id& id) const;
    const HardwareDef* hardwareDef(const Id& id) const;
    const ConstructionMethod* method(const Id& id) const;   // пусто/нет — первый метод; методов нет — nullptr
    const ConstructionMethod& methodOf(const Assembly& a) const;
    Id hardwareSlot(const Assembly& a, const std::string& slot) const;  // изделие → метод
    Id edgeFor(const Assembly& a, const std::string& cls) const;        // правило кромления: изделие → метод
    Assembly* assembly(const Id& id);
    const Assembly* assembly(const Id& id) const;
};

// Проект с библиотекой по умолчанию (материалы ТЗ: ЛДСП 16, ХДФ 3, МДФ 19 и др.).
Project makeDefaultProject();
// Шкаф по умолчанию — контрольное изделие ТЗ: 1800 × 2400 × 600, 3 двери.
Assembly makeDefaultCabinet(const Project& prj, const std::string& name = "Шкаф");
// Пустая свободная модель (компонент): габарит W×H×D, материалы по умолчанию, без корпуса и ниш.
// design = габарит: панели, нарисованные в нём, растягиваются по привязкам к краям при другом размере.
Assembly makeComponentBody(const Project& prj, ComponentMount mount, double W, double H, double D, const std::string& name);

// ---------- производная модель ----------

const char* orientName(PanelOrient o);



struct Part {
    Id id;            // стабильный: derivedId(assemblyId, roleKey)
    std::string roleKey;  // «side.L», «shelf.s2.n1», «door.s1.L»
    PartRole role = PartRole::Side;
    std::string name;     // «Бок левый»
    Id assemblyId;
    Id materialId;
    PanelOrient orient = PanelOrient::Horizontal;
    double x0 = 0, y0 = 0, z0 = 0;   // мин. угол в координатах сборки, мм
    double length = 0, width = 0, thickness = 0;  // u, v, w
    bool grainAlongLength = true;
    // Кромка по торцам: UMin, UMax, VMin, VMax (пустой ID — без кромки)
    std::array<Id, 4> edges;
    std::vector<Operation> ops;
    bool edited = false;   // есть свойства поверх метода (PartOverride)
    std::array<double, 4> bevel{0, 0, 0, 0};   // скос торца стороны: на сколько короче короткая пласть, мм (ус)
    std::array<bool, 4> bevelShortA{false, false, false, false};   // короткая — пласть A (иначе B)
    PartContour contour;   // форма в плане (пусто — прямоугольник); заготовка — описанный прямоугольник
    bool custom = false;   // свободная деталь (CustomPart)
    bool ruleEdges = false;   // своя деталь с кромкой по правилам метода (edgesAuto)
    bool keepEdges = false;   // деталь компонента с кромкой, заданной в модели, — правила её не трогают
    Id componentId;           // деталь вставленного компонента (определение проекта)
    std::string groupKey;     // детали одного фасада/короба из компонента — общий ключ (анимация, выбор)
    PartMotion motion = PartMotion::None;
    // место в дереве ниш: разделитель (zoneId — делимая ниша, divider — номер) или содержимое ниши / фасад
    Id zoneId;
    int divider = -1;
    Id frontId;

    // Габарит в координатах сборки (dx, dy, dz)
    std::array<double, 3> extent() const;
};

enum class HardwareKind { Hinge, Runner, Handle, Confirmat, ShelfPin, Leg, Appliance };
const char* hardwareName(HardwareKind k);

struct HardwareItem {
    Id id;
    HardwareKind kind = HardwareKind::Hinge;
    std::string article;   // артикул/модель
    std::string name;
    Id hostPartId;         // деталь, на которую ставится
    Id defId;              // позиция каталога (пусто — по правилам)
    double price = 0;      // за единицу, из каталога
    double length = 0;     // для направляющих
    int quantity = 1;
};

// Ниша в результате пересчёта: габарит в свету (координаты изделия) — для выбора в 3D и панели
struct ZoneBox {
    Id id;
    std::string name;      // «Ниша 2.1»
    bool leaf = true;
    ZoneFill fill = ZoneFill::Empty;
    SplitAxis split = SplitAxis::None;
    double x0 = 0, x1 = 0, y0 = 0, y1 = 0, z0 = 0, z1 = 0;
    int depth = 0;         // уровень в дереве (0 — корень)
};

// Стык двух деталей с крепежом (applyJoints): для свойств детали — замена и удаление крепежа
struct JointInfo {
    Id facePartId;      // деталь, в пласть которой входит крепёж («стенка»)
    Id edgePartId;      // деталь, торец которой упирается («полка», «крыша»)
    HwCategory type = HwCategory::Confirmat;
    int fasteners = 0;  // сколько единиц крепежа
    double length = 0;  // длина стыка
    std::string key;    // «joint:<пласть>|<торец>» — ключ замены в Assembly::jointOverrides
    Id defId;           // позиция каталога (пусто — по правилам)
    bool overridden = false;
    std::vector<double> at;      // положение каждой штуки вдоль шва, мм (все, включая удалённые)
    std::vector<bool> removed;   // удалена вручную
    bool camOutside = false;
};

struct GeneratedAssembly {
    Id assemblyId;
    std::vector<ZoneBox> zones;
    std::vector<Part> parts;
    std::vector<HardwareItem> hardware;
    std::vector<JointInfo> joints;       // стыки с крепежом (ключи замен — Assembly::jointOverrides)
    std::vector<std::pair<Id, Id>> joinedPairs;   // пары деталей со столярным соединением: без крепежа, перекрытие допустимо
    bool joined(const Id& x, const Id& y) const {
        for (const auto& pr : joinedPairs) if ((pr.first == x && pr.second == y) || (pr.first == y && pr.second == x)) return true;
        return false;
    }
    Diagnostics diag;
    // Описание «как пересчиталось» — для показа пользователю
    std::vector<std::string> notes;
    const Part* part(const Id& id) const;
};

}  // namespace f3d
