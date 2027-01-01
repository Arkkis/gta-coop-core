"""crashview.py -- the developer's view of the reports crashd.py stores: /view, behind a password. Python 3 standard library only.

The view exists only while the password file does (crashd.py password writes it: a salted scrypt hash, never the password). The file is
read again at each request: a new password works at once and ends every session made with the old one, no file closes the view.
A session is a random cookie, kept in memory for SESSION_KEEP (a restart ends them all). Reports are text from strangers: everything
shown is escaped, the pages carry no script and forbid any, and a file is only opened when its name has the shape crashd.py gives it.
"""
import base64, collections, hashlib, hmac, html, ipaddress, itertools, json, os, re, secrets, threading, time, urllib.parse

REPORT = re.compile(r"(?:(?:iii|vc|sa|cod2|racer|other)/\d{4}-\d\d-\d\d/[\w-]+|bugs/[0-9a-f]{16}/[\w-]+)\.txt", re.A)
GAMES = (("vc", "Vice City"), ("iii", "GTA III"), ("sa", "San Andreas"), ("cod2", "Call of Duty 2"), ("racer", "Combat Racer"), ("other", "Other"))
STATES = (("new", "New"), ("open", "Open"), ("fixed", "Fixed"), ("closed", "Closed"), ("old", "Old version"))
STATUS = "status.jsonl"
# A fault the exe's own start raises and catches: the log of some versions has it as a crash, and the game runs on.
HARMLESS = re.compile(r"^\[COOP\] CRASH \S+ at 00a123b4\b.*$", re.M)
HEAD_BYTES = 128 * 1024
# What the list keeps in memory of each report, in characters: 2000 reports have to fit the container beside the rest
KEEP_HEAD, KEEP_NOTE, KEEP_FIELD = 1500, 500, 120
CHUNK = 64 * 1024
PER_PAGE = 100
NEARLY_FULL = 0.8  # of the room for reports: the list says so
LOGIN_BODY = 1024
MIN_PASSWORD = 12
SESSION_KEEP = 7 * 86400
SESSIONS = 100
SCRYPT = {"n": 16384, "r": 8, "p": 1}  # 16 MB for one try: tries go one at a time, the container has 64


def make_hash(password):
    salt = secrets.token_bytes(16)
    key = hashlib.scrypt(password.encode(), salt=salt, **SCRYPT)
    return "scrypt %s %s" % (base64.b64encode(salt).decode(), base64.b64encode(key).decode())


def fits(password, line):
    try:
        kind, salt, key = line.split()
        if kind != "scrypt":
            return False
        return hmac.compare_digest(hashlib.scrypt(password.encode(), salt=base64.b64decode(salt), **SCRYPT), base64.b64decode(key))
    except ValueError:
        return False


def clean(text):
    return re.sub(r"[^\n\t\x20-\x7e\xa0-\uffff]", "?", text)


def version(text):
    return tuple(int(x) for x in re.findall(r"[0-9]{1,9}", text or ""))  # (int() refuses thousands of digits)


def source(ip):
    """Who a sender's requests are counted for: an IPv6 home has a whole /64 of addresses."""
    try:
        a = ipaddress.ip_address(ip)
        return str(ipaddress.ip_network((a, 64), strict=False)) if a.version == 6 else ip
    except ValueError:
        return ip


def crash_stack(text):
    """The words after "stack...:" on the first crash line that has them. By hand: a search pattern for it took time by the line's square."""
    for line in re.findall(r"^\[COOP\] CRASH .*$", text, re.M):
        m = re.search(r"\bstack\b", line)
        colon = line.find(":", m.end()) if m else -1
        if colon >= 0:
            return line[colon + 1:].split()
    return []


