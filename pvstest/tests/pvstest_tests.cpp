#include <QCryptographicHash>
#include <QDir>
#include <QFile>
#include <QJsonDocument>
#include <QJsonObject>
#include <QTemporaryDir>
#include <QtTest>

#include "backend.h"
#include "filepicker.h"
#include "theme.h"
#include "translator.h"

namespace {
class FakeFilePicker : public FilePicker {
    Q_OBJECT
public:
    QString nextPath;
    void openFirmwareFile(const QString &, const QString &) override {
        if (!nextPath.isEmpty())
            emit fileSelected(nextPath);
    }
};

void writeLe32(QByteArray &buf, int offset, uint32_t value) {
    buf[offset + 0] = static_cast<char>(value & 0xffu);
    buf[offset + 1] = static_cast<char>((value >> 8) & 0xffu);
    buf[offset + 2] = static_cast<char>((value >> 16) & 0xffu);
    buf[offset + 3] = static_cast<char>((value >> 24) & 0xffu);
}

QByteArray makeFakeUf2(uint32_t blocks, uint32_t familyId) {
    QByteArray out(static_cast<int>(blocks * 512u), '\0');
    for (uint32_t i = 0; i < blocks; ++i) {
        const int base = static_cast<int>(i * 512u);
        writeLe32(out, base + 0, 0x0A324655u);
        writeLe32(out, base + 4, 0x9E5D5157u);
        writeLe32(out, base + 8, 0x00002000u);
        writeLe32(out, base + 12, 0x10000000u + i * 256u);
        writeLe32(out, base + 16, 256u);
        writeLe32(out, base + 20, i);
        writeLe32(out, base + 24, blocks);
        writeLe32(out, base + 28, familyId);
        out[base + 32] = static_cast<char>(0x40 + (i & 0x3f));
        writeLe32(out, base + 508, 0x0AB16F30u);
    }
    return out;
}
} // namespace

class PvsTestSuite : public QObject {
    Q_OBJECT

private slots:
    void recognizesAllSixteenPushbuttons() {
        Backend backend(false);
        backend.setConnectedForTest(true);

        // Phrase keys 1..9, 0 across multiple PVS firmware log formats.
        backend.processSerialLine("1: HELLO WORLD (locks:0)");
        backend.processSerialLine("2: TEST PHRASE (locks:3)");
        backend.processSerialLine("No phrase assigned to key 3");
        backend.processSerialLine("Pitch mode D#: previous phrase 1"); // key 4 (index 3)
        backend.processSerialLine("PRESET 5 LOADED");
        backend.processSerialLine("PRESET 6 STORED");
        backend.processSerialLine("PRESET 7 IS EMPTY");
        backend.processSerialLine("VOICE LOCK key 8: release stores; hold2s clears");
        backend.processSerialLine("Phrase bank 9 loaded (10 phrases)");
        backend.processSerialLine("0: ZERO (locks:0)");

        // Dedicated delay keys (*, #) and mode keys A, B, C, D.
        backend.processSerialLine("DELAY MODE ON");
        backend.processSerialLine("DELAY FX MODE ON");
        backend.processSerialLine("VOICE MODE ON");
        backend.processSerialLine("SAMPLE MODE ON");
        backend.processSerialLine("PITCH MODE ON");
        backend.processSerialLine("BANK MODE ON");

        QCOMPARE(backend.keysTestedCount(), 16);
        QVERIFY(backend.keysPassed());

        Backend build30(false);
        build30.setConnectedForTest(true);
        build30.processSerialLine("PRESET key 3: release loads; hold2s stores");
        build30.processSerialLine("PVS PARAMS 1 72 96 128 128 22050 8 0 0 0 1 4 ok");
        QCOMPARE(build30.keysTestedCount(), 1);
        QCOMPARE(build30.pvsModeName(), QString("Bank (D)"));
        QCOMPARE(build30.pot1Param(), QString("Bank Pan"));
        QCOMPARE(build30.pot2Param(), QString("Bank Scroll"));

        build30.processSerialLine("DELAY MODE ON");
        build30.processSerialLine("PVS PARAMS 1 72 96 128 128 22050 8 0 0 0 1 7 ok");
        QCOMPARE(build30.keysTestedCount(), 2);
        QCOMPARE(build30.pvsModeName(), QString("Delay (*)"));
        QCOMPARE(build30.pot1Param(), QString("Delay Time"));
        QCOMPARE(build30.pot2Param(), QString("Delay Feedback"));

        build30.processSerialLine("DELAY FX MODE ON");
        build30.processSerialLine("PVS PARAMS 1 72 96 128 128 22050 8 0 0 0 1 8 ok");
        QCOMPARE(build30.keysTestedCount(), 3);
        QCOMPARE(build30.pvsModeName(), QString("Delay FX (#)"));
        QCOMPARE(build30.pot1Param(), QString("Delay Mix"));
        QCOMPARE(build30.pot2Param(), QString("Delay Bits"));
    }

