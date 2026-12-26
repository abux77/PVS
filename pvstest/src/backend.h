#pragma once

#include <QByteArray>
#include <QElapsedTimer>
#include <QFile>
#include <QObject>
#include <QProcess>
#include <QSocketNotifier>
#include <QStringList>
#include <QTimer>
#include <QUrl>
#include <QVariantList>
#include <array>
#include <cstdint>
#include <functional>

class FilePicker;
class QNetworkAccessManager;

class Backend : public QObject {
    Q_OBJECT

    Q_PROPERTY(bool connected READ connected NOTIFY stateChanged)
    Q_PROPERTY(QString serialDevice READ serialDevice NOTIFY stateChanged)
    Q_PROPERTY(QString connectionError READ connectionError NOTIFY stateChanged)
    Q_PROPERTY(QString firmwareInfo READ firmwareInfo NOTIFY stateChanged)
    Q_PROPERTY(QString boardInfo READ boardInfo NOTIFY stateChanged)
    Q_PROPERTY(QString storageStatus READ storageStatus NOTIFY stateChanged)
    Q_PROPERTY(int pvsMode READ pvsMode NOTIFY stateChanged)
    Q_PROPERTY(QString pvsModeName READ pvsModeName NOTIFY stateChanged)

    Q_PROPERTY(QVariantList keysModel READ keysModel NOTIFY keysChanged)
    Q_PROPERTY(int keysTestedCount READ keysTestedCount NOTIFY keysChanged)
    Q_PROPERTY(bool keysPassed READ keysPassed NOTIFY keysChanged)
    Q_PROPERTY(QString lastKeyEvent READ lastKeyEvent NOTIFY keysChanged)

    Q_PROPERTY(bool pot1Active READ pot1Active NOTIFY potsChanged)
    Q_PROPERTY(QString pot1Param READ pot1Param NOTIFY potsChanged)
    Q_PROPERTY(QString pot1ValueText READ pot1ValueText NOTIFY potsChanged)
    Q_PROPERTY(double pot1Normalized READ pot1Normalized NOTIFY potsChanged)
    Q_PROPERTY(bool pot1HasSweep READ pot1HasSweep NOTIFY potsChanged)
    Q_PROPERTY(double pot1Min READ pot1Min NOTIFY potsChanged)
    Q_PROPERTY(double pot1Max READ pot1Max NOTIFY potsChanged)
    Q_PROPERTY(int pot1SweepPercent READ pot1SweepPercent NOTIFY potsChanged)
    Q_PROPERTY(bool pot1Passed READ pot1Passed NOTIFY potsChanged)

    Q_PROPERTY(bool pot2Active READ pot2Active NOTIFY potsChanged)
    Q_PROPERTY(QString pot2Param READ pot2Param NOTIFY potsChanged)
    Q_PROPERTY(QString pot2ValueText READ pot2ValueText NOTIFY potsChanged)
    Q_PROPERTY(double pot2Normalized READ pot2Normalized NOTIFY potsChanged)
    Q_PROPERTY(bool pot2HasSweep READ pot2HasSweep NOTIFY potsChanged)
    Q_PROPERTY(double pot2Min READ pot2Min NOTIFY potsChanged)
    Q_PROPERTY(double pot2Max READ pot2Max NOTIFY potsChanged)
    Q_PROPERTY(int pot2SweepPercent READ pot2SweepPercent NOTIFY potsChanged)
    Q_PROPERTY(bool pot2Passed READ pot2Passed NOTIFY potsChanged)

    Q_PROPERTY(int potsPassedCount READ potsPassedCount NOTIFY potsChanged)
    Q_PROPERTY(bool potsPassed READ potsPassed NOTIFY potsChanged)
    Q_PROPERTY(bool rawPotsSupported READ rawPotsSupported NOTIFY potsChanged)

    Q_PROPERTY(QString oledState READ oledState NOTIFY oledChanged)
    Q_PROPERTY(bool oledOnline READ oledOnline NOTIFY oledChanged)
    Q_PROPERTY(QString oledAddress READ oledAddress NOTIFY oledChanged)
    Q_PROPERTY(int oledErrors READ oledErrors NOTIFY oledChanged)
    Q_PROPERTY(QString oledDiagnostic READ oledDiagnostic NOTIFY oledChanged)
    Q_PROPERTY(int oledFrames READ oledFrames NOTIFY oledChanged)
    Q_PROPERTY(bool oledInverted READ oledInverted NOTIFY oledChanged)

