#include <QDir>
#include <QFile>
#include <QTemporaryDir>
#include <QtTest>

#include "backend.h"
#include "theme.h"
#include "translator.h"

class SnapcamTests : public QObject {
    Q_OBJECT

private slots:
    void prefersTheCameraOnACord()
    {
        QCOMPARE(Backend::preferredCamera({"HD User Facing: HD User Facing", "NexiGo N60 FHD Webcam"}), 1);
        QCOMPARE(Backend::preferredCamera({"NexiGo N60 FHD Webcam", "Integrated Camera"}), 0);
    }

    void fallsBackToTheBuiltInCamera()
    {
        QCOMPARE(Backend::preferredCamera({"Integrated Camera"}), 0);
        QCOMPARE(Backend::preferredCamera({}), -1);
    }

    void namesFilesByTime()
    {
        const QDateTime when(QDate(2026, 12, 14), QTime(9, 5, 7));
        QCOMPARE(Backend::outputPath("/tmp/cam", "jpg", when), QString("/tmp/cam/cam-20261214-090507.jpg"));
    }

    void splitsTheStreamIntoFrames()
    {
        const QByteArray a("\xFF\xD8" "one" "\xFF\xD9", 7), b("\xFF\xD8" "two" "\xFF\xD9", 7);
        QByteArray buffer = "junk" + a + b.left(4);
        QCOMPARE(Backend::takeFrames(buffer), QList<QByteArray>{a});
        QCOMPARE(buffer, b.left(4));
        buffer += b.mid(4);
        QCOMPARE(Backend::takeFrames(buffer), QList<QByteArray>{b});
        QVERIFY(buffer.isEmpty());
    }

    void keepsAMarkerSplitAcrossReads()
    {
        QByteArray buffer("x\xFF", 2);
        QVERIFY(Backend::takeFrames(buffer).isEmpty());
        buffer += QByteArray("\xD8" "a" "\xFF\xD9", 4);
        QCOMPARE(Backend::takeFrames(buffer).size(), 1);
    }

    void shrinksTheDecodeToTheWindow()
    {
        QCOMPARE(Backend::decodeDivisor(1920, 960), 2);
        QCOMPARE(Backend::decodeDivisor(1920, 1000), 1);
        QCOMPARE(Backend::decodeDivisor(1920, 400), 4);
        QCOMPARE(Backend::decodeDivisor(1920, 0), 1);
    }

    void namesWhoHoldsTheCamera()
    {
        QTemporaryDir dir;
        const QString device = dir.filePath("video9");
        write(device, "");
        QDir(dir.path()).mkpath("proc/41/fd");
        QDir(dir.path()).mkpath("proc/42/fd");
        QDir(dir.path()).mkpath("proc/self/fd");
        write(dir.filePath("proc/41/comm"), "zoom\n");
        write(dir.filePath("proc/42/comm"), "idle\n");
        QVERIFY(QFile::link(device, dir.filePath("proc/41/fd/7")));
        QVERIFY(QFile::link(dir.filePath("proc/42/comm"), dir.filePath("proc/42/fd/3")));

        // An ffmpeg holding it is reported as the program that ran it.
        QDir(dir.path()).mkpath("proc/43/fd");
        QDir(dir.path()).mkpath("proc/40");
        write(dir.filePath("proc/43/comm"), "ffmpeg\n");
        write(dir.filePath("proc/43/stat"), "43 (ffmpeg) S 40 43 43 0\n");
        write(dir.filePath("proc/40/comm"), "cam-snap\n");
        QVERIFY(QFile::link(device, dir.filePath("proc/43/fd/5")));

        QCOMPARE(Backend::deviceUsers(device, dir.filePath("proc")), (QStringList{"zoom", "cam-snap"}));
    }

    void themeFallsBack()
    {
        QTemporaryDir dir;
        Theme theme(dir.path());
        QCOMPARE(theme.accent(), QString("#FFD60A"));
        QCOMPARE(theme.accentForeground(), QString("black"));
    }

    void themeReadsAccent()
    {
        QTemporaryDir dir;
        QDir(dir.path()).mkpath("theme");
        write(dir.path() + "/theme/colors.toml", "accent = \"#112233\"\n");

        Theme theme(dir.path());
        QCOMPARE(theme.accent(), QString("#112233"));
        QCOMPARE(theme.accentForeground(), QString("white"));
    }

    void translatorFallsBackToEnglish()
    {
        QTemporaryDir dir;
        Translator translator(dir.path() + "/language", dir.path());
        QCOMPARE(translator.language(), QString("en"));
        QVERIFY(translator.translate("Main", "Snapshot").isNull());
    }

    void translatorFollowsTheLanguageFile()
    {
        QTemporaryDir dir;
        write(dir.path() + "/language", "da\n");
        write(dir.path() + "/da.json", R"({"Record": "Optag"})");

        Translator translator(dir.path() + "/language", dir.path());
        QCOMPARE(translator.language(), QString("da"));
        QCOMPARE(translator.translate("Main", "Record"), QString("Optag"));
        QVERIFY(translator.translate("Main", "Quit").isNull());
    }

private:
    static void write(const QString &path, const QByteArray &contents)
    {
        QFile file(path);
        QVERIFY(file.open(QIODevice::WriteOnly));
        file.write(contents);
    }
};

QTEST_MAIN(SnapcamTests)
#include "snapcam_tests.moc"