    void potSweepRequiresHardwareActiveAndFullRange() {
        Backend backend(false);
        backend.setConnectedForTest(true);

        // Hardware mask = 0 (waiting): speed/pitch changes must NOT count as physical sweeps.
        backend.processSerialLine("PVS PARAMS 1 255 10 128 128 22050 8 0 0 0 1 0 ok");
        backend.processSerialLine("PVS PARAMS 1 1 255 128 128 22050 8 0 0 0 1 0 ok");
        QVERIFY(!backend.pot1HasSweep());
        QVERIFY(!backend.pot2HasSweep());
        QVERIFY(!backend.potsPassed());

        // Hardware mask = 3 (both Pot 1 speed & Pot 2 pitch active): sweep < 70% should not pass yet.
        backend.processSerialLine("PVS PARAMS 1 200 100 128 128 22050 8 3 0 0 1 0 ok");
        backend.processSerialLine("PVS PARAMS 1 120 180 128 128 22050 8 3 0 0 1 0 ok");
        QVERIFY(backend.pot1Active());
        QVERIFY(backend.pot2Active());
        QVERIFY(!backend.pot1Passed());
        QVERIFY(!backend.pot2Passed());

        // Full sweep across >= 70% travel passes both pots.
        backend.processSerialLine("PVS PARAMS 1 250 15 128 128 22050 8 3 0 0 1 0 ok");
        backend.processSerialLine("PVS PARAMS 1 10 250 128 128 22050 8 3 0 0 1 0 ok");
        QVERIFY(backend.pot1Passed());
        QVERIFY(backend.pot2Passed());
        QVERIFY(backend.potsPassed());
        QCOMPARE(backend.potsPassedCount(), 2);
    }

    void directAdcPotsWorkInBankAndDelayModes() {
        Backend backend(false);
        backend.setConnectedForTest(true);

        // Even in Bank (4), Delay (7), and Delay FX (8) modes where PVS PARAMS
        // reports hardware_mask=0, direct PVS POTS 1 ADC lines track both sweeps.
        backend.processSerialLine("PVS PARAMS 1 72 96 128 128 22050 8 0 0 0 1 4 ok");
        backend.processSerialLine("PVS POTS 1 4000 5000 0 4");
        QVERIFY(backend.rawPotsSupported());
        QVERIFY(!backend.pot1Active());
        QVERIFY(!backend.pot2Active());
        QCOMPARE(backend.pot1Param(), QString("Bank Pan"));
        QCOMPARE(backend.pot2Param(), QString("Bank Scroll"));

        // Follow-up PVS PARAMS 1 must not clobber direct ADC tracking.
        backend.processSerialLine("PVS POTS 1 60000 58000 3 4");
        backend.processSerialLine("PVS PARAMS 1 72 96 128 128 22050 8 0 0 0 1 4 ok");
        QVERIFY(backend.pot1Active());
        QVERIFY(backend.pot2Active());
        QVERIFY(backend.pot1Passed());
        QVERIFY(backend.pot2Passed());
        QVERIFY(backend.potsPassed());
    }