    Q_PROPERTY(bool midiDetected READ midiDetected NOTIFY midiChanged)
    Q_PROPERTY(QString midiDevice READ midiDevice NOTIFY midiChanged)
    Q_PROPERTY(QString midiDeviceName READ midiDeviceName NOTIFY midiChanged)
    Q_PROPERTY(QString midiState READ midiState NOTIFY midiChanged)
    Q_PROPERTY(QString midiDetail READ midiDetail NOTIFY midiChanged)
    Q_PROPERTY(QString midiNoteDetail READ midiNoteDetail NOTIFY midiChanged)

    Q_PROPERTY(QString firmwareFilePath READ firmwareFilePath NOTIFY flashChanged)
    Q_PROPERTY(QString firmwareFileName READ firmwareFileName NOTIFY flashChanged)
    Q_PROPERTY(QString firmwareFileSummary READ firmwareFileSummary NOTIFY flashChanged)
    Q_PROPERTY(bool firmwareFileValid READ firmwareFileValid NOTIFY flashChanged)
    Q_PROPERTY(bool bootselDetected READ bootselDetected NOTIFY flashChanged)
    Q_PROPERTY(QString bootselPath READ bootselPath NOTIFY flashChanged)
    Q_PROPERTY(QString bootselBoard READ bootselBoard NOTIFY flashChanged)
    Q_PROPERTY(QString flashState READ flashState NOTIFY flashChanged)
    Q_PROPERTY(bool flashing READ flashing NOTIFY flashChanged)
    Q_PROPERTY(bool canFlash READ canFlash NOTIFY flashChanged)
    Q_PROPERTY(QString flashStatus READ flashStatus NOTIFY flashChanged)
    Q_PROPERTY(double flashProgress READ flashProgress NOTIFY flashChanged)
    Q_PROPERTY(bool firmwareFetching READ firmwareFetching NOTIFY flashChanged)
    Q_PROPERTY(QString firmwareFetchStatus READ firmwareFetchStatus NOTIFY flashChanged)

    Q_PROPERTY(int checksPassedCount READ checksPassedCount NOTIFY summaryChanged)
    Q_PROPERTY(bool allPassed READ allPassed NOTIFY summaryChanged)
    Q_PROPERTY(QStringList logLines READ logLines NOTIFY logChanged)

public:
    struct Uf2Info {
        bool valid = false;
        uint32_t numBlocks = 0;
        uint32_t familyId = 0;
        qint64 fileSize = 0;
        int buildNumber = 0;
        QString familyName;
    };

    struct BootselDrive {
        QString mountPath;
        QString blockDevice;
        QString boardId;
    };

    explicit Backend(bool autoConnect = true, FilePicker *filePicker = nullptr, QObject *parent = nullptr);
    ~Backend() override;

    bool connected() const { return m_connected; }
    QString serialDevice() const { return m_serialDevice; }
    QString connectionError() const { return m_connectionError; }
    QString firmwareInfo() const { return m_firmwareInfo; }
    QString boardInfo() const { return m_boardInfo; }
    QString storageStatus() const { return m_storageStatus; }
    int pvsMode() const { return m_pvsMode; }
    QString pvsModeName() const;

    QVariantList keysModel() const;
    int keysTestedCount() const;
    bool keysPassed() const { return keysTestedCount() == 16; }
    QString lastKeyEvent() const { return m_lastKeyEvent; }

    bool pot1Active() const { return m_pots[0].active; }
    QString pot1Param() const { return m_pots[0].paramName; }
    QString pot1ValueText() const { return m_pots[0].valueText; }
    double pot1Normalized() const { return m_pots[0].normalized; }
    bool pot1HasSweep() const { return m_pots[0].hasSweep; }
    double pot1Min() const { return m_pots[0].minNorm; }
    double pot1Max() const { return m_pots[0].maxNorm; }
    int pot1SweepPercent() const;
    bool pot1Passed() const { return m_pots[0].passed; }

