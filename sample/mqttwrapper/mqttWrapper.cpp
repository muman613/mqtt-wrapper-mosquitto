/**
 * @file mqttWrapper.cpp
 * @author Michael Uman <muman613@gmail.com>
 * @date May 14, 2023
 */

#include <QDebug>
#include <QMetaObject>
//#include <functional>
#include <utility>
#include <sys/types.h>
#include <unistd.h>
#include "mqttWrapper.h"

//using namespace std::placeholders;

static void displayMosquittoVersion() {
    int maj, min, rev;
    qDebug() << mosquitto_lib_version(&maj, &min, &rev);
    qDebug().nospace() << "Version : " << maj << '.' << min << '.' << rev;
}

static QString client_id_generate(QString base_id) {
    QString client_id;
    auto pid = getpid();
    client_id = QString("%1-%2").arg(base_id).arg(pid);
    return client_id;
}


mqttWrapper::mqttWrapper(QString id) : conn_id_(std::move(client_id_generate(id))) {
    qDebug() << Q_FUNC_INFO;
    mosquitto_lib_init();
    displayMosquittoVersion();

    mosq = mosquitto_new(conn_id_.toStdString().c_str(), true, this);
    qDebug() << errno;

//    auto cb = std::bind(&mqttWrapper::log_callback_, this, _1, _2, _3, 4);

#ifdef MQTTWRAPPER_DEBUG_LOGGING
    mosquitto_log_callback_set(mosq, log_callback_);
#endif

    mosquitto_connect_v5_callback_set(mosq, connect_callback_);
    mosquitto_disconnect_v5_callback_set(mosq, disconnect_callback_);
    mosquitto_publish_v5_callback_set(mosq, publish_callback_);
    mosquitto_subscribe_v5_callback_set(mosq, subscribe_callback_);
    mosquitto_message_v5_callback_set(mosq, message_callback_);
}

mqttWrapper::~mqttWrapper() {
    qDebug() << Q_FUNC_INFO;
    if (mosq && loop_running_) {
        mosquitto_disconnect(this->mosq);
        mosquitto_loop_stop(mosq, false);
        loop_running_ = false;
    }
    mosquitto_destroy(mosq);
    mosq = nullptr;
    mosquitto_lib_cleanup();
}

bool mqttWrapper::connect(const QString &host, int port) {
    qDebug() << Q_FUNC_INFO;
    if (!mosq || connection_state_ != ConnectionState::Disconnected) {
        return false;
    }

    auto rc = mosquitto_connect_async(mosq, host.toStdString().c_str(), port, 60);
    if (rc == MOSQ_ERR_SUCCESS) {
        connection_state_ = ConnectionState::Connecting;
        rc = mosquitto_loop_start(mosq);
        if (rc != MOSQ_ERR_SUCCESS) {
            connection_state_ = ConnectionState::Disconnected;
            qWarning() << "Event loop failed to start:" << mosquitto_strerror(rc);
        } else {
            loop_running_ = true;
            broker_port_ = port;
            broker_host_ = host;
        }
    } else {
        qWarning() << "Unable to start connection to broker" << host << "port" << port << ':'
                   << mosquitto_strerror(rc);
    }

    return connection_state_ == ConnectionState::Connecting;
}

bool mqttWrapper::disconnect() {
    qDebug() << Q_FUNC_INFO;

    if (!mosq || connection_state_ == ConnectionState::Disconnected) {
        return true;
    }

    if (connection_state_ == ConnectionState::Disconnecting) {
        return false;
    }

    if (loop_running_) {
        qDebug() << "Disconnecting";
        auto rc = mosquitto_disconnect(mosq);
        if (rc == MOSQ_ERR_SUCCESS) {
            connection_state_ = ConnectionState::Disconnecting;
            return true;
        } else {
            qWarning() << "Unable to disconnect:" << mosquitto_strerror(rc);
            return false;
        }
    }

    finishDisconnect(MOSQ_ERR_SUCCESS);
    return true;
}


bool mqttWrapper::getConnected() {
    return connection_state_ == ConnectionState::Connected;
}

QString mqttWrapper::getHost() {
    return broker_host_;
}

int mqttWrapper::getPort() {
    return broker_port_;
}

bool mqttWrapper::subscribe(const QString &topic, int qos) {
    bool result = false;
    qDebug() << Q_FUNC_INFO;
    if (topic.isEmpty() || qos < 0 || qos > 2) {
        qWarning() << "Invalid subscription topic or QoS:" << topic << qos;
        return false;
    }

    if (mosq && getConnected()) {
        int mid = -1;
        const auto rc = mosquitto_subscribe(mosq, &mid, topic.toUtf8().constData(), qos);
        if (rc == MOSQ_ERR_SUCCESS) {
            result = true;
        } else {
            qWarning() << "Unable to subscribe:" << mosquitto_strerror(rc);
        }
    } else {
        qWarning() << "Not connected";
    }
    return result;
}

bool mqttWrapper::unsubscribe(const QString &topic) {
    qDebug() << Q_FUNC_INFO;
    bool result = false;
    if (mosq && getConnected()) {
        int mid = -1;
        auto rc = mosquitto_unsubscribe(mosq, &mid, topic.toStdString().c_str());
        if (rc == MOSQ_ERR_SUCCESS) {
            result = true;
        } else {
            qWarning() << "Unable to unsubscribe";
        }
    }

    return result;
}


