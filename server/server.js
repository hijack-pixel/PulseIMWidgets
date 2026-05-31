const WebSocket = require("ws");
const fs = require("fs");
const path = require("path");

const PORT = Number(process.env.PULSEIM_PORT || 8765);
const HOST = process.env.PULSEIM_HOST || "127.0.0.1";
const MAX_ROOM_HISTORY = 50;
const BASE_DIR = process.pkg ? path.dirname(process.execPath) : path.join(__dirname, "..");
const DATA_DIR = path.join(BASE_DIR, "data");
const ROOM_HISTORY_FILE = path.join(DATA_DIR, "room_histories.json");
const ROOM_KEYS_FILE = path.join(DATA_DIR, "room_keys.json");

let nextClientNumber = 1;
const clients = new Map();
const rooms = new Map();
const roomHistories = new Map();
const groupMembersByRoom = new Map();
const roomSessionKeys = new Map();

function nowTimeText() {
  return new Date().toTimeString().slice(0, 5);
}

function ensureDataDir() {
  if (!fs.existsSync(DATA_DIR)) {
    fs.mkdirSync(DATA_DIR, { recursive: true });
  }
}

function saveRoomHistories() {
  ensureDataDir();
  const data = {};
  for (const [roomId, messages] of roomHistories.entries()) {
    data[roomId] = messages;
  }
  fs.writeFileSync(ROOM_HISTORY_FILE, JSON.stringify(data, null, 2), "utf8");
}

function saveRoomSessionKeys() {
  ensureDataDir();
  const data = {};
  for (const [roomId, sessionKey] of roomSessionKeys.entries()) {
    data[roomId] = sessionKey;
  }
  fs.writeFileSync(ROOM_KEYS_FILE, JSON.stringify(data, null, 2), "utf8");
}

function loadRoomHistories() {
  ensureDataDir();
  if (!fs.existsSync(ROOM_HISTORY_FILE)) {
    return;
  }

  try {
    const raw = fs.readFileSync(ROOM_HISTORY_FILE, "utf8");
    const parsed = JSON.parse(raw);
    for (const [roomId, messages] of Object.entries(parsed)) {
      if (Array.isArray(messages)) {
        const trimmedMessages = messages.slice(-MAX_ROOM_HISTORY);
        roomHistories.set(roomId, trimmedMessages);
        for (const message of trimmedMessages) {
          if (message && message.type === "group.membership") {
            replayGroupMembership(roomId, message.action, message.memberUserIds);
          }
        }
      }
    }
    console.log(`Loaded ${roomHistories.size} room history record(s) from disk.`);
  } catch (error) {
    console.error("Failed to load room histories:", error.message);
  }
}

function loadRoomSessionKeys() {
  ensureDataDir();
  if (!fs.existsSync(ROOM_KEYS_FILE)) {
    return;
  }

  try {
    const raw = fs.readFileSync(ROOM_KEYS_FILE, "utf8");
    const parsed = JSON.parse(raw);
    for (const [roomId, sessionKey] of Object.entries(parsed)) {
      if (roomId && sessionKey) {
        roomSessionKeys.set(roomId, String(sessionKey));
      }
    }
    console.log(`Loaded ${roomSessionKeys.size} room session key(s) from disk.`);
  } catch (error) {
    console.error("Failed to load room session keys:", error.message);
  }
}

function randomSessionKey() {
  return require("crypto").randomBytes(32).toString("hex");
}

function roomSessionKey(roomId) {
  if (!roomSessionKeys.has(roomId)) {
    roomSessionKeys.set(roomId, randomSessionKey());
    saveRoomSessionKeys();
  }

  return roomSessionKeys.get(roomId);
}

function sendJson(socket, payload) {
  if (socket.readyState !== WebSocket.OPEN) {
    return false;
  }

  socket.send(JSON.stringify(payload));
  return true;
}

