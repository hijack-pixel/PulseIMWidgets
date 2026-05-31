#include "websocketclient.h"

#include <QJsonDocument>
#include <QJsonObject>
#include <QWebSocket>

WebSocketClient::WebSocketClient(QObject *parent)
    : QObject(parent)
    , m_socket(new QWebSocket(QString(), QWebSocketProtocol::VersionLatest, this))
{
    connect(m_socket, &QWebSocket::connected, this, &WebSocketClient::connected);
    connect(m_socket, &QWebSocket::disconnected, this, &WebSocketClient::disconnected);

    connect(m_socket,
            &QWebSocket::textMessageReceived,
            this,
            [this](const QString &message) {
                const QJsonDocument document = QJsonDocument::fromJson(message.toUtf8());
                if (!document.isObject()) {
                    emit errorOccurred(tr("Received non-JSON WebSocket message."));
                    return;
                }

                emit jsonReceived(document.object());
            });

    connect(m_socket,
            &QWebSocket::errorOccurred,
            this,
            [this](QAbstractSocket::SocketError) {
                emit errorOccurred(m_socket->errorString());
            });
}

WebSocketClient::~WebSocketClient()
{
    disconnectFromServer();
}

void WebSocketClient::connectToServer(const QUrl &url)
{
    if (isConnected()) {
        return;
    }

    m_socket->open(url);
}

void WebSocketClient::disconnectFromServer()
{
    if (m_socket->state() != QAbstractSocket::UnconnectedState) {
        m_socket->close();
    }
}

bool WebSocketClient::sendJson(const QJsonObject &payload)
{
    if (!isConnected()) {
        emit errorOccurred(tr("WebSocket is not connected."));
        return false;
    }

    const QJsonDocument document(payload);
    const QString message = QString::fromUtf8(document.toJson(QJsonDocument::Compact));
    return m_socket->sendTextMessage(message) > 0;
}

bool WebSocketClient::isConnected() const
{
    return m_socket->state() == QAbstractSocket::ConnectedState;
}
