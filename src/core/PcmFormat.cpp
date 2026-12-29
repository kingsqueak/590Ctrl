#include "PcmFormat.h"

#include <algorithm>
#include <cmath>
#include <cstring>

namespace ts590 {

namespace {

template <typename T>
char *put(char *p, T value)
{
    std::memcpy(p, &value, sizeof value);
    return p + sizeof value;
}

}   // namespace

QAudioFormat workingFormat(const QAudioDevice &device)
{
    QAudioFormat format;
    format.setSampleRate(kAudioRate);
    format.setChannelCount(2);
    for (const auto sampleFormat : {QAudioFormat::Int16, QAudioFormat::Float}) {
        format.setSampleFormat(sampleFormat);
        if (device.isFormatSupported(format))
            return format;
    }
    const QAudioFormat preferred = device.preferredFormat();
    return preferred.isValid() ? preferred : format;
}

char *writeSample(char *p, float value, QAudioFormat::SampleFormat sampleFormat)
{
    const float v = std::clamp(value, -1.f, 1.f);
    switch (sampleFormat) {
    case QAudioFormat::Int16: return put(p, qint16(std::lround(v * 32767.f)));
    case QAudioFormat::Int32: return put(p, qint32(std::llround(double(v) * 2147483647.0)));
    case QAudioFormat::UInt8: return put(p, quint8(std::lround(v * 127.f) + 128));
    default: return put(p, v);
    }
}

}   // namespace ts590
