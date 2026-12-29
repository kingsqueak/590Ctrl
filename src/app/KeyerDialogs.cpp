#include "KeyerDialogs.h"

#include "CatCodec.h"
#include "KeyerPanel.h"
#include "PcmFormat.h"
#include "VoiceMessage.h"

#include <QApplication>
#include <QComboBox>
#include <QDialogButtonBox>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QPermissions>
#include <QProgressBar>
#include <QPushButton>
#include <QSettings>
#include <QSlider>
#include <QVBoxLayout>

#include <algorithm>
#include <cmath>

using namespace ts590;

namespace {

const QString kMicrophoneKey = QStringLiteral("voice/microphone");
const QString kSpeakersKey = QStringLiteral("voice/speakers");
const QString kLevelKey = QStringLiteral("voice/level");
constexpr int kDefaultLevel = 50;
constexpr int kMaxMacro = 240;
constexpr int kMeterFloorDb = 50;

// Applied at once: they belong to every message, not to this button.
QComboBox *deviceCombo(const QList<QAudioDevice> &devices, const QString &key)
{
    auto *combo = new QComboBox;
    combo->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
    combo->addItem(QCoreApplication::translate("VoiceDialog", "System default"), QByteArray());
    for (const QAudioDevice &device : devices)
        combo->addItem(device.description(), device.id());
    combo->setCurrentIndex(std::max(combo->findData(QSettings().value(key).toByteArray()), 0));
    QObject::connect(combo, &QComboBox::activated, combo,
                     [combo, key] { QSettings().setValue(key, combo->currentData().toByteArray()); });
    return combo;
}

QLineEdit *labelEdit(const QString &label)
{
    auto *edit = new QLineEdit(label);
    edit->setMaxLength(KeyerPanel::kMaxLabel);
    return edit;
}

QLabel *noteLabel(const QString &text = {})
{
    auto *note = new QLabel(text);
    note->setWordWrap(true);
    note->setProperty("dim", true);
    return note;
}

QFormLayout *createForm()
{
    auto *form = new QFormLayout;
    form->setLabelAlignment(Qt::AlignLeft | Qt::AlignVCenter);
    form->setFormAlignment(Qt::AlignLeft | Qt::AlignTop);
    form->setFieldGrowthPolicy(QFormLayout::AllNonFixedFieldsGrow);
    form->setRowWrapPolicy(QFormLayout::DontWrapRows);
    return form;
}

}   // namespace

int voiceTransmitLevel()
{
    return std::clamp(QSettings().value(kLevelKey, kDefaultLevel).toInt(), 1, 100);
}

QByteArray savedSpeakers()
{
    return QSettings().value(kSpeakersKey).toByteArray();
}

// --------------------------------------------------------------------- voice

