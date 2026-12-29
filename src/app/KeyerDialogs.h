#pragma once

#include "LocalAudio.h"

#include <QDialog>
#include <QList>

class QComboBox;
class QLabel;
class QLineEdit;
class QProgressBar;
class QPushButton;

// Shared by every voice message.
int voiceTransmitLevel();     // percent of full scale into the radio's USB audio
QByteArray savedSpeakers();   // device id; empty for the system's default

// Sets up one voice button: its label and its recording, with the microphone
// and speakers to use and the transmit level. The recording changes only when
// the dialog is accepted.
class VoiceDialog : public QDialog
{
    Q_OBJECT

public:
    VoiceDialog(int number, const QString &label, const QList<float> &recording, QWidget *parent);

    QString label() const;
    QList<float> recording() const { return m_recording; }   // empty: cleared
    bool recordingChanged() const { return m_changed; }

    void done(int result) override;

private:
    void toggleRecording();
    void startRecording();
    void finishRecording();
    void togglePlaying();
    void refresh();

    LocalAudio m_audio;
    QList<float> m_recording;
    bool m_changed = false;
    QString m_note;   // a problem to show in place of the length

    QLineEdit *m_label = nullptr;
    QPushButton *m_record = nullptr;
    QPushButton *m_play = nullptr;
    QPushButton *m_clear = nullptr;
    QPushButton *m_ok = nullptr;
    QProgressBar *m_level = nullptr;
    QLabel *m_status = nullptr;
    QComboBox *m_microphone = nullptr;
    QComboBox *m_speakers = nullptr;
};

// Sets up one CW macro button: its label and the text to key.
class CwMacroDialog : public QDialog
{
    Q_OBJECT

public:
    CwMacroDialog(int number, const QString &label, const QString &text, int wpm, QWidget *parent);

    QString label() const;
    QString text() const;

private:
    void refresh();

    int m_wpm;
    QLineEdit *m_label = nullptr;
    QLineEdit *m_text = nullptr;
    QLabel *m_note = nullptr;
};
