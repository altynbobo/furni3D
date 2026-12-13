// Формулы и параметры (ТЗ, модуль 04; разд. 6 — детерминированный пересчёт с диагностикой)
#include <algorithm>

#include "TestUtil.h"
#include "core/Expression.h"
#include "core/Parameters.h"

using namespace f3d;

static double ev(const std::string& s) {
    return evalFormula(s, [](const std::string& n, double& v) {
        if (n == "W") { v = 1800; return true; }
        if (n == "rule.door.gap") { v = 3; return true; }
        return false;
    });
}

int main() {
    CHECK_NEAR(ev("1+2*3"), 7, 1e-12);
    CHECK_NEAR(ev("(1+2)*3"), 9, 1e-12);
    CHECK_NEAR(ev("2^3^2"), 512, 1e-9);  // правоассоциативно
    CHECK_NEAR(ev("-2^2"), -4, 1e-12);
    CHECK_NEAR(ev("W/2 - rule.door.gap"), 897, 1e-12);
    CHECK_NEAR(ev("16,5 + 0,5"), 17, 1e-12);  // десятичная запятая
    CHECK_NEAR(ev("max(1,2)"), 2, 1e-12);      // в аргументах запятая — разделитель
    CHECK_NEAR(ev("max(1; (2,5))"), 2.5, 1e-12);
    CHECK_NEAR(ev("max(1, round((W - 32) / 600))"), 3, 1e-12);
    CHECK_NEAR(ev("if(W > 1000, 2, 1)"), 2, 1e-12);
    CHECK_NEAR(ev("clamp(W, 0, 1200)"), 1200, 1e-12);
    CHECK_NEAR(ev("floor(2.9999999999)"), 3, 1e-12);  // устойчивость к погрешности
    CHECK_NEAR(ev("ceil(3.0000000001)"), 3, 1e-12);
    CHECK_NEAR(ev("W % 7"), 1800 % 7, 1e-12);
    CHECK_NEAR(ev("(W >= 1800) + (W != 1800)"), 1, 1e-12);

    bool thrown = false;
    try { ev("1 +"); } catch (const ExprError&) { thrown = true; }
    CHECK(thrown);
    thrown = false;
    try { ev("X * 2"); } catch (const ExprError& e) { thrown = std::string(e.what()).find("X") != std::string::npos; }
    CHECK(thrown);
    thrown = false;
    try { ev("1/0"); } catch (const ExprError&) { thrown = true; }
    CHECK(thrown);
    thrown = false;
    try { ev("foo(1)"); } catch (const ExprError&) { thrown = true; }
    CHECK(thrown);

    auto e = Expression::parse("a + b*c - max(a, d.e)");
    CHECK(e.variables().size() == 4);
    CHECK(e.variables().count("d.e") == 1);

    // Параметры: порядок объявления не важен, зависимости разрешаются
    {
        ParameterSet ps;
        ps.add({"inner", "W - 2*t", "мм"});
        ps.add({"W", "1800", "мм"});
        ps.add({"half", "inner / 2", "мм"});
        Diagnostics d;
        bool ok = ps.evaluate([](const std::string& n, double& v) { if (n == "t") { v = 16; return true; } return false; }, d, "x");
        CHECK(ok);
        CHECK(d.items.empty());
        CHECK_NEAR(ps.get("half"), 884, 1e-12);
        auto deps = ps.dependentsOf("W");
        CHECK(std::find(deps.begin(), deps.end(), "half") != deps.end());
        auto up = ps.dependenciesOf("half");
        CHECK(std::find(up.begin(), up.end(), "W") != up.end());
    }
    // Цикл — ошибка с описанием, а не зависание и не молчаливое значение
    {
        ParameterSet ps;
        ps.add({"a", "b + 1"});
        ps.add({"b", "a + 1"});
        ps.add({"c", "5"});
        Diagnostics d;
        CHECK(!ps.evaluate(nullptr, d, "x"));
        CHECK(d.hasCode("param.cycle"));
        CHECK_NEAR(ps.get("c"), 5, 0);  // независимые параметры всё равно считаются
        CHECK(!ps.find("a")->valid);
    }
    // Диапазон — ошибка
    {
        ParameterSet ps;
        Parameter p; p.name = "W"; p.formula = "5000"; p.minValue = 300; p.maxValue = 4000;
        ps.add(p);
        Diagnostics d;
        CHECK(!ps.evaluate(nullptr, d, "x"));
        CHECK(d.hasCode("param.range"));
    }
    return testResult("test_expression");
}