VoiceDialog::VoiceDialog(int number, const QString &label, const QList<float> &recording, QWidget *parent)
    : QDialog(parent)
    , m_recording(recording)
{
    setWindowTitle(tr("Voice Message %1").arg(number));
    m_label = labelEdit(label);
    m_label->setPlaceholderText(tr("Shown on the button, such as CQ"));

    m_record = new QPushButton;
    m_record->setObjectName(QStringLiteral("recordButton"));
    m_record->setCheckable(true);
    m_play = new QPushButton;
    m_clear = new QPushButton(tr("Clear"));
    for (QPushButton *button : {m_record, m_play, m_clear})
        button->setAutoDefault(false);
    m_level = new QProgressBar;
    m_level->setRange(0, kMeterFloorDb);
    m_level->setTextVisible(false);
    m_level->setFixedHeight(6);
    m_status = new QLabel;
    m_status->setWordWrap(true);
    auto *controls = new QHBoxLayout;
    controls->addWidget(m_record);
    controls->addWidget(m_play);
    controls->addWidget(m_clear);
    controls->addStretch();

    m_microphone = deviceCombo(LocalAudio::microphones(), kMicrophoneKey);
    m_speakers = deviceCombo(LocalAudio::speakers(), kSpeakersKey);

    auto *level = new QSlider(Qt::Horizontal);
    level->setRange(1, 100);
    level->setPageStep(5);
    level->setValue(voiceTransmitLevel());
    auto *levelValue = new QLabel;
    levelValue->setFixedWidth(fontMetrics().horizontalAdvance(QStringLiteral("100%")) + 4);
    levelValue->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
    const auto showLevel = [levelValue](int value) { levelValue->setText(QStringLiteral("%1%").arg(value)); };
    showLevel(level->value());
    connect(level, &QSlider::valueChanged, this, [showLevel](int value) {
        showLevel(value);
        QSettings().setValue(kLevelKey, value);
    });
    auto *levelRow = new QHBoxLayout;
    levelRow->addWidget(level, 1);
    levelRow->addWidget(levelValue);

    auto *form = createForm();
    form->addRow(tr("Label"), m_label);
    form->addRow(tr("Recording"), controls);
    form->addRow(QString(), m_level);
    form->addRow(QString(), m_status);
    form->addRow(tr("Microphone"), m_microphone);
    form->addRow(tr("Listen on"), m_speakers);
    form->addRow(tr("Transmit level"), levelRow);

    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel);
    m_ok = buttons->button(QDialogButtonBox::Ok);
    connect(buttons, &QDialogButtonBox::accepted, this, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);

    auto *layout = new QVBoxLayout(this);
    layout->addLayout(form);
    layout->addWidget(noteLabel(tr("Play and Listen never transmit. The microphone, speakers and transmit level "
                                   "are shared by all six messages. Set the level so the radio's ALC meter stays "
                                   "within its zone.")));
    layout->addWidget(buttons);
    resize(460, sizeHint().height());

    connect(m_record, &QPushButton::clicked, this, &VoiceDialog::toggleRecording);
    connect(m_play, &QPushButton::clicked, this, &VoiceDialog::togglePlaying);
    connect(m_clear, &QPushButton::clicked, this, [this] {
        m_audio.stopPlaying();
        m_recording.clear();
        m_changed = true;
        m_note.clear();
        refresh();
    });
    connect(&m_audio, &LocalAudio::level, this, [this](float peak) {
        const float db = 20.f * std::log10(std::max(peak, 1e-5f));
        m_level->setValue(std::clamp(int(db) + kMeterFloorDb, 0, kMeterFloorDb));
        refresh();
    });
    connect(&m_audio, &LocalAudio::recordingStopped, this, &VoiceDialog::finishRecording, Qt::QueuedConnection);
    connect(&m_audio, &LocalAudio::playbackFinished, this, &VoiceDialog::refresh);
    refresh();
}

QString VoiceDialog::label() const
{
    return m_label->text().trimmed();
}

void VoiceDialog::done(int result)
{
    if (m_audio.isRecording())
        finishRecording();
    m_audio.stopPlaying();
    QDialog::done(result);
}

void VoiceDialog::toggleRecording()
{
    if (m_audio.isRecording()) {
        finishRecording();
        return;
    }
    const QMicrophonePermission microphone;
    switch (qApp->checkPermission(microphone)) {
    case Qt::PermissionStatus::Undetermined:
        qApp->requestPermission(microphone, this, [this](const QPermission &permission) {
            if (permission.status() == Qt::PermissionStatus::Granted)
                startRecording();
            refresh();
        });
        break;
    case Qt::PermissionStatus::Denied:
        m_note = tr("Allow 590Ctrl in System Settings → Privacy & Security → Microphone to record.");
        break;
    case Qt::PermissionStatus::Granted:
        startRecording();
        break;
    }
    refresh();
}

void VoiceDialog::startRecording()
{
    m_note.clear();
    m_audio.startRecording(m_microphone->currentData().toByteArray(), &m_note);
    refresh();
}

