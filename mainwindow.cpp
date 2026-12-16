#include "mainwindow.h"
#include "ui_mainwindow.h"

#include <QSerialPortInfo>
#include <QRegularExpression>
#include <QMessageBox>
#include <QStringList>

MainWindow::MainWindow(QWidget *parent)
    : QMainWindow(parent), ui(new Ui::MainWindow)
{
    ui->setupUi(this);

    const QStringList rates = {
        "9600", "19200", "38400", "57600", "115200",
        "230400", "460800", "921600", "1000000"
    };
    ui->baudCombo->addItems(rates);
    ui->baudCombo->setCurrentText("115200");

    // One packet per non-empty line. Examples, not protocol-specific commands.
    ui->hexEdit->setPlainText("01 02 03 04\nAA BB CC DD\n10 20 30 40");
    ui->hexEdit->setPlaceholderText(
        tr("Например:\n01 02 03 04\nAABBCCDD"));

    sendTimer.setSingleShot(true);
    sendTimer.setTimerType(Qt::PreciseTimer);
    statsTimer.setInterval(500);

    connect(ui->refreshButton, &QPushButton::clicked,
            this, &MainWindow::refreshPorts);
    connect(ui->startButton, &QPushButton::clicked,
            this, &MainWindow::startSending);
    connect(ui->stopButton, &QPushButton::clicked,
            this, &MainWindow::stopSending);
    connect(&sendTimer, &QTimer::timeout, this, &MainWindow::sendNext);
    connect(&statsTimer, &QTimer::timeout, this, &MainWindow::updateStats);
    connect(&serial, &QSerialPort::bytesWritten,
            this, &MainWindow::onBytesWritten);
    connect(&serial, &QSerialPort::errorOccurred,
            this, &MainWindow::onSerialError);

    refreshPorts();
    setRunning(false);
    updateStats();
}

MainWindow::~MainWindow()
{
    running = false;
    sendTimer.stop();
    statsTimer.stop();
    if (serial.isOpen())
        serial.close();
    delete ui;
}

void MainWindow::refreshPorts()
{
    const QString previous = ui->portCombo->currentText().trimmed();
    ui->portCombo->clear();
    const auto ports = QSerialPortInfo::availablePorts();
    for (const QSerialPortInfo &port : ports)
        ui->portCombo->addItem(port.portName());

    // Manual input also works if a virtual port is absent from the list.
    if (!previous.isEmpty()) {
        ui->portCombo->setCurrentText(previous);
    } else if (ui->portCombo->findText("COM10") >= 0) {
        ui->portCombo->setCurrentText("COM10");
    }
}

bool MainWindow::parseFrames()
{
    frames.clear();
    const QStringList lines = ui->hexEdit->toPlainText().split('\n');
    const QRegularExpression spaces("\\s+");
    const QRegularExpression hexPattern("^[0-9A-Fa-f]+$");

    for (int i = 0; i < lines.size(); ++i) {
        QString line = lines.at(i).trimmed();
        if (line.isEmpty())
            continue;

        // Both AA BB CC and AABBCC are accepted.
        line.remove(spaces);
        if (!hexPattern.match(line).hasMatch() || line.size() % 2 != 0) {
            QMessageBox::warning(this, tr("Ошибка HEX"),
                tr("Строка %1: нужны HEX-символы 0–9, A–F "
                   "и чётное количество цифр.").arg(i + 1));
            frames.clear();
            return false;
        }
        frames.append(QByteArray::fromHex(line.toLatin1()));
    }

    if (frames.isEmpty()) {
        QMessageBox::warning(this, tr("Ошибка HEX"),
                             tr("Введите хотя бы одну посылку."));
        return false;
    }
    return true;
}

