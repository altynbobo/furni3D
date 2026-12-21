#include "Expression.h"

#include <cctype>
#include <cmath>
#include <cstdlib>
#include <vector>

#include "Diagnostics.h"

namespace f3d {

const char* severityName(Severity s) {
    switch (s) {
        case Severity::Info: return "Инфо";
        case Severity::Warning: return "Предупреждение";
        case Severity::Error: return "Ошибка";
    }
    return "";
}

struct Expression::Node {
    enum Kind { Num, Var, Unary, Binary, Call } kind = Num;
    double num = 0;
    std::string name;  // имя переменной/функции или оператор
    std::vector<std::shared_ptr<const Node>> args;
};

using NodeP = std::shared_ptr<const Expression::Node>;

namespace {

struct Parser {
    const std::string& s;
    size_t p = 0;
    std::set<std::string>& vars;
    int callDepth = 0;  // внутри аргументов функции запятая — разделитель, иначе — десятичная

    [[noreturn]] void fail(const std::string& what) const {
        throw ExprError("Формула «" + s + "»: " + what + " (позиция " + std::to_string(p + 1) + ")");
    }
    void ws() { while (p < s.size() && std::isspace((unsigned char)s[p])) ++p; }
    bool eat(const char* tok) {
        ws();
        size_t n = std::char_traits<char>::length(tok);
        if (s.compare(p, n, tok) == 0) { p += n; return true; }
        return false;
    }
    static NodeP bin(const std::string& op, NodeP a, NodeP b) {
        auto n = std::make_shared<Expression::Node>();
        n->kind = Expression::Node::Binary; n->name = op; n->args = {std::move(a), std::move(b)};
        return n;
    }