class File:
    """What the list needs of one stored file: everything above its log."""

    def __init__(self, path, size):
        self.size = size
        with open(path, "rb") as f:
            text = clean(f.read(HEAD_BYTES).decode("utf-8", "replace")).split("\n--- the log", 1)[0]
        self.head = text.split("\n--- ", 1)[0][:KEEP_HEAD]
        self.received = self.field("received")[:16]
        self.end, self.exe, self.build = (self.field(x) for x in ("end", "game", "plugin"))
        m = re.match(r"version (\S+?),", self.build)
        self.version = m.group(1) if m else ""
        m = re.search(r"^--- the player's note\n(.*?)(?=\n--- |\Z)", text, re.M | re.S)
        self.note = m.group(1).strip()[:KEEP_NOTE] if m else ""
        text = HARMLESS.sub("", text)
        m = re.search(r"^\[COOP\] CRASH .*?\bat ([0-9A-Za-z_.+-]+)", text, re.M)
        if m and m.group(1).startswith("+"):  # an offset in the exe: the registers line has the address
            m = re.search(r"^\[COOP\] CRASH registers eip ([0-9a-f]+)", text, re.M) or m
        self.at = m.group(1)[:KEEP_FIELD] if m else ""
        self.place = self.find_place(self.at, crash_stack(text))

    def field(self, name):
        m = re.search(r"^%s: (.*)$" % name, self.head, re.M)
        return m.group(1).strip()[:KEEP_FIELD] if m else ""

    def find_place(self, at, stack):
        """What makes two crashes the same one, or "" when it cannot be told."""
        if "+" in at:  # an offset in a module: the plugin's own fits one build only
            own = at.startswith(("asi+", "coop"))
            return "" if own and not self.version else "%s %s %s" % (self.exe, at, self.build if own else "")
        if not re.fullmatch(r"[0-9a-f]{1,8}", at):
            return ""
        if 0x401000 <= int(at, 16) < 0xb00000:
            return "%s %s" % (self.exe, at)
        # another module, loaded elsewhere each time: its low 16 bits stay, with the first exe address of the stack
        caller = next((s for s in stack if re.fullmatch(r"[0-9a-f]{6}", s)), "")
        return "%s ..%s from %s" % (self.exe, at[-4:], caller) if caller else ""


class Report:
    """One crash report, or one bug report with each game's file."""

    def __init__(self, rid, names, files):
        self.id, self.names, self.files = rid, names, files
        first, bug = files[0], rid.startswith("bugs/")
        self.game = re.split(r"[/-]", names[0])[2 if bug else 0]
        self.received = min(f.received for f in files)
        self.version, self.at, self.place = first.version, first.at, first.place
        self.note = next((f.note for f in files if f.note), "")
        if bug:
            self.what = "Bug report: " + ", ".join(n.rsplit("/", 1)[1][:-4] for n in names)
        else:
            end = first.end or "ending unknown"
            self.what = end[:1].upper() + end[1:] + (" at " + self.at if self.at else "")
        self.state, self.remark = "new", ""


class Store:
    def __init__(self, folder):
        self.folder, self.lock, self.files = folder, threading.Lock(), {}

    def marks(self):
        out = {}
        try:
            with open(os.path.join(self.folder, STATUS), encoding="utf-8", errors="replace") as f:
                for line in f:
                    try:
                        row = json.loads(line)
                        mark = {k: str(row.get(k, "")) for k in ("status", "in", "note")}
                        mark["files"] = int(row.get("files", 1))
                        out[row["id"]] = mark
                    except (ValueError, KeyError, TypeError, AttributeError):
                        pass
        except OSError:
            pass
        return out

    def load(self):
        """Every report, newest first, with its state."""
        with self.lock:
            found = {}
            for d, _, names in os.walk(self.folder):
                for n in names:
                    path = os.path.join(d, n)
                    name = os.path.relpath(path, self.folder).replace(os.sep, "/")
                    if REPORT.fullmatch(name):
                        try:
                            size = os.path.getsize(path)
                            old = self.files.get(name)
                            found[name] = old if old and old.size == size else File(path, size)
                        except OSError:
                            pass
            self.files = found
        groups = collections.defaultdict(list)
        for name in sorted(found):
            groups[name.rsplit("/", 1)[0] if name.startswith("bugs/") else name[:-4]].append(name)
        reports = [Report(rid, names, [found[n] for n in names]) for rid, names in groups.items()]
        reports.sort(key=lambda r: (r.received, r.id))
        self.judge(reports, self.marks())
        return reports[::-1]

    @staticmethod
    def judge(reports, marks):
        """The rules of the coop-reports skill: a mark counts; without one, a crash where a later version is fixed is old."""
        known = dict(STATES)
        marks = {k: m for k, m in marks.items() if m["status"] != "new" and m["status"] in known}
        places = collections.defaultdict(list)
        for r in reports:
            if r.id in marks and r.place:
                places[r.place].append((r, marks[r.id]))
        for r in reports:
            m = marks.get(r.id)
            if m:
                if len(r.files) > m["files"]:
                    r.remark = "Another log came after it was marked %s: %s" % (m["status"], m["note"])
                else:
                    r.state, r.remark = m["status"], ("In %s: " % m["in"] if m["in"] else "") + m["note"]
                continue
            same = places.get(r.place, []) if r.place else []
            fixes = [x for x in same if x[1]["status"] == "fixed"]
            if fixes:
                q, t = max(fixes, key=lambda x: version(x[1]["in"]))
                r.remark = "Same place as %s, fixed in %s" % (q.id, t["in"])
                if not r.version:
                    r.remark += "; this one's version is unknown"
                elif version(r.version) < version(t["in"]):
                    r.state = "old"
                else:
                    r.remark = "Back again? " + r.remark
            elif same:
                q, t = same[-1]
                r.remark = "Same place as %s (%s): %s" % (q.id, t["status"], t["note"])

    def read(self, name):
        with open(os.path.join(self.folder, name), "rb") as f:
            return f.read()