function roomMembers(roomId) {
  if (!rooms.has(roomId)) {
    rooms.set(roomId, new Set());
  }

  return rooms.get(roomId);
}

function roomHistory(roomId) {
  if (!roomHistories.has(roomId)) {
    roomHistories.set(roomId, []);
  }

  return roomHistories.get(roomId);
}

function isGroupRoom(roomId) {
  return String(roomId || "").startsWith("group:");
}

function groupMembers(roomId) {
  if (!groupMembersByRoom.has(roomId)) {
    groupMembersByRoom.set(roomId, new Set());
  }

  return groupMembersByRoom.get(roomId);
}

function replayGroupMembership(roomId, action, memberUserIds) {
  if (!isGroupRoom(roomId) || !Array.isArray(memberUserIds) || memberUserIds.length === 0) {
    return;
  }

  if (action === "dissolved") {
    groupMembersByRoom.delete(roomId);
    return;
  }

  const members = groupMembers(roomId);
  if (action === "added") {
    for (const userId of memberUserIds) {
      if (userId) {
        members.add(String(userId));
      }
    }
    return;
  }

  if (action === "removed") {
    for (const userId of memberUserIds) {
      members.delete(String(userId));
    }
    if (members.size === 0) {
      groupMembersByRoom.delete(roomId);
    }
  }
}

function canAccessGroupRoom(client, roomId) {
  if (!client || !isGroupRoom(roomId)) {
    return true;
  }

  const members = groupMembersByRoom.get(roomId);
  if (!members || members.size === 0) {
    return true;
  }

  return members.has(client.userId);
}

function sendGroupAccessDenied(socket, roomId) {
  sendJson(socket, {
    type: "error",
    code: "group_access_denied",
    roomId,
    conversation: roomId,
    message: "You are not a member of this group."
  });
}

function appendRoomHistory(roomId, message) {
  const history = roomHistory(roomId);
  history.push(message);
  if (history.length > MAX_ROOM_HISTORY) {
    history.splice(0, history.length - MAX_ROOM_HISTORY);
  }
  saveRoomHistories();
}

function joinRoom(socket, roomId) {
  const client = clients.get(socket);
  if (!client || !roomId) {
    return;
  }

  if (client.rooms.has(roomId)) {
    return;
  }

  client.rooms.add(roomId);
  roomMembers(roomId).add(socket);
}

function leaveAllRooms(socket) {
  const client = clients.get(socket);
  if (!client) {
    return;
  }

  for (const roomId of client.rooms) {
    const members = rooms.get(roomId);
    if (members) {
      members.delete(socket);
      if (members.size === 0) {
        rooms.delete(roomId);
      }
    }
  }
}

function broadcastToRoom(roomId, payload, exceptSocket = null) {
  const members = rooms.get(roomId);
  if (!members) {
    return;
  }

  for (const socket of members) {
    if (socket === exceptSocket) {
      continue;
    }

    sendJson(socket, payload);
  }
}

function sendOnlineSnapshot() {
  const users = [...clients.values()].map((client) => ({
    clientId: client.clientId,
    userId: client.userId,
    displayName: client.displayName
  }));

  const payload = {
    type: "presence.snapshot",
    users
  };

  for (const socket of clients.keys()) {
    sendJson(socket, payload);
  }
}

function handleHello(socket, payload) {
  const client = clients.get(socket);
  if (!client) {
    return;
  }

  const requestedUserId = String(payload.userId || client.clientId);
  const requestedDisplayName = String(payload.displayName || requestedUserId);

  for (const [otherSocket, otherClient] of clients.entries()) {
    if (otherSocket !== socket && otherClient.userId === requestedUserId) {
      sendJson(socket, {
        type: "error",
        code: "duplicate_login",
        userId: requestedUserId,
        message: "This account is already signed in on another client."
      });
      return;
    }
  }

  client.userId = requestedUserId;
  client.displayName = requestedDisplayName;
  console.log(`[${client.clientId}] hello as ${client.displayName}`);

  sendJson(socket, {
    type: "hello.ack",
    clientId: client.clientId,
    userId: client.userId,
    displayName: client.displayName,
    serverTime: new Date().toISOString()
  });

  sendOnlineSnapshot();
}

