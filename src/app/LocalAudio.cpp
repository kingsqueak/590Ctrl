#include "LocalAudio.h"

#include "PcmFormat.h"
#include "RadioAudio.h"
#include "VoiceMessage.h"

#include <QAudioSink>
#include <QAudioSource>
#include <QMediaDevices>
#include <QSettings>

#include <algorithm>
#include <cmath>
#include <utility>

using namespace ts590;

namespace {

QList<QAudioDevice> without(QList<QAudioDevice> devices, const QAudioDevice &radio)
{
    devices.removeIf([&](const QAudioDevice &device) { return !radio.isNull() && device.id() == radio.id(); });
    return devices;
}

QAudioDevice choose(const QList<QAudioDevice> &devices, const QByteArray &wanted, const QByteArray &standard)
{
    for (const QByteArray &id : {wanted, standard}) {
        for (const QAudioDevice &device : devices) {
            if (!id.isEmpty() && device.id() == id)
                return device;
        }
    }
    return devices.value(0);
}

}   // namespace

LocalAudio::LocalAudio(QObject *parent)
    : QObject(parent)
{
}

LocalAudio::~LocalAudio()
{
    closeSource();
    stopPlaying();
}

QList<QAudioDevice> LocalAudio::microphones()
{
    return without(QMediaDevices::audioInputs(),
                   RadioAudio::findInput(QSettings().value(QStringLiteral("tci/audioInput")).toByteArray()));
}

QList<QAudioDevice> LocalAudio::speakers()
{
    return without(QMediaDevices::audioOutputs(),
                   RadioAudio::findOutput(QSettings().value(QStringLiteral("tci/audioOutput")).toByteArray()));
}

bool LocalAudio::startRecording(const QByteArray &microphone, QString *error)
{
    closeSource();
    stopPlaying();
    for (QList<float> &channel : m_channels)
        channel.clear();
    const QAudioDevice device = choose(microphones(), microphone, QMediaDevices::defaultAudioInput().id());
    if (device.isNull()) {
        *error = tr("This computer has no microphone other than the radio.");
        return false;
    }
    m_inFormat = workingFormat(device);
    m_source = new QAudioSource(device, m_inFormat, this);
    m_in = m_source->start();
    if (!m_in || m_source->error() != QtAudio::NoError) {
        *error = tr("Couldn't open the microphone (%1).").arg(device.description());
        closeSource();
        return false;
    }
    connect(m_in, &QIODevice::readyRead, this, &LocalAudio::readMicrophone);
    connect(m_source, &QAudioSource::stateChanged, this, [this](QtAudio::State) {
        if (m_source && m_source->error() == QtAudio::FatalError)
            emit recordingStopped();
    });
    return true;
}

void LocalAudio::readMicrophone()
{
    if (!m_in)
        return;
    const QByteArray bytes = m_in->readAll();
    const int channels = m_inFormat.channelCount();
    const int sampleBytes = m_inFormat.bytesPerSample();
    const qsizetype frames = bytes.size() / m_inFormat.bytesPerFrame();
    const char *p = bytes.constData();
    float peak = 0;
    for (qsizetype f = 0; f < frames; ++f, p += m_inFormat.bytesPerFrame()) {
        for (int c = 0; c < 2; ++c) {
            const float v = m_inFormat.normalizedSampleValue(p + std::min(c, channels - 1) * sampleBytes);
            m_channels[c].append(v);
            peak = std::max(peak, std::abs(v));
        }
    }
    emit level(peak);
    if (recordedSeconds() >= voice::kMaxSeconds - 0.5)
        emit recordingStopped();
}

double LocalAudio::recordedSeconds() const
{
    return double(m_channels[0].size()) / std::max(m_inFormat.sampleRate(), 1);
}

QList<float> LocalAudio::finishRecording()
{
    if (!m_source)
        return {};
    readMicrophone();
    closeSource();
    // Whichever channel the voice is on.
    const auto energy = [](const QList<float> &samples) {
        double sum = 0;
        for (float v : samples)
            sum += double(v) * v;
        return sum;
    };
    const QList<float> samples = std::move(m_channels[energy(m_channels[1]) > energy(m_channels[0]) ? 1 : 0]);
    for (QList<float> &channel : m_channels)
        channel.clear();
    return m_inFormat.sampleRate() == kAudioRate
               ? samples
               : RateConverter(m_inFormat.sampleRate(), kAudioRate).process(samples.constData(), samples.size());
}

void LocalAudio::closeSource()
{
    m_in = nullptr;
    if (QAudioSource *source = std::exchange(m_source, nullptr)) {
        source->disconnect(this);
        source->stop();
        source->deleteLater();
    }
}

bool LocalAudio::play(const QList<float> &samples, const QByteArray &speakers, QString *error)
{
    stopPlaying();
    const QAudioDevice device = choose(LocalAudio::speakers(), speakers, QMediaDevices::defaultAudioOutput().id());
    if (device.isNull()) {
        *error = tr("This computer has no speakers other than the radio.");
        return false;
    }
    const QAudioFormat format = workingFormat(device);
    const QList<float> audio = format.sampleRate() == kAudioRate
                                   ? samples
                                   : RateConverter(kAudioRate, format.sampleRate()).process(samples.constData(), samples.size());
    m_playback.setData(encodeMono(audio.size(), format, [p = audio.constData()]() mutable { return *p++; }));
    m_playback.open(QIODevice::ReadOnly);
    m_sink = new QAudioSink(device, format, this);
    // Idle: it has played everything.
    connect(m_sink, &QAudioSink::stateChanged, this, [this](QtAudio::State state) {
        if (!m_sink || (state != QtAudio::IdleState && m_sink->error() != QtAudio::FatalError))
            return;
        stopPlaying();
        emit playbackFinished();
    }, Qt::QueuedConnection);
    m_sink->start(&m_playback);
    if (m_sink->error() != QtAudio::NoError) {
        *error = tr("Couldn't open the speakers (%1).").arg(device.description());
        stopPlaying();
        return false;
    }
    return true;
}

void LocalAudio::stopPlaying()
{
    if (QAudioSink *sink = std::exchange(m_sink, nullptr)) {
        sink->disconnect(this);
        sink->stop();
        sink->deleteLater();
    }
    m_playback.close();
}
