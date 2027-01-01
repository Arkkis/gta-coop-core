#!/usr/bin/env python3
"""crashd.py -- receives the crash reports players choose to send (docs/CRASHREPORTS.md). Python 3 standard library only.

  crashd.py serve [--port 8740] [--bind 127.0.0.1] [--dir reports] [--per-hour 30] [--signal-per-hour 120] [--invite-per-hour 60]
                  [--lookup-per-hour 30] [--max-mb 2000] [--max-files 2000] [--test-code XXXXXXXX]
                  [--password-file FILE]
      POST /v1/report: a plain-text body of at most 256 KB that starts with "coop crash report 1" is stored as
      <dir>/<game>/YYYY-MM-DD/HHMMSS-<sha8>.txt (game: iii, vc, sa, cod2, racer or other, from the report's "game:" line) and answered "ok <id>". Nothing about the sender is stored or logged: not the
      address (it only keys an in-memory hourly limit, as a salted hash that changes each start), not the headers.
      A bug report (REPORT BUG in the game's CO-OP menu) starts with "coop bug report 1", may be 1000 KB and counts against the same
      limit; it is stored as <dir>/bugs/<id>/<game>-<side>.txt (id: the report's "bug:" line, 16 hex digits; side: host, guest or alone),
      so the two games of one link that report the same moment land in one folder.
      When the reports hold --max-mb or --max-files together, new ones are refused (507) until somebody deletes old ones: the server never
      does. From 80 % on the view and the server's output say so.
      An upload is read to the disk piece by piece (at most 4 at a time per sender, 2 minutes each), and at most 300 connections are open.
      POST /v1/signal/<topic> (topic: 32 hex digits): one printable line of at most 100 bytes (a guest joining by invite code posts
      "punch a.b.c.d:port", its public address), answered "ok"; GET /v1/signal/<topic>?after=N holds up to 25 s until the topic has a
      line newer than N and answers "seq M" (the newest), then "<seq> <line>" per newer line. Lines live 2 minutes in memory only, at most
      8 per topic and 10000 topics; posts count against their own hourly limit (--signal-per-hour).
      One sender may hold 8 GETs at a time, all together 200 (429 or 503 beyond).
      POST /v1/invite: "<owner> <invite code>" (owner: 32 hex digits the host derives from its code's key; the code: the game's 20
      characters in four groups) gives that host a short code of 8 Crockford characters, answered "ok XXXXXXXX"; the same owner posting
      again keeps its short code and refreshes it (the long code may change: its public port moved). "<owner> -" drops it. A short code
      lives 5 minutes after its last post, in memory only, at most 10000; posts count against --invite-per-hour.
      GET /v1/invite/XXXXXXXX answers "code <invite code>" or 404; lookups count against --lookup-per-hour, so 40 bits are not guessed.
      --test-code (tests only): a new short code is this one while it is free.
      GET /view (crashview.py): the developer's pages with every report, its log and its mark, behind the password in --password-file;
      without the option or the file there is no such page (404).
      Run it behind a TLS proxy (Caddy, nginx) on a public name; it binds to localhost by default.
  crashd.py password --password-file FILE
      Asks for the view's password twice and writes its salted hash. It counts at once, and ends the sessions of the one before.
  crashd.py top [--dir reports] [--days 30]
      The crashes grouped by game, where they happened (the first "CRASH ... at X" line) and plugin version, most first.
  crashd.py bugs [--dir reports] [--days 30]
      The bug reports, newest first: id, when, which games and sides sent their log, and the player's note.
"""
import argparse, collections, datetime, getpass, hashlib, http.server, os, re, secrets, sys, tempfile, threading, time

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))  # python3 -I leaves this folder out
import crashview

HEAD = b"coop crash report 1"
MAX_BODY = 256 * 1024
BUG_HEAD = b"coop bug report 1"
BUG_MAX_BODY = 1000 * 1024
SALT = secrets.token_bytes(16)
VIEW = re.compile(r"/view(?:[/?]|$)")
VIEW_TRIES = 20  # logins an hour per sender
CONNECTIONS = 300  # each has a thread: together they must fit the container's 64 MB
UPLOADS_EACH = 4  # reports one sender may upload at the same time
UPLOADS = 60
BODY_SECONDS = 120  # a whole body, however slowly it drips in
PIECE = 64 * 1024
BUG_FILES = 16  # in one bug report's folder
NEARLY_FULL = 0.8


def game_of(text):
    m = re.search(r"^game: (.*)$", text, re.M)
    name = m.group(1) if m else ""
    for key, slug in (("sgh-talvijami-2027", "racer"), ("Vice City", "vc"), ("San Andreas", "sa"), ("III", "iii"), ("Call of Duty 2", "cod2")):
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
SIGNAL_HELD_EACH = 8  # one home may hold several games
SIGNAL_HELD = 200