    void oledPresenceAndFramebufferAssembly() {
        Backend backend(false);
        backend.setConnectedForTest(true);

        backend.processSerialLine(
            "OLED: SSD1306 128x64 PIO0 SM1 I2C SDA GP15 SCL GP14, online, address 0x3c, errors0");
        backend.processSerialLine(
            "OLED diagnostic: stage=ready result=17 probe3C=2 probe3D=0 chunks=64");
        QCOMPARE(backend.oledState(), QString("pass"));
        QVERIFY(backend.oledOnline());
        QCOMPARE(backend.oledAddress(), QString("0x3c"));
        QCOMPARE(backend.oledErrors(), 0);

        const QString hexChunk(128, 'a');
        for (int c = 0; c < 16; ++c)
            backend.processSerialLine(QString("PVS OLED 1 7 %1 0 1 %2").arg(c).arg(hexChunk));
        QCOMPARE(backend.oledFrames(), 1);
        QCOMPARE(backend.oledPixels().size(), 1024);
        QCOMPARE(static_cast<unsigned char>(backend.oledPixels().at(0)), static_cast<unsigned char>(0xaa));

        // Offline OLED reports FAIL clearly.
        backend.processSerialLine(
            "OLED: SSD1306 128x64 PIO0 SM1 I2C SDA GP15 SCL GP14, offline, address 0x3c, errors4");
        QCOMPARE(backend.oledState(), QString("fail"));
        QVERIFY(!backend.oledOnline());
        QCOMPARE(backend.oledErrors(), 4);
    }

    void usbMidiCcRoundTripAndNoteSuppression() {
        Backend backend(false);
        backend.setConnectedForTest(true);
        backend.setMidiPortForTest("hw:2,0,0", "PVS Portable Voice Synthesizer");

        QByteArray lastMidi;
        QStringList serialSent;
        backend.setMidiWriter([&](const QString &, const QByteArray &bytes, QString *) {
            lastMidi = bytes;
            return true;
        });
        backend.setSerialWriter([&](const QByteArray &data) {
            serialSent.append(QString::fromUtf8(data).trimmed());
            return true;
        });

        // Baseline params: mouth = 128, mode = 0 (Normal).
        backend.processSerialLine("PVS PARAMS 1 72 96 128 128 22050 8 0 0 0 1 0 ok");
        backend.runMidiCcTest();

        QCOMPARE(backend.midiState(), QString("testing"));
        QCOMPARE(lastMidi.size(), 3);
        QCOMPARE(static_cast<unsigned char>(lastMidi[0]), static_cast<unsigned char>(0xB0));
        QCOMPARE(static_cast<unsigned char>(lastMidi[1]), static_cast<unsigned char>(22)); // CC22 Mouth
        const int sentCc = static_cast<unsigned char>(lastMidi[2]);
        const uint32_t expected = Backend::expectedMidiCcValue(2, sentCc);

        // Simulate PVS reporting the new mouth value after applying USB MIDI CC.
        backend.processSerialLine(QString("PVS PARAMS 1 72 96 %1 128 22050 8 0 0 0 1 0 ok").arg(expected));
        QCOMPARE(backend.midiState(), QString("pass"));
        QVERIFY(serialSent.contains("set mouth 128"));

        // Sending MIDI Note 36 should NOT falsely pass physical pushbutton 1.
        backend.sendMidiNote();
        backend.processSerialLine("1: HELLO WORLD (locks:0)");
        QCOMPARE(backend.keysTestedCount(), 0);
        QVERIFY(backend.midiNoteDetail().contains("Confirmed"));
    }

    void themeFallsBackAndReadsAccent() {
        QTemporaryDir dir;
        Theme fallback(dir.path());
        QCOMPARE(fallback.accent(), QString("#FFD60A"));
        QCOMPARE(fallback.accentForeground(), QString("black"));

        QDir(dir.path()).mkpath("theme");
        write(dir.path() + "/theme/colors.toml", "accent = \"#112233\"\n");
        Theme custom(dir.path());
        QCOMPARE(custom.accent(), QString("#112233"));
        QCOMPARE(custom.accentForeground(), QString("white"));
    }

    void themeFollowsHyprlandRounding() {
        QTemporaryDir dir;
        const QString response = dir.filePath("response.json");
        const QString command = dir.filePath("hyprctl");
        write(command, "#!/bin/sh\ncat '" + response.toUtf8() + "'\n");
        QVERIFY(QFile::setPermissions(command, QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner));
        write(response, "{\"int\":0}");

        Theme theme(dir.path(), nullptr, command);
        QCOMPARE(theme.radius(), 0);
        write(response, "{\"int\":8}");
        QTRY_COMPARE(theme.radius(), 8);
    }

