// Rooms for charting together in the Res Extensa Editor.
//
// A room is one Durable Object that passes messages between the editors in it.
// It puts the edits in one order and sends them to everybody; the song itself
// is only on the computers of the people in the room: a newcomer gets it, music
// included, from somebody who is there already. Nothing is stored here, and an
// empty room is gone.
//
// Text messages are JSON:
//   editor -> room
//     { t: "join", v, name, mode }   first message; mode: "new" (a code nobody
//                                    uses), "join" (somebody has to be there),
//                                    "back" (the connection was lost)
//     { t: "ready" }                 it has the song now
//     { t: "again" }                 the song didn't come, ask somebody else
//     { t: "op", n, p }              an edit, goes to everybody, the sender too
//     { t: "at", ... }               where somebody is, goes to the others
//     { t: "get" | "none", to, ... } goes to one of them
//   room -> editor
//     { t: "hi", id, first, peers: [{ id, name }] }
//     { t: "no", why }               and the connection is closed
//     { t: "in", id, name }, { t: "out", id }
//     { t: "want", from }            send the song to this one
//   op, at, get and none arrive with `from`, op also with `seq`.
// Binary messages: a byte that says what it is, a byte for whom (when it
// arrives: from whom), and the data.

const VERSION = 1;
const MAX_PEOPLE = 8;
const MAX_TEXT = 4 * 1024 * 1024;
const MAX_BINARY = 8 * 1024 * 1024;
// messages a second for one editor, and how many at once
const RATE = 40;
const BURST = 400;

const cleanName = (v) =>
  String(v ?? "")
    .replace(/[\u0000-\u001f\u007f\u200b-\u200f\u2028-\u202e\u2066-\u2069]/g, "")
    .trim()
    .slice(0, 24) || "?";

export class Room {
  constructor(ctx) {
    this.ctx = ctx;
    this.seq = 0;
    this.rates = new Map(); // ws -> { left, at }
  }

  async fetch() {
    if (this.ctx.getWebSockets().length >= MAX_PEOPLE * 4) return new Response("full", { status: 503 });
    const [client, server] = Object.values(new WebSocketPair());
    // hibernation: a quiet room costs nothing
    this.ctx.acceptWebSocket(server);
    server.serializeAttachment({ id: 0 });
    return new Response(null, { status: 101, webSocket: client });
  }

  info(ws) {
    return ws.deserializeAttachment() || { id: 0 };
  }

  // everybody who has joined, in the order they came
  people() {
    return this.ctx
      .getWebSockets()
      .filter((ws) => ws.readyState === 1)
      .map((ws) => ({ ws, ...this.info(ws) }))
      .filter((p) => p.id)
      .sort((a, b) => a.since - b.since || a.id - b.id);
  }

  send(ws, m) {
    try {
      ws.send(typeof m === "string" || m instanceof Uint8Array ? m : JSON.stringify(m));
    } catch {
      // it is closing, webSocketClose follows
    }
  }

  refuse(ws, why) {
    this.send(ws, { t: "no", why });
    ws.close(4000, why);
  }

  allowed(ws, now) {
    const r = this.rates.get(ws) || { left: BURST, at: now };
    r.left = Math.min(BURST, r.left + ((now - r.at) / 1000) * RATE) - 1;
    r.at = now;
    this.rates.set(ws, r);
    return r.left >= 0;
  }

  // asks somebody who has the song to send it to `id`
  want(id, not = 0) {
    const have = this.people().filter((p) => p.ready && p.id !== id);
    const from = have.find((p) => p.id !== not) || have[0];
    if (!from) return false;
    const who = this.people().find((p) => p.id === id);
    if (who) this.keep(who.ws, { asked: from.id });
    this.send(from.ws, { t: "want", from: id });
    return true;
  }

  keep(ws, change) {
    ws.serializeAttachment({ ...this.info(ws), ...change });
  }

