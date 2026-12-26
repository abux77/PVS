#include "backend.h"
#include "filepicker.h"

#include <QCoreApplication>
#include <QCryptographicHash>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLocale>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QPointer>
#include <QRegularExpression>
#include <QStandardPaths>
#include <QVariantMap>

#include <alsa/asoundlib.h>
#include <algorithm>
#include <cerrno>
#include <cmath>
#include <cstring>
#include <fcntl.h>
#include <poll.h>
#include <sys/ioctl.h>
#include <termios.h>
#include <unistd.h>

namespace {
// Physical 4x4 keypad order mapped to PVS logical indices (0..15).
constexpr int kPhysicalOrder[16] = {
    0,  1,  2, 12,
    3,  4,  5, 13,
    6,  7,  8, 14,
    10, 9, 11, 15
};

constexpr char kLogicalLabels[16] = {
    '1', '2', '3', '4', '5', '6', '7', '8',
    '9', '0', '*', '#', 'A', 'B', 'C', 'D'
};

constexpr double kPotPassSpan = 0.70;
constexpr uint32_t kMinRate = 8000;
constexpr uint32_t kDefaultRate = 22050;
constexpr uint32_t kMaxRate = 88200;

constexpr uint32_t kUf2MagicStart0 = 0x0A324655u;
constexpr uint32_t kUf2MagicStart1 = 0x9E5D5157u;
constexpr uint32_t kUf2MagicEnd = 0x0AB16F30u;
constexpr uint32_t kUf2FlagFamilyPresent = 0x00002000u;
constexpr uint32_t kFamilyRp2040 = 0xE48BFF56u;
constexpr uint32_t kFamilyAbsolute = 0xE48BFF57u;
constexpr uint32_t kFamilyData = 0xE48BFF58u;
constexpr uint32_t kFamilyRp2350ArmS = 0xE48BFF59u;
constexpr uint32_t kFamilyRp2350RiscV = 0xE48BFF5Au;
constexpr uint32_t kFamilyRp2350ArmNS = 0xE48BFF5Bu;

constexpr qint64 kFlashChunkBytes = 32768;
constexpr qint64 kWaitBootselTimeoutMs = 12000;
constexpr qint64 kWaitRebootTimeoutMs = 15000;
constexpr qint64 kWaitVerifyTimeoutMs = 5000;

uint32_t readLe32(const unsigned char *p) {
    return static_cast<uint32_t>(p[0]) |
           (static_cast<uint32_t>(p[1]) << 8) |
           (static_cast<uint32_t>(p[2]) << 16) |
           (static_cast<uint32_t>(p[3]) << 24);
}

QString familyDisplayName(uint32_t familyId) {
    switch (familyId) {
    case kFamilyRp2040: return QStringLiteral("RP2040");
    case kFamilyRp2350ArmS:
    case kFamilyRp2350ArmNS:
    case kFamilyRp2350RiscV: return QStringLiteral("RP2350");
    case kFamilyAbsolute: return QStringLiteral("RP2350/Universal");
    case kFamilyData: return QStringLiteral("Data");
    default: return QStringLiteral("0x%1").arg(familyId, 8, 16, QChar('0')).toUpper();
    }
}

QString unescapeMountPath(QString path) {
    path.replace("\\040", " ");
    path.replace("\\011", "\t");
    path.replace("\\012", "\n");
    path.replace("\\134", "\\");
    return path;
}

QByteArray readProcFile(const char *path) {
    // Linux procfs files report st_size == 0, which causes QFile::atEnd() to
    // return true before reading anything. Read until EOF directly.
    const int fd = ::open(path, O_RDONLY);
    if (fd < 0)
        return {};
    QByteArray out;
    char buf[4096];
    for (;;) {
        const ssize_t n = ::read(fd, buf, sizeof(buf));
        if (n > 0) {
            out.append(buf, static_cast<int>(n));
        } else if (n < 0 && errno == EINTR) {
            continue;
        } else {
            break;
        }
    }
    ::close(fd);
    return out;
}

int readBuildNumberBesideUf2(const QString &uf2Path) {
    const QFileInfo fi(uf2Path);
    const QString headerPath = fi.dir().filePath("generated/pvs_build_generated.h");
    QFile f(headerPath);
    if (!f.open(QIODevice::ReadOnly | QIODevice::Text))
        return 0;
    const QString text = QString::fromUtf8(f.read(1024));
    static const QRegularExpression re(R"(PVS_BUILD_NUMBER\s+(\d+))");
    const auto m = re.match(text);
    return m.hasMatch() ? m.captured(1).toInt() : 0;
}
} // namespace

Backend::Backend(bool autoConnect, FilePicker *filePicker, QObject *parent)
    : QObject(parent),
      m_autoConnect(autoConnect),
      m_filePicker(filePicker),
      m_oledPixels(1024, '\0'),
      m_oledScratch(1024, '\0'),
      m_firmwareManifestUrl(QStringLiteral("https://github.com/abux77/PVS/releases/download/latest/firmware-manifest.json")) {
    m_clock.start();
    m_pots[0].paramName = tr("Speed");
    m_pots[1].paramName = tr("Pitch");

    if (m_filePicker) {
        connect(m_filePicker, &FilePicker::fileSelected, this, &Backend::setFirmwareFile);
        connect(m_filePicker, &FilePicker::failed, this, [this](const QString &error) {
            m_flashState = "fail";
            m_flashStatus = error;
            appendLog(error);
            emit flashChanged();
        });
    }

    m_flashClearTimer.setInterval(60);
    connect(&m_flashClearTimer, &QTimer::timeout, this, [this] {
        const qint64 now = m_clock.elapsed();
        bool changed = false;
        bool anyActive = false;
        for (int i = 0; i < 16; ++i) {
            if (m_keys[i].flash) {
                if (now >= m_keyFlashUntil[i]) {
                    m_keys[i].flash = false;
                    changed = true;
                } else {
                    anyActive = true;
                }
            }
        }
        if (!anyActive)
            m_flashClearTimer.stop();
        if (changed)
            emit keysChanged();
    });

    m_reconnectTimer.setInterval(1500);
    connect(&m_reconnectTimer, &QTimer::timeout, this, [this] {
        if (m_flashPhase != FlashPhase::Idle)
            return;
        scanBootselDrive();
        if (!m_connected)
            tryConnect();
        else if (!m_midiDetected)
            scanMidiPorts();
    });

    m_pollTimer.setInterval(100);
    connect(&m_pollTimer, &QTimer::timeout, this, &Backend::pollTick);

    m_oledTimer.setInterval(40);
    connect(&m_oledTimer, &QTimer::timeout, this, &Backend::oledTick);

    m_flashPollTimer.setInterval(200);
    connect(&m_flashPollTimer, &QTimer::timeout, this, &Backend::flashTick);

    m_flashWriteTimer.setInterval(10);
    connect(&m_flashWriteTimer, &QTimer::timeout, this, &Backend::writeFlashChunk);

    m_midiVerifyTimer.setSingleShot(true);
    connect(&m_midiVerifyTimer, &QTimer::timeout, this, [this] {
        if (m_midiPhase == MidiTestPhase::WaitVerify) {
            if (m_midiVerifyRetries >= 4) {
                finishMidiCcTest(false, tr("Timed out waiting for PVS to apply USB MIDI CC"));
                return;
            }
            ++m_midiVerifyRetries;
            sendSerialCommand("params");
            m_midiVerifyTimer.start(120);
        } else if (m_midiPhase == MidiTestPhase::WaitBaseline) {
            finishMidiCcTest(false, tr("Timed out reading baseline parameters over USB serial"));
        }
    });

    if (m_autoConnect) {
        discoverDefaultFirmwareFile();
        scanBootselDrive();
        scanMidiPorts();
        tryConnect();
        m_reconnectTimer.start();
        fetchLatestFirmwareInternal(true);
    }
}

Backend::~Backend() {
    m_flashPollTimer.stop();
    m_flashWriteTimer.stop();
    if (m_flashDstFd >= 0) {
        ::close(m_flashDstFd);
        m_flashDstFd = -1;
    }
    if (m_flashSrc.isOpen())
        m_flashSrc.close();
    closeSerial();
}

QString Backend::pvsModeName() const {
    switch (m_pvsMode) {
    case 0: return tr("Voice · Speed/Pitch");
    case 1: return tr("Voice · Mouth/Throat");
    case 2: return tr("Sample (B)");
    case 3: return tr("Chromatic (C)");
    case 4: return tr("Bank (D)");
    case 5: return tr("USB Edit");
    case 6: return tr("BOOTSEL");
    case 7: return tr("Delay (*)");
    case 8: return tr("Delay FX (#)");
    default: return tr("Unknown");
    }
}

QVariantList Backend::keysModel() const {
    QVariantList list;
    list.reserve(16);
    for (int pos = 0; pos < 16; ++pos) {
        const int idx = kPhysicalOrder[pos];
        QString sublabel;
        if (idx == 10) sublabel = tr("Delay");
        else if (idx == 11) sublabel = tr("Delay FX");
        else if (idx == 12) sublabel = tr("Voice");
        else if (idx == 13) sublabel = tr("Sample");
        else if (idx == 14) sublabel = tr("Pitch");
        else if (idx == 15) sublabel = tr("Bank");

        QVariantMap item;
        item.insert("label", QString(QChar(kLogicalLabels[idx])));
        item.insert("sublabel", sublabel);
        item.insert("logicalIndex", idx);
        item.insert("isModeKey", idx >= 10);
        item.insert("tested", m_keys[idx].tested);
        item.insert("pressCount", m_keys[idx].pressCount);
        item.insert("flash", m_keys[idx].flash);
        list.append(item);
    }
    return list;
}

int Backend::keysTestedCount() const {
    int count = 0;
    for (const auto &k : m_keys)
        if (k.tested)
            ++count;
    return count;
}

int Backend::pot1SweepPercent() const {
    if (!m_pots[0].hasSweep)
        return 0;
    return qBound(0, static_cast<int>(std::lround((m_pots[0].maxNorm - m_pots[0].minNorm) * 100.0)), 100);
}

int Backend::pot2SweepPercent() const {
    if (!m_pots[1].hasSweep)
        return 0;
    return qBound(0, static_cast<int>(std::lround((m_pots[1].maxNorm - m_pots[1].minNorm) * 100.0)), 100);
}

bool Backend::canFlash() const {
    if (m_flashPhase != FlashPhase::Idle || m_firmwareFetching)
        return false;
    if (!m_firmwareFileValid)
        return false;
    if (m_connected && m_pvsMode == 5)
        return false;
    return m_connected || m_bootselDetected;
}

int Backend::checksPassedCount() const {
    int total = 0;
    if (keysPassed()) ++total;
    if (potsPassed()) ++total;
    if (m_oledState == "pass") ++total;
    if (m_midiState == "pass") ++total;
    return total;
}

