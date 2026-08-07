#include "jsonrpcserver.h"
#include <QJsonDocument>
#include <QJsonObject>

JsonRPCServer::JsonRPCServer(QObject *parent) : QObject(parent),
        ws_server(new QWebSocketServer(QStringLiteral("CloudCompare"), QWebSocketServer::NonSecureMode))
{
    if(ws_server) {
        connect(ws_server, &QWebSocketServer::newConnection, this, &JsonRPCServer::onNewConnection);
        connect(ws_server, &QWebSocketServer::closed, this, &JsonRPCServer::onClosed);
    }
}

JsonRPCServer::~JsonRPCServer()
{
    for(QWebSocket *conn: connections) {
        conn->close();
        delete conn;
    }
}

void JsonRPCServer::listen(unsigned int port)
{
    qDebug() << "JsonRPCServer::listen";
    if(ws_server == nullptr) {
        return;
    }
    if(ws_server->isListening()) {
        ws_server->close();
    }
    ws_server->listen(QHostAddress::Any, port);
}

void JsonRPCServer::close()
{
    qDebug() << "JsonRPCServer::close";
    if(ws_server == nullptr) {
        return;
    }
    ws_server->close();

    for(QWebSocket *conn: connections) {
        conn->close();
        conn->deleteLater();
    }
    connections.clear();
}

void JsonRPCServer::onNewConnection()
{
    qDebug() << "JsonRPCServer::onNewConnection";
    QWebSocket *pSocket = ws_server->nextPendingConnection();
    if(pSocket == nullptr) {
        return;
    }
    connect(pSocket, &QWebSocket::textMessageReceived, this, &JsonRPCServer::processTextMessage);
    connect(pSocket, &QWebSocket::binaryMessageReceived, this, &JsonRPCServer::processBinaryMessage);
    connect(pSocket, &QWebSocket::disconnected, this, &JsonRPCServer::socketDisconnected);

    connections.append(pSocket);
}

void JsonRPCServer::onClosed()
{
    qDebug() << "JsonRPCServer::onClosed";
}

#ifdef _WIN32
#include <windows.h>
#include <wincred.h>
#elif defined(__APPLE__)
#include <Security/Security.h>
#endif

QString JsonRPCServer::getLocalBeaconToken()
{
#ifdef _WIN32
    PCREDENTIALW pcred = NULL;
    if (CredReadW(L"local_token@BeaconCADOrchestrator", CRED_TYPE_GENERIC, 0, &pcred)) {
        QString token = QString::fromWCharArray(
            reinterpret_cast<const wchar_t*>(pcred->CredentialBlob),
            pcred->CredentialBlobSize / sizeof(wchar_t)
        );
        CredFree(pcred);
#ifndef NDEBUG
        qDebug() << "[BeaconRPC Auth DEBUG] local_token@BeaconCADOrchestrator is in use. Token value:" << token;
#endif
        return token;
    }
#elif defined(__APPLE__)
    // TODO(macOS): Retrieve local_token@BeaconCADOrchestrator from macOS Keychain using SecItemCopyMatching
    // Target Service/Account: "local_token@BeaconCADOrchestrator" / "BeaconCADOrchestrator"
#endif
    return QString();
}

void JsonRPCServer::processTextMessage(QString message)
{
    QWebSocket *pClient = qobject_cast<QWebSocket *>(sender());
    qDebug() << "Message received:" << message;
    if (pClient == nullptr) {
        return;
    }
    QJsonDocument doc = QJsonDocument::fromJson(message.toUtf8());
	QJsonObject obj = doc.object();
    auto method = obj.value("method").toString();
    auto params = obj.value("params").toVariant().toMap();

    qDebug() << "method: " << method << ", params: " << params;
    
    // Validate local token if stored in Windows Credential Manager
    QString expectedToken = getLocalBeaconToken();
    if (!expectedToken.isEmpty()) {
        QString providedToken = params.value("auth_token").toString();
        if (providedToken.isEmpty()) {
            providedToken = params.value("token").toString();
        }
        if (providedToken != expectedToken) {
            qWarning() << "[BeaconRPC Auth Error] Unauthorized RPC call: invalid or missing auth_token";
            JsonRPCResult result = JsonRPCResult::error(-32001, "Unauthorized: Invalid auth_token");
            QJsonObject response;
            response["jsonrpc"] = "2.0";
            if (obj.contains("id")) response["id"] = obj.value("id");
            QJsonObject error;
            error["code"] = result.error_code;
            error["message"] = result.error_message;
            response["error"] = error;
            pClient->sendTextMessage(QJsonDocument(response).toJson());
            return;
        }
    }

    // check invalid JSON RPC
    JsonRPCResult result;
    if(!method.isEmpty() && !obj.value("jsonrpc").toString().isEmpty()) {
        // perform the RPC
        result = Q_EMIT execute(method, params);
    } else {
        result = JsonRPCResult::error(-32600, "Invalid Request");
    }
    // now build JSON response
    QJsonObject response;
    response["jsonrpc"] = "2.0";
    if(obj.contains("id")) {
        response["id"] = obj.value("id");
    }
    if(result.isError) {
        QJsonObject error;
        error["code"] = result.error_code;
        if(!result.error_message.isEmpty()) {
            error["message"] = result.error_message;
        }
        response["error"] = error;
    } else {
        response["result"] = QJsonValue::fromVariant(result.result);
    }

    pClient->sendTextMessage(QJsonDocument(response).toJson());
}

void JsonRPCServer::processBinaryMessage(QByteArray message)
{
    QWebSocket *pClient = qobject_cast<QWebSocket *>(sender());
    qDebug() << "Binary Message received:" << message;
    if (pClient) {
        pClient->sendBinaryMessage(message);
    }
}

void JsonRPCServer::socketDisconnected()
{
    QWebSocket *pClient = qobject_cast<QWebSocket *>(sender());
    qDebug() << "socketDisconnected:" << pClient;
    if (pClient) {
        connections.removeAll(pClient);
        pClient->deleteLater();
    }
}

