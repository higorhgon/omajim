#include "qrcode.h"

#include <QByteArray>
#include <QColor>
#include <QMetaObject>
#include <QTimer>
#include <QUrl>
#include <algorithm>
#include <array>
#include <cstdint>
#include <vector>

#ifdef Q_OS_ANDROID
#include <QCoreApplication>
#include <QJniEnvironment>
#include <QJniObject>
#endif

namespace {

struct VersionSpec {
    int version;
    int size;
    int totalData;
    int ecPerBlock;
    int group1Blocks;
    int group1Data;
    int group2Blocks;
    int group2Data;
};

// ISO/IEC 18004 Level M, Versions 1..16.
constexpr std::array<VersionSpec, 16> kVersions = {{
    {1,  21,  16, 10, 1, 16, 0,  0},
    {2,  25,  28, 16, 1, 28, 0,  0},
    {3,  29,  44, 26, 1, 44, 0,  0},
    {4,  33,  64, 18, 2, 32, 0,  0},
    {5,  37,  86, 24, 2, 43, 0,  0},
    {6,  41, 108, 16, 4, 27, 0,  0},
    {7,  45, 124, 18, 4, 31, 0,  0},
    {8,  49, 154, 22, 2, 38, 2, 39},
    {9,  53, 182, 22, 3, 36, 2, 37},
    {10, 57, 216, 26, 4, 43, 1, 44},
    {11, 61, 254, 30, 1, 50, 4, 51},
    {12, 65, 290, 22, 6, 36, 2, 37},
    {13, 69, 334, 22, 8, 37, 1, 38},
    {14, 73, 365, 24, 4, 40, 5, 41},
    {15, 77, 415, 24, 5, 41, 5, 42},
    {16, 81, 453, 28, 7, 45, 3, 46},
}};

uint8_t gfMul(uint8_t a, uint8_t b) {
    uint8_t p = 0;
    for (int i = 0; i < 8; ++i) {
        if (b & 1)
            p ^= a;
        const bool hi = (a & 0x80) != 0;
        a = uint8_t(a << 1);
        if (hi)
            a ^= 0x1D;
        b >>= 1;
    }
    return p;
}

std::vector<uint8_t> rsCompute(const std::vector<uint8_t> &data, int ecCount) {
    std::vector<uint8_t> gen(ecCount + 1, 0);
    gen[0] = 1;
    uint8_t root = 1;
    for (int i = 0; i < ecCount; ++i) {
        for (int j = i + 1; j >= 1; --j)
            gen[j] = uint8_t(gen[j] ^ gfMul(gen[j - 1], root));
        root = gfMul(root, 2);
    }
    std::vector<uint8_t> rem(ecCount, 0);
    for (uint8_t byte : data) {
        const uint8_t factor = uint8_t(byte ^ rem[0]);
        for (int i = 0; i < ecCount - 1; ++i)
            rem[i] = rem[i + 1];
        rem[ecCount - 1] = 0;
        for (int i = 0; i < ecCount; ++i)
            rem[i] = uint8_t(rem[i] ^ gfMul(gen[i + 1], factor));
    }
    return rem;
}

std::vector<int> alignmentCenters(int version) {
    switch (version) {
    case 1: return {};
    case 2: return {6, 18};
    case 3: return {6, 22};
    case 4: return {6, 26};
    case 5: return {6, 30};
    case 6: return {6, 34};
    case 7: return {6, 22, 38};
    case 8: return {6, 24, 42};
    case 9: return {6, 26, 46};
    case 10: return {6, 28, 50};
    case 11: return {6, 30, 54};
    case 12: return {6, 32, 58};
    case 13: return {6, 34, 62};
    case 14: return {6, 26, 46, 66};
    case 15: return {6, 26, 48, 70};
    case 16: return {6, 26, 50, 74};
    default: return {};
    }
}

void appendBits(std::vector<bool> &bits, uint32_t value, int count) {
    for (int i = count - 1; i >= 0; --i)
        bits.push_back(((value >> i) & 1u) != 0);
}

bool maskBit(int mask, int r, int c) {
    switch (mask) {
    case 0: return (r + c) % 2 == 0;
    case 1: return r % 2 == 0;
    case 2: return c % 3 == 0;
    case 3: return (r + c) % 3 == 0;
    case 4: return ((r / 2) + (c / 3)) % 2 == 0;
    case 5: return ((r * c) % 2) + ((r * c) % 3) == 0;
    case 6: return (((r * c) % 2) + ((r * c) % 3)) % 2 == 0;
    case 7: return (((r + c) % 2) + ((r * c) % 3)) % 2 == 0;
    default: return false;
    }
}

uint32_t formatBitsM(int mask) {
    // EC Level M = 00 (2 bits), mask = 3 bits.
    const uint32_t data = uint32_t(mask & 7);
    uint32_t rem = data << 10;
    for (int i = 14; i >= 10; --i) {
        if ((rem >> i) & 1u)
            rem ^= (0x537u << (i - 10));
    }
    return ((data << 10) | rem) ^ 0x5412u;
}

uint32_t versionBits(int version) {
    if (version < 7)
        return 0;
    uint32_t rem = uint32_t(version) << 12;
    for (int i = 17; i >= 12; --i) {
        if ((rem >> i) & 1u)
            rem ^= (0x1F25u << (i - 12));
    }
    return (uint32_t(version) << 12) | rem;
}

int penaltyScore(const std::vector<uint8_t> &grid, int size) {
    int score = 0;
    // N1: adjacent same-color modules in rows/cols
    for (int r = 0; r < size; ++r) {
        int run = 1;
        for (int c = 1; c < size; ++c) {
            if (grid[r * size + c] == grid[r * size + c - 1]) {
                ++run;
                if (run == 5) score += 3;
                else if (run > 5) score += 1;
            } else {
                run = 1;
            }
        }
    }
    for (int c = 0; c < size; ++c) {
        int run = 1;
        for (int r = 1; r < size; ++r) {
            if (grid[r * size + c] == grid[(r - 1) * size + c]) {
                ++run;
                if (run == 5) score += 3;
                else if (run > 5) score += 1;
            } else {
                run = 1;
            }
        }
    }
    // N2: 2x2 blocks of same color
    for (int r = 0; r < size - 1; ++r) {
        for (int c = 0; c < size - 1; ++c) {
            const uint8_t v = grid[r * size + c];
            if (v == grid[r * size + c + 1] && v == grid[(r + 1) * size + c] && v == grid[(r + 1) * size + c + 1])
                score += 3;
        }
    }
    // N4: dark ratio balance
    int dark = 0;
    for (uint8_t v : grid)
        dark += v ? 1 : 0;
    const int pct = (dark * 100) / (size * size);
    score += (std::abs(pct - 50) / 5) * 10;
    return score;
}

QrScanner *g_scanner = nullptr;
QString g_pendingResult;

} // namespace

