#include "backend.h"

#include <QBuffer>
#include <QClipboard>
#include <QCoreApplication>
#include <QDesktopServices>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QGuiApplication>
#include <QImage>
#include <QImageReader>
#include <QRegularExpression>
#include <QSaveFile>
#include <QStandardPaths>
#include <QUrl>
#include <QVideoFrame>
#include <QVideoSink>

namespace {
// The last thing ffmpeg said, which is its reason for stopping.
QString lastLine(const QByteArray &output) {
    const auto lines = QString::fromUtf8(output).split('\n', Qt::SkipEmptyParts);
    return lines.isEmpty() ? QString() : lines.last().trimmed();
}
}

Backend::Backend(const QString &pictureDirectory, const QString &videoDirectory, QObject *parent)
    : QObject(parent),
      m_pictureDirectory(!pictureDirectory.isEmpty() ? pictureDirectory
                             : QStandardPaths::writableLocation(QStandardPaths::PicturesLocation) + "/cam"),
      m_videoDirectory(!videoDirectory.isEmpty() ? videoDirectory
                           : QStandardPaths::writableLocation(QStandardPaths::MoviesLocation) + "/cam") {
    connect(&m_capture, &QProcess::readyReadStandardOutput, this, &Backend::readFrames);
    connect(&m_recorder, &QProcess::errorOccurred, this, [this](QProcess::ProcessError error) {
        if (error != QProcess::FailedToStart)
            return;
        m_recording = false;
        m_recordingTick.stop();
        emit recordingChanged();
        setError(tr("ffmpeg is missing. Install it to record."));
    });
    connect(&m_capture, &QProcess::errorOccurred, this, [this](QProcess::ProcessError error) {
        if (error == QProcess::FailedToStart)
            setError(tr("ffmpeg is missing. Install it to use the camera."));
    });
    connect(&m_capture, &QProcess::finished, this, [this] {
        // closeCamera() silences this signal for stops of our own, so getting
        // here means the camera failed or was unplugged.
        const QString reason = lastLine(m_capture.readAllStandardError());
        stopRecording();
        m_frame.clear();
        emit liveChanged();
        if (m_index < 0)
            return;
        // Only one program can read a camera at a time. Say so plainly, and
        // who has it when we can tell, instead of passing on ffmpeg's words.
        if (reason.contains("Device or resource busy")) {
            const QStringList users = deviceUsers(QString::fromUtf8(m_cameraDevices.value(m_index).id()));
            setError(users.isEmpty() ? tr("The camera is in use by another program. Close it and try again.")
                                     : tr("The camera is in use by %1. Close it and try again.").arg(users.join(", ")));
        } else {
            setError(reason.isEmpty() ? tr("The camera stopped.") : tr("The camera stopped: %1").arg(reason));
        }
    });

    connect(&m_recorder, &QProcess::finished, this, [this](int code, QProcess::ExitStatus status) {
        // It can stop on its own (no microphone, a full disk), so the
        // recording state follows the process, not just the button.
        m_recording = false;
        m_recordingTick.stop();
        emit recordingChanged();
        emit elapsedChanged();
        // Only a clean exit leaves a file worth calling saved.
        if (code == 0 && status == QProcess::NormalExit && QFileInfo(m_recordingFile).size() > 0) {
            m_lastFile = m_recordingFile;
            emit saved(m_lastFile);
        } else {
            const QString reason = lastLine(m_recorder.readAllStandardError());
            setError(reason.isEmpty() ? tr("The recording failed.") : tr("The recording failed: %1").arg(reason));
        }
    });
    m_recordingTick.setInterval(500);
    connect(&m_recordingTick, &QTimer::timeout, this, &Backend::elapsedChanged);

    // Cameras come and go with the cord, so the list follows them live.
    connect(&m_devices, &QMediaDevices::videoInputsChanged, this, &Backend::refreshCameras);
    refreshCameras();
}

Backend::~Backend() {
    // Closing the recorder's input finishes the file, so quitting
    // mid-recording keeps it.
    m_capture.disconnect(this);
    m_recorder.disconnect(this);
    // Let go of the camera first: finishing the file can take a while, and
    // nothing else can use the camera until we do.
    if (m_capture.state() != QProcess::NotRunning) {
        m_capture.kill();
        m_capture.waitForFinished(1000);
    }
    if (m_recorder.state() != QProcess::NotRunning) {
        m_recorder.closeWriteChannel();
        // A long recording takes a while to finish its file; killing it early
        // would leave it unplayable.
        if (!m_recorder.waitForFinished(60000))
            m_recorder.kill();
        m_recorder.waitForFinished(1000);
    }
}