  join(ws, m) {
    if (m.v !== VERSION) return this.refuse(ws, "version");
    const people = this.people();
    if (people.length >= MAX_PEOPLE) return this.refuse(ws, "full");
    if (m.mode === "new" && people.length) return this.refuse(ws, "taken");
    const first = !people.some((p) => p.ready);
    if (first && m.mode !== "new" && m.mode !== "back") return this.refuse(ws, "nobody");
    // numbers go round, so one that has just left isn't mistaken for the next
    const used = new Set(people.map((p) => p.id));
    let id = (Math.max(this.last || 0, 0, ...used) % 250) + 1;
    while (used.has(id)) id = (id % 250) + 1;
    this.last = id;
    const name = cleanName(m.name);
    ws.serializeAttachment({ id, name, ready: first, since: Date.now() });
    this.send(ws, { t: "hi", id, first, peers: people.map((p) => ({ id: p.id, name: p.name })) });
    for (const p of people) this.send(p.ws, { t: "in", id, name });
    if (!first) this.want(id);
  }

  async webSocketMessage(ws, raw) {
    if (!this.allowed(ws, Date.now())) return ws.close(4008, "too many messages");
    const me = this.info(ws);
    if (typeof raw !== "string") {
      const data = new Uint8Array(raw);
      if (!me.id || data.length < 2 || data.length > MAX_BINARY) return;
      const to = this.people().find((p) => p.id === data[1]);
      if (!to || !me.ready) return;
      data[1] = me.id;
      return this.send(to.ws, data);
    }
    if (raw.length > MAX_TEXT) return ws.close(4009, "too long");
    let m;
    try {
      m = JSON.parse(raw);
    } catch {
      return;
    }
    if (!m || typeof m !== "object") return;
    if (!me.id) {
      if (m.t === "join") this.join(ws, m);
      return;
    }
    switch (m.t) {
      case "ready":
        this.keep(ws, { ready: true });
        break;
      case "again":
        if (!me.ready) this.want(me.id, me.asked);
        break;
      case "op": {
        if (!me.ready) break;
        // Always growing, also after the room slept and forgot the last one
        this.seq = Math.max(this.seq + 1, Date.now());
        const text = JSON.stringify({ ...m, seq: this.seq, from: me.id });
        for (const p of this.people()) this.send(p.ws, text);
        break;
      }
      case "at": {
        const text = JSON.stringify({ ...m, from: me.id });
        for (const p of this.people()) if (p.id !== me.id) this.send(p.ws, text);
        break;
      }
      case "get":
      case "none": {
        const to = this.people().find((p) => p.id === m.to);
        if (to) this.send(to.ws, { ...m, from: me.id });
        break;
      }
    }
  }

  gone(ws) {
    this.rates.delete(ws);
    const me = this.info(ws);
    if (!me.id) return;
    ws.serializeAttachment({ id: 0 });
    const people = this.people().filter((p) => p.ws !== ws);
    for (const p of people) this.send(p.ws, { t: "out", id: me.id });
    // those who waited for its song get it from somebody else
    for (const p of people)
      if (!p.ready && p.asked === me.id && !this.want(p.id, me.id)) this.refuse(p.ws, "nobody");
  }

  async webSocketClose(ws, code) {
    this.gone(ws);
    try {
      ws.close(code === 1005 || code === 1006 ? 1000 : code, "");
    } catch {
      // closed already
    }
  }

  async webSocketError(ws) {
    this.gone(ws);
  }
}

export default {
  async fetch(request, env) {
    const m = new URL(request.url).pathname.match(/^\/room\/([A-Z0-9]{6})$/);
    if (!m) return new Response("Res Extensa Editor: rooms for charting together.\n");
    if (request.headers.get("Upgrade")?.toLowerCase() !== "websocket")
      return new Response("Open this room in the Res Extensa Editor.\n", { status: 426 });
    return env.ROOMS.get(env.ROOMS.idFromName(m[1])).fetch(request);
  },
};
