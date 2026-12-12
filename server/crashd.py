#!/usr/bin/env python3
"""crashd.py -- receives the crash reports players choose to send (docs/CRASHREPORTS.md). Python 3 standard library only.

  crashd.py serve [--port 8740] [--bind 127.0.0.1] [--dir reports] [--per-hour 30]
      POST /v1/report: a plain-text body of at most 256 KB that starts with "coop crash report 1" is stored as
      <dir>/<game>/YYYY-MM-DD/HHMMSS-<sha8>.txt (game: iii, vc, sa or other, from the report's "game:" line) and answered "ok <id>". Nothing about the sender is stored or logged: not the
      address (it only keys an in-memory hourly limit, as a salted hash that changes each start), not the headers.
      Run it behind a TLS proxy (Caddy, nginx) on a public name; it binds to localhost by default.
  crashd.py top [--dir reports] [--days 30]
      The crashes grouped by game, where they happened (the first "CRASH ... at X" line) and plugin version, most first.
"""
import argparse, collections, datetime, hashlib, http.server, os, re, secrets, sys, threading, time

HEAD = b"coop crash report 1"
MAX_BODY = 256 * 1024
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
        self.reply(200 if self.path == "/v1/health" else 404, "ok" if self.path == "/v1/health" else "not found")

    def do_POST(self):
        if self.path != "/v1/report":
            return self.reply(404, "not found")
        try:
            size = int(self.headers.get("Content-Length", "-1"))
        except ValueError:
            size = -1
        if size < 0 or size > MAX_BODY:
            return self.reply(413, "too big or no length")
        # behind a proxy the sender is the last X-Forwarded-For entry: the proxy appends it (the first ones are the sender's own)
        sender = (self.headers.get("X-Forwarded-For") or self.client_address[0]).split(",")[-1].strip()
        if not self.server.limits.allow(sender):
            return self.reply(429, "too many reports, try later")
        body = self.rfile.read(size)
        if not body.startswith(HEAD):
            return self.reply(400, "not a crash report")
        text = body.decode("utf-8", "replace").replace("\r\n", "\n")
        now = datetime.datetime.now(datetime.timezone.utc)
        rid = now.strftime("%Y%m%d-%H%M%S-") + hashlib.sha256(body).hexdigest()[:8]
        day = os.path.join(self.server.dir, game_of(text), now.strftime("%Y-%m-%d"))
        os.makedirs(day, exist_ok=True)
        with open(os.path.join(day, rid[9:] + ".txt"), "w", encoding="utf-8") as f:
            f.write("received: %s\n" % now.strftime("%Y-%m-%d %H:%M:%S UTC"))
            f.write(text)
        self.reply(200, "ok " + rid)


def serve(a):
    srv = http.server.ThreadingHTTPServer((a.bind, a.port), Handler)
    srv.dir, srv.limits = a.dir, Limits(a.per_hour)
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


def main():
    p = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    sub = p.add_subparsers(dest="cmd", required=True)
    s = sub.add_parser("serve")
    s.add_argument("--port", type=int, default=8740)
    s.add_argument("--bind", default="127.0.0.1")
    s.add_argument("--dir", default="reports")
    s.add_argument("--per-hour", type=int, default=30)
    t = sub.add_parser("top")
    t.add_argument("--dir", default="reports")
    t.add_argument("--days", type=int, default=30)
    a = p.parse_args()
    serve(a) if a.cmd == "serve" else top(a)


if __name__ == "__main__":
    sys.exit(main())