bool Backend::validateUf2File(const QString &path, Uf2Info *infoOut, QString *errorOut) {
    Uf2Info info;
    if (path.isEmpty()) {
        if (errorOut) *errorOut = tr("No firmware file selected");
        return false;
    }

    QFile file(path);
    if (!file.exists()) {
        if (errorOut) *errorOut = tr("Firmware file not found");
        return false;
    }
    const qint64 size = file.size();
    if (size < 512 || (size % 512) != 0) {
        if (errorOut) *errorOut = tr("Invalid UF2 size (%1 bytes)").arg(size);
        return false;
    }
    if (!file.open(QIODevice::ReadOnly)) {
        if (errorOut) *errorOut = tr("Cannot read firmware file: %1").arg(file.errorString());
        return false;
    }

    const QByteArray allData = file.readAll();
    if (allData.size() != size) {
        if (errorOut) *errorOut = tr("Unable to read UF2 image");
        return false;
    }

    const uint32_t totalBlocks = static_cast<uint32_t>(size / 512);
    struct FamilyCount {
        uint32_t familyId = 0;
        uint32_t declared = 0;
        uint32_t seen = 0;
    };
    QList<FamilyCount> families;

    for (uint32_t idx = 0; idx < totalBlocks; ++idx) {
        const auto *b = reinterpret_cast<const unsigned char *>(allData.constData() + static_cast<qint64>(idx) * 512);
        const uint32_t magic0 = readLe32(b + 0);
        const uint32_t magic1 = readLe32(b + 4);
        const uint32_t flags = readLe32(b + 8);
        const uint32_t payloadSize = readLe32(b + 16);
        const uint32_t blockNo = readLe32(b + 20);
        const uint32_t numBlocks = readLe32(b + 24);
        const uint32_t familyId = (flags & kUf2FlagFamilyPresent) ? readLe32(b + 28) : 0u;
        const uint32_t magicEnd = readLe32(b + 508);

        if (magic0 != kUf2MagicStart0 || magic1 != kUf2MagicStart1 || magicEnd != kUf2MagicEnd) {
            if (errorOut) *errorOut = tr("File is not a valid UF2 image");
            return false;
        }
        if (payloadSize > 476 || numBlocks == 0 || blockNo >= numBlocks) {
            if (errorOut) *errorOut = tr("UF2 block count does not match file size");
            return false;
        }

        auto it = std::find_if(families.begin(), families.end(), [familyId](const FamilyCount &fc) {
            return fc.familyId == familyId;
        });
        if (it == families.end()) {
            families.append(FamilyCount{familyId, numBlocks, 1u});
        } else {
            if (it->declared != numBlocks) {
                if (errorOut) *errorOut = tr("UF2 block count does not match file size");
                return false;
            }
            ++it->seen;
        }
    }

    // Prefer a concrete MCU family (RP2040 / RP2350) over RP2350-E10 ABSOLUTE/DATA preamble blocks.
    uint32_t primaryFamily = 0;
    for (const FamilyCount &fc : families) {
        if (fc.familyId == kFamilyAbsolute) {
            // RP2350-E10 errata workaround emits a single ABSOLUTE block with numBlocks=2.
            if (fc.seen == 0 || fc.seen > fc.declared) {
                if (errorOut) *errorOut = tr("UF2 block count does not match file size");
                return false;
            }
        } else if (fc.seen != fc.declared) {
            if (errorOut) *errorOut = tr("UF2 block count does not match file size");
            return false;
        }
        const bool isConcreteMcu = (fc.familyId == kFamilyRp2040 ||
                                    fc.familyId == kFamilyRp2350ArmS ||
                                    fc.familyId == kFamilyRp2350ArmNS ||
                                    fc.familyId == kFamilyRp2350RiscV);
        if (isConcreteMcu || primaryFamily == 0)
            primaryFamily = fc.familyId;
    }

    info.valid = true;
    info.numBlocks = totalBlocks;
    info.familyId = primaryFamily;
    info.fileSize = size;
    info.buildNumber = readBuildNumberBesideUf2(path);
    info.familyName = primaryFamily ? familyDisplayName(primaryFamily) : tr("Generic");

    if (infoOut)
        *infoOut = info;
    return true;
}

QString Backend::parseBoardIdFromInfoUf2(const QString &mountDir) {
    QFile f(QDir(mountDir).filePath("INFO_UF2.TXT"));
    if (!f.open(QIODevice::ReadOnly | QIODevice::Text))
        return {};
    const QString text = QString::fromUtf8(f.read(2048));
    static const QRegularExpression re(R"(Board-ID:\s*(\S+))");
    const auto m = re.match(text);
    return m.hasMatch() ? m.captured(1).trimmed() : QString();
}

bool Backend::boardMatchesUf2Family(const QString &boardId, uint32_t familyId, QString *mismatchOut) {
    if (boardId.isEmpty() || familyId == 0 || familyId == kFamilyAbsolute || familyId == kFamilyData)
        return true;

    const bool boardIsRp2350 = boardId.contains("RP2350", Qt::CaseInsensitive);
    const bool boardIsRp2040 = boardId.contains("RPI-RP2", Qt::CaseInsensitive) && !boardIsRp2350;
    const bool uf2IsRp2040 = (familyId == kFamilyRp2040);
    const bool uf2IsRp2350 = (familyId == kFamilyRp2350ArmS || familyId == kFamilyRp2350RiscV ||
                              familyId == kFamilyRp2350ArmNS);

    if (boardIsRp2040 && uf2IsRp2350) {
        if (mismatchOut) *mismatchOut = tr("RP2350 firmware cannot be flashed to an RP2040 board (%1)").arg(boardId);
        return false;
    }
    if (boardIsRp2350 && uf2IsRp2040) {
        if (mismatchOut) *mismatchOut = tr("RP2040 firmware cannot be flashed to an RP2350 board (%1)").arg(boardId);
        return false;
    }
    return true;
}

QString Backend::firmwareCacheDir() const {
    if (!m_firmwareCacheDir.isEmpty())
        return m_firmwareCacheDir;
    QString base = QStandardPaths::writableLocation(QStandardPaths::CacheLocation);
    if (base.isEmpty())
        base = QDir::home().filePath(".cache/pvstest");
    return QDir(base).filePath("firmware");
}

QString Backend::preferredBoardKey() const {
    if (m_bootselDetected && m_bootselBoard.contains("RP2350", Qt::CaseInsensitive))
        return QStringLiteral("pico2");
    if (m_connected && (m_boardInfo.contains("pico2", Qt::CaseInsensitive) ||
                        m_boardInfo.contains("RP2350", Qt::CaseInsensitive)))
        return QStringLiteral("pico2");
    return QStringLiteral("pico");
}

QString Backend::fileSha256Hex(const QString &path) {
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly))
        return {};
    QCryptographicHash hash(QCryptographicHash::Sha256);
    if (!hash.addData(&f))
        return {};
    return QString::fromLatin1(hash.result().toHex());
}

Backend::RemoteManifest Backend::parseManifestJson(const QByteArray &data, QString *errorOut) {
    RemoteManifest manifest;
    QJsonParseError parseErr;
    const QJsonDocument doc = QJsonDocument::fromJson(data, &parseErr);
    if (parseErr.error != QJsonParseError::NoError || !doc.isObject()) {
        if (errorOut)
            *errorOut = tr("Invalid firmware manifest JSON");
        return manifest;
    }

    const QJsonObject root = doc.object();
    manifest.buildNumber = root.value("build_number").toInt(0);
    manifest.shortCommit = root.value("short_commit").toString().trimmed();
    manifest.builtAt = root.value("built_at").toString().trimmed();
    manifest.rawJson = data;

    const QJsonObject assetsObj = root.value("assets").toObject();
    for (const QString &board : {QStringLiteral("pico"), QStringLiteral("pico2")}) {
        const QJsonValue val = assetsObj.value(board);
        if (!val.isObject())
            continue;
        const QJsonObject obj = val.toObject();
        const QString filename = obj.value("filename").toString().trimmed();
        const QUrl url(obj.value("url").toString().trimmed());
        if (filename.isEmpty() || filename.contains('/') || filename.contains('\\') || filename.contains(".."))
            continue;
        if (!url.isValid() || url.scheme().isEmpty())
            continue;

        RemoteAsset asset;
        asset.board = board;
        asset.filename = filename;
        asset.url = url;
        asset.size = static_cast<qint64>(obj.value("size").toDouble(0));
        asset.sha256 = obj.value("sha256").toString().trimmed().toLower();
        manifest.assets.append(asset);
    }

    if (manifest.assets.isEmpty()) {
        if (errorOut)
            *errorOut = tr("Firmware manifest contains no downloadable UF2 assets");
        return manifest;
    }

    manifest.valid = true;
    return manifest;
}

bool Backend::loadCachedManifest() {
    QFile f(QDir(firmwareCacheDir()).filePath("firmware-manifest.json"));
    if (!f.open(QIODevice::ReadOnly))
        return false;
    const RemoteManifest parsed = parseManifestJson(f.readAll(), nullptr);
    if (!parsed.valid)
        return false;
    m_cachedManifest = parsed;
    return true;
}

bool Backend::selectCachedGithubFirmwareForCurrentBoard() {
    if (!m_cachedManifest.valid)
        return false;

    const QString wantedBoard = preferredBoardKey();
    const QDir cacheDir(firmwareCacheDir());
    const RemoteAsset *chosen = nullptr;
    for (const RemoteAsset &a : m_cachedManifest.assets) {
        if (a.board == wantedBoard && QFileInfo::exists(cacheDir.filePath(a.filename))) {
            chosen = &a;
            break;
        }
    }
    if (!chosen) {
        for (const RemoteAsset &a : m_cachedManifest.assets) {
            if (QFileInfo::exists(cacheDir.filePath(a.filename))) {
                chosen = &a;
                break;
            }
        }
    }
    if (!chosen)
        return false;

    const QString path = cacheDir.filePath(chosen->filename);
    if (m_usingCachedGithubFirmware && m_firmwareFileValid &&
        m_firmwareFilePath == path &&
        m_uf2Info.buildNumber == m_cachedManifest.buildNumber &&
        m_firmwareShortCommit == m_cachedManifest.shortCommit) {
        return true;
    }
    applyFirmwareFile(path, true, m_cachedManifest.buildNumber, m_cachedManifest.shortCommit);
    return m_firmwareFileValid;
}

void Backend::updateFirmwareSummary() {
    if (m_firmwareFileValid) {
        const int kb = qMax(1, static_cast<int>((m_uf2Info.fileSize + 512) / 1024));
        if (m_usingCachedGithubFirmware) {
            if (m_uf2Info.buildNumber > 0 && !m_firmwareShortCommit.isEmpty()) {
                m_firmwareFileSummary = tr("GitHub Build %1 (%2) · %3 · %4 KB")
                    .arg(m_uf2Info.buildNumber).arg(m_firmwareShortCommit, m_uf2Info.familyName).arg(kb);
            } else if (m_uf2Info.buildNumber > 0) {
                m_firmwareFileSummary = tr("GitHub Build %1 · %2 · %3 KB")
                    .arg(m_uf2Info.buildNumber).arg(m_uf2Info.familyName).arg(kb);
            } else {
                m_firmwareFileSummary = tr("GitHub · %1 · %2 KB").arg(m_uf2Info.familyName).arg(kb);
            }
        } else if (m_uf2Info.buildNumber > 0) {
            m_firmwareFileSummary = tr("Build %1 · %2 · %3 KB").arg(m_uf2Info.buildNumber).arg(m_uf2Info.familyName).arg(kb);
        } else {
            m_firmwareFileSummary = tr("%1 · %2 KB").arg(m_uf2Info.familyName).arg(kb);
        }
    } else if (m_firmwareFilePath.isEmpty()) {
        m_firmwareFileSummary = tr("Select a .uf2 firmware image to flash");
    }
}