bool mqttWrapper::publish(const QString &topic, const QByteArray &payload, int qos, bool retain) {
    bool result = false;

    if (topic.isEmpty() || qos < 0 || qos > 2) {
        qWarning() << "Invalid publish topic or QoS:" << topic << qos;
        return false;
    }

    if (mosq && getConnected()) {
        int mid = -1;
        auto rc = mosquitto_publish(mosq, &mid, topic.toUtf8().constData(), payload.length(), payload.constData(), qos,
                                    retain);
        if (rc == MOSQ_ERR_SUCCESS) {
            qDebug() << "Published message #" << mid << "to topic" << topic;
            result = true;
        } else {
            qWarning() << "Unable to publish:" << mosquitto_strerror(rc);
        }
    } else {
        qWarning() << "Not connected";
    }
    return result;
}


void mqttWrapper::log_callback(mosquitto *mosq, int level, const char *str) {
    qDebug() << Q_FUNC_INFO << level << ':' << str;
    return;
}


void mqttWrapper::connect_callback(mosquitto *mosq, int rc, int flags, const mosquitto_property *props) {
    qDebug() << Q_FUNC_INFO << rc;
    QMetaObject::invokeMethod(this, [this, rc]() {
        if (connection_state_ != ConnectionState::Connecting) {
            return;
        }

        if (rc == MOSQ_ERR_SUCCESS) {
            connection_state_ = ConnectionState::Connected;
            qDebug() << "Connected to broker" << broker_host_ << "port" << broker_port_;
            emit onConnectionChanged(true);
            return;
        }

        qWarning() << "Broker connection failed:" << mosquitto_connack_string(rc);
        connection_state_ = ConnectionState::Disconnecting;
        mosquitto_disconnect(this->mosq);
        finishDisconnect(rc);
    }, Qt::QueuedConnection);
}

void mqttWrapper::disconnect_callback(mosquitto *mosq, int rc, const mosquitto_property *props) {
    qDebug() << Q_FUNC_INFO << rc;
    QMetaObject::invokeMethod(this, [this, rc]() {
        finishDisconnect(rc);
    }, Qt::QueuedConnection);
}

void mqttWrapper::finishDisconnect(int reasonCode) {
    if (loop_running_) {
        qDebug() << "Stopping mosquitto event loop";
        mosquitto_loop_stop(mosq, reasonCode != MOSQ_ERR_SUCCESS);
        loop_running_ = false;
    }

    const bool wasDisconnected = connection_state_ == ConnectionState::Disconnected;
    connection_state_ = ConnectionState::Disconnected;
    if (!wasDisconnected) {
        emit onConnectionChanged(false);
    }
}


void mqttWrapper::publish_callback(mosquitto *mosq, int mid, int rc, const mosquitto_property *prop) {
    qDebug() << Q_FUNC_INFO;

}

void
mqttWrapper::message_callback(mosquitto *mosq, const struct mosquitto_message *msg, const mosquitto_property *prop) {
    QByteArray message_array((char *) msg->payload, msg->payloadlen);
    QString topic = QString::fromLocal8Bit(msg->topic);

    emit onMessage(topic, message_array);
    emit onMessageReceived(topic, message_array, msg->qos, msg->retain);

    QString message = QString::fromLocal8Bit(message_array);
    qDebug() << Q_FUNC_INFO << "topic :" << topic << "message :" << message;
}


void mqttWrapper::subscribe_callback(struct mosquitto *, int mid, int qos_count, const int *granted_qos,
                                     const mosquitto_property *props) {
    qDebug() << Q_FUNC_INFO;
}


void mqttWrapper::log_callback_(struct mosquitto *mosq, void *obj, int level, const char *str) {
    ((mqttWrapper *) obj)->log_callback(mosq, level, str);
}

void
mqttWrapper::connect_callback_(struct mosquitto *mosq, void *obj, int rc, int flags, const mosquitto_property *props) {
    ((mqttWrapper *) obj)->connect_callback(mosq, rc, flags, props);
}

void mqttWrapper::disconnect_callback_(struct mosquitto *mosq, void *obj, int rc, const mosquitto_property *props) {
    ((mqttWrapper *) obj)->disconnect_callback(mosq, rc, props);
}

void
mqttWrapper::publish_callback_(struct mosquitto *mosq, void *obj, int mid, int rc, const mosquitto_property *prop) {
    ((mqttWrapper *) obj)->publish_callback(mosq, mid, rc, prop);
}

void mqttWrapper::message_callback_(struct mosquitto *mosq, void *obj, const struct mosquitto_message *msg,
                                    const mosquitto_property *prop) {
    ((mqttWrapper *) obj)->message_callback(mosq, msg, prop);
}

void mqttWrapper::subscribe_callback_(struct mosquitto *mosq, void *obj, int mid, int qos_count, const int *granted_qos,
                                      const mosquitto_property *props) {
    ((mqttWrapper *) obj)->subscribe_callback(mosq, mid, qos_count, granted_qos, props);

}