function handleJoin(socket, payload) {
  const roomId = String(payload.roomId || payload.conversation || "global");
  const client = clients.get(socket);
  if (!canAccessGroupRoom(client, roomId)) {
    sendGroupAccessDenied(socket, roomId);
    return;
  }
  joinRoom(socket, roomId);
  const clientName = client ? client.displayName : "unknown";
  console.log(`[${clientName}] joined room ${roomId}`);

  sendJson(socket, {
    type: "room.joined",
    roomId,
    sessionKey: roomSessionKey(roomId)
  });

  sendJson(socket, {
    type: "room.history",
    roomId,
    sessionKey: roomSessionKey(roomId),
    messages: roomHistory(roomId)
  });
}

function handleLeave(socket, payload) {
  const roomId = String(payload.roomId || payload.conversation || "global");
  const members = rooms.get(roomId);
  const client = clients.get(socket);
  if (client) {
    client.rooms.delete(roomId);
  }
  if (members) {
    members.delete(socket);
    if (members.size === 0) {
      rooms.delete(roomId);
    }
  }
}

function handleChatMessage(socket, payload) {
  const client = clients.get(socket);
  if (!client) {
    return;
  }

  const localId = String(payload.localId || "");
  const roomId = String(payload.roomId || payload.conversation || "global");
  const conversation = String(payload.conversation || roomId);
  const body = String(payload.body || "");
  const messageType = String(payload.messageType || "text");
  const fileName = String(payload.fileName || "");
  const filePath = String(payload.filePath || "");
  const messageId = `server-${Date.now()}-${Math.random().toString(16).slice(2)}`;
  const timeText = String(payload.timeText || nowTimeText());
  if (!canAccessGroupRoom(client, roomId)) {
    sendGroupAccessDenied(socket, roomId);
    return;
  }
  console.log(`[${client.displayName}] -> [${roomId}] ${messageType} message`);

  joinRoom(socket, roomId);

  sendJson(socket, {
    type: "chat.ack",
    localId,
    messageId,
    status: "success",
    serverTime: new Date().toISOString()
  });

  const chatMessage = {
    type: "chat.message",
    messageId,
    localId,
    conversation,
    roomId,
    sender: String(payload.sender || client.displayName),
    senderId: String(payload.senderId || client.userId),
    body,
    messageType,
    fileName,
    filePath,
    timeText
  };

  appendRoomHistory(roomId, chatMessage);
  broadcastToRoom(roomId, chatMessage, socket);
}

function handleTyping(socket, payload) {
  const client = clients.get(socket);
  if (!client) {
    return;
  }

  const roomId = String(payload.roomId || payload.conversation || "global");
  const conversation = String(payload.conversation || roomId);
  if (!canAccessGroupRoom(client, roomId)) {
    sendGroupAccessDenied(socket, roomId);
    return;
  }
  joinRoom(socket, roomId);

  const typingPayload = {
    type: "chat.typing",
    roomId,
    conversation,
    senderId: String(payload.senderId || client.userId),
    sender: String(payload.sender || client.displayName)
  };

  broadcastToRoom(roomId, typingPayload, socket);
}

function handleReadReceipt(socket, payload) {
  const client = clients.get(socket);
  if (!client) {
    return;
  }

  const roomId = String(payload.roomId || payload.conversation || "global");
  const conversation = String(payload.conversation || roomId);
  const messageId = String(payload.messageId || "");
  if (!messageId) {
    return;
  }
  if (!canAccessGroupRoom(client, roomId)) {
    sendGroupAccessDenied(socket, roomId);
    return;
  }

  joinRoom(socket, roomId);

  const readPayload = {
    type: "chat.read",
    roomId,
    conversation,
    messageId,
    readerId: String(payload.readerId || client.userId),
    reader: String(payload.reader || client.displayName),
    readAt: String(payload.readAt || nowTimeText())
  };

  appendRoomHistory(roomId, readPayload);
  broadcastToRoom(roomId, readPayload, socket);
}

