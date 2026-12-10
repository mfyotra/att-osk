#include "layout/LayoutModel.h"

#include <QFile>
#include <QTemporaryDir>

#include <cstddef>
#include <cstdint>

// libFuzzer entry point for the layout loader. Build with -DOSK_BUILD_FUZZERS=ON and a
// clang toolchain, then run e.g. `./fuzz_layout -max_total_time=60`.
extern "C" int LLVMFuzzerTestOneInput(const uint8_t* data, std::size_t size) {
    if (size == 0 || size > 300000) return 0;

    static QTemporaryDir dir;
    if (!dir.isValid()) return 0;
    static const QString path = dir.filePath(QStringLiteral("input.json"));

    QFile file(path);
    if (!file.open(QIODevice::WriteOnly | QIODevice::Truncate)) return 0;
    file.write(reinterpret_cast<const char*>(data), static_cast<qint64>(size));
    file.close();

    QString error;
    (void)osk::layout::LayoutModel::loadFromFile(path, &error);
    return 0;
}