class Sessions:
    def __init__(self):
        self.lock, self.all = threading.Lock(), {}

    def start(self, line):
        token = secrets.token_urlsafe(32)
        with self.lock:
            while len(self.all) >= SESSIONS:
                del self.all[min(self.all, key=lambda k: self.all[k][1])]
            self.all[self.key(token)] = (line, time.monotonic())
        return token

    def good(self, token, line):
        with self.lock:
            entry = self.all.get(self.key(token))
            return bool(entry) and entry[0] == line and time.monotonic() - entry[1] < SESSION_KEEP

    def end(self, token):
        with self.lock:
            self.all.pop(self.key(token), None)

    @staticmethod
    def key(token):
        return hashlib.sha256(token.encode()).digest()


STYLE = """
:root{color-scheme:light dark;--bg:#f6f7f8;--card:#fff;--text:#1b1f24;--dim:#59636e;--line:#d8dee4;--link:#0a58ca;
--new:#b42318;--open:#8a5a00;--fixed:#1a7f37;--mark:#fff1c2}
@media(prefers-color-scheme:dark){:root{--bg:#111418;--card:#1a1f25;--text:#e4e8ec;--dim:#98a3ae;--line:#303841;--link:#7ab7ff;
--new:#ff8a80;--open:#f0b94a;--fixed:#5fd07a;--mark:#4a3b10}}
*{box-sizing:border-box}body{margin:0;background:var(--bg);color:var(--text);font:15px/1.45 system-ui,sans-serif}
a{color:var(--link);text-decoration:none}a:hover{text-decoration:underline}
header{display:flex;align-items:center;gap:16px;padding:12px 20px;border-bottom:1px solid var(--line);background:var(--card)}
header h1{font-size:17px;margin:0;flex:1}header h1 a{color:inherit}main{max-width:1200px;margin:0 auto;padding:16px 20px 48px}
button,input,select{font:inherit;color:inherit;background:var(--card);border:1px solid var(--line);border-radius:6px;padding:6px 10px}
button{cursor:pointer}:focus-visible{outline:2px solid var(--link);outline-offset:1px}
.filter{display:flex;flex-wrap:wrap;gap:8px;margin-bottom:12px}.filter input{flex:1 1 220px;min-width:0}
.dim{color:var(--dim)}.list{list-style:none;margin:0;padding:0;border:1px solid var(--line);border-radius:8px;background:var(--card)}
.list li+li{border-top:1px solid var(--line)}
.row{display:grid;grid-template-columns:130px 120px 60px 1fr 90px;gap:4px 14px;padding:10px 14px;color:inherit}
.row:hover{background:var(--bg);text-decoration:none}.row>*{min-width:0;overflow-wrap:anywhere}.wide{grid-column:4/-1}
.state{font-weight:600;color:var(--dim)}.new{color:var(--new)}.open{color:var(--open)}.fixed{color:var(--fixed)}
h2{font-size:20px;margin:16px 0 4px;overflow-wrap:anywhere}h3{font-size:15px;margin:22px 0 6px}
dl{display:grid;grid-template-columns:max-content 1fr;gap:4px 16px;margin:12px 0}dt{color:var(--dim)}dd{margin:0;overflow-wrap:anywhere}
pre{margin:0;padding:12px;border:1px solid var(--line);border-radius:8px;background:var(--card);font:12.5px/1.5 ui-monospace,monospace;
white-space:pre-wrap;overflow-wrap:anywhere}pre b{font-weight:inherit;background:var(--mark)}
.login{max-width:320px;margin:15vh auto;padding:0 20px}.login form{display:grid;gap:10px}
.pages{display:flex;gap:16px;margin-top:12px}
@media(max-width:760px){main{padding:12px}.row{grid-template-columns:auto auto 1fr auto;gap:4px 10px;font-size:14px}.row .what,.wide{grid-column:1/-1}
.row .what{order:1}.wide{order:2}dl{grid-template-columns:1fr;gap:0}dd{margin-bottom:8px}}
"""
CSP = "default-src 'none'; style-src 'sha256-%s'; form-action 'self'; frame-ancestors 'none'; base-uri 'none'" % (
    base64.b64encode(hashlib.sha256(STYLE.encode()).digest()).decode())