    bool pot2Active() const { return m_pots[1].active; }
    QString pot2Param() const { return m_pots[1].paramName; }
    QString pot2ValueText() const { return m_pots[1].valueText; }
    double pot2Normalized() const { return m_pots[1].normalized; }
    bool pot2HasSweep() const { return m_pots[1].hasSweep; }
    double pot2Min() const { return m_pots[1].minNorm; }
    double pot2Max() const { return m_pots[1].maxNorm; }
    int pot2SweepPercent() const;
    bool pot2Passed() const { return m_pots[1].passed; }

    int potsPassedCount() const { return (m_pots[0].passed ? 1 : 0) + (m_pots[1].passed ? 1 : 0); }
    bool potsPassed() const { return m_pots[0].passed && m_pots[1].passed; }
    bool rawPotsSupported() const { return m_rawPotsSupport == RawPotsSupport::Supported; }

    QString oledState() const { return m_oledState; }
    bool oledOnline() const { return m_oledOnline; }
    QString oledAddress() const { return m_oledAddress; }
    int oledErrors() const { return m_oledErrors; }
    QString oledDiagnostic() const { return m_oledDiagnostic; }
    int oledFrames() const { return m_oledFrames; }
    bool oledInverted() const { return m_oledInverted; }
    QByteArray oledPixels() const { return m_oledPixels; }

    bool midiDetected() const { return m_midiDetected; }
    QString midiDevice() const { return m_midiDevice; }
    QString midiDeviceName() const { return m_midiDeviceName; }
    QString midiState() const { return m_midiState; }
    QString midiDetail() const { return m_midiDetail; }
    QString midiNoteDetail() const { return m_midiNoteDetail; }

    QString firmwareFilePath() const { return m_firmwareFilePath; }
    QString firmwareFileName() const { return m_firmwareFileName; }
    QString firmwareFileSummary() const { return m_firmwareFileSummary; }
    bool firmwareFileValid() const { return m_firmwareFileValid; }
    bool bootselDetected() const { return m_bootselDetected; }
    QString bootselPath() const { return m_bootselPath; }
    QString bootselBoard() const { return m_bootselBoard; }
    QString flashState() const { return m_flashState; }
    bool flashing() const { return m_flashPhase != FlashPhase::Idle; }
    bool canFlash() const;
    QString flashStatus() const { return m_flashStatus; }
    double flashProgress() const { return m_flashProgress; }
    bool firmwareFetching() const { return m_firmwareFetching; }
    QString firmwareFetchStatus() const { return m_firmwareFetchStatus; }

    int checksPassedCount() const;
    bool allPassed() const { return checksPassedCount() == 4; }
    QStringList logLines() const { return m_logLines; }

    Q_INVOKABLE void runAutoChecks();
    Q_INVOKABLE void runMidiCcTest();
    Q_INVOKABLE void sendMidiNote();
    Q_INVOKABLE void resetTests();
    Q_INVOKABLE void reconnect();
    Q_INVOKABLE void chooseFirmwareFile();
    Q_INVOKABLE void setFirmwareFile(const QString &path);
    Q_INVOKABLE void fetchLatestFirmware();
    Q_INVOKABLE void flashFirmware();
    void retranslate();

    // Testable helpers exposed for unit tests and offscreen previews.
    void processSerialLine(const QString &rawLine);
    void setConnectedForTest(bool on, const QString &device = "/dev/ttyACM0");
    void setMidiPortForTest(const QString &device, const QString &name);
    void setSerialWriter(std::function<bool(const QByteArray &)> writer);
    void setMidiWriter(std::function<bool(const QString &, const QByteArray &, QString *)> writer);
    void setBootselScanner(std::function<BootselDrive()> scanner);
    void setMountHelper(std::function<bool(const QString &, QString *)> helper);
    void setPostFlashConnector(std::function<bool()> connector);
    void setFirmwareCacheDir(const QString &dir);
    void setFirmwareManifestUrl(const QUrl &url);
    void setHttpGetter(std::function<void(const QUrl &, std::function<void(const QByteArray &, const QString &)>)> getter);
    void scanBootselDrive();