    void translatorFollowsLanguageAndPlurals() {
        QTemporaryDir dir;
        write(dir.path() + "/language", "da\n");
        write(dir.path() + "/en.json", R"({"%n live frames received":{"one":"%n live frame received","other":"%n live frames received"}})");
        write(dir.path() + "/da.json", R"({"Pushbuttons":"Trykknapper","%n live frames received":{"one":"%n live-billede modtaget","other":"%n live-billeder modtaget"}})");

        Translator translator(dir.path() + "/language", dir.path());
        QCOMPARE(translator.language(), QString("da"));
        QCOMPARE(translator.translate("Main", "Pushbuttons"), QString("Trykknapper"));
        QCOMPARE(translator.translate("Main", "%n live frames received", nullptr, 1), QString("%n live-billede modtaget"));
        QCOMPARE(translator.translate("Main", "%n live frames received", nullptr, 5), QString("%n live-billeder modtaget"));
    }

    void validatesUf2ImagesAndBoardCompatibility() {
        QTemporaryDir dir;
        QDir(dir.path()).mkpath("generated");
        write(dir.filePath("generated/pvs_build_generated.h"),
              "#pragma once\n#define PVS_BUILD_NUMBER 30\n#define PVS_BUILD_TIME \"2026-12-09 23:12:20 UTC\"\n");

        const QString rp2040Path = dir.filePath("pvs.uf2");
        write(rp2040Path, makeFakeUf2(4, 0xE48BFF56u));

        Backend::Uf2Info info;
        QString err;
        QVERIFY(Backend::validateUf2File(rp2040Path, &info, &err));
        QCOMPARE(info.numBlocks, 4u);
        QCOMPARE(info.familyId, 0xE48BFF56u);
        QCOMPARE(info.familyName, QString("RP2040"));
        QCOMPARE(info.buildNumber, 30);

        // Multi-family RP2350 UF2 with RP2350-E10 errata preamble (1 ABSOLUTE block with numBlocks=2 + 5 RP2350 ARM-S blocks).
        QByteArray e10Preamble = makeFakeUf2(2, 0xE48BFF57u).left(512);
        const QString rp2350Path = dir.filePath("pvs-pico2.uf2");
        write(rp2350Path, e10Preamble + makeFakeUf2(5, 0xE48BFF59u));
        QVERIFY(Backend::validateUf2File(rp2350Path, &info, &err));
        QCOMPARE(info.numBlocks, 6u);
        QCOMPARE(info.familyId, 0xE48BFF59u);
        QCOMPARE(info.familyName, QString("RP2350"));

        const QString badPath = dir.filePath("bad.uf2");
        write(badPath, QByteArray(512, 'X'));
        QVERIFY(!Backend::validateUf2File(badPath, &info, &err));
        QVERIFY(!err.isEmpty());

        const QString shortPath = dir.filePath("short.uf2");
        write(shortPath, QByteArray(100, 'X'));
        QVERIFY(!Backend::validateUf2File(shortPath, &info, &err));

        QString mismatch;
        QVERIFY(Backend::boardMatchesUf2Family("RPI-RP2", 0xE48BFF56u, &mismatch));
        QVERIFY(!Backend::boardMatchesUf2Family("RP2350", 0xE48BFF56u, &mismatch));
        QVERIFY(mismatch.contains("RP2040"));
        QVERIFY(!Backend::boardMatchesUf2Family("RPI-RP2", 0xE48BFF59u, &mismatch));
        QVERIFY(mismatch.contains("RP2350"));
    }