void Backend::applyFirmwareFile(const QString &path, bool fromGithubCache, int manifestBuildNumber, const QString &manifestShortCommit) {
    if (m_flashPhase != FlashPhase::Idle)
        return;

    m_firmwareFilePath = path;
    m_firmwareFileName = path.isEmpty() ? QString() : QFileInfo(path).fileName();

    Uf2Info info;
    QString err;
    if (validateUf2File(path, &info, &err)) {
        if (fromGithubCache && manifestBuildNumber > 0)
            info.buildNumber = manifestBuildNumber;
        m_uf2Info = info;
        m_firmwareFileValid = true;
        m_usingCachedGithubFirmware = fromGithubCache;
        m_firmwareShortCommit = fromGithubCache ? manifestShortCommit : QString();
        updateFirmwareSummary();
        if (m_flashState == "fail") {
            m_flashState = "idle";
            m_flashStatus.clear();
        }
        appendLog(tr("Firmware selected: %1 (%2)").arg(m_firmwareFileName, m_firmwareFileSummary));
    } else {
        m_uf2Info = Uf2Info{};
        m_firmwareFileValid = false;
        m_usingCachedGithubFirmware = false;
        m_firmwareShortCommit.clear();
        m_firmwareFileSummary = err;
    }
    emit flashChanged();
}

void Backend::discoverDefaultFirmwareFile() {
    if (loadCachedManifest() && selectCachedGithubFirmwareForCurrentBoard())
        return;

    QStringList candidates;
    if (QCoreApplication::instance()) {
        const QDir appDir(QCoreApplication::applicationDirPath());
        candidates.append(QFileInfo(appDir.filePath("../../build/pvs.uf2")).canonicalFilePath());
        candidates.append(QFileInfo(appDir.filePath("../../build-pico2/pvs.uf2")).canonicalFilePath());
    }
    candidates.append(QDir::home().filePath("Work/PVS/build/pvs.uf2"));
    candidates.append(QDir::home().filePath("Work/PVS/build-pico2/pvs.uf2"));
    for (const QString &candidate : candidates) {
        if (!candidate.isEmpty() && QFileInfo::exists(candidate)) {
            applyFirmwareFile(candidate, false);
            return;
        }
    }
    m_firmwareFileSummary = tr("Select a .uf2 firmware image to flash");
    emit flashChanged();
}

void Backend::fetchLatestFirmware() {
    m_manualFirmwareSelection = false;
    fetchLatestFirmwareInternal(false);
}

void Backend::fetchLatestFirmwareInternal(bool silentOnError) {
    if (m_firmwareFetching || m_flashPhase != FlashPhase::Idle)
        return;

    m_firmwareFetching = true;
    m_fetchSilentOnError = silentOnError;
    m_fetchDownloadedCount = 0;
    m_pendingManifest = RemoteManifest{};
    m_pendingDownloads.clear();
    m_firmwareFetchStatus = tr("Checking GitHub for latest firmware…");
    if (!silentOnError && m_flashState == "fail") {
        m_flashState = "idle";
        m_flashStatus.clear();
    }
    emit flashChanged();

    httpGet(m_firmwareManifestUrl, [this](const QByteArray &data, const QString &error) {
        if (!error.isEmpty()) {
            finishFirmwareFetch(false, tr("GitHub firmware check failed: %1").arg(error));
            return;
        }

        QString parseErr;
        RemoteManifest manifest = parseManifestJson(data, &parseErr);
        if (!manifest.valid) {
            finishFirmwareFetch(false, parseErr);
            return;
        }

        const QDir cacheDir(firmwareCacheDir());
        if (!cacheDir.mkpath(".")) {
            finishFirmwareFetch(false, tr("Cannot create firmware cache directory"));
            return;
        }

        m_pendingManifest = manifest;
        m_pendingDownloads.clear();
        for (const RemoteAsset &asset : manifest.assets) {
            const QString localPath = cacheDir.filePath(asset.filename);
            Uf2Info existingInfo;
            const bool validExisting = QFileInfo::exists(localPath) && validateUf2File(localPath, &existingInfo, nullptr);
            const bool shaMatches = validExisting && !asset.sha256.isEmpty() &&
                                    (fileSha256Hex(localPath) == asset.sha256);
            if (!shaMatches)
                m_pendingDownloads.append(asset);
        }

        downloadNextPendingAsset();
    });
}

void Backend::downloadNextPendingAsset() {
    const QDir cacheDir(firmwareCacheDir());
    if (m_pendingDownloads.isEmpty()) {
        const QString manifestPath = cacheDir.filePath("firmware-manifest.json");
        const QString tmpManifest = manifestPath + ".tmp";
        QFile mf(tmpManifest);
        if (!mf.open(QIODevice::WriteOnly | QIODevice::Truncate) ||
            mf.write(m_pendingManifest.rawJson) != m_pendingManifest.rawJson.size()) {
            mf.close();
            QFile::remove(tmpManifest);
            finishFirmwareFetch(false, tr("Failed to save firmware manifest cache"));
            return;
        }
        mf.close();
        QFile::remove(manifestPath);
        if (!QFile::rename(tmpManifest, manifestPath)) {
            QFile::remove(tmpManifest);
            finishFirmwareFetch(false, tr("Failed to update firmware manifest cache"));
            return;
        }

        m_cachedManifest = m_pendingManifest;
        if (!m_manualFirmwareSelection)
            selectCachedGithubFirmwareForCurrentBoard();

        QString doneMsg;
        if (m_fetchDownloadedCount > 0) {
            doneMsg = m_cachedManifest.buildNumber > 0
                ? tr("Fetched Build %1 (%2) from GitHub")
                      .arg(m_cachedManifest.buildNumber)
                      .arg(m_cachedManifest.shortCommit.isEmpty() ? QStringLiteral("latest") : m_cachedManifest.shortCommit)
                : tr("Fetched latest firmware from GitHub");
        } else if (!m_fetchSilentOnError) {
            doneMsg = m_cachedManifest.buildNumber > 0
                ? tr("Firmware is up to date (Build %1)").arg(m_cachedManifest.buildNumber)
                : tr("Firmware is up to date");
        }
        finishFirmwareFetch(true, doneMsg);
        return;
    }

    const RemoteAsset asset = m_pendingDownloads.takeFirst();
    m_firmwareFetchStatus = tr("Downloading %1…").arg(asset.filename);
    emit flashChanged();

    httpGet(asset.url, [this, asset](const QByteArray &data, const QString &error) {
        if (!error.isEmpty()) {
            finishFirmwareFetch(false, tr("Failed to download %1: %2").arg(asset.filename, error));
            return;
        }

        if (!asset.sha256.isEmpty()) {
            const QString gotSha = QString::fromLatin1(
                QCryptographicHash::hash(data, QCryptographicHash::Sha256).toHex());
            if (gotSha != asset.sha256) {
                finishFirmwareFetch(false, tr("Checksum mismatch for %1").arg(asset.filename));
                return;
            }
        }

        const QDir cacheDir(firmwareCacheDir());
        const QString targetPath = cacheDir.filePath(asset.filename);
        const QString tmpPath = targetPath + ".tmp";
        QFile out(tmpPath);
        if (!out.open(QIODevice::WriteOnly | QIODevice::Truncate) ||
            out.write(data) != data.size()) {
            out.close();
            QFile::remove(tmpPath);
            finishFirmwareFetch(false, tr("Failed to write %1 to cache").arg(asset.filename));
            return;
        }
        out.close();

        QString uf2Err;
        if (!validateUf2File(tmpPath, nullptr, &uf2Err)) {
            QFile::remove(tmpPath);
            finishFirmwareFetch(false, tr("Downloaded %1 is invalid: %2").arg(asset.filename, uf2Err));
            return;
        }

        QFile::remove(targetPath);
        if (!QFile::rename(tmpPath, targetPath)) {
            QFile::remove(tmpPath);
            finishFirmwareFetch(false, tr("Failed to save %1 to cache").arg(asset.filename));
            return;
        }

        ++m_fetchDownloadedCount;
        downloadNextPendingAsset();
    });
}

void Backend::finishFirmwareFetch(bool ok, const QString &message) {
    m_firmwareFetching = false;
    m_firmwareFetchStatus.clear();
    m_pendingDownloads.clear();

    if (ok) {
        if (!message.isEmpty()) {
            appendLog(message);
            if (!m_fetchSilentOnError && m_flashPhase == FlashPhase::Idle) {
                if (m_flashState == "fail")
                    m_flashState = "idle";
                m_flashStatus = message;
            }
        } else if (m_cachedManifest.valid) {
            appendLog(tr("GitHub firmware up to date (Build %1)").arg(m_cachedManifest.buildNumber));
        }
    } else {
        appendLog(message);
        if (!m_fetchSilentOnError || !m_firmwareFileValid) {
            if (!m_fetchSilentOnError && m_flashPhase == FlashPhase::Idle) {
                m_flashState = "fail";
                m_flashStatus = message;
            }
        }
    }
    emit flashChanged();
}

void Backend::httpGet(const QUrl &url, std::function<void(const QByteArray &, const QString &)> callback) {
    if (m_httpGetter) {
        m_httpGetter(url, std::move(callback));
        return;
    }
    if (!m_net)
        m_net = new QNetworkAccessManager(this);

    QNetworkRequest req(url);
    req.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::NoLessSafeRedirectPolicy);
    req.setTransferTimeout(15000);
    req.setRawHeader("User-Agent", "pvstest/0.1.0");
    req.setRawHeader("Cache-Control", "no-cache");

    QNetworkReply *reply = m_net->get(req);
    QPointer<Backend> self(this);
    connect(reply, &QNetworkReply::finished, this, [self, reply, cb = std::move(callback)]() mutable {
        const QByteArray payload = reply->readAll();
        const int httpStatus = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        QString err;
        if (reply->error() != QNetworkReply::NoError) {
            err = httpStatus > 0
                ? tr("HTTP %1 (%2)").arg(httpStatus).arg(reply->errorString())
                : reply->errorString();
        } else if (httpStatus >= 400) {
            err = tr("HTTP %1").arg(httpStatus);
        }
        reply->deleteLater();
        if (self)
            cb(payload, err);
    });
}

void Backend::chooseFirmwareFile() {
    if (m_flashPhase != FlashPhase::Idle)
        return;
    if (!m_filePicker) {
        m_flashState = "fail";
        m_flashStatus = tr("File picker is not available");
        emit flashChanged();
        return;
    }
    QString folder;
    if (!m_firmwareFilePath.isEmpty())
        folder = QFileInfo(m_firmwareFilePath).absolutePath();
    else if (QDir(QDir::home().filePath("Work/PVS/build")).exists())
        folder = QDir::home().filePath("Work/PVS/build");
    else
        folder = QDir::homePath();
    m_filePicker->openFirmwareFile(tr("Select PVS Firmware (.uf2)"), folder);
}

void Backend::setFirmwareFile(const QString &path) {
    if (m_flashPhase != FlashPhase::Idle)
        return;
    m_manualFirmwareSelection = true;
    applyFirmwareFile(path, false);
}