function handleDelivered(socket, payload) {
  const client = clients.get(socket);
  if (!client) {
    return;
  }

  const roomId = String(payload.roomId || payload.conversation || "global");
  const conversation = String(payload.conversation || roomId);
  const localId = String(payload.localId || "");
  const messageId = String(payload.messageId || "");
  if (!messageId) {
    return;
  }
  if (!canAccessGroupRoom(client, roomId)) {
    sendGroupAccessDenied(socket, roomId);
    return;
  }

  joinRoom(socket, roomId);

  const deliveredPayload = {
    type: "chat.delivered",
    roomId,
    conversation,
    localId,
    messageId,
    recipientId: String(payload.recipientId || client.userId),
    deliveredAt: String(payload.deliveredAt || nowTimeText())
  };

  console.log(
    `[${client.displayName}] delivered ${messageId} in ${roomId} localId=${localId || "(none)"}`
  );
  appendRoomHistory(roomId, deliveredPayload);
  broadcastToRoom(roomId, deliveredPayload, socket);
}

function handleRecall(socket, payload) {
  const client = clients.get(socket);
  if (!client) {
    return;
  }

  const roomId = String(payload.roomId || payload.conversation || "global");
  const conversation = String(payload.conversation || roomId);
  const localId = String(payload.localId || "");
  const messageId = String(payload.messageId || "");
  const senderId = String(payload.senderId || client.userId);

  if ((!localId && !messageId) || senderId !== client.userId) {
    return;
  }
  if (!canAccessGroupRoom(client, roomId)) {
    sendGroupAccessDenied(socket, roomId);
    return;
  }

  joinRoom(socket, roomId);

  const recallPayload = {
    type: "chat.recall",
    roomId,
    conversation,
    localId,
    messageId,
    senderId
  };

  console.log(
    `[${client.displayName}] recalled message in ${roomId} localId=${localId || "(none)"} messageId=${messageId || "(none)"}`
  );
  appendRoomHistory(roomId, recallPayload);
  broadcastToRoom(roomId, recallPayload, socket);
  sendJson(socket, recallPayload);
}

function handleRoomHistoryRequest(socket, payload) {
  const roomId = String(payload.roomId || payload.conversation || "global");
  const client = clients.get(socket);
  if (!canAccessGroupRoom(client, roomId)) {
    sendGroupAccessDenied(socket, roomId);
    return;
  }
  sendJson(socket, {
    type: "room.history",
    roomId,
    sessionKey: roomSessionKey(roomId),
    messages: roomHistory(roomId)
  });
}