void MainWindow::startSending()
{
    if (running)
        return;

    const QString name = ui->portCombo->currentText().trimmed();
    if (name.isEmpty()) {
        QMessageBox::warning(this, tr("COM-порт"),
                             tr("Выберите или введите имя COM-порта."));
        return;
    }
    bool ok = false;
    const int baud = ui->baudCombo->currentText().toInt(&ok);
    if (!ok || baud <= 0) {
        QMessageBox::warning(this, tr("Скорость"),
                             tr("Введите положительную скорость в бодах."));
        return;
    }
    if (!parseFrames())
        return;

    serial.setPortName(name);
    if (!serial.open(QIODevice::WriteOnly)) {
        fail(tr("Не удалось открыть %1: %2").arg(name, serial.errorString()));
        return;
    }

    if (!serial.setBaudRate(baud) ||
        !serial.setDataBits(QSerialPort::Data8) ||
        !serial.setParity(QSerialPort::NoParity) ||
        !serial.setStopBits(QSerialPort::OneStop) ||
        !serial.setFlowControl(QSerialPort::NoFlowControl)) {
        fail(tr("Не удалось настроить %1: %2").arg(name, serial.errorString()));
        return;
    }

    sentFrames = sentBytes = completedCycles = previousBytes = 0;
    frameIndex = 0;
    waiting = false;
    statsClock.start();
    previousStatsMs = 0;
    ui->rateValue->setText("0");
    ui->framesValue->setText("0");
    ui->bytesValue->setText("0");
    ui->cyclesValue->setText("0");
    ui->statusLabel->setText(tr("Отправка: %1 | %2 бод | 8N1")
                             .arg(name).arg(baud));
    setRunning(true);
    statsTimer.start();
    sendNext();
}

void MainWindow::sendNext()
{
    if (!running || waiting || !serial.isOpen())
        return;

    const QByteArray &frame = frames.at(frameIndex);
    waiting = true;
    const qint64 accepted = serial.write(frame);

    // A serial error may already have stopped the loop.
    if (!running)
        return;
    if (accepted != frame.size()) {
        fail(tr("Ошибка отправки: записано %1 из %2 байт. %3")
             .arg(accepted).arg(frame.size()).arg(serial.errorString()));
        return;
    }
    if (serial.bytesToWrite() == 0)
        finishFrame();
}

void MainWindow::onBytesWritten(qint64 count)
{
    if (!running || !waiting)
        return;
    if (count > 0)
        sentBytes += static_cast<quint64>(count);
    if (serial.bytesToWrite() == 0)
        finishFrame();
}

void MainWindow::finishFrame()
{
    if (!running || !waiting)
        return;

    waiting = false;
    ++sentFrames;
    ++frameIndex;
    if (frameIndex >= frames.size()) {
        frameIndex = 0;
        ++completedCycles;
    }

    // 0 ms queues the next transfer in the event loop. There is never
    // an unbounded queue of packets if the receiver cannot keep up.
    sendTimer.start(ui->intervalSpin->value());
}

void MainWindow::stopSending()
{
    const bool wasWaiting = waiting;
    running = false;
    waiting = false;
    sendTimer.stop();
    statsTimer.stop();

    updateStats();
    if (serial.isOpen())
        serial.close();

    setRunning(false);
    ui->rateValue->setText("0");
    ui->statusLabel->setText(wasWaiting
        ? tr("Остановлено (последняя посылка могла быть прервана).")
        : tr("Остановлено. COM-порт закрыт."));
}

void MainWindow::onSerialError(QSerialPort::SerialPortError error)
{
    if (error == QSerialPort::NoError || !running)
        return;
    fail(tr("Ошибка COM-порта: %1").arg(serial.errorString()));
}

void MainWindow::fail(const QString &message)
{
    stopSending();
    ui->statusLabel->setText(message);
    QMessageBox::warning(this, tr("Ошибка"), message);
}

void MainWindow::setRunning(bool active)
{
    running = active;
    ui->startButton->setEnabled(!active);
    ui->stopButton->setEnabled(active);
    ui->refreshButton->setEnabled(!active);
    ui->portCombo->setEnabled(!active);
    ui->baudCombo->setEnabled(!active);
    ui->hexEdit->setReadOnly(active);
    // Pause can be adjusted during transmission.
    ui->intervalSpin->setEnabled(true);
}

void MainWindow::updateStats()
{
    ui->framesValue->setText(QString::number(sentFrames));
    ui->bytesValue->setText(QString::number(sentBytes));
    ui->cyclesValue->setText(QString::number(completedCycles));

    const qint64 now = statsClock.isValid() ? statsClock.elapsed() : 0;
    const qint64 elapsed = now - previousStatsMs;
    if (running && elapsed > 0) {
        const double rate = (sentBytes - previousBytes) * 1000.0 / elapsed;
        ui->rateValue->setText(QString::number(rate, 'f', 0));
    }
    previousStatsMs = now;
    previousBytes = sentBytes;
}
