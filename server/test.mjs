// node test.mjs [ws://127.0.0.1:8790] : the rooms of a server that runs already
// (npx wrangler dev --port 8790). Needs Node 22 or newer.
const base = process.argv[2] || "ws://127.0.0.1:8790";
let bad = 0;
const check = (what, ok) => {
  console.log((ok ? "ok    " : "FAIL  ") + what);
  if (!ok) bad++;
};
const sleep = (ms) => new Promise((r) => setTimeout(r, ms));
const code = () => Array.from({ length: 6 }, () => "ABCDEFGHJKMNPQRSTUVWXYZ23456789"[Math.floor(Math.random() * 31)]).join("");

class Man {
  constructor(room, name, mode = "join", v = 1) {
    this.got = [];
    this.ws = new WebSocket(`${base}/room/${room}`);
    this.ws.binaryType = "arraybuffer";
    this.ws.onmessage = (e) => this.got.push(typeof e.data === "string" ? JSON.parse(e.data) : new Uint8Array(e.data));
    this.closed = new Promise((r) => (this.ws.onclose = (e) => r(e.code)));
    this.ws.onopen = () => this.send({ t: "join", v, name, mode });
  }
  send(m) {
    this.ws.send(m instanceof Uint8Array ? m : JSON.stringify(m));
  }
  // the next message of a kind; what comes before it stays
  async next(t, ms = 3000) {
    for (const end = Date.now() + ms; Date.now() < end; await sleep(5)) {
      const i = this.got.findIndex((m) => (t === "binary" ? m instanceof Uint8Array : m.t === t));
      if (i >= 0) return this.got.splice(i, 1)[0];
    }
    return null;
  }
}

const parts = {
  async talking() {
    const room = code();
    const a = new Man(room, "  Ala\u202e\u0007 ", "new");
    const hi = await a.next("hi");
    check("the first one has the song", hi?.first && hi.peers.length === 0);
    const b = new Man(room, "Bartek");
    const hb = await b.next("hi");
    check("the second one doesn't, and sees a clean name", !hb.first && hb.peers.length === 1 && hb.peers[0].name === "Ala");
    check("the first one hears of it", (await a.next("in"))?.name === "Bartek" && (await a.next("want"))?.from === hb.id);
    b.send({ t: "op", n: 1, p: { x: 1 } });
    a.send({ t: "op", n: 1, p: { x: 2 } });
    check("no edits without the song", (await b.next("op"))?.p.x === 2 && (await a.next("op")).from === hi.id);
    a.send(new Uint8Array([1, hb.id, 7, 8, 9]));
    const song = await b.next("binary");
    check("the song goes to the one who needs it", song?.length === 5 && song[0] === 1 && song[1] === hi.id && song[4] === 9);
    b.send({ t: "ready" });
    for (let i = 0; i < 50; i++) (i % 2 ? a : b).send({ t: "op", n: i, p: {} });
    await sleep(400);
    const seqs = (m) => m.got.filter((x) => x.t === "op").map((x) => x.seq);
    check("everybody gets the edits in one order", seqs(a).length === 50 && seqs(a).join() === seqs(b).join() && seqs(a).every((x, i, l) => !i || x > l[i - 1]));
    a.send({ t: "at", s: 1.5, from: 99 });
    check("places go to the others only", (await b.next("at"))?.from === hi.id && !a.got.some((m) => m.t === "at"));
    b.send({ t: "get", to: hi.id, at: 0, len: 5 });
    check("get", (await a.next("get"))?.from === hb.id);
    a.send({ t: "none", to: hb.id });
    check("none", (await b.next("none"))?.from === hi.id);
    a.ws.send("{broken");
    a.ws.send("null");
    a.send({ t: "what" });
    b.ws.close();
    check("leaving", (await a.next("out"))?.id === hb.id);
    a.ws.close();
  },
  async doors() {
    const room = code();
    const x = new Man(room, "x");
    check("nobody there", (await x.next("no"))?.why === "nobody" && (await x.closed) >= 4000);
    const old = new Man(room, "x", "new", 0);
    check("another version", (await old.next("no"))?.why === "version");
    const back = new Man(room, "x", "back");
    check("back in an empty room", (await back.next("hi"))?.first);
    const taken = new Man(room, "y", "new");
    check("a code that is taken", (await taken.next("no"))?.why === "taken");
    const all = [];
    for (let i = 0; i < 7; i++) all.push(new Man(room, "p" + i));
    const his = await Promise.all(all.map((m) => m.next("hi")));
    check("eight people with numbers of their own", new Set(his.map((h) => h?.id)).size === 7);
    const ninth = new Man(room, "z");
    check("no place for a ninth", (await ninth.next("no"))?.why === "full");
    for (const m of [back, ...all]) m.ws.close();
  },
  async handover() {
    const room = code();
    const a = new Man(room, "a", "new");
    const ha = await a.next("hi");
    const b = new Man(room, "b");
    const hb = await b.next("hi");
    await a.next("want");
    b.send({ t: "ready" });
    const c = new Man(room, "c");
    const hc = await c.next("hi");
    check("the oldest one is asked first", (await a.next("want"))?.from === hc.id && !b.got.some((m) => m.t === "want"));
    c.send({ t: "again" });
    check("then the next one", (await b.next("want"))?.from === hc.id);
    b.ws.close();
    check("the one asked leaves: back to the first", (await a.next("want"))?.from === hc.id);
    a.ws.close();
    check("nobody has the song any more", (await c.next("no"))?.why === "nobody" && ha.id !== hb.id);
  },
  async flood() {
    const a = new Man(code(), "a", "new");
    await a.next("hi");
    for (let i = 0; i < 600; i++) a.send({ t: "at", s: i });
    check("too many messages close the connection", (await Promise.race([a.closed, sleep(4000)])) === 4008);
  },
  async web() {
    const http = base.replace(/^ws/, "http");
    check("a web page", (await fetch(http + "/")).status === 200 && (await fetch(http + "/room/ABCDEF")).status === 426);
  },
};
await Promise.all(Object.values(parts).map((f) => f()));
console.log(bad ? `${bad} bad` : "all good");
process.exit(bad ? 1 : 0);