function handleGroupMembership(socket, payload) {
  const client = clients.get(socket);
  if (!client) {
    return;
  }

  const roomId = String(payload.roomId || payload.conversation || "global");
  const conversation = String(payload.conversation || roomId);
  const action = String(payload.action || "");
  const memberUserIds = Array.isArray(payload.memberUserIds)
    ? payload.memberUserIds.map((value) => String(value || "")).filter(Boolean)
    : [];
  const currentMemberUserIds = Array.isArray(payload.currentMemberUserIds)
    ? payload.currentMemberUserIds.map((value) => String(value || "")).filter(Boolean)
    : [];

  if (!conversation || !action || memberUserIds.length === 0) {
    return;
  }

  const membershipPayload = {
    type: "group.membership",
    roomId,
    conversation,
    action,
    memberUserIds,
    currentMemberUserIds,
    actorUserId: String(payload.actorUserId || client.userId),
    actorDisplayName: String(payload.actorDisplayName || client.displayName)
  };

  if (isGroupRoom(roomId)) {
    if (action === "dissolved") {
      groupMembersByRoom.delete(roomId);
    } else {
      const members = groupMembers(roomId);
      members.clear();
      for (const userId of currentMemberUserIds) {
        if (userId) {
          members.add(userId);
        }
      }
      for (const userId of memberUserIds) {
        if (action === "added" && userId) {
          members.add(userId);
        }
        if (action === "removed") {
          members.delete(userId);
        }
      }
      if (members.size === 0) {
        groupMembersByRoom.delete(roomId);
      }
    }
  }

  if (action === "added") {
    for (const [memberSocket, memberClient] of clients.entries()) {
      if (memberUserIds.includes(memberClient.userId)) {
        joinRoom(memberSocket, roomId);
      }
    }
  }
  appendRoomHistory(roomId, membershipPayload);
  broadcastToRoom(roomId, membershipPayload, null);

  if (action === "removed" || action === "dissolved") {
    for (const [memberSocket, memberClient] of clients.entries()) {
      if (memberUserIds.includes(memberClient.userId)) {
        const memberRooms = rooms.get(roomId);
        if (memberRooms) {
          memberRooms.delete(memberSocket);
          if (memberRooms.size === 0) {
            rooms.delete(roomId);
          }
        }
        memberClient.rooms.delete(roomId);
      }
    }
  }
}

function handlePing(socket, payload) {
  sendJson(socket, {
    type: "pong",
    requestId: payload.requestId || "",
    serverTime: new Date().toISOString()
  });
}

function handleMessage(socket, rawMessage) {
  let payload;
  try {
    payload = JSON.parse(rawMessage);
  } catch (error) {
    sendJson(socket, {
      type: "error",
      code: "invalid_json",
      message: "Message must be valid JSON."
    });
    return;
  }

  switch (payload.type) {
    case "hello":
      handleHello(socket, payload);
      break;
    case "room.join":
      handleJoin(socket, payload);
      break;
    case "room.leave":
      handleLeave(socket, payload);
      break;
    case "chat.message":
      handleChatMessage(socket, payload);
      break;
    case "chat.typing":
      handleTyping(socket, payload);
      break;
    case "chat.read":
      handleReadReceipt(socket, payload);
      break;
    case "chat.delivered":
      handleDelivered(socket, payload);
      break;
    case "chat.recall":
      handleRecall(socket, payload);
      break;
    case "room.history":
      handleRoomHistoryRequest(socket, payload);
      break;
    case "group.membership":
      handleGroupMembership(socket, payload);
      break;
    case "ping":
      handlePing(socket, payload);
      break;
    default:
      sendJson(socket, {
        type: "error",
        code: "unknown_type",
        message: `Unsupported message type: ${payload.type || "(missing)"}`
      });
      break;
  }
}

const server = new WebSocket.Server({ host: HOST, port: PORT });
loadRoomHistories();
loadRoomSessionKeys();

server.on("connection", (socket) => {
  const clientId = `client-${nextClientNumber++}`;
  clients.set(socket, {
    clientId,
    userId: clientId,
    displayName: clientId,
    rooms: new Set(["global"])
  });
  roomMembers("global").add(socket);
  console.log(`[${clientId}] connected`);

  sendJson(socket, {
    type: "server.welcome",
    clientId,
    message: "Connected to PulseIM WebSocket server."
  });
  sendOnlineSnapshot();

  socket.on("message", (rawMessage) => {
    handleMessage(socket, rawMessage.toString());
  });

  socket.on("close", () => {
    console.log(`[${clientId}] disconnected`);
    leaveAllRooms(socket);
    clients.delete(socket);
    sendOnlineSnapshot();
  });

  socket.on("error", (error) => {
    console.error(`[${clientId}] socket error:`, error.message);
  });
});

server.on("listening", () => {
  console.log(`PulseIM WebSocket server listening on ws://${HOST}:${PORT}`);
});

server.on("error", (error) => {
  console.error("WebSocket server error:", error.message);
  process.exitCode = 1;
});