    static double normalizeRate(uint32_t rate);
    static uint32_t expectedMidiCcValue(int ccIndex, int ccValue);
    static bool validateUf2File(const QString &path, Uf2Info *infoOut, QString *errorOut);
    static QString parseBoardIdFromInfoUf2(const QString &mountDir);
    static bool boardMatchesUf2Family(const QString &boardId, uint32_t familyId, QString *mismatchOut);

signals:
    void stateChanged();
    void keysChanged();
    void potsChanged();
    void oledChanged();
    void oledFrameChanged();
    void midiChanged();
    void flashChanged();
    void summaryChanged();
    void logChanged();

private:
    struct KeyState {
        bool tested = false;
        int pressCount = 0;
        bool flash = false;
    };

    struct PotState {
        bool active = false;
        QString paramName;
        QString valueText;
        double normalized = 0.0;
        bool hasSweep = false;
        double minNorm = 1.0;
        double maxNorm = 0.0;
        bool passed = false;
    };

    enum class MidiTestPhase {
        Idle,
        WaitBaseline,
        WaitVerify
    };

    enum class RawPotsSupport {
        Unknown,
        Probing,
        Supported,
        Unsupported
    };

    enum class FlashPhase {
        Idle,
        WaitBootselDrive,
        Writing,
        WaitReboot,
        WaitVerify
    };

    struct RemoteAsset {
        QString board;
        QString filename;
        QUrl url;
        qint64 size = 0;
        QString sha256;
    };

    struct RemoteManifest {
        bool valid = false;
        int buildNumber = 0;
        QString shortCommit;
        QString builtAt;
        QByteArray rawJson;
        QList<RemoteAsset> assets;
    };

    void tryConnect();
    void closeSerial(const QString &reason = {});
    void onSerialReadable();
    bool sendSerialCommand(const QString &command);
    void scanMidiPorts();
    bool writeAlsaMidi(const QString &device, const QByteArray &bytes, QString *errorOut);

    void pollTick();
    void oledTick();
    void flashTick();
    void beginFlashWrite(const QString &mountDir, const QString &boardId);
    void writeFlashChunk();
    void finishFlash(bool pass, const QString &status);
    void clearHardwareResults();
    void discoverDefaultFirmwareFile();
    void requestBootselMount(const QString &blockDevice);
    void applyFirmwareFile(const QString &path, bool fromGithubCache, int manifestBuildNumber = 0, const QString &manifestShortCommit = {});
    void updateFirmwareSummary();
    QString firmwareCacheDir() const;
    QString preferredBoardKey() const;
    bool loadCachedManifest();
    bool selectCachedGithubFirmwareForCurrentBoard();
    void fetchLatestFirmwareInternal(bool silentOnError);
    void downloadNextPendingAsset();
    void finishFirmwareFetch(bool ok, const QString &message);
    void httpGet(const QUrl &url, std::function<void(const QByteArray &, const QString &)> callback);
    static RemoteManifest parseManifestJson(const QByteArray &data, QString *errorOut);
    static QString fileSha256Hex(const QString &path);

    void appendLog(const QString &line);
    void markKeyPressed(int logicalIndex, const QString &description);
    void handleParamsLine(const QString &line);
    void handlePotsLine(const QString &line);
    void handleOledLine(const QString &line);
    void handleStatusLine(const QString &line);
    void handleEventLine(const QString &line);
    void updatePotFromParams(int potIndex, int mode, const std::array<uint32_t, 6> &values, uint32_t hwMask);
    void startMidiCcSend();
    void finishMidiCcTest(bool pass, const QString &detail);
    void emitSummary();

    static QString findPvsSerialPort();
    static BootselDrive findSystemBootselDrive();
    static int logicalIndexFromLabel(QChar label);
    static int logicalIndexFromPitchName(const QString &name);

    bool m_autoConnect = true;
    FilePicker *m_filePicker = nullptr;
    int m_serialFd = -1;
    QSocketNotifier *m_serialNotifier = nullptr;
    QByteArray m_readBuffer;
    bool m_connected = false;
    QString m_serialDevice;
    QString m_connectionError;
    QString m_firmwareInfo;
    QString m_boardInfo;
    QString m_storageStatus;
    int m_pvsMode = 0;