    NodeP parseTop() {
        NodeP n = cmp();
        ws();
        if (p != s.size()) fail("лишние символы");
        return n;
    }
    NodeP cmp() {
        NodeP a = add();
        for (;;) {
            if (eat("<=")) a = bin("<=", a, add());
            else if (eat(">=")) a = bin(">=", a, add());
            else if (eat("==")) a = bin("==", a, add());
            else if (eat("!=")) a = bin("!=", a, add());
            else if (eat("<")) a = bin("<", a, add());
            else if (eat(">")) a = bin(">", a, add());
            else return a;
        }
    }
    NodeP add() {
        NodeP a = mul();
        for (;;) {
            if (eat("+")) a = bin("+", a, mul());
            else if (eat("-")) a = bin("-", a, mul());
            else return a;
        }
    }
    NodeP mul() {
        NodeP a = unary();
        for (;;) {
            if (eat("*")) a = bin("*", a, unary());
            else if (eat("/")) a = bin("/", a, unary());
            else if (eat("%")) a = bin("%", a, unary());
            else return a;
        }
    }
    NodeP unary() {
        if (eat("-")) {
            auto n = std::make_shared<Expression::Node>();
            n->kind = Expression::Node::Unary; n->name = "-"; n->args = {unary()};
            return n;
        }
        if (eat("+")) return unary();
        return power();
    }
    NodeP power() {
        NodeP a = primary();
        if (eat("^")) return bin("^", a, unary());  // правоассоциативно
        return a;
    }
    NodeP primary() {
        ws();
        if (p >= s.size()) fail("неожиданный конец");
        char c = s[p];
        if (c == '(') {
            ++p;
            const int saved = callDepth;
            callDepth = 0;  // в обычных скобках запятая снова десятичная
            NodeP n = cmp();
            callDepth = saved;
            if (!eat(")")) fail("ожидалась «)»");
            return n;
        }
        if (std::isdigit((unsigned char)c) || c == '.') {
            std::string num;
            while (p < s.size()) {
                const char ch = s[p];
                const bool decComma = ch == ',' && callDepth == 0 && p + 1 < s.size() && std::isdigit((unsigned char)s[p + 1]);
                if (!(std::isdigit((unsigned char)ch) || ch == '.' || decComma)) break;
                num += decComma ? '.' : ch;  // «16,5» вне функций — десятичная запятая
                ++p;
            }
            if (p < s.size() && (s[p] == 'e' || s[p] == 'E')) {
                num += s[p++];
                if (p < s.size() && (s[p] == '+' || s[p] == '-')) num += s[p++];
                while (p < s.size() && std::isdigit((unsigned char)s[p])) num += s[p++];
            }
            char* end = nullptr;
            double v = std::strtod(num.c_str(), &end);
            if (!end || *end) fail("неверное число «" + num + "»");
            auto n = std::make_shared<Expression::Node>();
            n->num = v;
            return n;
        }
        if (std::isalpha((unsigned char)c) || c == '_') {
            std::string id;
            while (p < s.size() && (std::isalnum((unsigned char)s[p]) || s[p] == '_' || s[p] == '.')) id += s[p++];
            if (eat("(")) {
                auto n = std::make_shared<Expression::Node>();
                n->kind = Expression::Node::Call; n->name = id;
                ws();
                ++callDepth;
                if (!eat(")")) {
                    do { n->args.push_back(cmp()); } while (eat(",") || eat(";"));
                    if (!eat(")")) fail("ожидалась «)» после аргументов " + id);
                }
                --callDepth;
                return n;
            }
            auto n = std::make_shared<Expression::Node>();
            n->kind = Expression::Node::Var; n->name = id;
            vars.insert(id);
            return n;
        }
        fail(std::string("неожиданный символ «") + c + "»");
    }
};

double evalNode(const Expression::Node& n, const Expression::Resolver& r, const std::string& text) {
    using N = Expression::Node;
    switch (n.kind) {
        case N::Num: return n.num;
        case N::Var: {
            double v = 0;
            if (!r || !r(n.name, v)) throw ExprError("Формула «" + text + "»: неизвестная переменная «" + n.name + "»");
            return v;
        }
        case N::Unary: return -evalNode(*n.args[0], r, text);
        case N::Binary: {
            double a = evalNode(*n.args[0], r, text), b = evalNode(*n.args[1], r, text);
            const std::string& o = n.name;
            if (o == "+") return a + b;
            if (o == "-") return a - b;
            if (o == "*") return a * b;
            if (o == "/") { if (b == 0) throw ExprError("Формула «" + text + "»: деление на ноль"); return a / b; }
            if (o == "%") { if (b == 0) throw ExprError("Формула «" + text + "»: деление на ноль"); return std::fmod(a, b); }
            if (o == "^") return std::pow(a, b);
            if (o == "<") return a < b;
            if (o == ">") return a > b;
            if (o == "<=") return a <= b;
            if (o == ">=") return a >= b;
            if (o == "==") return std::fabs(a - b) < 1e-9;
            if (o == "!=") return std::fabs(a - b) >= 1e-9;
            break;
        }
        case N::Call: {
            const std::string& f = n.name;
            auto argc = n.args.size();
            auto arg = [&](size_t i) { return evalNode(*n.args[i], r, text); };
            auto need = [&](size_t k) {
                if (argc != k) throw ExprError("Формула «" + text + "»: функция " + f + " ждёт " + std::to_string(k) + " арг.");
            };
            if (f == "if") { need(3); return arg(0) != 0 ? arg(1) : arg(2); }  // ленивое вычисление ветвей
            if (f == "min" || f == "max") {
                if (argc < 1) throw ExprError("Формула «" + text + "»: " + f + " без аргументов");
                double v = arg(0);
                for (size_t i = 1; i < argc; ++i) v = (f == "min") ? std::min(v, arg(i)) : std::max(v, arg(i));
                return v;
            }
            if (f == "abs") { need(1); return std::fabs(arg(0)); }
            // округление; второй аргумент — знаков после запятой (round(12.345; 2) = 12.35)
            if (f == "round" || f == "floor" || f == "ceil") {
                if (argc != 1 && argc != 2) throw ExprError("Формула «" + text + "»: функция " + f + " ждёт 1 или 2 арг.");
                const double k = argc == 2 ? std::pow(10.0, std::round(arg(1))) : 1.0, x = arg(0) * k;
                const double y = f == "round" ? std::round(x) : f == "floor" ? std::floor(x + 1e-9) : std::ceil(x - 1e-9);
                return y / k;
            }
            if (f == "sqrt") { need(1); return std::sqrt(arg(0)); }
            if (f == "clamp") { need(3); return std::min(std::max(arg(0), arg(1)), arg(2)); }
            throw ExprError("Формула «" + text + "»: неизвестная функция «" + f + "»");
        }
    }
    throw ExprError("Формула «" + text + "»: внутренняя ошибка");
}

}  // namespace

Expression Expression::parse(const std::string& text) {
    Expression e;
    e.text_ = text;
    Parser ps{text, 0, e.vars_};
    e.root_ = ps.parseTop();
    return e;
}

double Expression::evaluate(const Resolver& resolve) const {
    if (!root_) throw ExprError("Пустая формула");
    double v = evalNode(*root_, resolve, text_);
    if (!std::isfinite(v)) throw ExprError("Формула «" + text_ + "»: результат не число");
    return v;
}

double evalFormula(const std::string& text, const Expression::Resolver& resolve) {
    return Expression::parse(text).evaluate(resolve);
}

}  // namespace f3d
