# PulseIM WebSocket Server

This is the local WebSocket server for the PulseIM Widgets learning project.

## Run

```powershell
cd E:\QT_project\PulseIMWidgets\server
npm.cmd install
npm.cmd start
```

The server listens on:

```text
ws://127.0.0.1:8765
```

## Supported Messages

Client hello:

```json
{
  "type": "hello",
  "userId": "pulseim",
  "displayName": "pulseim"
}
```

Join a room or conversation:

```json
{
  "type": "room.join",
  "roomId": "Lin"
}
```

Send a chat message:

```json
{
  "type": "chat.message",
  "localId": "local-123",
  "conversation": "Lin",
  "sender": "Me",
  "body": "hello",
  "timeText": "22:30"
}
```

The server replies with:

```json
{
  "type": "chat.ack",
  "localId": "local-123",
  "messageId": "server-...",
  "status": "success"
}
```

It also broadcasts `chat.message` to other clients in the same room.