    void flashesRunningPvsThroughBootselAndVerifiesBuild() {
        QTemporaryDir dir;
        QDir(dir.path()).mkpath("fw/generated");
        QDir(dir.path()).mkpath("mount");
        write(dir.filePath("fw/generated/pvs_build_generated.h"), "#define PVS_BUILD_NUMBER 30\n");
        const QByteArray uf2Bytes = makeFakeUf2(3, 0xE48BFF56u);
        const QString uf2Path = dir.filePath("fw/pvs.uf2");
        write(uf2Path, uf2Bytes);
        write(dir.filePath("mount/INFO_UF2.TXT"),
              "UF2 Bootloader v3.0\nModel: Raspberry Pi RP2\nBoard-ID: RPI-RP2\n");

        FakeFilePicker picker;
        picker.nextPath = uf2Path;
        Backend backend(false, &picker);
        backend.setConnectedForTest(true);
        backend.processSerialLine("1: OLD UNIT KEY (locks:0)");
        QCOMPARE(backend.keysTestedCount(), 1);

        QStringList serialSent;
        backend.setSerialWriter([&](const QByteArray &data) {
            serialSent.append(QString::fromUtf8(data).trimmed());
            return true;
        });

        enum class Sim { Running, BootselMounted, Rebooted };
        Sim sim = Sim::Running;
        backend.setBootselScanner([&]() {
            Backend::BootselDrive d;
            if (sim == Sim::BootselMounted) {
                d.mountPath = dir.filePath("mount");
                d.boardId = "RPI-RP2";
            }
            return d;
        });
        backend.setPostFlashConnector([&]() {
            if (sim != Sim::Rebooted)
                return false;
            backend.setConnectedForTest(true);
            return true;
        });

        backend.chooseFirmwareFile();
        QVERIFY(backend.firmwareFileValid());
        QVERIFY(backend.firmwareFileSummary().contains("Build 30"));
        QVERIFY(backend.canFlash());

        backend.flashFirmware();
        QVERIFY(backend.flashing());
        QVERIFY(serialSent.contains("bootsel"));

        // BOOTSEL drive mounts; backend writes UF2 in chunks.
        sim = Sim::BootselMounted;
        QTRY_VERIFY_WITH_TIMEOUT(QFile::exists(dir.filePath("mount/pvs.uf2")), 3000);
        QTRY_VERIFY_WITH_TIMEOUT(backend.flashStatus().contains("reboot", Qt::CaseInsensitive), 3000);

        QFile written(dir.filePath("mount/pvs.uf2"));
        QVERIFY(written.open(QIODevice::ReadOnly));
        QCOMPARE(written.readAll(), uf2Bytes);

        // Pico reboots out of BOOTSEL and comes back on serial with Build 30.
        sim = Sim::Rebooted;
        QTRY_VERIFY_WITH_TIMEOUT(backend.flashStatus().contains("Verifying"), 3000);
        QCOMPARE(backend.keysTestedCount(), 0); // Cleared for freshly flashed unit.
        backend.processSerialLine("Firmware build: 30 (2026-12-09 23:12:20 UTC)");
        QCOMPARE(backend.flashState(), QString("pass"));
        QVERIFY(!backend.flashing());
        QCOMPARE(backend.flashProgress(), 1.0);
        QVERIFY(backend.flashStatus().contains("Build 30"));
    }

    void flashesDirectBootselPicoAndRejectsBoardMismatch() {
        QTemporaryDir dir;
        QDir(dir.path()).mkpath("mount");
        const QByteArray rp2040Uf2 = makeFakeUf2(2, 0xE48BFF56u);
        const QString uf2Path = dir.filePath("pvs.uf2");
        write(uf2Path, rp2040Uf2);

        // First simulate an RP2350 board: RP2040 UF2 must be rejected cleanly before writing.
        write(dir.filePath("mount/INFO_UF2.TXT"), "Board-ID: RP2350\n");

        Backend backend(false);
        backend.setFirmwareFile(uf2Path);
        bool mounted = true;
        QString boardId = "RP2350";
        backend.setBootselScanner([&]() {
            Backend::BootselDrive d;
            if (mounted) {
                d.mountPath = dir.filePath("mount");
                d.boardId = boardId;
            }
            return d;
        });

        backend.scanBootselDrive();
        QVERIFY(backend.bootselDetected());
        QVERIFY(!backend.connected());
        QVERIFY(backend.canFlash());

        backend.flashFirmware();
        QCOMPARE(backend.flashState(), QString("fail"));
        QVERIFY(backend.flashStatus().contains("RP2350"));
        QVERIFY(!QFile::exists(dir.filePath("mount/pvs.uf2")));

        // Now switch to matching RPI-RP2 board and flash directly without serial.
        boardId = "RPI-RP2";
        write(dir.filePath("mount/INFO_UF2.TXT"), "Board-ID: RPI-RP2\n");
        backend.scanBootselDrive();
        backend.setPostFlashConnector([&]() {
            if (mounted)
                return false;
            backend.setConnectedForTest(true);
            return true;
        });

        backend.flashFirmware();
        QTRY_VERIFY_WITH_TIMEOUT(backend.flashStatus().contains("reboot", Qt::CaseInsensitive), 3000);
        mounted = false;
        QTRY_VERIFY_WITH_TIMEOUT(backend.flashStatus().contains("Verifying"), 3000);
        backend.processSerialLine("Firmware build: 30 (2026-12-09 23:12:20 UTC)");
        QCOMPARE(backend.flashState(), QString("pass"));
    }