CROCKFORD = "0123456789ABCDEFGHJKMNPQRSTVWXYZ"
INVITE_SHORT = re.compile(r"^/v1/invite/([0-9A-HJKMNP-TV-Z]{8})$")
INVITE_POST = re.compile(r"^([0-9a-f]{32}) ([0-9A-HJKMNP-TV-Z]{5}(?:-[0-9A-HJKMNP-TV-Z]{5}){3}|-)$")
INVITE_LINE = 64
INVITE_KEEP = 300
INVITE_CODES = 10000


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
            while True:  # only this topic is looked at: every post wakes every waiter
                now = time.monotonic()
                lines = [x for x in self.topics.get(topic, []) if x[0] > after and now - x[2] < SIGNAL_KEEP]
                if lines or now >= end:
                    break
                self.cond.wait(end - now)
            return max([after] + [x[0] for x in lines]), [(x[0], x[1]) for x in lines]


class Held:
    """Requests that take long (waiting signal GETs, uploads): each keeps a thread, so they are counted, per sender (a salted hash) and together."""

    def __init__(self, each, most):
        self.each, self.most = each, most
        self.lock, self.now, self.all = threading.Lock(), collections.Counter(), 0

    def enter(self, ip):
        """0, or the answer's code when there are too many."""
        key = hashlib.sha256(SALT + ip.encode()).digest()[:8]
        with self.lock:
            if self.now[key] >= self.each:
                return 429
            if self.all >= self.most:
                return 503
            self.now[key] += 1
            self.all += 1
            return 0

    def leave(self, ip):
        key = hashlib.sha256(SALT + ip.encode()).digest()[:8]
        with self.lock:
            self.all -= 1
            self.now[key] -= 1
            if not self.now[key]:
                del self.now[key]


