// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <QQmlEngine>
#include <QTimer>
#include <QUrl>
#include <QVariantList>
#include <memory>
#include <mutex>
#include "pw_model_nodes.hpp"

class EffectsBase;
class TestSignals;

namespace pw {

// The QML name and model are shared with the Linux backend. On Windows this
// object owns endpoint selection, the audio callbacks and their lifetimes.
class Manager : public QObject {
  Q_OBJECT
  QML_NAMED_ELEMENT(PwManager)
  QML_SINGLETON
  Q_PROPERTY(QVariantList playbackDevices READ playbackDevices NOTIFY devicesChanged)
  Q_PROPERTY(QVariantList recordingDevices READ recordingDevices NOTIFY devicesChanged)
  Q_PROPERTY(QVariantList sources READ sources NOTIFY devicesChanged)
  Q_PROPERTY(QString micReturn READ micReturn WRITE setMicReturn NOTIFY routingChanged)
  Q_PROPERTY(QString appMessage READ appMessage NOTIFY appMessageChanged)
  Q_PROPERTY(QString feed READ feed WRITE setFeed NOTIFY routingChanged)
  Q_PROPERTY(QString sendTo READ sendTo WRITE setSendTo NOTIFY routingChanged)
  Q_PROPERTY(bool playback READ playback WRITE setPlayback NOTIFY routingChanged)
  Q_PROPERTY(bool microphone READ microphone WRITE setMicrophone NOTIFY routingChanged)
  Q_PROPERTY(bool resumeRoutes READ resumeRoutes WRITE setResumeRoutes NOTIFY routingChanged)
  Q_PROPERTY(bool running READ running NOTIFY statusChanged)
  Q_PROPERTY(bool allowSidechains READ allowSidechains WRITE setAllowSidechains NOTIFY routingChanged)
  Q_PROPERTY(QString sidechainWarning READ sidechainWarning NOTIFY statusChanged)
  Q_PROPERTY(QString suggestedCable READ suggestedCable NOTIFY statusChanged)
  Q_PROPERTY(QVariantMap playbackCable READ playbackCable NOTIFY statusChanged)
  Q_PROPERTY(QVariantMap recordingCable READ recordingCable NOTIFY statusChanged)
  Q_PROPERTY(bool temporaryPlayback READ temporaryPlayback NOTIFY statusChanged)
  Q_PROPERTY(bool temporaryRecording READ temporaryRecording NOTIFY statusChanged)
  Q_PROPERTY(QString defaultWarning READ defaultWarning NOTIFY statusChanged)
  Q_PROPERTY(QUrl cablePackage READ cablePackage CONSTANT)
  Q_PROPERTY(QString status READ status NOTIFY statusChanged)
  Q_PROPERTY(QString error READ error NOTIFY statusChanged)
  Q_PROPERTY(QString fileName READ fileName NOTIFY statusChanged)
  Q_PROPERTY(QString defaultOutputDeviceName MEMBER defaultOutputDeviceName NOTIFY devicesChanged)
  Q_PROPERTY(QString defaultInputDeviceName MEMBER defaultInputDeviceName NOTIFY devicesChanged)

 public:
  static Manager& self() {
    static Manager manager(nullptr);
    return manager;
  }

  static Manager* create(QQmlEngine* engine, QJSEngine*) {
    Q_ASSERT(engine->thread() == self().thread());
    QJSEngine::setObjectOwnership(&self(), QJSEngine::CppOwnership);
    return &self();
  }

  ~Manager() override;
  void start(EffectsBase* input, EffectsBase* output, TestSignals* generator);
  void stop();
  void rebuild();
  void lock();
  void unlock();
  [[nodiscard]] bool canPlayTest() const;
  [[nodiscard]] QVariantList playbackDevices() const;
  [[nodiscard]] QVariantList recordingDevices() const;
  [[nodiscard]] QVariantList sources() const;
  [[nodiscard]] QString micReturn() const;
  [[nodiscard]] QString appMessage() const;
  [[nodiscard]] QString feed() const;
  [[nodiscard]] QString sendTo() const;
  [[nodiscard]] bool playback() const;
  [[nodiscard]] bool microphone() const;
  [[nodiscard]] bool resumeRoutes() const;
  [[nodiscard]] bool running() const;
  [[nodiscard]] bool allowSidechains() const;
  [[nodiscard]] QString suggestedCable() const;
  [[nodiscard]] QVariantMap playbackCable() const;
  [[nodiscard]] QVariantMap recordingCable() const;
  [[nodiscard]] bool temporaryPlayback() const;
  [[nodiscard]] bool temporaryRecording() const;
  [[nodiscard]] QString defaultWarning() const;
  Q_INVOKABLE void switchDefault(bool recording, const QString& confirmed, bool includeCalls);
  Q_INVOKABLE void restoreDefault(bool recording);
  [[nodiscard]] QUrl cablePackage() const;
  [[nodiscard]] QString sidechainWarning() const;
  [[nodiscard]] uint64_t processedFrames() const;
  [[nodiscard]] bool outputActive() const;
  [[nodiscard]] bool inputActive() const;
  [[nodiscard]] QString status() const;
  [[nodiscard]] QString error() const;
  [[nodiscard]] QString fileName() const;
  void setMicReturn(const QString& value);
  void setFeed(const QString& value);
  void setSendTo(const QString& value);
  void setPlayback(bool enabled);
  void setMicrophone(bool enabled);
  void setResumeRoutes(bool enabled);
  void setAllowSidechains(bool enabled);

  Q_INVOKABLE void playFile(const QUrl& url);
  Q_INVOKABLE void stopFile();
  Q_INVOKABLE void stopAll();
  Q_INVOKABLE void refresh();
  Q_INVOKABLE void setNodeMute(uint serial, bool state);
  Q_INVOKABLE void setNodeVolume(uint serial, uint channels, float value);
  Q_INVOKABLE void connectStreamOutput(uint id);
  Q_INVOKABLE void connectStreamInput(uint id);
  Q_INVOKABLE void resetStream(uint id);
  Q_INVOKABLE void disconnectStream(uint id);

  QString defaultInputDeviceName, defaultOutputDeviceName;
  const QString defaultQuantum = QStringLiteral("256");
  const QString defaultClockRate = QStringLiteral("48000");
  models::Nodes model_nodes;

 Q_SIGNALS:
  void appMessageChanged();
  void devicesChanged();
  void routingChanged();
  void statusChanged();

 private:
  explicit Manager(QObject* parent);
  void schedule();
  void configure();
  void updateSessions();
  void reconcileDefaults();
  void onDeviceChanged(bool output);
  void saveRoutes();
  void routeStream(uint id, bool enable, bool reset = false);
  struct State;
  std::unique_ptr<State> d;
};
}  // namespace pw