Backend::BootselDrive Backend::findSystemBootselDrive() {
    BootselDrive found;

    // 1. Check already-mounted volumes for a Pico BOOTSEL INFO_UF2.TXT file.
    const QByteArray mountsData = readProcFile("/proc/self/mounts");
    for (const QByteArray &rawLine : mountsData.split('\n')) {
        if (rawLine.isEmpty())
            continue;
        const QList<QByteArray> parts = rawLine.split(' ');
        if (parts.size() < 3)
            continue;
        const QString fsType = QString::fromUtf8(parts[2]);
        if (fsType != "vfat" && fsType != "fat" && fsType != "msdos")
            continue;
        const QString mountPoint = unescapeMountPath(QString::fromUtf8(parts[1]));
        const QString boardId = parseBoardIdFromInfoUf2(mountPoint);
        if (!boardId.isEmpty() &&
            (boardId.contains("RPI-RP2", Qt::CaseInsensitive) ||
             boardId.contains("RP2350", Qt::CaseInsensitive))) {
            found.mountPath = mountPoint;
            found.blockDevice = QString::fromUtf8(parts[0]);
            found.boardId = boardId;
            return found;
        }
    }

    // 2. Check /dev/disk/by-label for an unmounted Pico bootloader partition.
    for (const char *label : {"RPI-RP2", "RP2350"}) {
        const QString linkPath = QString("/dev/disk/by-label/%1").arg(QLatin1String(label));
        const QFileInfo fi(linkPath);
        if (fi.exists()) {
            found.blockDevice = fi.canonicalFilePath();
            found.boardId = QLatin1String(label);
            return found;
        }
    }

    return found;
}

void Backend::scanBootselDrive() {
    const BootselDrive drive = m_bootselScanner ? m_bootselScanner() : findSystemBootselDrive();
    const bool detected = !drive.mountPath.isEmpty() || !drive.blockDevice.isEmpty();
    const QString path = !drive.mountPath.isEmpty() ? drive.mountPath : drive.blockDevice;

    if (detected != m_bootselDetected || path != m_bootselPath ||
        drive.boardId != m_bootselBoard || drive.blockDevice != m_bootselBlockDevice) {
        m_bootselDetected = detected;
        m_bootselPath = path;
        m_bootselBoard = drive.boardId;
        m_bootselBlockDevice = drive.blockDevice;
        if (m_usingCachedGithubFirmware && !m_manualFirmwareSelection && m_flashPhase == FlashPhase::Idle)
            selectCachedGithubFirmwareForCurrentBoard();
        emit flashChanged();
        emit stateChanged();
    }
}

void Backend::requestBootselMount(const QString &blockDevice) {
    if (blockDevice.isEmpty() || m_mountAttempted)
        return;
    m_mountAttempted = true;
    m_flashStatus = tr("Mounting %1…").arg(m_bootselBoard.isEmpty() ? QStringLiteral("RPI-RP2") : m_bootselBoard);
    emit flashChanged();

    if (m_mountHelper) {
        QString err;
        if (!m_mountHelper(blockDevice, &err)) {
            finishFlash(false, tr("Unable to mount BOOTSEL drive: %1").arg(err));
        }
        return;
    }

    if (m_mountProcess) {
        m_mountProcess->deleteLater();
        m_mountProcess = nullptr;
    }
    m_mountProcess = new QProcess(this);
    connect(m_mountProcess, qOverload<int, QProcess::ExitStatus>(&QProcess::finished),
            this, [this](int exitCode, QProcess::ExitStatus exitStatus) {
        const QString stderrText = QString::fromUtf8(m_mountProcess->readAllStandardError()).trimmed();
        m_mountProcess->deleteLater();
        m_mountProcess = nullptr;
        if (m_flashPhase != FlashPhase::WaitBootselDrive)
            return;
        if (exitStatus != QProcess::NormalExit || exitCode != 0) {
            appendLog(tr("udisksctl mount note: %1").arg(stderrText.isEmpty() ? tr("exit %1").arg(exitCode) : stderrText));
        }
    });
    m_mountProcess->start("udisksctl", {"mount", "-b", blockDevice});
}

void Backend::flashFirmware() {
    if (m_flashPhase != FlashPhase::Idle || m_firmwareFetching)
        return;

    // Re-validate the chosen file right before flashing in case it was rebuilt on disk.
    Uf2Info freshInfo;
    QString err;
    if (!validateUf2File(m_firmwareFilePath, &freshInfo, &err)) {
        m_firmwareFileValid = false;
        m_firmwareFileSummary = err;
        finishFlash(false, err);
        return;
    }
    if (m_usingCachedGithubFirmware && m_cachedManifest.valid && freshInfo.buildNumber == 0)
        freshInfo.buildNumber = m_cachedManifest.buildNumber;
    m_uf2Info = freshInfo;
    m_firmwareFileValid = true;
    updateFirmwareSummary();

    if (m_connected && m_pvsMode == 5) {
        finishFlash(false, tr("Eject USB edit disk before flashing firmware"));
        return;
    }

    scanBootselDrive();

    m_flashTimerClock.restart();
    m_flashPhaseClock.restart();
    m_mountAttempted = false;
    m_flashVerifyRetried = false;
    m_flashState = "flashing";

    // Case A: BOOTSEL drive is already mounted — skip serial reboot and write immediately.
    const BootselDrive current = m_bootselScanner ? m_bootselScanner() : findSystemBootselDrive();
    if (!current.mountPath.isEmpty()) {
        appendLog(tr("Flashing %1 to %2…").arg(m_firmwareFileName, current.mountPath));
        beginFlashWrite(current.mountPath, current.boardId);
        return;
    }

    // Case B: Unmounted BOOTSEL block device already connected.
    if (!current.blockDevice.isEmpty()) {
        m_flashPhase = FlashPhase::WaitBootselDrive;
        m_flashProgress = 0.15;
        m_flashStatus = tr("Mounting BOOTSEL drive…");
        appendLog(tr("BOOTSEL device detected at %1; mounting…").arg(current.blockDevice));
        emit flashChanged();
        requestBootselMount(current.blockDevice);
        m_flashPollTimer.start();
        return;
    }

    // Case C: Running PVS connected on serial — send "bootsel" and wait for RPI-RP2.
    if (!m_connected) {
        finishFlash(false, tr("Connect a PVS or hold BOOTSEL while plugging in a Pico"));
        return;
    }

    m_pollTimer.stop();
    m_oledTimer.stop();
    m_midiVerifyTimer.stop();
    m_midiPhase = MidiTestPhase::Idle;

    m_flashPhase = FlashPhase::WaitBootselDrive;
    m_flashProgress = 0.10;
    m_flashStatus = tr("Rebooting PVS into BOOTSEL…");
    appendLog(tr("Requesting BOOTSEL on %1 to flash %2…").arg(m_serialDevice, m_firmwareFileName));
    emit flashChanged();

    if (!sendSerialCommand("bootsel")) {
        finishFlash(false, tr("Failed to send bootsel command over USB serial"));
        return;
    }
    // Give the Pico a moment to flush USB CDC before closing our serial descriptor.
    QTimer::singleShot(120, this, [this] {
        if (m_flashPhase == FlashPhase::WaitBootselDrive)
            closeSerial();
    });
    m_flashPollTimer.start();
}

void Backend::beginFlashWrite(const QString &mountDir, const QString &boardId) {
    QString mismatch;
    if (!boardMatchesUf2Family(boardId, m_uf2Info.familyId, &mismatch)) {
        finishFlash(false, mismatch);
        return;
    }

    m_flashSrc.setFileName(m_firmwareFilePath);
    if (!m_flashSrc.open(QIODevice::ReadOnly)) {
        finishFlash(false, tr("Cannot open %1: %2").arg(m_firmwareFileName, m_flashSrc.errorString()));
        return;
    }

    const QString destPath = QDir(mountDir).filePath(m_firmwareFileName.isEmpty() ? QStringLiteral("pvs.uf2") : m_firmwareFileName);
    m_flashDstFd = ::open(destPath.toUtf8().constData(), O_WRONLY | O_CREAT | O_TRUNC, 0644);
    if (m_flashDstFd < 0) {
        m_flashSrc.close();
        finishFlash(false, tr("Cannot write %1: %2").arg(destPath, QString::fromLocal8Bit(std::strerror(errno))));
        return;
    }

    m_flashPollTimer.stop();
    m_flashPhase = FlashPhase::Writing;
    m_flashPhaseClock.restart();
    m_flashBytesWritten = 0;
    m_flashBytesTotal = m_flashSrc.size();
    m_flashProgress = 0.25;
    m_flashStatus = tr("Writing %1…").arg(m_firmwareFileName);
    emit flashChanged();
    m_flashWriteTimer.start();
}

void Backend::writeFlashChunk() {
    if (m_flashPhase != FlashPhase::Writing) {
        m_flashWriteTimer.stop();
        return;
    }

    const QByteArray chunk = m_flashSrc.read(kFlashChunkBytes);
    if (chunk.isEmpty()) {
        m_flashWriteTimer.stop();
        m_flashSrc.close();
        if (m_flashDstFd >= 0) {
            // RP2040/RP2350 ROM bootloaders immediately reboot upon receiving the
            // final 512-byte UF2 block, so fsync/close may report EIO/ENODEV even
            // when all blocks landed cleanly.
            const int syncRc = ::fsync(m_flashDstFd);
            const int syncErr = errno;
            ::close(m_flashDstFd);
            m_flashDstFd = -1;
            if (syncRc < 0 && m_flashBytesWritten < m_flashBytesTotal &&
                syncErr != EIO && syncErr != ENODEV && syncErr != ENXIO) {
                finishFlash(false, tr("Sync error after writing UF2: %1").arg(QString::fromLocal8Bit(std::strerror(syncErr))));
                return;
            }
        }

        m_flashPhase = FlashPhase::WaitReboot;
        m_flashPhaseClock.restart();
        m_flashProgress = 0.88;
        m_flashStatus = tr("Waiting for PVS to reboot…");
        appendLog(tr("UF2 written (%1 bytes); waiting for PVS reboot…").arg(m_flashBytesWritten));
        emit flashChanged();
        m_flashPollTimer.start();
        return;
    }

    const char *ptr = chunk.constData();
    qint64 remaining = chunk.size();
    while (remaining > 0) {
        const ssize_t n = ::write(m_flashDstFd, ptr, static_cast<size_t>(remaining));
        if (n < 0) {
            if (errno == EINTR)
                continue;
            const int writeErr = errno;
            m_flashWriteTimer.stop();
            m_flashSrc.close();
            ::close(m_flashDstFd);
            m_flashDstFd = -1;
            finishFlash(false, tr("Write failed on BOOTSEL drive: %1").arg(QString::fromLocal8Bit(std::strerror(writeErr))));
            return;
        }
        ptr += n;
        remaining -= n;
        m_flashBytesWritten += n;
    }

    const double frac = (m_flashBytesTotal > 0)
        ? static_cast<double>(m_flashBytesWritten) / static_cast<double>(m_flashBytesTotal)
        : 1.0;
    m_flashProgress = 0.25 + 0.60 * qBound(0.0, frac, 1.0);
    const int pct = qBound(0, static_cast<int>(std::lround(frac * 100.0)), 100);
    m_flashStatus = tr("Writing %1 (%2%)…").arg(m_firmwareFileName).arg(pct);
    emit flashChanged();
}