QImage QrCode::encode(const QString &text, int scale, int quietZone) {
    const QByteArray payload = text.toUtf8();
    if (payload.isEmpty())
        return {};

    // Select smallest version that fits Byte mode header + payload.
    const VersionSpec *spec = nullptr;
    for (const auto &v : kVersions) {
        const int countBits = v.version <= 9 ? 8 : 16;
        const int neededBits = 4 + countBits + payload.size() * 8;
        if (neededBits <= v.totalData * 8) {
            spec = &v;
            break;
        }
    }
    if (!spec)
        return {};

    // Build bit stream.
    std::vector<bool> bits;
    bits.reserve(spec->totalData * 8);
    appendBits(bits, 0b0100, 4); // Byte mode
    appendBits(bits, uint32_t(payload.size()), spec->version <= 9 ? 8 : 16);
    for (unsigned char ch : payload)
        appendBits(bits, ch, 8);
    const int capacityBits = spec->totalData * 8;
    const int term = std::min(4, capacityBits - int(bits.size()));
    appendBits(bits, 0, term);
    while (bits.size() % 8 != 0)
        bits.push_back(false);

    std::vector<uint8_t> dataCodewords;
    dataCodewords.reserve(spec->totalData);
    for (size_t i = 0; i < bits.size(); i += 8) {
        uint8_t byte = 0;
        for (int b = 0; b < 8; ++b)
            byte = uint8_t((byte << 1) | (bits[i + b] ? 1 : 0));
        dataCodewords.push_back(byte);
    }
    static constexpr uint8_t kPad[2] = {0xEC, 0x11};
    int padIdx = 0;
    while (int(dataCodewords.size()) < spec->totalData)
        dataCodewords.push_back(kPad[padIdx++ & 1]);

    // Split into RS blocks & interleave.
    std::vector<std::vector<uint8_t>> dataBlocks;
    std::vector<std::vector<uint8_t>> ecBlocks;
    size_t offset = 0;
    auto pushBlocks = [&](int count, int len) {
        for (int i = 0; i < count; ++i) {
            std::vector<uint8_t> blk(dataCodewords.begin() + offset, dataCodewords.begin() + offset + len);
            offset += len;
            ecBlocks.push_back(rsCompute(blk, spec->ecPerBlock));
            dataBlocks.push_back(std::move(blk));
        }
    };
    pushBlocks(spec->group1Blocks, spec->group1Data);
    pushBlocks(spec->group2Blocks, spec->group2Data);

    std::vector<uint8_t> finalBytes;
    const int maxDataLen = std::max(spec->group1Data, spec->group2Data);
    for (int i = 0; i < maxDataLen; ++i) {
        for (const auto &blk : dataBlocks)
            if (i < int(blk.size()))
                finalBytes.push_back(blk[i]);
    }
    for (int i = 0; i < spec->ecPerBlock; ++i) {
        for (const auto &ec : ecBlocks)
            finalBytes.push_back(ec[i]);
    }

    const int n = spec->size;
    std::vector<uint8_t> base(n * n, 0);
    std::vector<uint8_t> func(n * n, 0);
    auto setFunc = [&](int r, int c, bool dark) {
        if (r >= 0 && r < n && c >= 0 && c < n) {
            base[r * n + c] = dark ? 1 : 0;
            func[r * n + c] = 1;
        }
    };

    // Finder patterns + separators.
    auto drawFinder = [&](int top, int left) {
        for (int dr = -1; dr <= 7; ++dr) {
            for (int dc = -1; dc <= 7; ++dc) {
                const int r = top + dr, c = left + dc;
                if (r < 0 || r >= n || c < 0 || c >= n)
                    continue;
                const bool border = dr == -1 || dr == 7 || dc == -1 || dc == 7;
                const bool outer = dr == 0 || dr == 6 || dc == 0 || dc == 6;
                const bool inner = dr >= 2 && dr <= 4 && dc >= 2 && dc <= 4;
                setFunc(r, c, !border && (outer || inner));
            }
        }
    };
    drawFinder(0, 0);
    drawFinder(0, n - 7);
    drawFinder(n - 7, 0);

    // Timing patterns.
    for (int i = 8; i < n - 8; ++i) {
        setFunc(6, i, (i % 2) == 0);
        setFunc(i, 6, (i % 2) == 0);
    }

    // Alignment patterns (skip only the 3 corners occupied by finder patterns;
    // centers along row/col 6 overlap the timing pattern and must still be drawn).
    const auto centers = alignmentCenters(spec->version);
    for (int r : centers) {
        for (int c : centers) {
            if ((r == centers.front() && c == centers.front())
                || (r == centers.front() && c == centers.back())
                || (r == centers.back() && c == centers.front()))
                continue;
            for (int dr = -2; dr <= 2; ++dr) {
                for (int dc = -2; dc <= 2; ++dc) {
                    const int dist = std::max(std::abs(dr), std::abs(dc));
                    setFunc(r + dr, c + dc, dist != 1);
                }
            }
        }
    }

    // Reserve format info areas & dark module.
    for (int i = 0; i <= 8; ++i) {
        if (i != 6) {
            setFunc(8, i, false);
            setFunc(i, 8, false);
        }
    }
    for (int i = n - 8; i < n; ++i) {
        setFunc(8, i, false);
        setFunc(i, 8, false);
    }
    setFunc(n - 8, 8, true);

    // Version information (versions 7..10).
    if (spec->version >= 7) {
        const uint32_t vb = versionBits(spec->version);
        for (int i = 0; i < 18; ++i) {
            const bool dark = ((vb >> i) & 1u) != 0;
            const int a = n - 11 + (i % 3);
            const int b = i / 3;
            setFunc(a, b, dark);
            setFunc(b, a, dark);
        }
    }

    // Place data bits in zig-zag columns from right to left.
    size_t bitIdx = 0;
    const size_t totalBits = finalBytes.size() * 8;
    bool upward = true;
    for (int right = n - 1; right >= 1; right -= 2) {
        if (right == 6)
            right = 5;
        for (int step = 0; step < n; ++step) {
            const int r = upward ? (n - 1 - step) : step;
            for (int j = 0; j < 2; ++j) {
                const int c = right - j;
                if (func[r * n + c])
                    continue;
                bool bit = false;
                if (bitIdx < totalBits) {
                    bit = ((finalBytes[bitIdx >> 3] >> (7 - (bitIdx & 7))) & 1u) != 0;
                    ++bitIdx;
                }
                base[r * n + c] = bit ? 1 : 0;
            }
        }
        upward = !upward;
    }

    // Evaluate all 8 masks and pick the best one.
    auto applyFormat = [&](std::vector<uint8_t> &g, int mask) {
        const uint32_t fb = formatBitsM(mask);
        for (int i = 0; i <= 5; ++i)
            g[i * n + 8] = ((fb >> i) & 1u) ? 1 : 0;
        g[7 * n + 8] = ((fb >> 6) & 1u) ? 1 : 0;
        g[8 * n + 8] = ((fb >> 7) & 1u) ? 1 : 0;
        g[8 * n + 7] = ((fb >> 8) & 1u) ? 1 : 0;
        for (int i = 9; i < 15; ++i)
            g[8 * n + (14 - i)] = ((fb >> i) & 1u) ? 1 : 0;
        for (int i = 0; i < 8; ++i)
            g[8 * n + (n - 1 - i)] = ((fb >> i) & 1u) ? 1 : 0;
        for (int i = 8; i < 15; ++i)
            g[(n - 15 + i) * n + 8] = ((fb >> i) & 1u) ? 1 : 0;
        g[(n - 8) * n + 8] = 1;
    };

    std::vector<uint8_t> best;
    int bestPenalty = 1e9;
    for (int m = 0; m < 8; ++m) {
        std::vector<uint8_t> cand = base;
        for (int r = 0; r < n; ++r) {
            for (int c = 0; c < n; ++c) {
                if (!func[r * n + c] && maskBit(m, r, c))
                    cand[r * n + c] ^= 1;
            }
        }
        applyFormat(cand, m);
        const int p = penaltyScore(cand, n);
        if (p < bestPenalty) {
            bestPenalty = p;
            best = std::move(cand);
        }
    }

    const int imgSize = (n + 2 * quietZone) * scale;
    QImage image(imgSize, imgSize, QImage::Format_RGB32);
    image.fill(Qt::white);
    const QRgb black = qRgb(0, 0, 0);
    for (int r = 0; r < n; ++r) {
        for (int c = 0; c < n; ++c) {
            if (!best[r * n + c])
                continue;
            const int y0 = (r + quietZone) * scale;
            const int x0 = (c + quietZone) * scale;
            for (int dy = 0; dy < scale; ++dy) {
                auto *line = reinterpret_cast<QRgb *>(image.scanLine(y0 + dy));
                for (int dx = 0; dx < scale; ++dx)
                    line[x0 + dx] = black;
            }
        }
    }
    return image;
}

