#include "mainwindow.h"
#include "./ui_mainwindow.h"
#include "mqttWrapper.h"
#include <QDebug>
#include <QFileDialog>
#include <QMessageBox>
#include <QSettings>
#include <QDateTime>
#include <algorithm>

MainWindow::MainWindow(QWidget *parent)
        : QMainWindow(parent), ui(new Ui::MainWindow) {
    qDebug() << Q_FUNC_INFO;
    // qInfo() << "endpoint = " << endpoint;

    ui->setupUi(this);

    connect(&mqtt, &mqttWrapper::onMessageReceived, this, &MainWindow::onMessage);
    connect(&mqtt, &mqttWrapper::onConnectionChanged, this, &MainWindow::onConnectionChanged);

    restoreOptions();
}

MainWindow::~MainWindow() {
    qDebug() << Q_FUNC_INFO;
    saveOptions();
    mqtt.disconnect();
    delete ui;
}

void MainWindow::on_pubButton_clicked() {
    qDebug() << Q_FUNC_INFO;
    QString pubTopic = ui->pubTopic->text();
    if (!pubTopic.isEmpty()) {
        auto pubMessage = ui->sendMessageText->toPlainText().toUtf8();
        const int qos = ui->pubQos->currentText().toInt();
        const bool retained = ui->retainMessage->isChecked();
        if (!mqtt.publish(pubTopic, pubMessage, qos, retained)) {
            QMessageBox::critical(this, "mqttgui", "Unable to publish message");
        }
    } else {
        QMessageBox::critical(this, "mqttgui", "No topic specified");
    }
}

void MainWindow::on_subButton_clicked() {
    qDebug() << Q_FUNC_INFO;
    QString subTopic = ui->subTopic->text();

    const int qos = ui->subQos->currentText().toInt();
    if (mqtt.subscribe(subTopic, qos)) {
        displayMessage(QString("Subscribed to topic %1 at QoS %2").arg(subTopic).arg(qos));
    } else {
        displayMessage(QString("Unable to subscribe to topic %1").arg(subTopic));
    }
}

void MainWindow::on_unSubButton_clicked() {
    qDebug() << Q_FUNC_INFO;
    QString subTopic = ui->subTopic->text();

    if (mqtt.unsubscribe(subTopic)) {
        displayMessage(QString("Unsubscribed from topic %1").arg(subTopic));
    } else {
        displayMessage(QString("Unable to unsubscribe from topic %1").arg(subTopic));
    }
}

void MainWindow::enableInterface(bool enabled) {
    ui->pubTopic->setEnabled(enabled);
    ui->subTopic->setEnabled(enabled);
    ui->pubButton->setEnabled(enabled);
    ui->unSubButton->setEnabled(enabled);
    ui->subButton->setEnabled(enabled);
    ui->sendMessageText->setEnabled(enabled);
    ui->messageText->setEnabled(enabled);
    ui->loadButton->setEnabled(enabled);
    ui->subQos->setEnabled(enabled);
    ui->pubQos->setEnabled(enabled);
    ui->retainMessage->setEnabled(enabled);
    ui->connectButton->setEnabled(true);
    if (enabled) {
        ui->connectButton->setText("Disconnect");
    } else {
        ui->connectButton->setText("Connect");
    }
}

void MainWindow::on_actionClear_message_text_triggered() { ui->messageText->clear(); }

void MainWindow::on_loadButton_clicked() {
    qDebug() << Q_FUNC_INFO;
    auto fileName = QFileDialog::getOpenFileName(this, tr("Open JSON"), "", tr("JSON Files (*.json)"));

    QFile jsonFile(fileName);
    if (jsonFile.open(QIODevice::ReadOnly)) {
        QByteArray data = jsonFile.readAll();
        ui->sendMessageText->clear();
        ui->sendMessageText->setText(data.data());
    } else {
        qWarning() << "Unable to open file" << fileName;
    }
}

void MainWindow::on_actionAbout_mqttgui_triggered() {
    QMessageBox::about(this, "mqttgui", "Qt Based MQTT using Mosquitto Client");
}

void MainWindow::on_connectButton_clicked() {
    if (mqtt.property("connected").toBool() == false) {
        QString host = ui->brokerCombo->currentText();
        int port = ui->port->text().toInt();

        if (mqtt.connect(host, port)) {
            ui->connectButton->setText("Connecting...");
            ui->connectButton->setEnabled(false);
        }
    } else {
        if (mqtt.disconnect()) {
            ui->connectButton->setText("Disconnecting...");
            ui->connectButton->setEnabled(false);
        }
    }
}

void MainWindow::onMessage(QString topic, QByteArray payload, int qos, bool retained) {
    displayMessage(QString("%1 [QoS %2%3]: %4")
                           .arg(topic)
                           .arg(qos)
                           .arg(retained ? ", retained" : "")
                           .arg(QString::fromLocal8Bit(payload)));
}

void MainWindow::restoreOptions() {
    QSettings settings("softwaremagic", "mqttwrapper", this);

    settings.beginGroup("options");
    const auto savedBrokers = settings.value("brokers");
    auto broker_list = savedBrokers.toStringList();

    // Support histories written by older versions as one colon-separated string.
    if (broker_list.size() == 1 && broker_list.first().contains(':')) {
        broker_list = broker_list.first().split(':', Qt::SkipEmptyParts);
    }

    for (const auto broker: broker_list) {
        ui->brokerCombo->addItem(broker);
    }

    auto port = settings.value("broker_port_").toString();
    ui->port->setText(port);
    ui->subQos->setCurrentIndex(std::clamp(settings.value("subscribe_qos", 1).toInt(), 0, 2));
    ui->pubQos->setCurrentIndex(std::clamp(settings.value("publish_qos", 1).toInt(), 0, 2));
    ui->retainMessage->setChecked(settings.value("retain_message", false).toBool());

    settings.endGroup();
}

void MainWindow::saveOptions() {
    QSettings settings("softwaremagic", "mqttwrapper", this);
    QStringList broker_list;
    for (int index = 0; index < ui->brokerCombo->count(); index++) {
        auto broker = ui->brokerCombo->itemText(index);
        broker_list.append(broker);
    }
    settings.beginGroup("options");
    settings.setValue("brokers", broker_list);
    auto port = ui->port->text().toInt();
    settings.setValue("broker_port_", port);
    settings.setValue("subscribe_qos", ui->subQos->currentIndex());
    settings.setValue("publish_qos", ui->pubQos->currentIndex());
    settings.setValue("retain_message", ui->retainMessage->isChecked());
    settings.endGroup();
}

void MainWindow::displayMessage(const QString &msg) {
    QDateTime ts = QDateTime::currentDateTime();
    auto time_stamp = ts.toString();
    ui->messageText->append(QString("%1 : %2").arg(time_stamp).arg(msg));
    ui->messageText->ensureCursorVisible();
}

void MainWindow::onConnectionChanged(bool connected) {
    if (connected) {
        auto port = mqtt.property("port").toInt();
        auto host = mqtt.property("host").toString();

        const int existingIndex = ui->brokerCombo->findText(host);
        if (existingIndex >= 0) {
            ui->brokerCombo->removeItem(existingIndex);
        }
        ui->brokerCombo->insertItem(0, host);
        ui->brokerCombo->setCurrentIndex(0);
        saveOptions();
        enableInterface(true);

        displayMessage(QString("Connected to broker %1 port %2").arg(host).arg(port));
    } else {
        enableInterface(false);
        displayMessage("Disconnected");
    }
}
