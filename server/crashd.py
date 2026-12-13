#!/usr/bin/env python3
"""crashd.py -- receives the crash reports players choose to send (docs/CRASHREPORTS.md). Python 3 standard library only.

  crashd.py serve [--port 8740] [--bind 127.0.0.1] [--dir reports] [--per-hour 30] [--signal-per-hour 120]
      POST /v1/report: a plain-text body of at most 256 KB that starts with "coop crash report 1" is stored as
      <dir>/<game>/YYYY-MM-DD/HHMMSS-<sha8>.txt (game: iii, vc, sa or other, from the report's "game:" line) and answered "ok <id>". Nothing about the sender is stored or logged: not the
      address (it only keys an in-memory hourly limit, as a salted hash that changes each start), not the headers.
      A bug report (REPORT BUG in the game's CO-OP menu) starts with "coop bug report 1", may be 1000 KB and counts against the same
      limit; it is stored as <dir>/bugs/<id>/<game>-<side>.txt (id: the report's "bug:" line, 16 hex digits; side: host, guest or alone),
      so the two games of one link that report the same moment land in one folder.
      POST /v1/signal/<topic> (topic: 32 hex digits): one printable line of at most 100 bytes (a guest joining by invite code posts
      "punch a.b.c.d:port", its public address), answered "ok"; GET /v1/signal/<topic>?after=N holds up to 25 s until the topic has a
      line newer than N and answers "seq M" (the newest), then "<seq> <line>" per newer line. Lines live 2 minutes in memory only, at most
      8 per topic and 10000 topics; posts count against their own hourly limit (--signal-per-hour).
      Run it behind a TLS proxy (Caddy, nginx) on a public name; it binds to localhost by default.
  crashd.py top [--dir reports] [--days 30]
      The crashes grouped by game, where they happened (the first "CRASH ... at X" line) and plugin version, most first.
  crashd.py bugs [--dir reports] [--days 30]
      The bug reports, newest first: id, when, which games and sides sent their log, and the player's note.
"""
import argparse, collections, datetime, hashlib, http.server, os, re, secrets, sys, threading, time

HEAD = b"coop crash report 1"
MAX_BODY = 256 * 1024
BUG_HEAD = b"coop bug report 1"
BUG_MAX_BODY = 1000 * 1024
SALT = secrets.token_bytes(16)


def game_of(text):
    m = re.search(r"^game: (.*)$", text, re.M)
    name = m.group(1) if m else ""
    for key, slug in (("Vice City", "vc"), ("San Andreas", "sa"), ("III", "iii")):
        if key in name:
            return slug
    return "other"


class Limits:
    def __init__(self, per_hour):
        self.per_hour, self.hits, self.lock = per_hour, collections.defaultdict(list), threading.Lock()

    def allow(self, ip):
        key = hashlib.sha256(SALT + ip.encode()).digest()[:8]
        now = time.monotonic()
        with self.lock:
            recent = [t for t in self.hits[key] if now - t < 3600]
            if len(self.hits) > 100000:  # a flood of sources: forget them all rather than grow
                self.hits.clear()
            ok = len(recent) < self.per_hour
            if ok:
                recent.append(now)
            self.hits[key] = recent
            return ok


SIGNAL_TOPIC = re.compile(r"^/v1/signal/([0-9a-f]{32})(?:\?after=(\d+))?$")
SIGNAL_LINE = 100
SIGNAL_KEEP = 120
SIGNAL_PER_TOPIC = 8
SIGNAL_TOPICS = 10000
SIGNAL_WAIT = 25


class Signals:
    """The invite code's meeting point: per topic, the last few lines posted, each with a sequence number."""

    def __init__(self):
        self.cond, self.seq, self.topics = threading.Condition(), 0, {}

    def expire(self, now):
        for topic in list(self.topics):
            lines = [x for x in self.topics[topic] if now - x[2] < SIGNAL_KEEP]
            if lines:
                self.topics[topic] = lines
            else:
                del self.topics[topic]

    def post(self, topic, line):
        with self.cond:
            now = time.monotonic()
            self.expire(now)
            if topic not in self.topics and len(self.topics) >= SIGNAL_TOPICS:
                return False
            self.seq += 1
            self.topics.setdefault(topic, []).append((self.seq, line, now))
            self.topics[topic] = self.topics[topic][-SIGNAL_PER_TOPIC:]
            self.cond.notify_all()
            return True

    def wait(self, topic, after, timeout):
        end = time.monotonic() + timeout
        with self.cond:
            while True:
                now = time.monotonic()
                self.expire(now)
                lines = [x for x in self.topics.get(topic, []) if x[0] > after]
                if lines or now >= end:
                    break
                self.cond.wait(end - now)
            return max([after] + [x[0] for x in lines]), [(x[0], x[1]) for x in lines]