QImage QrImageProvider::requestImage(const QString &id, QSize *size, const QSize &requestedSize) {
    const QString decoded = QUrl::fromPercentEncoding(id.toUtf8());
    const int scale = requestedSize.width() > 0 ? std::max(4, requestedSize.width() / 45) : 8;
    QImage img = QrCode::encode(decoded, scale, 4);
    if (size)
        *size = img.size();
    return img;
}

QrScanner::QrScanner(QObject *parent) : QObject(parent) {
    g_scanner = this;
    if (!g_pendingResult.isEmpty()) {
        const QString pending = std::exchange(g_pendingResult, {});
        QTimer::singleShot(0, this, [this, pending] { emit scanned(pending); });
    }
}

QrScanner::~QrScanner() {
    if (g_scanner == this)
        g_scanner = nullptr;
}

bool QrScanner::available() const {
#ifdef Q_OS_ANDROID
    return true;
#else
    return false;
#endif
}

void QrScanner::scan() {
#ifdef Q_OS_ANDROID
    const QJniObject activity = QNativeInterface::QAndroidApplication::context();
    if (!activity.isValid()) {
        emit failed(tr("Camera scanner isn't available right now."));
        return;
    }
    const jboolean started = QJniObject::callStaticMethod<jboolean>(
        "io/github/higorhgon/omajim/OmajimQrScanner",
        "startScan",
        "(Landroid/app/Activity;)Z",
        activity.object<jobject>());
    if (!started)
        emit failed(tr("Couldn't open the QR scanner."));
#else
    emit failed(tr("QR scanning is only available on mobile."));
#endif
}

