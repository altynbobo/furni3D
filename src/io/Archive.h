#pragma once
// Архив проекта .zip: запись ZIP (без сжатия или deflate через zlib Qt) и чтение несжатых записей.
// Имена файлов — UTF-8 (флаг 11), открываются Проводником Windows, 7-Zip и др.
#include <QByteArray>
#include <QDateTime>
#include <QString>

#include <vector>

namespace f3d {

class ZipWriter {
public:
    void add(const QString& name, const QByteArray& data, bool compress = true);
    QByteArray finish();  // весь архив
    int count() const { return int(entries_.size()); }

private:
    struct Entry {
        QByteArray name;
        quint32 crc = 0, compSize = 0, size = 0, offset = 0;
        quint16 method = 0;
    };
    std::vector<Entry> entries_;
    QByteArray out_;
    QDateTime when_ = QDateTime::currentDateTime();
};

struct ZipEntry {
    QString name;
    QByteArray data;   // для несжатых записей; у сжатых пусто
    bool stored = false;
    quint32 size = 0;
};
// Прочитать оглавление; содержимое — у несжатых записей (файл проекта кладётся без сжатия)
bool readZip(const QByteArray& zip, std::vector<ZipEntry>& out, QString* error = nullptr);

quint32 crc32(const QByteArray& data);

}  // namespace f3d