void VoiceDialog::finishRecording()
{
    if (!m_audio.isRecording())
        return;
    QList<float> recorded = m_audio.finishRecording();
    if (voice::prepare(recorded)) {
        m_recording = recorded;
        m_changed = true;
    } else {
        m_note = tr("Nothing was heard. Check the microphone chosen below.");
    }
    refresh();
}

void VoiceDialog::togglePlaying()
{
    if (m_audio.isPlaying()) {
        m_audio.stopPlaying();
    } else {
        m_note.clear();
        m_audio.play(m_recording, m_speakers->currentData().toByteArray(), &m_note);
    }
    refresh();
}

void VoiceDialog::refresh()
{
    const bool recording = m_audio.isRecording();
    const bool playing = m_audio.isPlaying();
    m_record->setChecked(recording);
    m_record->setText(recording ? tr("■ Stop") : tr("● Record"));
    m_play->setText(playing ? tr("■ Stop") : tr("▶ Play"));
    m_play->setEnabled(!recording && !m_recording.isEmpty());
    m_clear->setEnabled(!recording && !m_recording.isEmpty());
    m_microphone->setEnabled(!recording);
    m_ok->setEnabled(!recording);
    if (!recording)
        m_level->setValue(0);
    const auto seconds = [](double s) { return QString::number(s, 'f', 1); };
    m_status->setText(recording ? tr("Recording, %1 of %2 s").arg(seconds(m_audio.recordedSeconds())).arg(voice::kMaxSeconds)
                      : !m_note.isEmpty()     ? m_note
                      : m_recording.isEmpty() ? tr("Nothing recorded")
                                              : tr("%1 s recorded").arg(seconds(double(m_recording.size()) / kAudioRate)));
}

// ------------------------------------------------------------------------ CW

CwMacroDialog::CwMacroDialog(int number, const QString &label, const QString &text, int wpm, QWidget *parent)
    : QDialog(parent)
    , m_wpm(wpm)
{
    setWindowTitle(tr("CW Macro %1").arg(number));
    m_label = labelEdit(label);
    m_label->setPlaceholderText(tr("Shown on the button, such as CQ"));
    m_text = new QLineEdit(text);
    m_text->setMaxLength(kMaxMacro);
    m_text->setClearButtonEnabled(true);
    m_text->setPlaceholderText(tr("What to send, such as CQ CQ DE …"));
    m_note = noteLabel();

    auto *form = createForm();
    form->addRow(tr("Label"), m_label);
    form->addRow(tr("Text"), m_text);
    form->addRow(QString(), m_note);

    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel);
    connect(buttons, &QDialogButtonBox::accepted, this, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
    auto *layout = new QVBoxLayout(this);
    layout->addLayout(form);
    layout->addWidget(noteLabel(tr("Prosigns: [ BT   ] KN   < AS   > SK   _ AR   \\ BK   # HH   % SN\n"
                                   "Leave the text empty to clear the button.")));
    layout->addWidget(buttons);
    resize(520, sizeHint().height());
    connect(m_text, &QLineEdit::textChanged, this, &CwMacroDialog::refresh);
    refresh();
}

QString CwMacroDialog::label() const
{
    return m_label->text().trimmed();
}

QString CwMacroDialog::text() const
{
    return QString::fromLatin1(cwText(m_text->text())).simplified();
}

void CwMacroDialog::refresh()
{
    const QString typed = m_text->text();
    QString skipped;
    for (QChar c : typed) {
        if (cwText(QStringView(&c, 1)).isEmpty() && !skipped.contains(c))
            skipped += c;
    }
    if (!skipped.isEmpty())
        m_note->setText(tr("The radio can't send %1, so it's left out.").arg(skipped));
    else if (text().isEmpty())
        m_note->setText(tr("Nothing to send"));
    else
        m_note->setText(tr("About %1 s at %2 WPM")
                            .arg(std::max(1, (cwDurationMs(text().toLatin1(), m_wpm) + 500) / 1000))
                            .arg(m_wpm));
}
