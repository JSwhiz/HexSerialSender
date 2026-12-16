#ifndef MAINWINDOW_H
#define MAINWINDOW_H

#include <QMainWindow>
#include <QSerialPort>
#include <QTimer>
#include <QElapsedTimer>
#include <QVector>
#include <QByteArray>

namespace Ui { class MainWindow; }

class MainWindow : public QMainWindow
{
    Q_OBJECT

public:
    explicit MainWindow(QWidget *parent = nullptr);
    ~MainWindow();

private slots:
    void refreshPorts();
    void startSending();
    void stopSending();
    void sendNext();
    void onBytesWritten(qint64 count);
    void onSerialError(QSerialPort::SerialPortError error);
    void updateStats();

private:
    bool parseFrames();
    void finishFrame();
    void setRunning(bool running);
    void fail(const QString &message);

    Ui::MainWindow *ui;
    QSerialPort serial;
    QTimer sendTimer;
    QTimer statsTimer;
    QElapsedTimer statsClock;
    QVector<QByteArray> frames;

    bool running = false;
    bool waiting = false;
    int frameIndex = 0;
    quint64 sentFrames = 0;
    quint64 sentBytes = 0;
    quint64 completedCycles = 0;
    quint64 previousBytes = 0;
    qint64 previousStatsMs = 0;
};

#endif
