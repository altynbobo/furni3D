// Единый журнал ошибок и предупреждений (ТЗ, разд. 7, 8, 16):
// у каждой записи — понятное описание и привязка к объекту.
#pragma once
#include <string>
#include <vector>

#include "Id.h"

namespace f3d {

enum class Severity { Info, Warning, Error };

struct Diagnostic {
    Severity severity = Severity::Warning;
    std::string code;     // машинный код, например "geom.overlap"
    std::string message;  // текст для пользователя (рус.)
    Id objectId;          // объект, к которому относится запись (может быть пустым)
    Id otherId;           // второй участник (для столкновений)
};

class Diagnostics {
public:
    void add(Severity s, std::string code, std::string msg, Id obj = {}, Id other = {}) {
        items.push_back({s, std::move(code), std::move(msg), std::move(obj), std::move(other)});
    }
    void append(const Diagnostics& o) { items.insert(items.end(), o.items.begin(), o.items.end()); }
    int count(Severity s) const {
        int n = 0;
        for (const auto& d : items) n += d.severity == s;
        return n;
    }
    bool hasErrors() const { return count(Severity::Error) > 0; }
    bool hasCode(const std::string& c) const {
        for (const auto& d : items) if (d.code == c) return true;
        return false;
    }
    std::vector<Diagnostic> items;
};

const char* severityName(Severity s);

}  // namespace f3d