class Room:
    """How much the reports hold on the disk, counted at the start and again each hour (somebody may have deleted some)."""

    def __init__(self, folder, most, most_files):
        self.lock, self.folder, self.most, self.most_files = threading.Lock(), folder, most, most_files
        self.used, self.files, self.at, self.said = 0, 0, None, False

    def full(self):
        """How full it is: 1 takes no more."""
        with self.lock:
            return max(self.used / self.most, self.files / self.most_files)

    def fits(self, size):
        return self.used + size <= self.most and self.files < self.most_files

    def take(self, size):
        with self.lock:
            now = time.monotonic()
            if self.at is None or now - self.at > 3600 or not self.fits(size) and now - self.at > 60:
                self.used, self.files, self.at = 0, 0, now
                for path, _, names in os.walk(self.folder):
                    for name in names:
                        try:
                            self.used += os.path.getsize(os.path.join(path, name))
                            self.files += 1
                        except OSError:
                            pass
            nearly = self.used > self.most * NEARLY_FULL or self.files > self.most_files * NEARLY_FULL
            if nearly and not self.said:
                print("crashd: the reports are nearly out of room: %d of %d MB, %d of %d files" % (
                    self.used // 1000000, self.most // 1000000, self.files, self.most_files), flush=True)
            self.said = nearly
            if not self.fits(size):
                return False
            self.used += size
            self.files += 1
            return True


class Invites:
    """The short codes: per short code its owner, the long code and when it was posted last; per owner its short code."""

    def __init__(self, test_code):
        self.lock, self.codes, self.owners, self.test_code = threading.Lock(), {}, {}, test_code

    def expire(self, now):
        for short, (owner, _, at) in list(self.codes.items()):
            if now - at >= INVITE_KEEP:
                del self.codes[short]
                self.owners.pop(owner, None)

    def post(self, owner, code):
        """The owner's short code (None: the table is full), or "" when code is "-" (dropped)."""
        with self.lock:
            now = time.monotonic()
            self.expire(now)
            short = self.owners.get(owner)
            if code == "-":
                if short:
                    del self.codes[short]
                    del self.owners[owner]
                return ""
            if short is None:
                if len(self.codes) >= INVITE_CODES:
                    return None
                short = self.test_code if self.test_code and self.test_code not in self.codes else None
                while short is None or short in self.codes:
                    short = "".join(secrets.choice(CROCKFORD) for _ in range(8))
                self.owners[owner] = short
            self.codes[short] = (owner, code, now)
            return short

    def find(self, short):
        with self.lock:
            self.expire(time.monotonic())
            entry = self.codes.get(short)
            return entry[1] if entry else None


class Handler(http.server.BaseHTTPRequestHandler):
    server_version = "crashd/1"
    sys_version = ""
    timeout = 30  # a sender that says nothing for so long is cut off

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
        if VIEW.match(self.path):
            return self.server.view.get(self)
        m = INVITE_SHORT.match(self.path)
        if m:
            if not self.server.lookup_limits.allow(self.sender()):
                return self.reply(429, "too many, try later")
            code = self.server.invites.find(m.group(1))
            return self.reply(200, "code " + code) if code else self.reply(404, "unknown code")
        m = SIGNAL_TOPIC.match(self.path)
        if m:
            sender = self.sender()
            full = self.server.held.enter(sender)
            if full:
                return self.reply(full, "too many waiting, try later")
            try:
                seq, lines = self.server.signals.wait(m.group(1), int(m.group(2) or 0), SIGNAL_WAIT)
            finally:
                self.server.held.leave(sender)
            return self.reply(200, "\n".join(["seq %d" % seq] + ["%d %s" % x for x in lines]))
        self.reply(200 if self.path == "/v1/health" else 404, "ok" if self.path == "/v1/health" else "not found")

    def sender(self):
        # behind a proxy the sender is the last X-Forwarded-For entry: the proxy appends it (the first ones are the sender's own)
        return crashview.source((self.headers.get("X-Forwarded-For") or self.client_address[0]).split(",")[-1].strip())

    def read_body(self, size, put, good=None):
        """The body, each piece to put(piece); False: it broke off, took too long, or good(its first bytes) said no."""
        end, first = time.monotonic() + BODY_SECONDS, b""
        while size > 0:
            piece = self.rfile.read1(min(size, PIECE))
            if not piece or time.monotonic() > end:
                return False
            if good:
                first += piece
                if len(first) >= len(HEAD) or len(piece) == size:
                    if not good(first):
                        return False
                    good = None
            put(piece)
            size -= len(piece)
        return True

    def read_line(self, size):
        pieces = []
        return b"".join(pieces).decode("ascii", "replace").strip() if self.read_body(size, pieces.append) else ""

    def post_signal(self, topic):
        try:
            size = int(self.headers.get("Content-Length", "-1"))
        except ValueError:
            size = -1
        if size < 1 or size > SIGNAL_LINE:
            return self.reply(413, "one line of at most %d bytes" % SIGNAL_LINE)
        if not self.server.signal_limits.allow(self.sender()):
            return self.reply(429, "too many, try later")
        line = self.read_line(size)
        if not line or "\n" in line or not line.isprintable():
            return self.reply(400, "not one printable line")
        if not self.server.signals.post(topic, line):
            return self.reply(503, "busy, try later")
        self.reply(200, "ok")

    def post_invite(self):
        try:
            size = int(self.headers.get("Content-Length", "-1"))
        except ValueError:
            size = -1
        if size < 1 or size > INVITE_LINE:
            return self.reply(413, "one line of at most %d bytes" % INVITE_LINE)
        if not self.server.invite_limits.allow(self.sender()):
            return self.reply(429, "too many, try later")
        m = INVITE_POST.match(self.read_line(size))
        if not m:
            return self.reply(400, "not an owner and an invite code")
        short = self.server.invites.post(m.group(1), m.group(2))
        if short is None:
            return self.reply(503, "busy, try later")
        self.reply(200, ("ok " + short) if short else "ok")

    def do_POST(self):
        if VIEW.match(self.path):
            return self.server.view.post(self)
        if self.path == "/v1/invite":
            return self.post_invite()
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
        sender = self.sender()
        full = self.server.uploads.enter(sender)
        if full:
            return self.reply(full, "too many at once, try later")
        try:
            with tempfile.TemporaryFile(dir=self.server.dir) as f:
                if not self.read_body(size, f.write, lambda first: first.startswith((HEAD, BUG_HEAD))):
                    return self.reply(400, "not a crash report")
                with self.server.storing:  # one at a time: only here is a whole report in memory
                    f.seek(0)
                    self.store(f.read())
        finally:
            self.server.uploads.leave(sender)

    def store(self, body):
        bug = body.startswith(BUG_HEAD)
        if not bug and not body.startswith(HEAD):
            return self.reply(400, "not a crash report")
        if not bug and len(body) > MAX_BODY:
            return self.reply(413, "too big or no length")
        text = body.decode("utf-8", "replace").replace("\r\n", "\n")
        now = datetime.datetime.now(datetime.timezone.utc)
        if bug:
            return self.store_bug(text, now)
        if not self.server.room.take(len(text.encode())):  # the size on the disk: a byte that is no UTF-8 takes three there
            return self.reply(507, "no room for more reports")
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
        if os.path.isdir(folder) and len(os.listdir(folder)) >= BUG_FILES:
            return self.reply(409, "this bug report has enough logs")
        if not self.server.room.take(len(text.encode())):
            return self.reply(507, "no room for more reports")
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


class Server(http.server.ThreadingHTTPServer):
    daemon_threads = True

    def __init__(self, *args):
        self.free = threading.BoundedSemaphore(CONNECTIONS)
        super().__init__(*args)

    def process_request(self, request, client_address):
        if not self.free.acquire(blocking=False):  # the proxy answers the sender for us
            return self.shutdown_request(request)
        try:
            super().process_request(request, client_address)
        except BaseException:  # no thread started: nobody else gives the place back
            self.free.release()
            raise

    def process_request_thread(self, request, client_address):
        try:
            super().process_request_thread(request, client_address)
        finally:
            self.free.release()

    def handle_error(self, request, client_address):  # the default prints the sender's address; a sender that left is no error
        if not isinstance(sys.exc_info()[1], OSError):
            print("crashd: a request failed: %r" % sys.exc_info()[1], file=sys.stderr, flush=True)


def serve(a):
    srv = Server((a.bind, a.port), Handler)
    srv.dir, srv.limits = a.dir, Limits(a.per_hour)
    srv.signals, srv.signal_limits = Signals(), Limits(a.signal_per_hour)
    srv.invites, srv.invite_limits, srv.lookup_limits = Invites(a.test_code), Limits(a.invite_per_hour), Limits(a.lookup_per_hour)
    srv.held, srv.uploads, srv.storing = Held(SIGNAL_HELD_EACH, SIGNAL_HELD), Held(UPLOADS_EACH, UPLOADS), threading.Lock()
    srv.room = Room(a.dir, a.max_mb * 1000000, a.max_files)
    srv.view = crashview.View(a.dir, a.password_file, Limits(VIEW_TRIES), srv.room)
    os.makedirs(a.dir, exist_ok=True)
    print("crashd: %s:%d, reports in %s" % (a.bind, a.port, os.path.abspath(a.dir)), flush=True)
    srv.serve_forever()


def password(a):
    first = getpass.getpass("New password for the view (at least %d characters): " % crashview.MIN_PASSWORD)
    if len(first) < crashview.MIN_PASSWORD:
        sys.exit("too short, nothing changed")
    if getpass.getpass("Again: ") != first:
        sys.exit("not the same, nothing changed")
    part = a.password_file + ".part"
    with open(os.open(part, os.O_WRONLY | os.O_CREAT | os.O_TRUNC, 0o600), "w", encoding="ascii") as f:
        f.write(crashview.make_hash(first) + "\n")
    os.replace(part, a.password_file)
    print("the view's password is set")


def show(text):
    """A stranger's text for the terminal: no control characters."""
    return crashview.clean(text).replace("\n", " ").replace("\t", " ")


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
        print("%5d  %-5s at %-12s version %-10s e.g. %s" % (n, key[0], show(key[1]), show(key[2]), example[key]))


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
        print("%s  %s  %-28s %s" % (bid, when, " ".join(f[:-4] for f in files), show(note[:100])))


def short_code(text):
    if not re.fullmatch(r"[0-9A-HJKMNP-TV-Z]{8}", text):
        raise argparse.ArgumentTypeError("8 Crockford characters, upper case")
    return text


def main():
    p = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    sub = p.add_subparsers(dest="cmd", required=True)
    s = sub.add_parser("serve")
    s.add_argument("--port", type=int, default=8740)
    s.add_argument("--bind", default="127.0.0.1")
    s.add_argument("--dir", default="reports")
    s.add_argument("--per-hour", type=int, default=30)
    s.add_argument("--signal-per-hour", type=int, default=120)
    s.add_argument("--invite-per-hour", type=int, default=60)
    s.add_argument("--lookup-per-hour", type=int, default=30)
    s.add_argument("--max-mb", type=int, default=2000)
    s.add_argument("--max-files", type=int, default=2000)
    s.add_argument("--test-code", type=short_code)
    s.add_argument("--password-file")
    w = sub.add_parser("password")
    w.add_argument("--password-file", required=True)
    t = sub.add_parser("top")
    t.add_argument("--dir", default="reports")
    t.add_argument("--days", type=int, default=30)
    b = sub.add_parser("bugs")
    b.add_argument("--dir", default="reports")
    b.add_argument("--days", type=int, default=30)
    a = p.parse_args()
    {"serve": serve, "password": password, "top": top, "bugs": bugs}[a.cmd](a)


if __name__ == "__main__":
    sys.exit(main())
