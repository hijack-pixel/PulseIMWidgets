#pragma once

#include <QObject>
#include <QUrl>

class QJsonObject;
class QWebSocket;

class WebSocketClient : public QObject
{
    Q_OBJECT

public:
    explicit WebSocketClient(QObject *parent = nullptr);
    ~WebSocketClient() override;

    void connectToServer(const QUrl &url);
    void disconnectFromServer();
    bool sendJson(const QJsonObject &payload);
    bool isConnected() const;

signals:
    void connected();
    void disconnected();
    void jsonReceived(const QJsonObject &payload);
    void errorOccurred(const QString &message);

private:
    QWebSocket *m_socket;
};
