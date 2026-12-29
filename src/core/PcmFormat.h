#pragma once

#include <QAudioDevice>
#include <QAudioFormat>
#include <QByteArray>

namespace ts590 {

constexpr int kAudioRate = 48'000;

// 48 kHz stereo if the device takes it, as the 590's codec does, 16-bit
// before float. Otherwise the device's own format (on Windows the one set in
// Sound settings, the only one it opens with), which the caller converts to.
QAudioFormat workingFormat(const QAudioDevice &device);

// Mono samples (-1..1, clipped) in the device's sample type, on all channels.
// `next` is called once per frame.
template <typename Next>
QByteArray encodeMono(qsizetype frames, const QAudioFormat &format, Next next);

// One sample in `sampleFormat` at p; returns the position after it.
char *writeSample(char *p, float value, QAudioFormat::SampleFormat sampleFormat);

template <typename Next>
QByteArray encodeMono(qsizetype frames, const QAudioFormat &format, Next next)
{
    QByteArray bytes(frames * format.bytesPerFrame(), Qt::Uninitialized);
    char *p = bytes.data();
    for (qsizetype f = 0; f < frames; ++f) {
        const float v = next();
        for (int c = 0; c < format.channelCount(); ++c)
            p = writeSample(p, v, format.sampleFormat());
    }
    return bytes;
}

}   // namespace ts590
