#include "io/Archive.h"

#include <QtEndian>

namespace f3d {

quint32 crc32(const QByteArray& data) {
    static quint32 table[256];
    static bool init = false;
    if (!init) {
        for (quint32 i = 0; i < 256; ++i) {
            quint32 c = i;
            for (int k = 0; k < 8; ++k) c = (c & 1) ? 0xEDB88320u ^ (c >> 1) : c >> 1;
            table[i] = c;
        }
        init = true;
    }
    quint32 c = 0xFFFFFFFFu;
    for (unsigned char b : data) c = table[(c ^ b) & 0xFF] ^ (c >> 8);
    return c ^ 0xFFFFFFFFu;
}

namespace {
void put16(QByteArray& b, quint16 v) { char x[2]; qToLittleEndian(v, x); b.append(x, 2); }
void put32(QByteArray& b, quint32 v) { char x[4]; qToLittleEndian(v, x); b.append(x, 4); }
quint16 get16(const QByteArray& b, int at) { return qFromLittleEndian<quint16>(b.constData() + at); }
quint32 get32(const QByteArray& b, int at) { return qFromLittleEndian<quint32>(b.constData() + at); }
}  // namespace

void ZipWriter::add(const QString& name, const QByteArray& data, bool compress) {
    Entry e;
    e.name = name.toUtf8();
    e.crc = crc32(data);
    e.size = quint32(data.size());
    QByteArray payload = data;
    e.method = 0;
    if (compress && data.size() > 64) {
        // qCompress: 4 байта длины + поток zlib (2 байта заголовка … 4 байта adler32) → чистый deflate
        const QByteArray z = qCompress(data, 9);
        if (z.size() > 10) {
            const QByteArray raw = z.mid(6, z.size() - 10);
            if (raw.size() < data.size()) { payload = raw; e.method = 8; }
        }
    }
    e.compSize = quint32(payload.size());
    e.offset = quint32(out_.size());
    const QDate d = when_.date();
    const QTime t = when_.time();
    const quint16 dosTime = quint16((t.hour() << 11) | (t.minute() << 5) | (t.second() / 2));
    const quint16 dosDate = quint16(((d.year() - 1980) << 9) | (d.month() << 5) | d.day());
    put32(out_, 0x04034b50);
    put16(out_, 20);          // версия для распаковки
    put16(out_, 0x0800);      // флаг: имена в UTF-8
    put16(out_, e.method);
    put16(out_, dosTime);
    put16(out_, dosDate);
    put32(out_, e.crc);
    put32(out_, e.compSize);
    put32(out_, e.size);
    put16(out_, quint16(e.name.size()));
    put16(out_, 0);
    out_.append(e.name);
    out_.append(payload);
    entries_.push_back(e);
}

QByteArray ZipWriter::finish() {
    const quint32 cdStart = quint32(out_.size());
    const QDate d = when_.date();
    const QTime t = when_.time();
    const quint16 dosTime = quint16((t.hour() << 11) | (t.minute() << 5) | (t.second() / 2));
    const quint16 dosDate = quint16(((d.year() - 1980) << 9) | (d.month() << 5) | d.day());
    for (const auto& e : entries_) {
        put32(out_, 0x02014b50);
        put16(out_, 20);
        put16(out_, 20);
        put16(out_, 0x0800);
        put16(out_, e.method);
        put16(out_, dosTime);
        put16(out_, dosDate);
        put32(out_, e.crc);
        put32(out_, e.compSize);
        put32(out_, e.size);
        put16(out_, quint16(e.name.size()));
        put16(out_, 0);
        put16(out_, 0);
        put16(out_, 0);
        put16(out_, 0);
        put32(out_, 0);
        put32(out_, e.offset);
        out_.append(e.name);
    }
    const quint32 cdSize = quint32(out_.size()) - cdStart;
    put32(out_, 0x06054b50);
    put16(out_, 0);
    put16(out_, 0);
    put16(out_, quint16(entries_.size()));
    put16(out_, quint16(entries_.size()));
    put32(out_, cdSize);
    put32(out_, cdStart);
    put16(out_, 0);
    return out_;
}

bool readZip(const QByteArray& z, std::vector<ZipEntry>& out, QString* error) {
    auto fail = [&](const char* m) { if (error) *error = QString::fromUtf8(m); return false; };
    // конец центрального каталога — с конца файла
    int eocd = -1;
    for (int i = int(z.size()) - 22; i >= 0 && i >= int(z.size()) - 22 - 65535; --i)
        if (get32(z, i) == 0x06054b50) { eocd = i; break; }
    if (eocd < 0) return fail("это не ZIP-архив");
    const int n = get16(z, eocd + 10);
    int at = int(get32(z, eocd + 16));
    for (int k = 0; k < n; ++k) {
        if (at + 46 > z.size() || get32(z, at) != 0x02014b50) return fail("повреждён каталог архива");
        const quint16 method = get16(z, at + 10);
        const quint32 crc = get32(z, at + 16), csize = get32(z, at + 20), size = get32(z, at + 24);
        const int nlen = get16(z, at + 28), xlen = get16(z, at + 30), clen = get16(z, at + 32);
        const quint32 off = get32(z, at + 42);
        ZipEntry e;
        e.name = QString::fromUtf8(z.constData() + at + 46, nlen);
        e.size = size;
        e.stored = method == 0;
        if (e.stored) {
            if (int(off) + 30 > z.size() || get32(z, int(off)) != 0x04034b50) return fail("повреждена запись архива");
            const int dataAt = int(off) + 30 + get16(z, int(off) + 26) + get16(z, int(off) + 28);
            if (dataAt + int(csize) > z.size()) return fail("архив обрезан");
            e.data = z.mid(dataAt, int(csize));
            if (crc32(e.data) != crc) return fail("контрольная сумма записи не совпала — архив повреждён");
        }
        out.push_back(e);
        at += 46 + nlen + xlen + clen;
    }
    return true;
}

}  // namespace f3d