E = html.escape


def page(title, body, signed_in=True):
    top = ("<header><h1><a href='/view'>Crash reports</a></h1><form method='post' action='/view/logout'><button>Log out</button></form>"
           "</header>") if signed_in else ""
    return ("<!doctype html><html lang='en'><head><meta charset='utf-8'><meta name='viewport' content='width=device-width,initial-scale=1'>"
            "<title>%s</title><style>%s</style></head><body>%s%s</body></html>" % (E(title), STYLE, top, body))


def short(text):
    return text if len(text) <= 300 else text[:299] + "\u2026"


def row(r):
    more = "<span class='wide'>Player: %s</span>" % E(short(r.note)) if r.note else ""
    more += "<span class='wide dim'>%s</span>" % E(short(r.remark)) if r.remark else ""
    return ("<li><a class='row' href='/view/report/%s'><span>%s</span><span>%s</span><span>%s</span><span class='what'>%s</span>"
            "<span class='state %s'>%s</span>%s</a></li>" % (
                E(r.id), E(r.received), dict(GAMES).get(r.game, "Other"), E(r.version or "?"), E(r.what), r.state, dict(STATES)[r.state], more))


def options(rows, now):
    return "".join("<option value='%s'%s>%s</option>" % (k, " selected" if k == now else "", v) for k, v in rows)


