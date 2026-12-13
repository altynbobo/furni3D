#include "Parameters.h"

#include <algorithm>
#include <functional>
#include <set>

namespace f3d {

Parameter* ParameterSet::find(const std::string& name) {
    for (auto& p : params_) if (p.name == name) return &p;
    return nullptr;
}
const Parameter* ParameterSet::find(const std::string& name) const {
    for (auto& p : params_) if (p.name == name) return &p;
    return nullptr;
}

double ParameterSet::get(const std::string& name, double fallback) const {
    const Parameter* p = find(name);
    return (p && p->valid) ? p->value : fallback;
}

bool ParameterSet::evaluate(const Expression::Resolver& external, Diagnostics& diag, const Id& ownerId) {
    const size_t n = params_.size();
    std::vector<Expression> exprs(n);
    std::vector<bool> parsed(n, false);
    std::map<std::string, size_t> index;
    for (size_t i = 0; i < n; ++i) index[params_[i].name] = i;

    for (size_t i = 0; i < n; ++i) {
        params_[i].valid = false;
        try {
            exprs[i] = Expression::parse(params_[i].formula);
            parsed[i] = true;
        } catch (const ExprError& e) {
            diag.add(Severity::Error, "param.syntax", "Параметр " + params_[i].name + ": " + e.what(), ownerId);
        }
    }

    // Топологический порядок (Кан), стабильный по порядку объявления.
    std::vector<std::vector<size_t>> users(n);
    std::vector<int> indeg(n, 0);
    for (size_t i = 0; i < n; ++i) {
        if (!parsed[i]) continue;
        for (const auto& v : exprs[i].variables()) {
            auto it = index.find(v);
            if (it == index.end()) continue;
            if (it->second == i) {
                diag.add(Severity::Error, "param.cycle", "Параметр " + params_[i].name + " ссылается сам на себя", ownerId);
                parsed[i] = false;
                continue;
            }
            users[it->second].push_back(i);
            ++indeg[i];
        }
    }
    std::vector<size_t> order;
    std::set<size_t> ready;
    for (size_t i = 0; i < n; ++i) if (indeg[i] == 0) ready.insert(i);
    while (!ready.empty()) {
        size_t i = *ready.begin();
        ready.erase(ready.begin());
        order.push_back(i);
        for (size_t u : users[i]) if (--indeg[u] == 0) ready.insert(u);
    }
    if (order.size() < n) {
        std::string names;
        for (size_t i = 0; i < n; ++i)
            if (indeg[i] > 0) names += (names.empty() ? "" : ", ") + params_[i].name;
        diag.add(Severity::Error, "param.cycle", "Циклическая зависимость параметров: " + names, ownerId);
    }

    bool ok = order.size() == n;
    for (size_t i : order) {
        if (!parsed[i]) { ok = false; continue; }
        Expression::Resolver res = [&](const std::string& name, double& out) {
            auto it = index.find(name);
            if (it != index.end()) {
                if (!params_[it->second].valid) return false;
                out = params_[it->second].value;
                return true;
            }
            return external && external(name, out);
        };
        try {
            double v = exprs[i].evaluate(res);
            Parameter& p = params_[i];
            if (v < p.minValue - 1e-9 || v > p.maxValue + 1e-9) {
                diag.add(Severity::Error, "param.range",
                         "Параметр " + p.name + " = " + std::to_string(v) + " вне допустимого диапазона [" +
                             std::to_string(p.minValue) + "; " + std::to_string(p.maxValue) + "]",
                         ownerId);
                ok = false;
            }
            p.value = v;
            p.valid = true;
        } catch (const ExprError& e) {
            diag.add(Severity::Error, "param.eval", "Параметр " + params_[i].name + ": " + e.what(), ownerId);
            ok = false;
        }
    }
    return ok;
}

std::vector<std::string> ParameterSet::dependenciesOf(const std::string& name) const {
    std::vector<std::string> out;
    std::set<std::string> seen;
    std::function<void(const std::string&)> walk = [&](const std::string& nm) {
        const Parameter* p = find(nm);
        if (!p) return;
        try {
            const Expression e = Expression::parse(p->formula);
            for (const auto& v : e.variables())
                if (find(v) && seen.insert(v).second) { out.push_back(v); walk(v); }
        } catch (...) {}
    };
    walk(name);
    return out;
}

std::vector<std::string> ParameterSet::dependentsOf(const std::string& name) const {
    std::vector<std::string> out;
    for (const auto& p : params_) {
        if (p.name == name) continue;
        auto deps = dependenciesOf(p.name);
        if (std::find(deps.begin(), deps.end(), name) != deps.end()) out.push_back(p.name);
    }
    return out;
}

}  // namespace f3d
