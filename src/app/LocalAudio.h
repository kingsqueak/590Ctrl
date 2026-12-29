#pragma once

#include "Resampler.h"

#include <QAudioDevice>
#include <QAudioFormat>
#include <QBuffer>
#include <QList>
#include <QObject>

class QAudioSink;
class QAudioSource;

// Records voice messages from the computer's microphone and plays them on its
// speakers. Neither side ever uses the radio's sound device: the lists leave
// it out, since playing into it could key a radio that has DATA VOX on.
class LocalAudio : public QObject
{
    Q_OBJECT

public:
    explicit LocalAudio(QObject *parent = nullptr);
    ~LocalAudio() override;

    static QList<QAudioDevice> microphones();
    static QList<QAudioDevice> speakers();

    // The device with the saved id, else the system's default, else any.
    bool startRecording(const QByteArray &microphone, QString *error);
    // Ends it and returns what was recorded: mono, 48 kHz.
    QList<float> finishRecording();
    bool isRecording() const { return m_source != nullptr; }
    double recordedSeconds() const;

    bool play(const QList<float> &samples, const QByteArray &speakers, QString *error);
    void stopPlaying();   // no playbackFinished
    bool isPlaying() const { return m_sink != nullptr; }

signals:
    void level(float peak);     // 0..1, while recording
    void recordingStopped();    // by itself: full, or the microphone went away
    void playbackFinished();

private:
    void readMicrophone();
    void closeSource();

    QAudioSource *m_source = nullptr;
    QIODevice *m_in = nullptr;
    QAudioFormat m_inFormat;
    // The first two channels. A microphone on an interface may be on either.
    QList<float> m_channels[2];

    QAudioSink *m_sink = nullptr;
    QBuffer m_playback;
};