void Backend::flashTick() {
    if (m_flashPhase == FlashPhase::WaitBootselDrive) {
        const BootselDrive drive = m_bootselScanner ? m_bootselScanner() : findSystemBootselDrive();
        const bool detected = !drive.mountPath.isEmpty() || !drive.blockDevice.isEmpty();
        if (detected != m_bootselDetected || drive.boardId != m_bootselBoard) {
            m_bootselDetected = detected;
            m_bootselPath = !drive.mountPath.isEmpty() ? drive.mountPath : drive.blockDevice;
            m_bootselBoard = drive.boardId;
            m_bootselBlockDevice = drive.blockDevice;
            emit flashChanged();
        }

        if (!drive.mountPath.isEmpty()) {
            beginFlashWrite(drive.mountPath, drive.boardId);
            return;
        }
        if (!drive.blockDevice.isEmpty() && !m_mountAttempted && m_flashPhaseClock.elapsed() >= 900) {
            requestBootselMount(drive.blockDevice);
            return;
        }
        if (m_flashPhaseClock.elapsed() > kWaitBootselTimeoutMs) {
            finishFlash(false, tr("Timed out waiting for RPI-RP2 BOOTSEL drive"));
            return;
        }
        m_flashProgress = qMin(0.22, 0.10 + 0.12 * static_cast<double>(m_flashPhaseClock.elapsed()) / kWaitBootselTimeoutMs);
        m_flashStatus = tr("Waiting for RPI-RP2 BOOTSEL drive…");
        emit flashChanged();
        return;
    }

    if (m_flashPhase == FlashPhase::WaitReboot) {
        const BootselDrive drive = m_bootselScanner ? m_bootselScanner() : findSystemBootselDrive();
        const bool stillBootsel = !drive.mountPath.isEmpty() || !drive.blockDevice.isEmpty();
        if (!stillBootsel) {
            if (m_bootselDetected) {
                m_bootselDetected = false;
                m_bootselPath.clear();
                m_bootselBoard.clear();
                m_bootselBlockDevice.clear();
                emit flashChanged();
            }
            bool reconnected = false;
            if (m_postFlashConnector) {
                reconnected = m_postFlashConnector();
            } else if (!findPvsSerialPort().isEmpty()) {
                tryConnect();
                reconnected = m_connected;
            }
            if (reconnected) {
                clearHardwareResults();
                m_firmwareInfo.clear();
                emit stateChanged();
                m_flashPhase = FlashPhase::WaitVerify;
                m_flashPhaseClock.restart();
                m_flashVerifyRetried = false;
                m_flashProgress = 0.94;
                m_flashStatus = tr("Verifying firmware build…");
                emit flashChanged();
                sendSerialCommand("status");
                return;
            }
        }
        if (m_flashPhaseClock.elapsed() > kWaitRebootTimeoutMs) {
            finishFlash(false, tr("UF2 copied, but timed out waiting for PVS to reconnect on USB serial"));
            return;
        }
        return;
    }

    if (m_flashPhase == FlashPhase::WaitVerify) {
        if (!m_flashVerifyRetried && m_flashPhaseClock.elapsed() >= 1200) {
            m_flashVerifyRetried = true;
            sendSerialCommand("status");
        }
        if (m_flashPhaseClock.elapsed() > kWaitVerifyTimeoutMs) {
            finishFlash(true, tr("Flashed %1 (reconnected; check status log)").arg(m_firmwareFileName));
            return;
        }
    }
}

void Backend::finishFlash(bool pass, const QString &status) {
    m_flashPollTimer.stop();
    m_flashWriteTimer.stop();
    if (m_flashDstFd >= 0) {
        ::close(m_flashDstFd);
        m_flashDstFd = -1;
    }
    if (m_flashSrc.isOpen())
        m_flashSrc.close();

    m_flashPhase = FlashPhase::Idle;
    m_flashState = pass ? "pass" : "fail";
    m_flashStatus = status;
    m_flashProgress = pass ? 1.0 : 0.0;
    appendLog(QString("Flash: %1 (%2)").arg(pass ? "PASS" : "FAIL", status));
    emit flashChanged();
    emit stateChanged();

    if (!pass && m_autoConnect && !m_connected)
        tryConnect();
}

void Backend::clearHardwareResults() {
    for (auto &k : m_keys)
        k = KeyState{};
    m_lastKeyEvent.clear();

    for (auto &p : m_pots) {
        p.active = false;
        p.hasSweep = false;
        p.minNorm = 1.0;
        p.maxNorm = 0.0;
        p.passed = false;
    }

    m_midiState = "idle";
    m_midiDetail.clear();
    m_midiNoteDetail.clear();
    m_oledFrames = 0;
    m_oledLastCompleteSeq = -1;

    emit keysChanged();
    emit potsChanged();
    emit midiChanged();
    emit oledChanged();
    emitSummary();
}

QString Backend::findPvsSerialPort() {
    QDir byId("/dev/serial/by-id");
    if (byId.exists()) {
        const QStringList entries = byId.entryList(QDir::Files | QDir::System | QDir::NoDotAndDotDot, QDir::Name);
        for (const QString &entry : entries) {
            if (entry.contains("PVS", Qt::CaseInsensitive))
                return QFileInfo(byId.filePath(entry)).canonicalFilePath();
        }
    }
    return {};
}

void Backend::scanMidiPorts() {
    if (m_midiWriter)
        return;
    QString foundDevice;
    QString foundName;

    int card = -1;
    while (snd_card_next(&card) >= 0 && card >= 0) {
        const QString ctlName = QString("hw:%1").arg(card);
        snd_ctl_t *ctl = nullptr;
        if (snd_ctl_open(&ctl, ctlName.toUtf8().constData(), 0) < 0)
            continue;

        snd_ctl_card_info_t *cardInfo = nullptr;
        snd_ctl_card_info_alloca(&cardInfo);
        QString cardLongName;
        if (snd_ctl_card_info(ctl, cardInfo) >= 0)
            cardLongName = QString::fromUtf8(snd_ctl_card_info_get_name(cardInfo));

        int device = -1;
        while (snd_ctl_rawmidi_next_device(ctl, &device) >= 0 && device >= 0) {
            snd_rawmidi_info_t *info = nullptr;
            snd_rawmidi_info_alloca(&info);
            snd_rawmidi_info_set_device(info, device);
            snd_rawmidi_info_set_stream(info, SND_RAWMIDI_STREAM_OUTPUT);
            snd_rawmidi_info_set_subdevice(info, 0);
            if (snd_ctl_rawmidi_info(ctl, info) < 0)
                continue;

            const QString devName = QString::fromUtf8(snd_rawmidi_info_get_name(info)).trimmed();
            const QString subName = QString::fromUtf8(snd_rawmidi_info_get_subdevice_name(info)).trimmed();
            if (cardLongName.contains("PVS", Qt::CaseInsensitive) ||
                devName.contains("PVS", Qt::CaseInsensitive) ||
                subName.contains("PVS", Qt::CaseInsensitive)) {
                foundDevice = QString("hw:%1,%2,0").arg(card).arg(device);
                foundName = !devName.isEmpty() ? devName : cardLongName;
                break;
            }
        }
        snd_ctl_close(ctl);
        if (!foundDevice.isEmpty())
            break;
    }

    const bool detected = !foundDevice.isEmpty();
    if (detected != m_midiDetected || foundDevice != m_midiDevice || foundName != m_midiDeviceName) {
        m_midiDetected = detected;
        m_midiDevice = foundDevice;
        m_midiDeviceName = foundName;
        if (!detected && m_midiState != "testing") {
            m_midiState = "fail";
            m_midiDetail = tr("PVS USB MIDI port not detected in ALSA");
        }
        emit midiChanged();
        emitSummary();
    }
}

bool Backend::writeAlsaMidi(const QString &device, const QByteArray &bytes, QString *errorOut) {
    if (m_midiWriter)
        return m_midiWriter(device, bytes, errorOut);

    snd_rawmidi_t *output = nullptr;
    const int err = snd_rawmidi_open(nullptr, &output, device.toUtf8().constData(), SND_RAWMIDI_NONBLOCK);
    if (err < 0) {
        if (errorOut)
            *errorOut = QString::fromUtf8(snd_strerror(err));
        return false;
    }
    const ssize_t written = snd_rawmidi_write(output, bytes.constData(), static_cast<size_t>(bytes.size()));
    snd_rawmidi_drain(output);
    snd_rawmidi_close(output);
    if (written != bytes.size()) {
        if (errorOut)
            *errorOut = written < 0 ? QString::fromUtf8(snd_strerror(static_cast<int>(written)))
                                    : tr("Short MIDI write");
        return false;
    }
    return true;
}

void Backend::tryConnect() {
    scanMidiPorts();

    const QString port = findPvsSerialPort();
    if (port.isEmpty()) {
        const QString msg = m_bootselDetected
            ? tr("BOOTSEL drive ready (%1) — press F to flash firmware")
                  .arg(m_bootselBoard.isEmpty() ? QStringLiteral("RPI-RP2") : m_bootselBoard)
            : tr("PVS not found on USB serial (/dev/serial/by-id/usb-PVS*)");
        if (m_connectionError != msg || m_connected) {
            m_connected = false;
            m_serialDevice.clear();
            m_connectionError = msg;
            emit stateChanged();
            emit flashChanged();
        }
        return;
    }

    const int fd = ::open(port.toUtf8().constData(), O_RDWR | O_NOCTTY | O_NONBLOCK);
    if (fd < 0) {
        const QString err = tr("Cannot open %1: %2").arg(port, QString::fromLocal8Bit(std::strerror(errno)));
        if (m_connectionError != err) {
            m_connectionError = err;
            emit stateChanged();
        }
        return;
    }

    termios tio{};
    if (tcgetattr(fd, &tio) == 0) {
        cfmakeraw(&tio);
        cfsetispeed(&tio, B115200);
        cfsetospeed(&tio, B115200);
        tio.c_cflag |= (CLOCAL | CREAD);
        // With O_NONBLOCK, VMIN=1 ensures empty reads return EAGAIN rather
        // than 0, reserving 0 for an actual USB disconnect/hangup.
        tio.c_cc[VMIN] = 1;
        tio.c_cc[VTIME] = 0;
        tcsetattr(fd, TCSANOW, &tio);
    }
    int modemBits = TIOCM_DTR | TIOCM_RTS;
    ioctl(fd, TIOCMBIS, &modemBits);
    tcflush(fd, TCIOFLUSH);

    m_serialFd = fd;
    m_serialNotifier = new QSocketNotifier(m_serialFd, QSocketNotifier::Read, this);
    connect(m_serialNotifier, &QSocketNotifier::activated, this, &Backend::onSerialReadable);

    m_connected = true;
    m_serialDevice = port;
    m_connectionError.clear();
    m_readBuffer.clear();
    m_oledState = "checking";
    m_oledStatusSeen = false;
    m_oledChunkInFlight = false;
    m_oledNextChunk = 0;
    m_oledLastCompleteSeq = -1;
    m_haveParams = false;
    m_rawPotsSupport = RawPotsSupport::Unknown;

    appendLog(tr("Connected to %1").arg(port));
    emit stateChanged();
    emit potsChanged();
    emit oledChanged();
    emit flashChanged();

    m_pollTimer.start();
    m_oledTimer.start();

    // Kick off initial hardware discovery and automated MIDI/OLED checks.
    QTimer::singleShot(150, this, &Backend::runAutoChecks);
}