class View:
    def __init__(self, folder, password_file, limits, room):
        self.store, self.password_file, self.limits, self.room = Store(folder), password_file, limits, room
        self.sessions, self.trying = Sessions(), threading.Lock()

    def password_line(self):
        try:
            with open(self.password_file or "", encoding="ascii") as f:
                return f.read().strip()
        except (OSError, ValueError):
            return ""

    # --- answers (h: crashd's handler)

    @staticmethod
    def headers(h, code, kind, extra=()):
        h.send_response(code)
        for k, v in (("Content-Type", kind + "; charset=utf-8"), ("Cache-Control", "no-store"), ("Content-Security-Policy", CSP),
                     ("X-Content-Type-Options", "nosniff"), ("Referrer-Policy", "no-referrer"),
                     ("X-Robots-Tag", "noindex, nofollow")) + tuple(extra):
            h.send_header(k, v)

    def send(self, h, code, body, kind="text/html", extra=()):
        body = body.encode() if isinstance(body, str) else body
        self.headers(h, code, kind, (("Content-Length", str(len(body))),) + tuple(extra))
        h.end_headers()
        h.wfile.write(body)

    def send_pieces(self, h, pieces):
        """A page made and sent piece by piece, so that it is never whole in memory; the connection's end is the page's."""
        self.headers(h, 200, "text/html")
        h.end_headers()
        for piece in pieces:
            h.wfile.write(piece.encode())

    def home(self, h, cookie, keep):
        safe = "; Secure" if h.headers.get("X-Forwarded-Proto") == "https" else ""  # set by the TLS proxy
        self.send(h, 303, "", extra=(("Location", "/view"), (
            "Set-Cookie", "crashview=%s; Path=/view; HttpOnly; SameSite=Lax; Max-Age=%d%s" % (cookie, keep, safe))))

    @staticmethod
    def token(h):
        m = re.search(r"(?:^|;\s*)crashview=([\w-]{20,64})(?:;|$)", h.headers.get("Cookie") or "", re.A)
        return m.group(1) if m else ""

    def login(self, h, code, said=""):
        said = "<p class='new' role='alert'>%s</p>" % E(said) if said else ""
        self.send(h, code, page("Log in", "<main class='login'><h2>Crash reports</h2>%s<form method='post' action='/view/login'>"
                                "<label for='p'>Password</label><input id='p' name='password' type='password' autocomplete='current-password'"
                                " required autofocus><button>Log in</button></form></main>" % said, False))

    def missing(self, h):
        self.send(h, 404, page("Not found", "<main><h2>Not found</h2><p><a href='/view'>All reports</a></p></main>"))

    # --- requests

    def get(self, h):
        line = self.password_line()
        if not line:
            return h.reply(404, "not found")
        path, _, query = h.path.partition("?")
        if not self.sessions.good(self.token(h), line):
            return self.login(h, 200 if path == "/view" else 401)
        if path == "/view":
            return self.index(h, {k: v[0] for k, v in urllib.parse.parse_qs(query).items()})
        if path.startswith("/view/report/"):
            return self.report(h, path[len("/view/report/"):])
        if path.startswith("/view/file/"):
            return self.file(h, path[len("/view/file/"):])
        self.missing(h)

    def post(self, h):
        line = self.password_line()
        if not line or h.path not in ("/view/login", "/view/logout"):
            return h.reply(404, "not found")
        if h.path == "/view/logout":
            self.sessions.end(self.token(h))
            return self.home(h, "", 0)
        try:
            size = int(h.headers.get("Content-Length", "-1"))
        except ValueError:
            size = -1
        if size < 0 or size > LOGIN_BODY:
            return h.reply(413, "too big or no length")
        body = h.read_line(size)
        if not self.limits.allow(h.sender()):
            return self.login(h, 429, "Too many tries. Try again in an hour.")
        password = urllib.parse.parse_qs(body).get("password", [""])[0]
        if not self.trying.acquire(timeout=5):
            return self.login(h, 503, "Busy. Try again.")
        try:
            ok = fits(password, line)
        finally:
            self.trying.release()
        if not ok:
            return self.login(h, 403, "Wrong password.")
        self.home(h, self.sessions.start(line), SESSION_KEEP)

    # --- pages

    def index(self, h, q):
        reports = self.store.load()
        game, state, words = q.get("game", ""), q.get("state", ""), q.get("q", "").strip()[:200]
        for word in words.lower().split():
            reports = [r for r in reports if word in " ".join(
                [r.id, r.what, r.version, r.note, r.remark] + [f.head for f in r.files]).lower()]
        if game:
            reports = [r for r in reports if r.game == game]
        count, total = collections.Counter(r.state for r in reports), len(reports)
        if state:
            reports = [r for r in reports if r.state == state]
        pages = max(1, -(-len(reports) // PER_PAGE))
        at = min(max(int(q["page"]) if re.fullmatch(r"[0-9]{1,6}", q.get("page", "")) else 1, 1), pages)

        def to(n, text):
            return "<a href='/view?%s'>%s</a>" % (E(urllib.parse.urlencode({"q": words, "game": game, "state": state, "page": n})), text)

        out = ["<main><form class='filter' action='/view'><input type='search' name='q' value='%s' placeholder='Search address, version, mod, note'"
               " aria-label='Search'><select name='game' aria-label='Game'>%s</select><select name='state' aria-label='Status'>%s</select>"
               "<button>Show</button></form>" % (E(words), options((("", "All games"),) + GAMES, game), options(
                   (("", "Any status (%d)" % total),) + tuple((k, "%s (%d)" % (v, count[k])) for k, v in STATES), state))]
        full = self.room.full()
        if full > NEARLY_FULL:
            out.append("<p class='new' role='alert'>The room for reports is %d %% full%s. Delete old ones on the server.</p>" % (
                min(full, 1) * 100, "" if full < 1 else ": new reports are refused"))
        if reports:
            out.append("<p class='dim'>%d %s, newest first. Times are UTC.</p><ul class='list'>" % (
                len(reports), "report" if len(reports) == 1 else "reports"))
            out += [row(r) for r in reports[(at - 1) * PER_PAGE:at * PER_PAGE]]
            out.append("</ul>")
        else:
            out.append("<p>No reports match. <a href='/view'>Show all</a></p>" if game or state or words else "<p>No reports yet.</p>")
        if pages > 1:
            out.append("<nav class='pages'>%s<span>Page %d of %d</span>%s</nav>" % (
                to(at - 1, "Newer") if at > 1 else "", at, pages, to(at + 1, "Older") if at < pages else ""))
        self.send(h, 200, page("Crash reports", "".join(out) + "</main>"))

    def report(self, h, rid):
        reports = self.store.load()
        r = next((x for x in reports if x.id == rid), None)
        if not r:
            return self.missing(h)
        out = ["<main><p><a href='/view'>All reports</a></p><h2>%s</h2><p class='dim'>%s</p><p><span class='state %s'>%s</span> %s</p>" % (
            E(r.what), E(r.id), r.state, dict(STATES)[r.state], E(r.remark))]
        same = [x for x in reports if r.place and x.place == r.place and x is not r]
        if same:
            out.append("<h3>Crashed at the same place (%d)</h3><ul class='list'>%s</ul>" % (len(same), "".join(row(x) for x in same[:20])))
        top, _, end = page(r.what, "\0").partition("\0")
        self.send_pieces(h, itertools.chain([top] + out, (x for name in r.names for x in self.one_file(name, len(r.names) > 1)), ["</main>", end]))

    def one_file(self, name, titled):
        """The page's pieces for one stored file."""
        try:
            text = clean(self.store.read(name).decode("utf-8", "replace"))
        except OSError:
            return
        front, _, log = text.partition("\n--- the log")
        del text
        log = log.partition("\n")[2]  # (its title goes on when the log was cut: "'s last N of M lines")
        if titled:
            yield "<h2>%s</h2>" % E(name.rsplit("/", 1)[1][:-4])
        head, *parts = front[:HEAD_BYTES].split("\n--- ")
        yield "<dl>"
        for line in head.splitlines():
            key, colon, value = line.partition(":")
            if colon:
                yield "<dt>%s</dt><dd>%s</dd>" % (E(key[:1].upper() + key[1:]), E(value.strip()) or "-")
        yield "</dl><p><a href='/view/file/%s'>Download this report</a></p>" % E(name)
        for part in parts:
            title, _, body = part.partition("\n")
            if body.strip():
                yield "<h3>%s</h3><pre>%s</pre>" % (E(title[:1].upper() + title[1:]), E(body))
        if len(front) > HEAD_BYTES:
            yield "<p class='dim'>Cut here: the download has the rest.</p>"
        yield "<h3>The log (%d lines)</h3><pre>" % (log.count("\n") + (log[-1:] not in ("", "\n")))
        at = 0
        while at < len(log):
            to = log.find("\n", at + CHUNK) + 1 or len(log)
            yield re.sub(r"^.*\[COOP\] (?:CRASH|HANG).*$", r"<b>\g<0></b>", E(log[at:to]), flags=re.M)
            at = to
        yield "</pre>"

    def file(self, h, name):
        if not REPORT.fullmatch(name):
            return self.missing(h)
        try:
            body = self.store.read(name)
        except OSError:
            return self.missing(h)
        self.send(h, 200, body, "text/plain", (("Content-Disposition", 'attachment; filename="%s"' % name.replace("/", "-")),))