int Backend::preferredCamera(const QStringList &names) {
    static const QRegularExpression builtIn("user facing|integrated|built-?in|internal",
                                            QRegularExpression::CaseInsensitiveOption);
    for (int i = 0; i < names.size(); ++i)
        if (!builtIn.match(names[i]).hasMatch())
            return i;
    return names.isEmpty() ? -1 : 0;
}

QString Backend::outputPath(const QString &directory, const QString &extension, const QDateTime &when) {
    return directory + "/cam-" + when.toString("yyyyMMdd-HHmmss") + "." + extension;
}

QList<QByteArray> Backend::takeFrames(QByteArray &buffer) {
    static const QByteArray start("\xFF\xD8", 2), end("\xFF\xD9", 2);
    QList<QByteArray> frames;
    for (;;) {
        const qsizetype from = buffer.indexOf(start);
        if (from < 0) {
            // Keep a last 0xFF: it may be the first half of the next marker.
            buffer = buffer.endsWith('\xFF') ? QByteArray("\xFF", 1) : QByteArray();
            break;
        }
        const qsizetype to = buffer.indexOf(end, from + 2);
        if (to < 0) {
            buffer.remove(0, from);
            break;
        }
        frames << buffer.mid(from, to + 2 - from);
        buffer.remove(0, to + 2);
    }
    return frames;
}

int Backend::decodeDivisor(int frameWidth, int shownWidth) {
    int divisor = 1;
    while (divisor < 8 && shownWidth > 0 && frameWidth / (divisor * 2) >= shownWidth)
        divisor *= 2;
    return divisor;
}

QStringList Backend::deviceUsers(const QString &device, const QString &procDirectory) {
    QStringList users;
    const QString target = QFileInfo(device).canonicalFilePath();
    const QString self = QString::number(QCoreApplication::applicationPid());
    const auto pids = QDir(procDirectory).entryList(QDir::Dirs | QDir::NoDotAndDotDot);
    for (const auto &pid : pids) {
        bool number = false;
        pid.toLongLong(&number);
        if (!number || pid == self || target.isEmpty())
            continue;
        // Other users' processes can't be read, and are simply skipped.
        const QDir descriptors(procDirectory + "/" + pid + "/fd");
        const auto entries = descriptors.entryList(QDir::Files | QDir::System | QDir::NoDotAndDotDot);
        for (const auto &entry : entries) {
            if (QFile::symLinkTarget(descriptors.filePath(entry)) != target)
                continue;
            auto read = [&](const QString &process, const QString &file) {
                QFile f(procDirectory + "/" + process + "/" + file);
                return f.open(QIODevice::ReadOnly) ? QString::fromUtf8(f.readAll()).trimmed() : QString();
            };
            QString user = read(pid, "comm");
            // ffmpeg is a helper nobody started by hand; the program that ran
            // it (another Snapcam, a script) is the name that means something.
            // The parent's id is the second field after the name in "stat".
            if (user == "ffmpeg") {
                const QString stat = read(pid, "stat");
                const QString parent = stat.mid(stat.lastIndexOf(')') + 1).split(' ', Qt::SkipEmptyParts).value(1);
                const QString runner = parent.toLongLong() > 1 ? read(parent, "comm") : QString();
                // Run by hand from a terminal, ffmpeg itself is the thing to close.
                static const QStringList shells{"bash", "zsh", "sh", "fish", "dash", "nu"};
                if (!runner.isEmpty() && !shells.contains(runner))
                    user = runner;
            }
            if (user.isEmpty())
                user = pid;
            if (!users.contains(user))
                users << user;
            break;
        }
    }
    return users;
}

void Backend::refreshCameras() {
    const QByteArray current = m_index >= 0 ? m_cameraDevices.value(m_index).id() : QByteArray();
    m_cameraDevices = QMediaDevices::videoInputs();
    m_names.clear();
    for (const auto &device : m_cameraDevices)
        m_names << device.description().section(':', 0, 0).trimmed();
    emit camerasChanged();

    // The camera we mean to be on is remembered by name, because a camera on
    // a loose cord drops off and comes back as a new device. Stay on it while
    // it is there, return to it when it comes back, and only otherwise fall
    // back to whatever is left.
    if (m_wanted.isEmpty() && preferredCamera(m_names) >= 0)
        m_wanted = m_names[preferredCamera(m_names)];
    int same = -1;
    for (int i = 0; i < m_cameraDevices.size(); ++i)
        if (!current.isEmpty() && m_cameraDevices[i].id() == current)
            same = i;
    const int wanted = m_names.indexOf(m_wanted);
    const bool running = m_capture.state() != QProcess::NotRunning;
    if (same >= 0 && running && (wanted < 0 || wanted == same)) {
        if (same != m_index) {
            m_index = same;
            emit cameraIndexChanged();
        }
        return;
    }
    m_index = wanted >= 0 ? wanted : preferredCamera(m_names);
    emit cameraIndexChanged();
    openCamera();
}