void Backend::closeSerial(const QString &reason) {
    m_pollTimer.stop();
    m_oledTimer.stop();
    m_midiVerifyTimer.stop();
    m_midiPhase = MidiTestPhase::Idle;

    if (m_serialNotifier) {
        m_serialNotifier->setEnabled(false);
        m_serialNotifier->deleteLater();
        m_serialNotifier = nullptr;
    }
    if (m_serialFd >= 0) {
        ::close(m_serialFd);
        m_serialFd = -1;
    }

    const bool wasConnected = m_connected;
    const bool hadRawPots = (m_rawPotsSupport == RawPotsSupport::Supported);
    m_connected = false;
    m_rawPotsSupport = RawPotsSupport::Unknown;
    if (!reason.isEmpty()) {
        m_connectionError = reason;
        appendLog(reason);
    }
    if (hadRawPots)
        emit potsChanged();
    if (wasConnected || !reason.isEmpty()) {
        emit stateChanged();
        emit flashChanged();
    }
}

void Backend::onSerialReadable() {
    if (m_serialFd < 0)
        return;

    char buf[1024];
    for (;;) {
        const ssize_t n = ::read(m_serialFd, buf, sizeof(buf));
        if (n > 0) {
            m_readBuffer.append(buf, static_cast<int>(n));
        } else if (n == 0) {
            pollfd pfd{m_serialFd, POLLIN, 0};
            if (::poll(&pfd, 1, 0) >= 0 && (pfd.revents & (POLLHUP | POLLERR | POLLNVAL))) {
                closeSerial(m_flashPhase == FlashPhase::WaitBootselDrive ? QString() : tr("PVS disconnected"));
                return;
            }
            break;
        } else {
            if (errno == EAGAIN || errno == EWOULDBLOCK)
                break;
            closeSerial(m_flashPhase == FlashPhase::WaitBootselDrive
                            ? QString()
                            : tr("Serial read error: %1").arg(QString::fromLocal8Bit(std::strerror(errno))));
            return;
        }
    }

    int nl = -1;
    while ((nl = m_readBuffer.indexOf('\n')) >= 0) {
        QByteArray raw = m_readBuffer.left(nl);
        m_readBuffer.remove(0, nl + 1);
        if (raw.endsWith('\r'))
            raw.chop(1);
        const QString line = QString::fromUtf8(raw).trimmed();
        if (!line.isEmpty())
            processSerialLine(line);
    }
}

bool Backend::sendSerialCommand(const QString &command) {
    const QByteArray payload = (command + "\n").toUtf8();
    if (m_serialWriter)
        return m_serialWriter(payload);
    if (m_serialFd < 0)
        return false;
    const ssize_t written = ::write(m_serialFd, payload.constData(), static_cast<size_t>(payload.size()));
    return written == payload.size();
}

void Backend::pollTick() {
    if (!m_connected || m_flashPhase != FlashPhase::Idle)
        return;
    sendSerialCommand("params");
    if (m_rawPotsSupport == RawPotsSupport::Supported) {
        sendSerialCommand("pots");
    } else if (m_rawPotsSupport == RawPotsSupport::Unknown) {
        m_rawPotsSupport = RawPotsSupport::Probing;
        sendSerialCommand("pots");
    }
}

void Backend::oledTick() {
    if (!m_connected || m_pvsMode == 5 || m_pvsMode == 6 || m_flashPhase != FlashPhase::Idle)
        return;
    if (m_midiPhase != MidiTestPhase::Idle)
        return;
    const qint64 now = m_clock.elapsed();
    if (m_oledChunkInFlight) {
        if (now - m_oledChunkSentAt < 180)
            return;
        // Timed out waiting for a chunk; restart frame cleanly from chunk 0.
        m_oledChunkInFlight = false;
        m_oledNextChunk = 0;
    }
    if (sendSerialCommand(QString("oled %1").arg(m_oledNextChunk))) {
        m_oledChunkInFlight = true;
        m_oledChunkSentAt = now;
    }
}

void Backend::runAutoChecks() {
    if (m_flashPhase != FlashPhase::Idle && m_flashPhase != FlashPhase::WaitVerify)
        return;
    scanMidiPorts();
    if (!m_connected) {
        scanBootselDrive();
        tryConnect();
        return;
    }
    m_oledState = "checking";
    m_oledStatusSeen = false;
    m_oledChunkInFlight = false;
    m_oledNextChunk = 0;
    m_oledLastCompleteSeq = -1;
    emit oledChanged();

    sendSerialCommand("status");
    sendSerialCommand("params");
    if (m_rawPotsSupport == RawPotsSupport::Unknown) {
        m_rawPotsSupport = RawPotsSupport::Probing;
        sendSerialCommand("pots");
    } else if (m_rawPotsSupport == RawPotsSupport::Supported) {
        sendSerialCommand("pots");
    }
    runMidiCcTest();
}

void Backend::runMidiCcTest() {
    scanMidiPorts();
    if (!m_midiDetected) {
        finishMidiCcTest(false, tr("PVS USB MIDI device not found in ALSA"));
        return;
    }
    if (!m_connected) {
        finishMidiCcTest(false, tr("Connect PVS USB serial to verify MIDI round-trip"));
        return;
    }
    if (m_pvsMode == 5) {
        finishMidiCcTest(false, tr("Eject USB edit disk before testing MIDI"));
        return;
    }

    m_midiState = "testing";
    m_midiDetail = tr("Sending USB MIDI CC test…");
    m_midiVerifyRetries = 0;
    emit midiChanged();

    if (m_haveParams) {
        startMidiCcSend();
    } else {
        m_midiPhase = MidiTestPhase::WaitBaseline;
        sendSerialCommand("params");
        m_midiVerifyTimer.start(400);
    }
}

void Backend::startMidiCcSend() {
    // Pick a CC parameter that is not currently assigned to either hardware pot
    // (Normal/Sample/Pitch/Bank -> CC 22 Mouth; Voice -> CC 20 Speed).
    m_midiTestCcIndex = (m_pvsMode == 1) ? 0 : 2;
    m_midiOrigValue = m_lastParams[m_midiTestCcIndex];

    auto makeMidi3 = [](uint8_t b0, uint8_t b1, uint8_t b2) {
        const char buf[3] = {static_cast<char>(b0), static_cast<char>(b1), static_cast<char>(b2)};
        return QByteArray(buf, 3);
    };
    const int testCcVal = (m_midiOrigValue >= 64 && m_midiOrigValue <= 192) ? 42 : 64;
    int chosenCcVal = testCcVal;
    m_midiExpectedValue = expectedMidiCcValue(m_midiTestCcIndex, chosenCcVal);
    if (m_midiExpectedValue == m_midiOrigValue) {
        chosenCcVal = (testCcVal == 42) ? 96 : 42;
        m_midiExpectedValue = expectedMidiCcValue(m_midiTestCcIndex, chosenCcVal);
    }
    const QByteArray packet = makeMidi3(0xB0, static_cast<uint8_t>(20 + m_midiTestCcIndex),
                                        static_cast<uint8_t>(chosenCcVal));
    QString err;
    if (!writeAlsaMidi(m_midiDevice, packet, &err)) {
        finishMidiCcTest(false, tr("ALSA write failed (%1): %2").arg(m_midiDevice, err));
        return;
    }

    m_midiPhase = MidiTestPhase::WaitVerify;
    m_midiVerifyRetries = 0;
    m_midiTimer.restart();
    m_midiVerifyTimer.start(90);
}

void Backend::finishMidiCcTest(bool pass, const QString &detail) {
    m_midiPhase = MidiTestPhase::Idle;
    m_midiVerifyTimer.stop();
    m_midiState = pass ? "pass" : "fail";
    m_midiDetail = detail;
    appendLog(QString("MIDI CC test: %1 (%2)").arg(pass ? "PASS" : "FAIL", detail));
    emit midiChanged();
    emitSummary();
}

void Backend::sendMidiNote() {
    scanMidiPorts();
    if (!m_midiDetected) {
        m_midiNoteDetail = tr("No PVS USB MIDI port detected");
        emit midiChanged();
        return;
    }

    // Suppress key-0 ("1") physical button detection briefly so our own USB MIDI
    // Note 36 trigger does not falsely pass physical pushbutton 1.
    m_suppressMidiNoteKey0Until = m_clock.elapsed() + 1500;

    QString err;
    const char noteOnBuf[3] = {static_cast<char>(0x90), static_cast<char>(36), static_cast<char>(100)};
    if (!writeAlsaMidi(m_midiDevice, QByteArray(noteOnBuf, 3), &err)) {
        m_midiNoteDetail = tr("Note On failed: %1").arg(err);
        emit midiChanged();
        return;
    }
    const char noteOffBuf[3] = {static_cast<char>(0x80), static_cast<char>(36), static_cast<char>(0)};
    writeAlsaMidi(m_midiDevice, QByteArray(noteOffBuf, 3), nullptr);

    m_midiNoteDetail = tr("Sent Note 36 (C2 → Phrase 1) to %1").arg(m_midiDevice);
    appendLog(m_midiNoteDetail);
    emit midiChanged();
}

void Backend::resetTests() {
    clearHardwareResults();
    if (m_flashPhase == FlashPhase::Idle) {
        m_flashState = "idle";
        m_flashStatus.clear();
        m_flashProgress = 0.0;
        emit flashChanged();
    }
    if (m_connected)
        runAutoChecks();
}

void Backend::reconnect() {
    if (m_flashPhase != FlashPhase::Idle)
        return;
    closeSerial();
    m_connectionError.clear();
    emit stateChanged();
    scanBootselDrive();
    tryConnect();
}

void Backend::retranslate() {
    if (m_pvsMode == 4) {
        m_pots[0].paramName = tr("Bank Pan");
        m_pots[1].paramName = tr("Bank Scroll");
    } else if (m_pvsMode == 8) {
        m_pots[0].paramName = tr("Delay Mix");
        m_pots[1].paramName = tr("Delay Bits");
    } else if (m_pvsMode == 7) {
        m_pots[0].paramName = tr("Delay Time");
        m_pots[1].paramName = tr("Delay Feedback");
    } else if (m_pvsMode == 2) {
        m_pots[0].paramName = tr("Sample Rate");
        m_pots[1].paramName = tr("Bit Depth");
    } else if (m_pvsMode == 1) {
        m_pots[0].paramName = tr("Mouth");
        m_pots[1].paramName = tr("Throat");
    } else {
        m_pots[0].paramName = tr("Speed");
        m_pots[1].paramName = (m_pvsMode == 3) ? tr("Base Pitch") : tr("Pitch");
    }
    updateFirmwareSummary();
    emit stateChanged();
    emit keysChanged();
    emit potsChanged();
    emit oledChanged();
    emit midiChanged();
    emit flashChanged();
}

void Backend::appendLog(const QString &line) {
    m_logLines.append(line);
    while (m_logLines.size() > 40)
        m_logLines.removeFirst();
    emit logChanged();
}

void Backend::markKeyPressed(int logicalIndex, const QString &description) {
    if (logicalIndex < 0 || logicalIndex >= 16)
        return;
    if (logicalIndex == 0 && m_clock.elapsed() < m_suppressMidiNoteKey0Until) {
        m_midiNoteDetail = tr("Confirmed: PVS triggered Phrase 1 via USB MIDI Note 36");
        emit midiChanged();
        return;
    }

    m_keys[logicalIndex].tested = true;
    ++m_keys[logicalIndex].pressCount;
    m_keys[logicalIndex].flash = true;
    m_keyFlashUntil[logicalIndex] = m_clock.elapsed() + 350;
    if (!m_flashClearTimer.isActive())
        m_flashClearTimer.start();

    m_lastKeyEvent = description;
    emit keysChanged();
    emitSummary();
}