class Handler(http.server.BaseHTTPRequestHandler):
    server_version = "crashd/1"
    sys_version = ""

    def log_message(self, fmt, *args):  # the default logs the sender's address: never
        pass

    def reply(self, code, text):
        body = (text + "\n").encode()
        self.send_response(code)
        self.send_header("Content-Type", "text/plain; charset=utf-8")
        self.send_header("Content-Length", str(len(body)))
        self.end_headers()
        self.wfile.write(body)

    def do_GET(self):
        m = SIGNAL_TOPIC.match(self.path)
        if m:
            seq, lines = self.server.signals.wait(m.group(1), int(m.group(2) or 0), SIGNAL_WAIT)
            return self.reply(200, "\n".join(["seq %d" % seq] + ["%d %s" % x for x in lines]))
        self.reply(200 if self.path == "/v1/health" else 404, "ok" if self.path == "/v1/health" else "not found")

    def sender(self):
        # behind a proxy the sender is the last X-Forwarded-For entry: the proxy appends it (the first ones are the sender's own)
        return (self.headers.get("X-Forwarded-For") or self.client_address[0]).split(",")[-1].strip()

    def post_signal(self, topic):
        try:
            size = int(self.headers.get("Content-Length", "-1"))
        except ValueError:
            size = -1
        if size < 1 or size > SIGNAL_LINE:
            return self.reply(413, "one line of at most %d bytes" % SIGNAL_LINE)
        if not self.server.signal_limits.allow(self.sender()):
            return self.reply(429, "too many, try later")
        line = self.rfile.read(size).decode("ascii", "replace").strip()
        if not line or "\n" in line or not line.isprintable():
            return self.reply(400, "not one printable line")
        if not self.server.signals.post(topic, line):
            return self.reply(503, "busy, try later")
        self.reply(200, "ok")

    def do_POST(self):
        m = SIGNAL_TOPIC.match(self.path)
        if m and not m.group(2):
            return self.post_signal(m.group(1))
        if self.path != "/v1/report":
            return self.reply(404, "not found")
        try:
            size = int(self.headers.get("Content-Length", "-1"))
        except ValueError:
            size = -1
        if size < 0 or size > BUG_MAX_BODY:
            return self.reply(413, "too big or no length")
        if not self.server.limits.allow(self.sender()):
            return self.reply(429, "too many reports, try later")
        body = self.rfile.read(size)
        bug = body.startswith(BUG_HEAD)
        if not bug and not body.startswith(HEAD):
            return self.reply(400, "not a crash report")
        if not bug and size > MAX_BODY:
            return self.reply(413, "too big or no length")
        text = body.decode("utf-8", "replace").replace("\r\n", "\n")
        now = datetime.datetime.now(datetime.timezone.utc)
        if bug:
            return self.store_bug(text, now)
        rid = now.strftime("%Y%m%d-%H%M%S-") + hashlib.sha256(body).hexdigest()[:8]
        day = os.path.join(self.server.dir, game_of(text), now.strftime("%Y-%m-%d"))
        os.makedirs(day, exist_ok=True)
        with open(os.path.join(day, rid[9:] + ".txt"), "w", encoding="utf-8") as f:
            f.write("received: %s\n" % now.strftime("%Y-%m-%d %H:%M:%S UTC"))
            f.write(text)
        self.reply(200, "ok " + rid)

    def store_bug(self, text, now):
        bid = re.search(r"^bug: ([0-9a-f]{16})$", text, re.M)
        side = re.search(r"^side: (host|guest|alone)$", text, re.M)
        if not bid or not side:
            return self.reply(400, "not a bug report")
        folder = os.path.join(self.server.dir, "bugs", bid.group(1))
        os.makedirs(folder, exist_ok=True)
        # a second report of the same game and side (sent again) keeps the first
        name = "%s-%s" % (game_of(text), side.group(1))
        path = os.path.join(folder, name + ".txt")
        n = 1
        while os.path.exists(path):
            n += 1
            path = os.path.join(folder, "%s-%d.txt" % (name, n))
        with open(path, "w", encoding="utf-8") as f:
            f.write("received: %s\n" % now.strftime("%Y-%m-%d %H:%M:%S UTC"))
            f.write(text)
        self.reply(200, "ok " + bid.group(1))