void Backend::setCameraIndex(int index) {
    if (index == m_index || index < 0 || index >= m_cameraDevices.size())
        return;
    m_index = index;
    m_wanted = m_names[index];
    emit cameraIndexChanged();
    openCamera();
}

void Backend::nextCamera() {
    if (m_cameraDevices.size() > 1)
        setCameraIndex((m_index + 1) % m_cameraDevices.size());
}

void Backend::closeCamera() {
    stopRecording();
    if (m_capture.state() != QProcess::NotRunning) {
        // Quiet: this stop is ours, not the camera failing.
        m_capture.blockSignals(true);
        m_capture.kill();
        m_capture.waitForFinished(2000);
        m_capture.blockSignals(false);
    }
    m_buffer.clear();
    // Blank the view, so a camera that fails to open doesn't leave the last
    // one's picture standing as if it were live.
    if (auto *sink = qobject_cast<QVideoSink *>(m_sink))
        sink->setVideoFrame(QVideoFrame());
    if (!m_frame.isEmpty()) {
        m_frame.clear();
        emit liveChanged();
    }
}

void Backend::openCamera() {
    closeCamera();
    if (m_index < 0) {
        setError(tr("No camera found. Plug one in."));
        return;
    }
    setError({});

    // Take the largest picture the camera offers, and among those the
    // fastest. A camera that makes JPEG itself is read as is; otherwise
    // ffmpeg makes the JPEG.
    const QCameraDevice device = m_cameraDevices[m_index];
    QCameraFormat best;
    bool jpeg = false;
    auto area = [](const QCameraFormat &f) { return qint64(f.resolution().width()) * f.resolution().height(); };
    for (const auto &format : device.videoFormats()) {
        const bool isJpeg = format.pixelFormat() == QVideoFrameFormat::Format_Jpeg;
        if (jpeg && !isJpeg)
            continue;
        if (best.isNull() || (isJpeg && !jpeg) || area(format) > area(best)
            || (area(format) == area(best) && format.maxFrameRate() > best.maxFrameRate())) {
            best = format;
            jpeg = isJpeg;
        }
    }

    QStringList arguments{"-hide_banner", "-loglevel", "error", "-fflags", "nobuffer", "-f", "v4l2"};
    if (jpeg)
        arguments << "-input_format" << "mjpeg";
    if (!best.isNull())
        arguments << "-video_size" << QString("%1x%2").arg(best.resolution().width()).arg(best.resolution().height())
                  << "-framerate" << QString::number(qRound(best.maxFrameRate()));
    arguments << "-i" << QString::fromUtf8(device.id());
    if (jpeg)
        arguments << "-c:v" << "copy";
    else
        arguments << "-c:v" << "mjpeg" << "-q:v" << "3";
    arguments << "-f" << "mjpeg" << "pipe:1";
    m_capture.start("ffmpeg", arguments);
}

void Backend::readFrames() {
    m_buffer += m_capture.readAllStandardOutput();
    const auto frames = takeFrames(m_buffer);
    if (frames.isEmpty())
        return;
    // If the encoder falls behind, drop frames rather than queue them without
    // end; they are stamped on arrival, so the video just skips.
    if (m_recording && m_recorder.state() == QProcess::Running)
        for (const auto &frame : frames)
            if (m_recorder.bytesToWrite() < 64 * 1024 * 1024)
                m_recorder.write(frame);

    // When frames arrive faster than we draw, only the newest is worth showing.
    const bool wasLive = live();
    m_frame = frames.last();
    if (!wasLive) {
        // Whatever was wrong while it started is over now.
        setError({});
        emit liveChanged();
    }
    show(m_frame);
}

void Backend::show(const QByteArray &jpeg) {
    auto *sink = qobject_cast<QVideoSink *>(m_sink);
    if (!sink)
        return;
    // The JPEG decoder can shrink by halves as it decodes, far cheaper than
    // decoding a full frame thirty times a second for a small window.
    QBuffer buffer;
    buffer.setData(jpeg);
    QImageReader reader(&buffer, "jpeg");
    const QSize size = reader.size();
    if (size.isValid())
        reader.setScaledSize(size / decodeDivisor(size.width(), m_previewWidth));
    const QImage image = reader.read();
    if (!image.isNull())
        sink->setVideoFrame(QVideoFrame(image));
}