    void fetchesCachesSwitchesBoardsAndRejectsCorruptGithubFirmware() {
        QTemporaryDir cacheDir;
        const QByteArray picoUf2 = makeFakeUf2(3, 0xE48BFF56u);
        const QByteArray pico2Uf2 = makeFakeUf2(4, 0xE48BFF59u);
        const QString picoSha = QString::fromLatin1(
            QCryptographicHash::hash(picoUf2, QCryptographicHash::Sha256).toHex());
        const QString pico2Sha = QString::fromLatin1(
            QCryptographicHash::hash(pico2Uf2, QCryptographicHash::Sha256).toHex());

        const QUrl manifestUrl("https://example.test/latest/firmware-manifest.json");
        const QUrl picoUrl("https://example.test/latest/pvs-pico.uf2");
        const QUrl pico2Url("https://example.test/latest/pvs-pico2.uf2");

        auto makeManifest = [&](int buildNum, const QString &commit, const QString &pSha, const QString &p2Sha) {
            QJsonObject picoObj{
                {"filename", "pvs-pico.uf2"},
                {"url", picoUrl.toString()},
                {"size", picoUf2.size()},
                {"sha256", pSha}
            };
            QJsonObject pico2Obj{
                {"filename", "pvs-pico2.uf2"},
                {"url", pico2Url.toString()},
                {"size", pico2Uf2.size()},
                {"sha256", p2Sha}
            };
            QJsonObject root{
                {"schema_version", 1},
                {"build_number", buildNum},
                {"short_commit", commit},
                {"assets", QJsonObject{{"pico", picoObj}, {"pico2", pico2Obj}}}
            };
            return QJsonDocument(root).toJson();
        };

        QByteArray manifestBytes = makeManifest(42, "abc1234", picoSha, pico2Sha);
        int uf2DownloadCount = 0;

        Backend backend(false);
        backend.setFirmwareCacheDir(cacheDir.path());
        backend.setFirmwareManifestUrl(manifestUrl);
        backend.setHttpGetter([&](const QUrl &url, std::function<void(const QByteArray &, const QString &)> cb) {
            if (url == manifestUrl) {
                cb(manifestBytes, {});
            } else if (url == picoUrl) {
                ++uf2DownloadCount;
                cb(picoUf2, {});
            } else if (url == pico2Url) {
                ++uf2DownloadCount;
                cb(pico2Uf2, {});
            } else {
                cb({}, "404");
            }
        });

        backend.fetchLatestFirmware();
        QVERIFY(!backend.firmwareFetching());
        QVERIFY(backend.firmwareFileValid());
        QCOMPARE(uf2DownloadCount, 2);
        QCOMPARE(backend.firmwareFileName(), QString("pvs-pico.uf2"));
        QVERIFY(backend.firmwareFileSummary().contains("GitHub Build 42 (abc1234)"));
        QVERIFY(backend.firmwareFileSummary().contains("RP2040"));

        // Second fetch with identical SHA-256 reuses cache with zero UF2 downloads.
        backend.fetchLatestFirmware();
        QCOMPARE(uf2DownloadCount, 2);
        QVERIFY(backend.flashStatus().contains("up to date", Qt::CaseInsensitive));

        // Connecting a Pico 2 automatically switches to the cached RP2350 image.
        backend.setConnectedForTest(true);
        backend.processSerialLine("Board:pico2 CPU:150MHz");
        QCOMPARE(backend.firmwareFileName(), QString("pvs-pico2.uf2"));
        QVERIFY(backend.firmwareFileSummary().contains("RP2350"));

        // Corrupt download (SHA-256 mismatch) fails cleanly and preserves existing valid cache.
        manifestBytes = makeManifest(43, "def5678", QString(64, '0'), pico2Sha);
        backend.fetchLatestFirmware();
        QCOMPARE(backend.flashState(), QString("fail"));
        QVERIFY(backend.flashStatus().contains("Checksum", Qt::CaseInsensitive));
        QFile cachedPico(cacheDir.filePath("pvs-pico.uf2"));
        QVERIFY(cachedPico.open(QIODevice::ReadOnly));
        QCOMPARE(cachedPico.readAll(), picoUf2);
    }

private:
    static void write(const QString &path, const QByteArray &contents) {
        QFile file(path);
        QVERIFY(file.open(QIODevice::WriteOnly));
        QCOMPARE(file.write(contents), contents.size());
    }
};

QTEST_MAIN(PvsTestSuite)
#include "pvstest_tests.moc"