    std::array<KeyState, 16> m_keys{};
    QString m_lastKeyEvent;
    QTimer m_flashClearTimer;
    std::array<qint64, 16> m_keyFlashUntil{};
    QElapsedTimer m_clock;

    std::array<PotState, 2> m_pots{};
    std::array<uint32_t, 6> m_lastParams{72, 96, 128, 128, 22050, 8};
    bool m_haveParams = false;
    RawPotsSupport m_rawPotsSupport = RawPotsSupport::Unknown;

    QString m_oledState = "checking";
    bool m_oledOnline = false;
    QString m_oledAddress;
    int m_oledErrors = 0;
    QString m_oledDiagnostic;
    int m_oledFrames = 0;
    bool m_oledInverted = false;
    QByteArray m_oledPixels;
    QByteArray m_oledScratch;
    int m_oledNextChunk = 0;
    int m_oledSequence = -1;
    int m_oledLastCompleteSeq = -1;
    bool m_oledChunkInFlight = false;
    qint64 m_oledChunkSentAt = 0;
    bool m_oledStatusSeen = false;

    bool m_midiDetected = false;
    QString m_midiDevice;
    QString m_midiDeviceName;
    QString m_midiState = "idle";
    QString m_midiDetail;
    QString m_midiNoteDetail;
    MidiTestPhase m_midiPhase = MidiTestPhase::Idle;
    int m_midiTestCcIndex = 2; // 2 = mouth (CC 22), 0 = speed (CC 20)
    uint32_t m_midiOrigValue = 128;
    uint32_t m_midiExpectedValue = 84;
    int m_midiVerifyRetries = 0;
    QElapsedTimer m_midiTimer;
    qint64 m_suppressMidiNoteKey0Until = 0;

    QString m_firmwareFilePath;
    QString m_firmwareFileName;
    QString m_firmwareFileSummary;
    bool m_firmwareFileValid = false;
    Uf2Info m_uf2Info{};
    bool m_bootselDetected = false;
    QString m_bootselPath;
    QString m_bootselBoard;
    QString m_bootselBlockDevice;
    QString m_flashState = "idle";
    FlashPhase m_flashPhase = FlashPhase::Idle;
    QString m_flashStatus;
    double m_flashProgress = 0.0;
    QElapsedTimer m_flashTimerClock;
    QElapsedTimer m_flashPhaseClock;
    QTimer m_flashPollTimer;
    QTimer m_flashWriteTimer;
    QFile m_flashSrc;
    int m_flashDstFd = -1;
    qint64 m_flashBytesWritten = 0;
    qint64 m_flashBytesTotal = 0;
    bool m_mountAttempted = false;
    bool m_flashVerifyRetried = false;
    QProcess *m_mountProcess = nullptr;

    QNetworkAccessManager *m_net = nullptr;
    QString m_firmwareCacheDir;
    QUrl m_firmwareManifestUrl;
    std::function<void(const QUrl &, std::function<void(const QByteArray &, const QString &)>)> m_httpGetter;
    bool m_firmwareFetching = false;
    QString m_firmwareFetchStatus;
    bool m_manualFirmwareSelection = false;
    bool m_usingCachedGithubFirmware = false;
    QString m_firmwareShortCommit;
    RemoteManifest m_cachedManifest;
    RemoteManifest m_pendingManifest;
    QList<RemoteAsset> m_pendingDownloads;
    bool m_fetchSilentOnError = false;
    int m_fetchDownloadedCount = 0;

    QTimer m_reconnectTimer;
    QTimer m_pollTimer;
    QTimer m_oledTimer;
    QTimer m_midiVerifyTimer;

    QStringList m_logLines;
    std::function<bool(const QByteArray &)> m_serialWriter;
    std::function<bool(const QString &, const QByteArray &, QString *)> m_midiWriter;
    std::function<BootselDrive()> m_bootselScanner;
    std::function<bool(const QString &, QString *)> m_mountHelper;
    std::function<bool()> m_postFlashConnector;
};