void Backend::setVideoSink(QObject *sink) {
    if (sink == m_sink)
        return;
    m_sink = sink;
    emit videoSinkChanged();
}

void Backend::setPreviewWidth(int width) {
    if (width == m_previewWidth)
        return;
    m_previewWidth = width;
    emit previewWidthChanged();
}

QString Backend::prepare(const QString &directory, const QString &extension) {
    if (!live()) {
        if (m_error.isEmpty())
            setError(tr("The camera isn't running yet."));
        return {};
    }
    if (!QDir().mkpath(directory)) {
        setError(tr("Can't create %1.").arg(directory));
        return {};
    }
    setError({});
    // Two in the same second must not overwrite each other.
    const QDateTime now = QDateTime::currentDateTime();
    QString path = outputPath(directory, extension, now);
    for (int n = 2; QFileInfo::exists(path); ++n)
        path = outputPath(directory, QString("%1.%2").arg(n).arg(extension), now);
    return path;
}

void Backend::snapshot() {
    const QString path = prepare(m_pictureDirectory, "jpg");
    if (path.isEmpty())
        return;
    // The camera's own JPEG, untouched, written beside the target and renamed.
    QSaveFile file(path);
    if (!file.open(QIODevice::WriteOnly) || file.write(m_frame) != m_frame.size() || !file.commit()) {
        setError(tr("Can't save %1: %2").arg(path, file.errorString()));
        return;
    }
    m_lastFile = path;
    emit snapped();
    emit saved(path);
}

void Backend::copy() {
    if (!live()) {
        if (m_error.isEmpty())
            setError(tr("The camera isn't running yet."));
        return;
    }
    // PNG is the one picture type every app accepts on paste.
    const QImage image = QImage::fromData(m_frame, "jpeg");
    QByteArray png;
    QBuffer buffer(&png);
    if (image.isNull() || !buffer.open(QIODevice::WriteOnly) || !image.save(&buffer, "png")) {
        setError(tr("Can't copy the picture."));
        return;
    }

    // wl-copy keeps serving the picture after this window closes, which a
    // Wayland app's own clipboard can't; without it, ours has to do.
    const QString wlCopy = QStandardPaths::findExecutable("wl-copy");
    if (!wlCopy.isEmpty()) {
        auto *process = new QProcess(this);
        connect(process, &QProcess::finished, process, &QObject::deleteLater);
        connect(process, &QProcess::errorOccurred, process, &QObject::deleteLater);
        process->start(wlCopy, {"--type", "image/png"});
        process->write(png);
        process->closeWriteChannel();
    } else {
        QGuiApplication::clipboard()->setImage(image);
    }
    setError({});
    emit snapped();
    emit copied();
}

void Backend::toggleRecording() {
    if (m_recording) {
        stopRecording();
        return;
    }
    // The last recording may still be finishing its file.
    if (m_recorder.state() != QProcess::NotRunning)
        return;
    const QString path = prepare(m_videoDirectory, "mp4");
    if (path.isEmpty())
        return;
    m_recordingFile = path;
    // Frames and sound are both stamped as they arrive, which keeps them in
    // step without the camera telling us its frame rate. Sound is the default
    // microphone; closing our end of the pipe ends the video, and -shortest
    // ends the file with it.
    m_recorder.start("ffmpeg", {"-hide_banner", "-loglevel", "error", "-y",
                                "-use_wallclock_as_timestamps", "1", "-f", "mjpeg", "-i", "pipe:0",
                                "-f", "pulse", "-i", "default",
                                "-c:v", "libx264", "-preset", "veryfast", "-crf", "20", "-pix_fmt", "yuv420p",
                                "-c:a", "aac", "-shortest", "-movflags", "+faststart", path});
    m_recording = true;
    m_recordingClock.start();
    m_recordingTick.start();
    emit recordingChanged();
    emit elapsedChanged();
}

void Backend::stopRecording() {
    if (!m_recording)
        return;
    m_recording = false;
    m_recordingTick.stop();
    m_recorder.closeWriteChannel();
    emit recordingChanged();
    emit elapsedChanged();
}

void Backend::openFolder() {
    const QString directory = m_lastFile.isEmpty() ? m_pictureDirectory : QFileInfo(m_lastFile).absolutePath();
    QDir().mkpath(directory);
    QDesktopServices::openUrl(QUrl::fromLocalFile(directory));
}

void Backend::setError(const QString &error) {
    if (error == m_error)
        return;
    m_error = error;
    emit errorChanged();
}