def serve(a):
    srv = http.server.ThreadingHTTPServer((a.bind, a.port), Handler)
    srv.dir, srv.limits = a.dir, Limits(a.per_hour)
    srv.signals, srv.signal_limits = Signals(), Limits(a.signal_per_hour)
    srv.daemon_threads = True
    os.makedirs(a.dir, exist_ok=True)
    print("crashd: %s:%d, reports in %s" % (a.bind, a.port, os.path.abspath(a.dir)), flush=True)
    srv.serve_forever()


def top(a):
    since = datetime.date.today() - datetime.timedelta(days=a.days)
    groups = collections.Counter()
    example = {}
    days = []
    for game in sorted(os.listdir(a.dir)) if os.path.isdir(a.dir) else []:
        for day in sorted(os.listdir(os.path.join(a.dir, game))) if os.path.isdir(os.path.join(a.dir, game)) else []:
            try:
                if datetime.date.fromisoformat(day) >= since:
                    days.append((game, os.path.join(a.dir, game, day)))
            except ValueError:
                pass
    for game, folder in days:
        for name in sorted(os.listdir(folder)):
            path = os.path.join(folder, name)
            text = open(path, encoding="utf-8", errors="replace").read()
            at = re.search(r"\[COOP\] CRASH \S+ at ([0-9a-fA-F]+)", text)
            end = re.search(r"^end: (.*)$", text, re.M)
            plugin = re.search(r"^plugin: version (\S+?),", text, re.M)
            key = (game, at.group(1) if at else "(%s)" % (end.group(1) if end else "?"), plugin.group(1) if plugin else "?")
            groups[key] += 1
            example[key] = path
    for key, n in groups.most_common():
        print("%5d  %-5s at %-12s version %-10s e.g. %s" % (n, key[0], key[1], key[2], example[key]))


def bugs(a):
    folder = os.path.join(a.dir, "bugs")
    since = time.time() - a.days * 86400
    rows = []
    for bid in os.listdir(folder) if os.path.isdir(folder) else []:
        path = os.path.join(folder, bid)
        files = sorted(f for f in os.listdir(path) if f.endswith(".txt")) if os.path.isdir(path) else []
        if not files:
            continue
        first = min(os.path.getmtime(os.path.join(path, f)) for f in files)
        if first < since:
            continue
        note = ""
        for f in files:
            text = open(os.path.join(path, f), encoding="utf-8", errors="replace").read()
            m = re.search(r"^--- the player's note\n(.*?)\n---", text, re.M | re.S)
            if m:
                note = m.group(1).replace("\n", " ")
        rows.append((first, bid, files, note))
    for first, bid, files, note in sorted(rows, reverse=True):
        when = datetime.datetime.fromtimestamp(first, datetime.timezone.utc).strftime("%Y-%m-%d %H:%M")
        print("%s  %s  %-28s %s" % (bid, when, " ".join(f[:-4] for f in files), note[:100]))


def main():
    p = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    sub = p.add_subparsers(dest="cmd", required=True)
    s = sub.add_parser("serve")
    s.add_argument("--port", type=int, default=8740)
    s.add_argument("--bind", default="127.0.0.1")
    s.add_argument("--dir", default="reports")
    s.add_argument("--per-hour", type=int, default=30)
    s.add_argument("--signal-per-hour", type=int, default=120)
    t = sub.add_parser("top")
    t.add_argument("--dir", default="reports")
    t.add_argument("--days", type=int, default=30)
    b = sub.add_parser("bugs")
    b.add_argument("--dir", default="reports")
    b.add_argument("--days", type=int, default=30)
    a = p.parse_args()
    {"serve": serve, "top": top, "bugs": bugs}[a.cmd](a)


if __name__ == "__main__":
    sys.exit(main())