int Backend::logicalIndexFromLabel(QChar label) {
    const char c = label.toUpper().toLatin1();
    for (int i = 0; i < 16; ++i)
        if (kLogicalLabels[i] == c)
            return i;
    return -1;
}

int Backend::logicalIndexFromPitchName(const QString &name) {
    static const char *const kPitchNames[10] = {
        "C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A"
    };
    for (int i = 0; i < 10; ++i)
        if (name == QLatin1String(kPitchNames[i]))
            return i;
    return -1;
}

double Backend::normalizeRate(uint32_t rate) {
    // Inverse of PVS rate_from_raw(): raw=0 -> 88200 Hz, mid -> 22050 Hz, raw=65535 -> 8000 Hz.
    // Invert so 0.0 is low rate (CCW) and 1.0 is high rate (CW).
    if (rate <= kMinRate) return 0.0;
    if (rate >= kMaxRate) return 1.0;
    if (rate <= kDefaultRate)
        return 0.5 * static_cast<double>(rate - kMinRate) / static_cast<double>(kDefaultRate - kMinRate);
    return 0.5 + 0.5 * static_cast<double>(rate - kDefaultRate) / static_cast<double>(kMaxRate - kDefaultRate);
}

uint32_t Backend::expectedMidiCcValue(int ccIndex, int ccValue) {
    const uint32_t minVal = (ccIndex == 4) ? kMinRate : (ccIndex == 0 || ccIndex == 5) ? 1u : 0u;
    const uint32_t maxVal = (ccIndex == 4) ? kMaxRate : (ccIndex == 5) ? 8u : 255u;
    return minVal + (static_cast<uint32_t>(ccValue) * (maxVal - minVal) + 63u) / 127u;
}

void Backend::processSerialLine(const QString &rawLine) {
    const QString line = rawLine.trimmed();
    if (line.isEmpty())
        return;

    if (line.startsWith("PVS PARAMS 1 ")) {
        handleParamsLine(line);
        return;
    }
    if (line.startsWith("PVS POTS 1 ")) {
        handlePotsLine(line);
        return;
    }
    if (line.startsWith("PVS OLED 1 ")) {
        handleOledLine(line);
        return;
    }
    if (line.startsWith("PVS BANK 1 ") || line.startsWith("PVS PHRASE 1 ")) {
        return;
    }
    if (m_rawPotsSupport == RawPotsSupport::Probing && line.startsWith("Commands:")) {
        m_rawPotsSupport = RawPotsSupport::Unsupported;
        emit potsChanged();
        return;
    }

    appendLog(line);
    handleStatusLine(line);
    handleEventLine(line);
}

void Backend::handleParamsLine(const QString &line) {
    const QStringList fields = line.split(QRegularExpression("\\s+"), Qt::SkipEmptyParts);
    if (fields.size() != 15)
        return;

    std::array<uint32_t, 6> values{};
    for (int i = 0; i < 6; ++i) {
        bool ok = false;
        values[i] = fields[3 + i].toUInt(&ok);
        if (!ok)
            return;
    }
    bool okHw = false, okMode = false;
    const uint32_t hwMask = fields[9].toUInt(&okHw);
    const int mode = fields[13].toInt(&okMode);
    if (!okHw || !okMode)
        return;

    m_lastParams = values;
    m_haveParams = true;

    if (mode != m_pvsMode) {
        m_pvsMode = mode;
        emit stateChanged();
        emit flashChanged();
    }

    updatePotFromParams(0, mode, values, hwMask);
    updatePotFromParams(1, mode, values, hwMask);

    if (m_midiPhase == MidiTestPhase::WaitBaseline) {
        m_midiVerifyTimer.stop();
        startMidiCcSend();
    } else if (m_midiPhase == MidiTestPhase::WaitVerify) {
        if (values[m_midiTestCcIndex] == m_midiExpectedValue) {
            const qint64 elapsedMs = m_midiTimer.elapsed();
            const QString paramName = (m_midiTestCcIndex == 0) ? "speed" : "mouth";
            const QString label = (m_midiTestCcIndex == 0) ? "CC20 Speed" : "CC22 Mouth";
            // Restore original value cleanly so the test leaves PVS state intact.
            sendSerialCommand(QString("set %1 %2").arg(paramName).arg(m_midiOrigValue));
            finishMidiCcTest(true, tr("%1: %2 → %3 → %2 verified (%4 ms)")
                                       .arg(label)
                                       .arg(m_midiOrigValue)
                                       .arg(m_midiExpectedValue)
                                       .arg(elapsedMs));
        }
    }
}

void Backend::handlePotsLine(const QString &line) {
    const QStringList fields = line.split(QRegularExpression("\\s+"), Qt::SkipEmptyParts);
    if (fields.size() != 7)
        return;

    bool ok1 = false, ok2 = false, okMask = false, okMode = false;
    const uint32_t raw[2] = {fields[3].toUInt(&ok1), fields[4].toUInt(&ok2)};
    const uint32_t activeMask = fields[5].toUInt(&okMask);
    const int mode = fields[6].toInt(&okMode);
    if (!ok1 || !ok2 || !okMask || !okMode || raw[0] > 65535u || raw[1] > 65535u)
        return;

    bool changed = false;
    if (m_rawPotsSupport != RawPotsSupport::Supported) {
        m_rawPotsSupport = RawPotsSupport::Supported;
        changed = true;
    }
    if (mode != m_pvsMode) {
        m_pvsMode = mode;
        emit stateChanged();
        emit flashChanged();
    }

    const bool showPercentText = (mode == 4 || mode == 7 || mode == 8);
    for (int i = 0; i < 2; ++i) {
        auto &pot = m_pots[i];
        const double norm = qBound(0.0, static_cast<double>(raw[i]) / 65535.0, 1.0);
        if (!pot.hasSweep) {
            pot.hasSweep = true;
            pot.minNorm = norm;
            pot.maxNorm = norm;
            changed = true;
        } else {
            if (norm < pot.minNorm) { pot.minNorm = norm; changed = true; }
            if (norm > pot.maxNorm) { pot.maxNorm = norm; changed = true; }
        }
        const bool active = ((activeMask & (1u << i)) != 0) || ((pot.maxNorm - pot.minNorm) >= 0.015);
        QString nextValueText = pot.valueText;
        if (showPercentText || nextValueText.isEmpty())
            nextValueText = tr("%1%").arg(static_cast<int>(std::lround(norm * 100.0)));

        if (pot.active != active || pot.valueText != nextValueText || std::abs(pot.normalized - norm) > 0.0005)
            changed = true;

        pot.active = active;
        pot.valueText = nextValueText;
        pot.normalized = norm;

        if (!pot.passed && (pot.maxNorm - pot.minNorm) >= kPotPassSpan) {
            pot.passed = true;
            changed = true;
            appendLog(tr("Pot %1 sweep PASS (%2%)").arg(i + 1).arg(
                static_cast<int>(std::lround((pot.maxNorm - pot.minNorm) * 100.0))));
            emitSummary();
        }
    }

    if (changed)
        emit potsChanged();
}

void Backend::updatePotFromParams(int potIndex, int mode, const std::array<uint32_t, 6> &values, uint32_t hwMask) {
    auto &pot = m_pots[potIndex];
    int paramIndex = -1;
    double norm = pot.normalized;
    QString paramName;
    QString valueText;

    if (mode == 4) {
        // In Bank Mode (build 30+), pots browse the OLED phrase list without modifying voice parameters.
        paramName = (potIndex == 0) ? tr("Bank Pan") : tr("Bank Scroll");
        valueText.clear();
    } else if (mode == 8) {
        // In Delay FX Mode, pots edit Delay Mix (0..100%) and Delay Bit Depth (1..8 bit).
        paramName = (potIndex == 0) ? tr("Delay Mix") : tr("Delay Bits");
        valueText.clear();
    } else if (mode == 7) {
        // In Delay Mode, pots edit Delay Time (0..1000 ms) and Delay Feedback (0..120%).
        paramName = (potIndex == 0) ? tr("Delay Time") : tr("Delay Feedback");
        valueText.clear();
    } else if (potIndex == 0) {
        if (mode == 2) {
            paramIndex = 4;
            paramName = tr("Sample Rate");
            valueText = tr("%1 Hz").arg(values[4]);
            norm = normalizeRate(values[4]);
        } else if (mode == 1) {
            paramIndex = 2;
            paramName = tr("Mouth");
            valueText = QString::number(values[2]);
            norm = qBound(0.0, (255.0 - static_cast<double>(values[2])) / 254.0, 1.0);
        } else {
            paramIndex = 0;
            paramName = tr("Speed");
            valueText = QString::number(values[0]);
            norm = qBound(0.0, (255.0 - static_cast<double>(values[0])) / 254.0, 1.0);
        }
    } else {
        if (mode == 2) {
            paramIndex = 5;
            paramName = tr("Bit Depth");
            valueText = tr("%1 bit").arg(values[5]);
            norm = qBound(0.0, (static_cast<double>(values[5]) - 1.0) / 7.0, 1.0);
        } else if (mode == 1) {
            paramIndex = 3;
            paramName = tr("Throat");
            valueText = QString::number(values[3]);
            norm = qBound(0.0, (255.0 - static_cast<double>(values[3])) / 254.0, 1.0);
        } else {
            paramIndex = 1;
            paramName = (mode == 3) ? tr("Base Pitch") : tr("Pitch");
            valueText = QString::number(values[1]);
            norm = qBound(0.0, (static_cast<double>(values[1]) - 10.0) / 245.0, 1.0);
        }
    }

    if (m_rawPotsSupport == RawPotsSupport::Supported) {
        const QString nextValueText = valueText.isEmpty()
            ? tr("%1%").arg(static_cast<int>(std::lround(pot.normalized * 100.0)))
            : valueText;
        if (pot.paramName != paramName || pot.valueText != nextValueText) {
            pot.paramName = paramName;
            pot.valueText = nextValueText;
            emit potsChanged();
        }
        return;
    }

    const bool active = (paramIndex >= 0) && ((hwMask & (1u << paramIndex)) != 0);
    bool changed = (pot.active != active || pot.paramName != paramName ||
                    pot.valueText != valueText || std::abs(pot.normalized - norm) > 0.0005);

    pot.active = active;
    pot.paramName = paramName;
    pot.valueText = valueText;
    pot.normalized = norm;

    // Only record sweep travel while the physical hardware pot actually owns
    // this parameter, preventing USB MIDI CC changes from faking a pot sweep.
    if (active) {
        if (!pot.hasSweep) {
            pot.hasSweep = true;
            pot.minNorm = norm;
            pot.maxNorm = norm;
            changed = true;
        } else {
            if (norm < pot.minNorm) { pot.minNorm = norm; changed = true; }
            if (norm > pot.maxNorm) { pot.maxNorm = norm; changed = true; }
        }
        if (!pot.passed && (pot.maxNorm - pot.minNorm) >= kPotPassSpan) {
            pot.passed = true;
            changed = true;
            appendLog(tr("Pot %1 sweep PASS (%2%)").arg(potIndex + 1).arg(
                static_cast<int>(std::lround((pot.maxNorm - pot.minNorm) * 100.0))));
            emitSummary();
        }
    }

    if (changed)
        emit potsChanged();
}