void QrScanner::deliverResult(const QString &text) {
    if (!g_scanner) {
        g_pendingResult = text;
        return;
    }
    QMetaObject::invokeMethod(g_scanner, [text] {
        if (g_scanner)
            emit g_scanner->scanned(text);
    }, Qt::QueuedConnection);
}

void QrScanner::deliverError(const QString &error) {
    if (!g_scanner)
        return;
    QMetaObject::invokeMethod(g_scanner, [error] {
        if (g_scanner)
            emit g_scanner->failed(error);
    }, Qt::QueuedConnection);
}

#ifdef Q_OS_ANDROID
extern "C" JNIEXPORT void JNICALL
Java_io_github_higorhgon_omajim_OmajimQrScanner_nativeOnResult(JNIEnv *env, jclass, jstring value) {
    if (!value)
        return;
    const char *chars = env->GetStringUTFChars(value, nullptr);
    const QString text = chars ? QString::fromUtf8(chars) : QString();
    if (chars)
        env->ReleaseStringUTFChars(value, chars);
    if (!text.isEmpty())
        QrScanner::deliverResult(text);
}

extern "C" JNIEXPORT void JNICALL
Java_io_github_higorhgon_omajim_OmajimQrScanner_nativeOnError(JNIEnv *env, jclass, jstring value) {
    const char *chars = value ? env->GetStringUTFChars(value, nullptr) : nullptr;
    const QString error = chars ? QString::fromUtf8(chars) : QString();
    if (chars)
        env->ReleaseStringUTFChars(value, chars);
    if (!error.isEmpty())
        QrScanner::deliverError(error);
}
#endif
