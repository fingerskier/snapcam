#pragma once

#include <QByteArray>
#include <QCameraDevice>
#include <QDateTime>
#include <QElapsedTimer>
#include <QMediaDevices>
#include <QObject>
#include <QProcess>
#include <QSize>
#include <QStringList>
#include <QTimer>

// The camera, and the two things done with it: a still and a recording.
//
// One ffmpeg process owns the camera and streams its JPEG frames to us. The
// preview decodes them, a snapshot saves one exactly as the camera made it,
// and a recording pipes them on to a second ffmpeg that encodes the file. So
// the camera is opened once, and starting or stopping a recording never
// interrupts the view.
class Backend : public QObject {
    Q_OBJECT
    Q_PROPERTY(QStringList cameras READ cameras NOTIFY camerasChanged)
    Q_PROPERTY(int cameraIndex READ cameraIndex WRITE setCameraIndex NOTIFY cameraIndexChanged)
    Q_PROPERTY(QObject *videoSink READ videoSink WRITE setVideoSink NOTIFY videoSinkChanged)
    Q_PROPERTY(int previewWidth READ previewWidth WRITE setPreviewWidth NOTIFY previewWidthChanged)
    Q_PROPERTY(bool live READ live NOTIFY liveChanged)
    Q_PROPERTY(bool recording READ recording NOTIFY recordingChanged)
    Q_PROPERTY(bool finishing READ finishing NOTIFY recordingChanged)
    Q_PROPERTY(int elapsed READ elapsed NOTIFY elapsedChanged)
    Q_PROPERTY(QString error READ error NOTIFY errorChanged)
    Q_PROPERTY(QString lastFile READ lastFile NOTIFY saved)

public:
    // Tests pass temp directories; the app saves under Pictures and Videos.
    explicit Backend(const QString &pictureDirectory = {}, const QString &videoDirectory = {},
                     QObject *parent = nullptr);
    ~Backend() override;

    QStringList cameras() const { return m_names; }
    int cameraIndex() const { return m_index; }
    void setCameraIndex(int index);
    QObject *videoSink() const { return m_sink; }
    void setVideoSink(QObject *sink);
    int previewWidth() const { return m_previewWidth; }
    void setPreviewWidth(int width);
    bool live() const { return !m_frame.isEmpty(); }
    bool recording() const { return m_recording; }
    // The last recording is still writing out its file; a new one must wait.
    bool finishing() const { return !m_recording && m_recorder.state() != QProcess::NotRunning; }
    int elapsed() const { return m_recording ? int(m_recordingClock.elapsed() / 1000) : 0; }
    QString error() const { return m_error; }
    QString lastFile() const { return m_lastFile; }

    Q_INVOKABLE void snapshot();
    // Puts the current picture on the clipboard, without making a file.
    Q_INVOKABLE void copy();
    Q_INVOKABLE void toggleRecording();
    Q_INVOKABLE void nextCamera();
    Q_INVOKABLE void openFolder();
    // Opens the camera again, after whatever held it has let go.
    Q_INVOKABLE void retry() { openCamera(); }

    // The camera to start on: the first that isn't built into the laptop, since
    // the point is the one on a cord. Falls back to the first, or -1 for none.
    static int preferredCamera(const QStringList &names);
    static QString outputPath(const QString &directory, const QString &extension, const QDateTime &when);
    // Removes every complete JPEG from the front of a stream buffer and returns
    // them, leaving a partial frame for the next read.
    static QList<QByteArray> takeFrames(QByteArray &buffer);
    // How far to shrink a frame while decoding it (1, 2, 4 or 8) and still
    // cover the width it is shown at.
    static int decodeDivisor(int frameWidth, int shownWidth);
    // Names of the other programs holding a device open, read from /proc, so
    // "the camera is busy" can say who has it.
    static QStringList deviceUsers(const QString &device, const QString &procDirectory = "/proc");

signals:
    void camerasChanged();
    void cameraIndexChanged();
    void videoSinkChanged();
    void previewWidthChanged();
    void liveChanged();
    void recordingChanged();
    void elapsedChanged();
    void errorChanged();
    void saved(const QString &path);
    void snapped();
    void copied();

private:
    void refreshCameras();
    void openCamera();
    void closeCamera();
    void readFrames();
    void show(const QByteArray &jpeg);
    void stopRecording();
    void setError(const QString &error);
    QString prepare(const QString &directory, const QString &extension);

    QString m_pictureDirectory, m_videoDirectory;
    QMediaDevices m_devices;
    QList<QCameraDevice> m_cameraDevices;
    QStringList m_names;
    int m_index = -1;
    QObject *m_sink = nullptr;
    int m_previewWidth = 960;

    QProcess m_capture, m_recorder;
    QByteArray m_buffer, m_frame;
    bool m_recording = false;
    QElapsedTimer m_recordingClock;
    QTimer m_recordingTick;
    QString m_error, m_lastFile, m_recordingFile, m_wanted;
};
