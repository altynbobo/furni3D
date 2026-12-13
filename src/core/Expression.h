// Формулы параметров (ТЗ, модуль 04): + - * / ^, скобки, сравнения,
// десятичная точка или запятая (запятая — только вне аргументов функций;
// аргументы разделяются «,» или «;»),
// переменные (имена с точками: rule.door.gap), функции
// min, max, abs, round, floor, ceil, sqrt, clamp, if(усл, да, нет).
#pragma once
#include <functional>
#include <memory>
#include <set>
#include <stdexcept>
#include <string>

namespace f3d {

struct ExprError : std::runtime_error {
    using std::runtime_error::runtime_error;
};

class Expression {
public:
    using Resolver = std::function<bool(const std::string& name, double& out)>;

    // Бросает ExprError при синтаксической ошибке.
    static Expression parse(const std::string& text);

    // Бросает ExprError, если переменная не найдена или деление на ноль.
    double evaluate(const Resolver& resolve) const;

    const std::set<std::string>& variables() const { return vars_; }
    const std::string& text() const { return text_; }
    bool isConstant() const { return vars_.empty(); }

    struct Node;

private:
    std::shared_ptr<const Node> root_;
    std::set<std::string> vars_;
    std::string text_;
};

// Удобная функция: число или формула.
double evalFormula(const std::string& text, const Expression::Resolver& resolve);

}  // namespace f3d