void Backend::handleOledLine(const QString &line) {
    static const QRegularExpression re(R"(^PVS OLED 1 (\d+) (\d+) ([01]) ([01]) ([0-9a-fA-F]{128})$)");
    const auto match = re.match(line);
    if (!match.hasMatch())
        return;

    const int seq = match.captured(1).toInt();
    const int chunk = match.captured(2).toInt();
    const bool inverted = (match.captured(3) == "1");
    const bool online = (match.captured(4) == "1");
    const QByteArray bytes = QByteArray::fromHex(match.captured(5).toLatin1());
    if (chunk < 0 || chunk > 15 || bytes.size() != 64)
        return;

    m_oledChunkInFlight = false;
    if (chunk == 0) {
        if (m_oledFrames > 0 && seq == m_oledLastCompleteSeq &&
            inverted == m_oledInverted && online == m_oledOnline) {
            m_oledNextChunk = 0;
            return;
        }
        m_oledSequence = seq;
        m_oledScratch.fill('\0', 1024);
    }
    if (seq != m_oledSequence) {
        m_oledNextChunk = 0;
        return;
    }

    std::memcpy(m_oledScratch.data() + chunk * 64, bytes.constData(), 64);

    if (chunk == 15) {
        m_oledPixels = m_oledScratch;
        m_oledInverted = inverted;
        m_oledLastCompleteSeq = seq;
        ++m_oledFrames;
        m_oledNextChunk = 0;

        const bool prevOnline = m_oledOnline;
        const QString prevState = m_oledState;
        m_oledOnline = online;
        m_oledState = (online && m_oledErrors == 0) ? "pass" : "fail";
        emit oledFrameChanged();
        if (prevOnline != m_oledOnline || prevState != m_oledState || m_oledFrames <= 2) {
            emit oledChanged();
            emitSummary();
        } else {
            emit oledChanged();
        }
    } else {
        m_oledNextChunk = chunk + 1;
        if (m_connected && m_serialFd >= 0 && m_pvsMode != 5 && m_pvsMode != 6 &&
            m_flashPhase == FlashPhase::Idle && m_midiPhase == MidiTestPhase::Idle &&
            sendSerialCommand(QString("oled %1").arg(m_oledNextChunk))) {
            m_oledChunkInFlight = true;
            m_oledChunkSentAt = m_clock.elapsed();
        }
    }
}

void Backend::handleStatusLine(const QString &line) {
    static const QRegularExpression fwRe(R"(^Firmware build:\s*(\d+)\s*\((.+)\)$)");
    if (const auto m = fwRe.match(line); m.hasMatch()) {
        m_firmwareInfo = tr("Build %1 · %2").arg(m.captured(1), m.captured(2));
        emit stateChanged();
        if (m_flashPhase == FlashPhase::WaitVerify) {
            const double sec = static_cast<double>(m_flashTimerClock.elapsed()) / 1000.0;
            finishFlash(true, tr("Flashed Build %1 (%2 s)")
                                  .arg(m.captured(1), QLocale().toString(sec, 'f', 1)));
        }
        return;
    }

    static const QRegularExpression boardRe(R"(^Board:(\S+)\s+CPU:(\S+))");
    if (const auto m = boardRe.match(line); m.hasMatch()) {
        m_boardInfo = QString("%1 · %2").arg(m.captured(1), m.captured(2));
        if (m_usingCachedGithubFirmware && !m_manualFirmwareSelection && m_flashPhase == FlashPhase::Idle)
            selectCachedGithubFirmwareForCurrentBoard();
        emit stateChanged();
        return;
    }

    static const QRegularExpression storageRe(R"(^Storage:\s*(.+)$)");
    if (const auto m = storageRe.match(line); m.hasMatch()) {
        m_storageStatus = m.captured(1);
        emit stateChanged();
        return;
    }

    // OLED: SSD1306 128x64 PIO0 SM1 I2C SDA GP15 SCL GP14, online, address 0x3c, errors0
    static const QRegularExpression oledRe(
        R"(^OLED:.*,\s*(online|offline),\s*address\s*(0x[0-9a-fA-F]+),\s*errors(\d+))");
    if (const auto m = oledRe.match(line); m.hasMatch()) {
        m_oledOnline = (m.captured(1) == "online");
        m_oledAddress = m.captured(2);
        m_oledErrors = m.captured(3).toInt();
        m_oledStatusSeen = true;
        m_oledState = (m_oledOnline && m_oledErrors == 0) ? "pass" : "fail";
        emit oledChanged();
        emitSummary();
        return;
    }

    // OLED diagnostic: stage=ready result=17 probe3C=2 probe3D=0 chunks=64
    static const QRegularExpression oledDiagRe(
        R"(^OLED diagnostic:\s*stage=(\S+)\s+result=(-?\d+)\s+probe3C=(-?\d+)\s+probe3D=(-?\d+))");
    if (const auto m = oledDiagRe.match(line); m.hasMatch()) {
        m_oledDiagnostic = tr("stage=%1 · probe 0x3C=%2 · 0x3D=%3")
                               .arg(m.captured(1), m.captured(3), m.captured(4));
        emit oledChanged();
        return;
    }
}

void Backend::handleEventLine(const QString &line) {
    // Mode buttons A/B/C/D and dedicated delay keys */#.
    static const QRegularExpression modeRe(R"(^(VOICE|SAMPLE|DELAY FX|DELAY|PITCH|PRESET|BANK) MODE (ON|OFF)$)");
    if (const auto m = modeRe.match(line); m.hasMatch()) {
        const QString name = m.captured(1);
        const int idx = (name == "DELAY") ? 10 : (name == "DELAY FX") ? 11 :
                        (name == "VOICE") ? 12 : (name == "SAMPLE") ? 13 :
                        (name == "PITCH") ? 14 : 15;
        markKeyPressed(idx, tr("Key %1 · %2").arg(QChar(kLogicalLabels[idx]), line));
        return;
    }

    // Normal phrase key press: "1: HELLO WORLD (locks:0)"
    static const QRegularExpression phraseRe(R"(^([1-9*0#]):\s*(.+)\s+\(locks:\d+\)$)");
    if (const auto m = phraseRe.match(line); m.hasMatch()) {
        const QChar label = m.captured(1).at(0);
        const int idx = logicalIndexFromLabel(label);
        markKeyPressed(idx, tr("Key %1 · %2").arg(label, m.captured(2)));
        return;
    }

    // Empty phrase key slot: "No phrase assigned to key #"
    static const QRegularExpression emptyKeyRe(R"(^No phrase assigned to key ([1-9*0#])$)");
    if (const auto m = emptyKeyRe.match(line); m.hasMatch()) {
        const QChar label = m.captured(1).at(0);
        markKeyPressed(logicalIndexFromLabel(label), tr("Key %1 · (empty slot)").arg(label));
        return;
    }

    // Chromatic mode key press: "Pitch mode F#: previous phrase 1"
    static const QRegularExpression pitchRe(R"(^Pitch mode ([A-G]#?):)");
    if (const auto m = pitchRe.match(line); m.hasMatch()) {
        const int idx = logicalIndexFromPitchName(m.captured(1));
        if (idx >= 0)
            markKeyPressed(idx, tr("Key %1 · Pitch %2").arg(QChar(kLogicalLabels[idx]), m.captured(1)));
        return;
    }

    // Preset chord start (build 30+): "PRESET key 3: release loads; hold2s stores"
    static const QRegularExpression presetKeyRe(R"(^PRESET key ([1-9*0#]):)");
    if (const auto m = presetKeyRe.match(line); m.hasMatch()) {
        const QChar label = m.captured(1).at(0);
        markKeyPressed(logicalIndexFromLabel(label), tr("Key %1 · Preset").arg(label));
        return;
    }

    // Preset mode/chord result: "PRESET 3 LOADED" / "PRESET * STORED" / "PRESET 0 IS EMPTY"
    static const QRegularExpression presetRe(R"(^PRESET ([1-9*0#]) (LOADED|STORED|IS EMPTY)$)");
    if (const auto m = presetRe.match(line); m.hasMatch()) {
        const QChar label = m.captured(1).at(0);
        markKeyPressed(logicalIndexFromLabel(label), tr("Key %1 · %2").arg(label, line));
        return;
    }

    // Parameter lock combo press: "VOICE LOCK key 4: release stores; hold2s clears"
    static const QRegularExpression lockRe(R"(^(VOICE|SAMPLE|PITCH|DELAY FX|DELAY) LOCK key ([1-9*0#]):)");
    if (const auto m = lockRe.match(line); m.hasMatch()) {
        const QChar label = m.captured(2).at(0);
        markKeyPressed(logicalIndexFromLabel(label), tr("Key %1 · %2 lock").arg(label, m.captured(1)));
        return;
    }

    // Bank load: "Phrase bank 4 loaded (10 phrases)"
    static const QRegularExpression bankRe(R"(^Phrase bank (\d+) loaded)");
    if (const auto m = bankRe.match(line); m.hasMatch()) {
        const int bank = m.captured(1).toInt();
        if (bank >= 1 && bank <= 10)
            markKeyPressed(bank - 1, tr("Key %1 · Bank %2").arg(QChar(kLogicalLabels[bank - 1])).arg(bank));
        return;
    }

    // A+D USB edit chord.
    if (line.startsWith("A+D: USB edit")) {
        markKeyPressed(12, tr("Keys A+D · USB Edit"));
        markKeyPressed(15, tr("Keys A+D · USB Edit"));
        return;
    }

    // Pot pickup events.
    if (line == "Pot1 active" && !m_pots[0].active) {
        m_pots[0].active = true;
        emit potsChanged();
    } else if (line == "Pot2 active" && !m_pots[1].active) {
        m_pots[1].active = true;
        emit potsChanged();
    }
}

void Backend::emitSummary() {
    emit summaryChanged();
}

void Backend::setConnectedForTest(bool on, const QString &device) {
    m_connected = on;
    m_serialDevice = on ? device : QString();
    m_connectionError.clear();
    emit stateChanged();
    emit flashChanged();
}

void Backend::setMidiPortForTest(const QString &device, const QString &name) {
    m_midiDetected = !device.isEmpty();
    m_midiDevice = device;
    m_midiDeviceName = name;
    emit midiChanged();
    emitSummary();
}

void Backend::setSerialWriter(std::function<bool(const QByteArray &)> writer) {
    m_serialWriter = std::move(writer);
}

void Backend::setMidiWriter(std::function<bool(const QString &, const QByteArray &, QString *)> writer) {
    m_midiWriter = std::move(writer);
}

void Backend::setBootselScanner(std::function<BootselDrive()> scanner) {
    m_bootselScanner = std::move(scanner);
}

void Backend::setMountHelper(std::function<bool(const QString &, QString *)> helper) {
    m_mountHelper = std::move(helper);
}

void Backend::setPostFlashConnector(std::function<bool()> connector) {
    m_postFlashConnector = std::move(connector);
}

void Backend::setFirmwareCacheDir(const QString &dir) {
    m_firmwareCacheDir = dir;
}

void Backend::setFirmwareManifestUrl(const QUrl &url) {
    m_firmwareManifestUrl = url;
}

void Backend::setHttpGetter(std::function<void(const QUrl &, std::function<void(const QByteArray &, const QString &)>)> getter) {
    m_httpGetter = std::move(getter);
}
