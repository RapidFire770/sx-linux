#!/usr/bin/env python3
"""store-server.py - the SX-Linux software store (from SX-ELKS), served from a PC on the LAN.

Usage:  python3 tools/store-server.py [FOLDER] [--port 8386] [--github] [--print] [--scan [URL]]

FOLDER (default ./store) holds program packages: .tar files made by
tools/mkpkg.sh, or folders with app.txt, bin/ and lib/, which are packed
into .tar files when the list is asked for. The Store program on the laptop
(sxstore) reads http://<this PC>:8386/index.txt and downloads packages from
here. Set the address in the Store with Server... (it is kept in
/etc/sxstore.conf on the laptop).

index.txt has one line per package:  id|version|name|KB|file|about|category
(category= from app.txt: games, office, ... see src/sxdesk/sxcat.h)
Package file names are kept 8.3 so the laptop's FAT partition can hold them.

--github keeps FOLDER up to date with the latest build on GitHub: the
packages of the "nightly" release (sx-linux-store.tar.gz), fetched at start
and again when the Store asks for the list, at most every 10 minutes. They
include the System Update (sxsys.tar), which brings the desktop and its
programs on the laptop up to that build without writing the card again.
Packages of your own in FOLDER are kept. Beside a package NAME.tar, a
NAME.txt (sxsys.txt for the System Update, from tools/mksysupdate.sh) holds
"VERSION|change" lines, newest first: the Store shows the ones newer than
the laptop's version before it updates.

Backups: the Backup program on the laptop (sxbackup) sends a tar file with
PUT /backups/<user>/<name>.tar (chunked), kept as
FOLDER/backups/users/<user>/<name>.tar. GET /backups/<user>/list.txt lists
that user's (a line "?|1 if there is a password|older backups", then
name|KB|date for each), GET /backups/<user>/<name>.tar sends one back for a
restore, and DELETE moves it to the user's deleted/ folder, out of the
list; empty that folder by hand. Each user's backups have a password, which
the first backup sets: the laptop sends a key made from it (X-Backup-Key)
and only a hash of the key is kept here, in the user's folder, as the file
"password". Forgotten? Delete that file; the next key sent is then the new
one. The backups themselves are plain tar files: whoever can open FOLDER on
this PC can read them.

Before there were users on the laptop, backups were FOLDER/backups/<name>.tar
for everybody, without a password (PUT /backup/<name>.tar, GET /backups.txt,
GET and DELETE /backups/<name>.tar). Laptops not updated yet still do that.
POST /backups/<user>/adopt makes the ones that are there that user's.

Printing (only with --print): the laptop's Print window (sxprint) asks
GET /printers.txt for this PC's printers (name|1 for the default|) and
sends a file with PUT /print/<file name>?printer=P&copies=N&layout=landscape
(or portrait, for a PDF that is wide; neither: as the file is),
plus pages=1-3,5 and o=KEY=VALUE for each choice from GET
/options.txt?printer=P (KEY|Label|default|value=Label|...: what CUPS or,
for a printer CUPS only found on the network, the printer itself says it
can do, asked with IPP Get-Printer-Attributes),
which is printed here: with `lp` on Linux and macOS (CUPS), with PowerShell
on Windows (Out-Printer for text, the file's own program for anything
else). Off by default, so a store server doesn't print for anyone on the
LAN unless you ask it to. CUPS takes a job even when it then stops the
printer's queue (it can't reach the printer, or the printer's certificate
changed), so the server checks the queue before and for a few seconds
after `lp`, and tells the laptop when it is stopped and here how to fix it.

Scanning (only with --scan): the laptop's Scan window (sxscan) asks GET
/scanners.txt for the scanners found on the network (eSCL, which printers
that scan speak; give one with --scan http://PRINTER/eSCL if it isn't
found), GET /scanopts.txt?scanner=S for its choices (same lines as
options.txt) and POST /scan?scanner=S&o=KEY=VALUE... to scan. The files
are kept in FOLDER/scans and the laptop fetches them from there, with a
small grey picture of the first page for its preview (needs Pillow).

Print preview (with --print): PUT /preview/<file name> with the same
query as a print, plus pw=W&ph=H, lays the file out with CUPS's own
filters (cupsfilter) and draws the pages with pdftoppm (poppler-utils).
The answer is "N pages of M" and a "page|NAME.pgm" line for each page,
which the laptop fetches with GET /previews/NAME.pgm (kept 15 minutes).
"""
import argparse
import hashlib
import hmac
import http.server
import io
import os
import re
import shutil
import socket
import ssl
import subprocess
import sys
import tarfile
import tempfile
import threading
import time
import urllib.error
import urllib.parse
import urllib.request
import xml.etree.ElementTree as ET

GITHUB_STORE = ('https://github.com/RapidFire770/sx-linux/releases/download/'
                'nightly/sx-linux-store.tar.gz')
GITHUB_EVERY = 600          # seconds between checks
github_lock = threading.Lock()
github_last = [0.0]

SHORT = re.compile(r'^[a-z0-9_-]{1,8}(\.[a-z0-9_-]{1,3})?$')
BACKUP_NAME = re.compile(r'^[A-Za-z0-9_-]{1,24}$')
BACKUP_USER = re.compile(r'^[a-z_][a-z0-9_-]{0,30}$')     # as valid_name() in sxacct.h
BACKUP_KEY = re.compile(r'^[./0-9A-Za-z]{16,64}$')
PRINT_MAX = 4 * 1024 * 1024     # bytes in one print job
WINDOWS = os.name == 'nt'


def app_info(text):
    info = {}
    for line in text.splitlines():
        if '=' in line:
            k, v = line.split('=', 1)
            info[k.strip()] = v.strip()
    return info


def pack_folder(folder, out):
    """Pack a package folder (app.txt, bin/, lib/) into out, like mkpkg.sh."""
    with tarfile.open(out, 'w', format=tarfile.USTAR_FORMAT) as t:
        def norm(ti):
            ti.uid = ti.gid = 0
            ti.uname = ti.gname = 'root'
            return ti
        t.add(os.path.join(folder, 'app.txt'), 'app.txt', filter=norm)
        for part in ('bin', 'lib'):
            p = os.path.join(folder, part)
            if os.path.isdir(p):
                t.add(p, part, filter=norm)


def check_names(tar, system=False):
    for m in tar.getmembers():
        if m.name == 'app.txt':
            continue
        # a System Update's files go to the root (ext4) and /boot, so
        # their names need not be 8.3
        if system and m.name.strip('./').split('/')[0] == 'sys':
            continue
        for part in m.name.strip('./').split('/'):
            if part not in ('bin', 'lib') and not SHORT.match(part):
                return part
    return None


def build_index(folder):
    lines, problems = [], []
    # package folders first: (re)pack them when they changed
    for name in sorted(os.listdir(folder)):
        p = os.path.join(folder, name)
        if os.path.isdir(p) and os.path.isfile(os.path.join(p, 'app.txt')):
            info = app_info(open(os.path.join(p, 'app.txt')).read())
            pid = info.get('id', '')
            if not re.match(r'^[a-z0-9_-]{1,8}$', pid):
                problems.append(f'{name}: app.txt needs id= (up to 8 letters/digits)')
                continue
            out = os.path.join(folder, pid + '.tar')
            newest = max(os.path.getmtime(os.path.join(r, f))
                         for r, _, fs in os.walk(p) for f in fs)
            if not os.path.exists(out) or os.path.getmtime(out) < newest:
                pack_folder(p, out)
    for name in sorted(os.listdir(folder)):
        if not name.endswith('.tar'):
            continue
        p = os.path.join(folder, name)
        if not SHORT.match(name):
            problems.append(f'{name}: the file name must be 8.3 (e.g. pong.tar)')
            continue
        try:
            with tarfile.open(p) as t:
                info = app_info(t.extractfile('app.txt').read().decode('latin-1'))
                bad = check_names(t, info.get('system') == 'yes')
                if bad:
                    problems.append(f'{name}: {bad} is not an 8.3 lower-case name')
                    continue
        except (KeyError, tarfile.TarError, OSError) as e:
            problems.append(f'{name}: not a package ({e})')
            continue
        system = info.get('system') == 'yes'
        if not info.get('id') or not (info.get('run') or system):
            problems.append(f'{name}: app.txt needs id= and run=')
            continue
        kb = (os.path.getsize(p) + 1023) // 1024
        fields = [info['id'], info.get('version', ''), info.get('name', info['id']),
                  str(kb), name, info.get('about', ''), info.get('category', '')]
        lines.append('|'.join(f.replace('|', '/') for f in fields))
    return ''.join(l + '\n' for l in lines), problems


def github_update(folder, url, force=False):
    """Fetch the nightly packages into folder; quietly keep the old ones on errors."""
    with github_lock:
        if not force and time.time() - github_last[0] < GITHUB_EVERY:
            return
        github_last[0] = time.time()
        try:
            req = urllib.request.Request(url, headers={'User-Agent': 'sx-linux-store'})
            data = urllib.request.urlopen(req, timeout=30).read()
            with tarfile.open(fileobj=io.BytesIO(data)) as t:
                got = []
                for m in t.getmembers():
                    base = os.path.basename(m.name)
                    # packages, and the notes beside them (sxsys.txt)
                    if not m.isfile() or not SHORT.match(base) or \
                            not base.endswith(('.tar', '.txt')):
                        continue
                    body = t.extractfile(m).read()
                    dest = os.path.join(folder, base)
                    if os.path.exists(dest) and open(dest, 'rb').read() == body:
                        continue
                    with open(dest + '.new', 'wb') as f:
                        f.write(body)
                    os.replace(dest + '.new', dest)
                    got.append(base)
            print('GitHub: ' + (', '.join(got) + ' updated' if got else 'up to date'))
        except (OSError, tarfile.TarError) as e:
            print(f'GitHub: could not fetch the nightly packages ({e})', file=sys.stderr)


# ---------- backups ----------

backup_lock = threading.Lock()


def backup_files(d):
    """the names of the backups in folder d, without .tar"""
    return [f[:-4] for f in (os.listdir(d) if os.path.isdir(d) else [])
            if f.endswith('.tar') and os.path.isfile(os.path.join(d, f))]


def free_name(d, name):
    """NAME.tar in folder d, or NAME-2.tar and so on: never over another backup"""
    path = os.path.join(d, name + '.tar')
    n = 1
    while os.path.exists(path) or os.path.exists(path + '.part'):
        n += 1
        path = os.path.join(d, '%s-%d.tar' % (name, n))
    return path


def key_hash(salt, key):
    return hashlib.sha256((salt + key).encode('ascii')).hexdigest()


def key_known(d):
    """is there a password for the backups in the user's folder d"""
    return os.path.exists(os.path.join(d, 'password'))


def key_fits(d, key):
    """is key the one for the user's folder d? The first one sent becomes it"""
    if not BACKUP_KEY.match(key or ''):
        return False
    path = os.path.join(d, 'password')
    with backup_lock:
        if not os.path.exists(path):
            os.makedirs(d, mode=0o700, exist_ok=True)
            salt = os.urandom(8).hex()
            with open(os.open(path + '.new', os.O_WRONLY | os.O_CREAT | os.O_TRUNC, 0o600),
                      'w') as f:
                f.write('sha256 %s %s\n' % (salt, key_hash(salt, key)))
            os.replace(path + '.new', path)
            return True
        with open(path) as f:
            words = f.read().split()
    return (len(words) == 3 and words[0] == 'sha256' and
            hmac.compare_digest(words[2], key_hash(words[1], key)))


def is_inside(path, d):
    """is path in folder d (or d itself), however it is spelled"""
    path = os.path.abspath(path)
    while True:
        try:
            if os.path.samefile(path, d):
                return True
        except OSError:
            pass
        up = os.path.dirname(path)
        if up == path:
            return False
        path = up


def backup_list(d):
    """name|KB|date for each backup in folder d, newest first"""
    rows = []
    if os.path.isdir(d):
        for f in os.listdir(d):
            p = os.path.join(d, f)
            if f.endswith('.tar') and os.path.isfile(p):
                st = os.stat(p)
                rows.append((st.st_mtime, f[:-4], (st.st_size + 1023) // 1024))
    rows.sort(reverse=True)
    return ''.join('%s|%d|%s\n' % (n, kb, time.strftime('%Y-%m-%d %H:%M', time.localtime(t)))
                   for t, n, kb in rows)


# ---------- printing (--print) ----------

def run(cmd, data=None):
    """run a command; (exit code, output) and never an exception"""
    try:
        r = subprocess.run(cmd, input=data, capture_output=True, text=True, timeout=60)
        return r.returncode, (r.stdout + r.stderr).strip()
    except (OSError, subprocess.SubprocessError) as e:
        return -1, str(e)


def powershell(script):
    return run(['powershell', '-NoProfile', '-NonInteractive', '-Command', script])


def printers():
    """[(name, is_default)] of the printers this PC can print to"""
    names, default = [], ''
    if WINDOWS:
        code, out = powershell('Get-Printer | ForEach-Object { $_.Name }')
        if code == 0:
            names = [n.strip() for n in out.splitlines() if n.strip()]
        code, out = powershell("(Get-CimInstance Win32_Printer -Filter 'Default=true').Name")
        if code == 0:
            default = out.strip()
    else:
        code, out = run(['lpstat', '-e'])
        if code == 0:
            names = [n.strip() for n in out.splitlines() if n.strip()]
        code, out = run(['lpstat', '-d'])
        if code == 0 and ':' in out:
            default = out.split(':', 1)[1].strip()
            if default.startswith('no '):
                default = ''
    return [(n, n == default) for n in names]


def is_text(data):
    """plain text (what the laptop's programs write), not a picture or a program"""
    return b'\0' not in data[:4096]


CUPS_HELP = """\
  CUPS has to be installed and running on this computer for printing:
    Alpine:          sudo apk add cups cups-client cups-filters
                     sudo rc-service cupsd start; sudo rc-update add cupsd
    Debian/Ubuntu:   sudo apt install cups cups-client cups-filters
                     sudo systemctl enable --now cups
  Then check with:   lpstat -r     (should say "scheduler is running")
                     lp -d PRINTER /etc/hostname   (prints a test page)"""
HOSTS_HELP = """\
  print: if CUPS's log (sudo tail /var/log/cups/error_log) says
  "Unable to connect to NAME.local ... Name does not resolve", this computer
  can't look up .local names (Alpine and other musl systems can't). Give the
  printer a fixed IP address in the router and add it to /etc/hosts:
    echo 'PRINTER-IP NAME.local' | sudo tee -a /etc/hosts"""
PKI_HELP = """\
  print: CUPS stopped %s: the printer's security certificate is
  not the one CUPS saved the first time (a firmware update or a reset of
  the printer makes a new one). Remove the saved one and restart CUPS:
    ls /etc/cups/ssl/                    (find the printer's file)
    sudo rm /etc/cups/ssl/PRINTER-FILE
    Alpine:          sudo rc-service cupsd restart
    Debian/Ubuntu:   sudo systemctl restart cups"""
STOPPED_HELP = """\
  print: CUPS has stopped %s (%s). Start it again with
    sudo cupsenable '%s'
  and see why in sudo tail -30 /var/log/cups/error_log"""
FILTER_DIRS = ('/usr/lib/cups/filter', '/usr/libexec/cups/filter')
STOP_WAIT = 8                   # seconds to watch a new job for a stop


def cups_problems():
    """what is missing for printing through CUPS here, in plain words"""
    if WINDOWS:
        return []
    found = []
    for tool in ('lp', 'lpstat'):
        if not shutil.which(tool):
            found.append('the %s command is missing (install cups-client)' % tool)
    if found:
        return found
    code, out = run(['lpstat', '-r'])
    if 'not running' in out or code != 0:
        # printers found on the network still show up in lpstat -e, but
        # lp can only print through the CUPS scheduler (cupsd)
        found.append('the CUPS scheduler (cupsd) is not running')
    if not any(os.path.exists(os.path.join(d, f)) for d in FILTER_DIRS
               for f in ('texttopdf', 'universal')):
        found.append('text files need cups-filters (no texttopdf filter)')
    return found


def queue_stopped(printer):
    """None while CUPS's queue for the printer runs, else (why, alerts).
    A queue CUPS makes by itself for a printer found on the network is
    only there once something was printed: then there is nothing to say."""
    code, out = run(['lpstat', '-l', '-p', printer])
    lines = out.splitlines()
    if code != 0 or not lines or 'disabled' not in lines[0]:
        return None
    why, alerts = '', ''
    for ln in lines[1:]:
        t = ln.strip()
        if t.startswith('Alerts:'):
            alerts = t[7:].strip()
        elif t and not why and ':' not in t:
            why = t                     # the printer-state-message
    return why or alerts or 'no reason given', alerts


def stopped_reply(printer, why, alerts):
    """explain a stopped queue on the server, and in short to the laptop"""
    if 'cups-pki' in alerts or 'Credentials' in why:
        print(PKI_HELP % printer, file=sys.stderr)
        return "PC's printer stopped: certificate changed. See the server."
    print(STOPPED_HELP % (printer, why, printer), file=sys.stderr)
    return ("PC's printer stopped: " + why)[:56]


def job_pending(job):
    code, out = run(['lpstat', '-o'])
    return code == 0 and any(ln.split()[:1] == [job] for ln in out.splitlines())


# ---------- what a printer can do (IPP) ----------

IPP_WANTED = ('sides-supported', 'sides-default', 'print-color-mode-supported',
              'print-color-mode-default', 'media-supported', 'media-default',
              'media-ready', 'media-type-supported', 'media-type-default',
              'media-source-supported', 'media-source-default',
              'print-quality-supported', 'print-quality-default')


def ipp_attrs(url, uri):
    """IPP Get-Printer-Attributes over HTTP: {name: [values]}, or None.
    Only the plain value types are decoded; that is all IPP_WANTED needs."""
    def attr(tag, name, value):
        b = name.encode()
        v = value if isinstance(value, bytes) else value.encode()
        return bytes([tag]) + len(b).to_bytes(2, 'big') + b + len(v).to_bytes(2, 'big') + v
    req = b'\x02\x00\x00\x0b\x00\x00\x00\x01\x01'
    req += attr(0x47, 'attributes-charset', 'utf-8')
    req += attr(0x48, 'attributes-natural-language', 'en')
    req += attr(0x45, 'printer-uri', uri)
    for i, a in enumerate(IPP_WANTED):
        req += attr(0x44, 'requested-attributes' if i == 0 else '', a)
    req += b'\x03'
    try:
        r = urllib.request.Request(url, data=req, headers={'Content-Type': 'application/ipp'})
        with urllib.request.urlopen(r, timeout=8) as f:
            data = f.read()
    except (OSError, ValueError):
        return None
    if len(data) < 9 or int.from_bytes(data[2:4], 'big') >= 0x0100:
        return None                     # not found, or another error
    out, i, last = {}, 8, None
    while i < len(data):
        tag = data[i]
        i += 1
        if tag < 0x10:                  # a group, or the end
            if tag == 0x03:
                break
            continue
        n = int.from_bytes(data[i:i + 2], 'big')
        name = data[i + 2:i + 2 + n].decode('utf-8', 'replace')
        i += 2 + n
        n = int.from_bytes(data[i:i + 2], 'big')
        raw = data[i + 2:i + 2 + n]
        i += 2 + n
        if name:
            last = name
        if tag in (0x21, 0x23) and n == 4:
            val = int.from_bytes(raw, 'big', signed=True)
        elif 0x41 <= tag <= 0x49:
            val = raw.decode('utf-8', 'replace')
        else:
            continue                    # booleans, ranges, collections: not needed
        if last:
            out.setdefault(last, []).append(val)
    return out


def dnssd_printer(printer):
    """(url, uri) of a printer on the network whose CUPS name is printer,
    from avahi-browse. CUPS makes a queue for such a printer only while it
    prints, so between jobs the printer itself is asked."""
    if WINDOWS or not shutil.which('avahi-browse'):
        return None
    want = re.sub(r'[^A-Za-z0-9]+', '_', printer).strip('_').lower()
    for svc, scheme in (('_ipp._tcp', 'ipp'), ('_ipps._tcp', 'ipps')):
        code, out = run(['timeout', '6', 'avahi-browse', '-rpt', svc])
        for ln in out.splitlines():
            f = ln.split(';')
            if len(f) < 10 or f[0] != '=' or f[2] != 'IPv4':
                continue
            name = re.sub(r'\\(\d{3})', lambda m: chr(int(m.group(1))), f[3])
            if re.sub(r'[^A-Za-z0-9]+', '_', name).strip('_').lower() != want:
                continue
            rp = 'ipp/print'
            for t in re.findall(r'"([^"]*)"', f[9]):
                if t.startswith('rp='):
                    rp = t[3:]
            addr, port = f[7], f[8]
            http = 'https' if scheme == 'ipps' else 'http'
            return ('%s://%s:%s/%s' % (http, addr, port, rp),
                    '%s://%s:%s/%s' % (scheme, addr, port, rp))
    return None


def printer_attrs(printer):
    q = urllib.parse.quote(printer)
    a = ipp_attrs('http://localhost:631/printers/' + q, 'ipp://localhost/printers/' + q)
    if a is None:
        d = dnssd_printer(printer)
        if d:
            a = ipp_attrs(*d)
    return a or {}


# what the laptop shows for IPP keywords; anything else is made readable
NICE = {
    'one-sided': 'One side', 'two-sided-long-edge': 'Both, long edge',
    'two-sided-short-edge': 'Both, short edge',
    'color': 'Colour', 'monochrome': 'Black and white', 'auto': 'Automatic',
    'bi-level': 'Black only', 'process-monochrome': 'Grey',
    'stationery': 'Plain', 'stationery-lightweight': 'Thin',
    'stationery-heavyweight': 'Thick', 'stationery-recycled': 'Recycled',
    'stationery-letterhead': 'Letterhead', 'cardstock': 'Card',
    'main': 'Main tray', 'manual': 'Manual feed', 'by-pass-tray': 'Bypass tray',
    'envelope': 'Envelope', 'labels': 'Labels', 'transparency': 'Transparency',
}
MEDIA_NICE = {
    'na_letter': 'Letter', 'na_legal': 'Legal', 'na_executive': 'Executive',
    'na_number-10': 'Envelope #10', 'na_monarch': 'Envelope Monarch',
    'na_index-4x6': 'Card 4x6', 'na_5x7': '5x7', 'na_invoice': 'Statement',
    'na_foolscap': 'Folio', 'iso_a4': 'A4', 'iso_a5': 'A5', 'iso_a6': 'A6',
    'iso_a3': 'A3', 'iso_b5': 'B5 (ISO)', 'jis_b5': 'B5 (JIS)', 'iso_dl': 'Envelope DL',
    'iso_c5': 'Envelope C5', 'iso_c6': 'Envelope C6', 'jpn_hagaki': 'Hagaki',
}
QUALITY = {3: 'Draft', 4: 'Normal', 5: 'High'}
MAX_CHOICES = 16                # the laptop's list holds this many


def nice(v):
    if v in NICE:
        return NICE[v]
    m = re.match(r'^tray-(\d+)$', v)
    if m:
        return 'Tray ' + m.group(1)
    return v.replace('-', ' ').capitalize()[:22]


def media_nice(v):
    parts = v.split('_')
    key = '_'.join(parts[:2])
    if key in MEDIA_NICE:
        return MEDIA_NICE[key]
    return (parts[1] if len(parts) > 2 else v).replace('-', ' ').capitalize()[:22]


def print_options(printer):
    """[(key, label, default, [(value, label)])]: what the Print window
    offers for this printer. Scaling, pages a sheet and page ranges are
    done by CUPS's own filters, so every printer has them; the rest is
    what the printer says it can do."""
    if WINDOWS:
        return []
    a = printer_attrs(printer)
    opts = [('print-scaling', 'Scale', 'auto', [('auto', 'Automatic'), ('fit', 'Fit to page'),
             ('fill', 'Fill page'), ('none', 'Actual size')]),
            ('number-up', 'Per sheet', '1', [(n, n) for n in ('1', '2', '4', '6', '9', '16')])]

    def add(key, label, values, default, name=nice):
        values = [v for v in dict.fromkeys(values)][:MAX_CHOICES]
        if len(values) > 1:
            if default not in values:
                default = values[0]
            opts.append((key, label, str(default), [(str(v), name(v)) for v in values]))

    def first(k, fallback=None):
        return (a.get(k) or [fallback])[0]

    add('print-color-mode', 'Colour', a.get('print-color-mode-supported', []),
        first('print-color-mode-default'))
    add('sides', '2-sided', a.get('sides-supported', []), first('sides-default'))
    media = [m for m in a.get('media-supported', [])
             if not m.startswith(('custom_', 'om_')) and 'fullbleed' not in m]
    if len(media) > MAX_CHOICES:        # a long generic list: the common sizes,
        common = [m for m in media if '_'.join(m.split('_')[:2]) in MEDIA_NICE]
        ready = [m for m in a.get('media-ready', []) if m in media]
        media = list(dict.fromkeys([first('media-default', '')] + ready + common))
        media = [m for m in media if m]
    add('media', 'Paper', media, first('media-default'), media_nice)
    add('media-type', 'Type', a.get('media-type-supported', []), first('media-type-default'))
    src = a.get('media-source-supported', [])
    if len(src) > MAX_CHOICES:
        src = [s for s in src if s in NICE or s.startswith('tray-')]
    add('media-source', 'Tray', src, first('media-source-default'))
    q = [v for v in a.get('print-quality-supported', []) if v in QUALITY]
    add('print-quality', 'Quality', q, first('print-quality-default', 4),
        lambda v: QUALITY[int(v)])
    return opts


_opt_cache = {}


def printer_options(printer):
    """print_options(), kept for a few minutes (asking takes a second)"""
    t, opts = _opt_cache.get(printer, (0, None))
    if opts is None or time.time() - t > 300:
        opts = print_options(printer)
        _opt_cache[printer] = (time.time(), opts)
    return opts


def lp_options(printer, wanted, pages):
    """the lp arguments for the laptop's choices, only ones on offer"""
    args = []
    offered = {k: [v for v, _ in vals] for k, _, _, vals in printer_options(printer)}
    for kv in wanted:
        k, _, v = kv.partition('=')
        if v in offered.get(k, ()):
            args += ['-o', '%s=%s' % (k, v)]
    if pages and re.match(r'^\d+(-\d*)?(,\d+(-\d*)?)*$', pages):
        args += ['-P', pages]
    return args


# ---------- the way the pages lie (--print) ----------
#
# CUPS's own `-o landscape` doesn't do what the word says for a finished
# PDF: cups-filters 1.x turns the portrait page round twice, so it comes
# out upside down on an upright sheet, and 2.x shrinks it and lays it on
# its side. But a PDF whose pages are wide is printed right by both, along
# the paper's long side. So a file that shall lie the other way becomes
# such a PDF here first (lay_out), and `-o landscape` isn't used.

def media_of(printer, extra):
    """the paper chosen on the laptop, or else the printer's usual one"""
    for i in range(0, len(extra) - 1, 2):
        if extra[i] == '-o' and extra[i + 1].startswith('media='):
            return extra[i + 1][6:]
    return next((d for k, _, d, _ in printer_options(printer) if k == 'media'), '')


def pdf_pages(path):
    """[1 if the page is wider than high, else 0, ...]; [] if it is no PDF"""
    with open(path, 'rb') as f:
        if b'%PDF-' not in f.read(1024):
            return []
    if not shutil.which('pdfinfo'):
        return []
    code, out = run(['pdfinfo', '-f', '1', '-l', '100000', path])
    size = dict(re.findall(r'^Page\s+(\d+) size:\s+(.*)$', out, re.M))
    rot = dict(re.findall(r'^Page\s+(\d+) rot:\s+(\d+)$', out, re.M))
    wide = []
    for n in sorted(size, key=int):
        m = re.match(r'([\d.]+) x ([\d.]+)', size[n])
        w, h = (float(m.group(1)), float(m.group(2))) if m else (1, 1)
        if int(rot.get(n, 0)) % 180:
            w, h = h, w
        wide.append(1 if w > h else 0)
    return wide


def cups_filter(path, out, ppd, opts):
    """run CUPS's own filters on a file, for a PDF as a printer gets it"""
    with open(out, 'wb') as f:
        r = subprocess.run(['cupsfilter', '-p', ppd, '-m', 'application/vnd.cups-pdf']
                           + opts + [path], stdout=f, stderr=subprocess.PIPE, timeout=120)
    if r.returncode == 0 and os.path.getsize(out) >= 100:
        return True
    err = [ln for ln in r.stderr.decode(errors='replace').splitlines()
           if ln.startswith('ERROR')]
    print('cupsfilter failed: ' + ('; '.join(err[-2:]) or 'no PDF'), file=sys.stderr)
    return False


def other_sheet(path, out, wide, w, h):
    """a PDF's pages upright on sheets of w x h points, smaller if need be"""
    with tempfile.TemporaryDirectory(prefix='sxprint-') as d:
        parts, a = [], 0
        while a < len(wide):
            b = a                       # a run of pages that lie the same way
            while b < len(wide) and wide[b] == wide[a]:
                b += 1
            parts.append(os.path.join(d, '%d.pdf' % a) if a or b < len(wide) else out)
            # pdftocairo swaps the paper's sides for a page that is wide
            pw, ph = (h, w) if wide[a] else (w, h)
            code, msg = run(['pdftocairo', '-pdf', '-paperw', str(pw), '-paperh', str(ph),
                             '-f', str(a + 1), '-l', str(b), path, parts[-1]])
            if code != 0:
                print('pdftocairo: ' + msg[-200:], file=sys.stderr)
                return False
            a = b
        if len(parts) > 1 and run(['pdfunite'] + parts + [out])[0] != 0:
            return False
    return os.path.getsize(out) > 0


def lay_out(path, printer, layout, extra):
    """the file as a PDF whose pages lie as `layout` says ('landscape' or
    'portrait'), in a new file; None when it does already or can't be made
    so here. A PDF's pages are put on the other sheet, smaller where they
    must be; a text gets longer lines, a picture the whole wide sheet."""
    wide = pdf_pages(path)
    want = 1 if layout == 'landscape' else 0
    if WINDOWS or not layout or (wide and wide[0] == want) or not (wide or want):
        return None
    w, h = media_points(media_of(printer, extra))
    if want:
        w, h = max(w, h), min(w, h)
    fd, out = tempfile.mkstemp(prefix='sxprint-', suffix='.pdf')
    os.close(fd)
    ok = False
    try:
        if wide:
            ok = other_sheet(path, out, wide, w, h)
        elif shutil.which('cupsfilter'):
            fd, ppd = tempfile.mkstemp(prefix='sxprint-', suffix='.ppd')
            try:
                with os.fdopen(fd, 'w') as f:
                    f.write(preview_ppd(w, h))
                # 3: a picture stays as it is, whichever way fits better
                opts = ['-o', 'orientation-requested=3']
                for o in extra[1::2]:
                    if o.startswith('print-scaling='):
                        opts += ['-o', o]
                ok = cups_filter(path, out, ppd, opts)
            finally:
                os.unlink(ppd)
    except (OSError, subprocess.SubprocessError) as e:
        print('lay_out: %s' % e, file=sys.stderr)
    if ok:
        return out
    os.unlink(out)
    print("print: can't lay the pages out in %s here.\n%s" % (layout, PREVIEW_HELP),
          file=sys.stderr)
    return None


def turns(wide, extra):
    """how the printed sheets must be turned to be read: a function from a
    sheet's number (from 0) to quarter turns clockwise. CUPS always gives
    the sheets upright and turns what is on them: a wide page, or two or
    six pages on a sheet, a quarter each."""
    up, pages = 1, None
    for i in range(0, len(extra) - 1, 2):
        if extra[i] == '-o' and extra[i + 1].startswith('number-up='):
            up = int(extra[i + 1][10:])
        elif extra[i] == '-P':
            pages = extra[i + 1]
    if pages:
        on = set()
        for r in pages.split(','):
            a, dash, b = r.partition('-')
            last = int(b) if b else len(wide) if dash else int(a)
            on.update(range(int(a), min(last, len(wide)) + 1))
        wide = [wide[n - 1] for n in sorted(on) if n > 0]
    if not wide:
        return lambda sheet: 0
    if up == 1:
        return lambda sheet: wide[min(sheet, len(wide) - 1)]
    return lambda sheet: wide[0] + (up in (2, 6))


def in_order(wide, extra):
    """lp's choices, with the pages of a sheet in the order they are read:
    CUPS counts along the upright sheet, across the lines of wide pages"""
    if wide[:1] == [1] and any(re.match(r'number-up=(?!1$|2$)', o) for o in extra[1::2]):
        return list(extra) + ['-o', 'number-up-layout=btlr']
    return list(extra)


def turn_pgm(path, quarters):
    """turn a grey picture clockwise"""
    with open(path, 'rb') as f:
        data = f.read()
    m = re.match(rb'P5\s+(\d+)\s+(\d+)\s+255\s', data)
    if not m or not quarters:
        return
    w, h = int(m.group(1)), int(m.group(2))
    px = data[m.end():m.end() + w * h]
    if quarters == 2:
        px = px[::-1]
    else:
        px = b''.join(px[w * (h - 1) + x::-w] for x in range(w))
        w, h = h, w
    with open(path, 'wb') as f:
        f.write(b'P5\n%d %d\n255\n' % (w, h) + px)


def print_file(path, text, printer, copies, layout, extra=()):
    """print one file; (ok, a short message for the laptop)"""
    landscape = layout == 'landscape'
    if WINDOWS:
        q = printer.replace("'", "''")
        f = path.replace("'", "''")
        if text:
            script = ("$t = Get-Content -LiteralPath '%s'; for ($i = 0; $i -lt %d; $i++) "
                      "{ $t | Out-Printer -Name '%s' }" % (f, copies, q))
        else:
            script = ("for ($i = 0; $i -lt %d; $i++) { Start-Process -FilePath '%s' "
                      "-Verb PrintTo -ArgumentList '\"%s\"' -Wait }" % (copies, f, q))
        code, out = powershell(script)
        if code != 0:
            return False, out.splitlines()[-1][:70] if out else 'Windows could not print it'
        return True, 'Sent to ' + printer + (' (landscape is not offered here)' if landscape and text else '')
    st = queue_stopped(printer)
    if st:
        return False, stopped_reply(printer, *st)
    cmd = ['lp', '-d', printer, '-n', str(copies)]
    laid = lay_out(path, printer, layout, extra)
    try:
        wide = pdf_pages(laid or path)
        cmd += in_order(wide, extra)
        if landscape and not laid and wide[:1] != [1]:
            cmd += ['-o', 'landscape']      # the best there is without the tools
        code, out = run(cmd + [laid or path])
    finally:
        if laid:
            os.unlink(laid)
    if code != 0:
        problems = cups_problems()
        if problems:
            print('print: ' + '; '.join(problems) + '\n' + CUPS_HELP, file=sys.stderr)
            if 'scheduler' in problems[0]:
                return False, "The PC's printing service (CUPS) isn't running"
            return False, "The PC's printing isn't set up: see the server's window"
        if 'No such file or directory' in out:
            # what lp says when CUPS can't make a queue for a printer it
            # only found on the network, usually because NAME.local
            # doesn't resolve here
            print(HOSTS_HELP, file=sys.stderr)
            return False, "The PC can't reach the printer: see the server's window"
        return False, (out.splitlines()[-1] if out else 'lp failed')[:70]
    m = re.search(r'request id is (\S+)', out)
    job = m.group(1) if m else None
    # CUPS takes the job even when it can't reach the printer, then stops
    # the queue a moment later: watch it for a few seconds, so the laptop
    # doesn't say "sent" for a job that waits for ever
    for _ in range(STOP_WAIT):
        if job and not job_pending(job):
            return True, 'Printed on %s (%s)' % (printer, job)
        time.sleep(1)
        st = queue_stopped(printer)
        if st:
            return False, stopped_reply(printer, *st)
    return True, 'Sent to %s%s' % (printer, ' as ' + job if job else '')


# ---------- print preview (--print) ----------
#
# The laptop's Print window can show the pages before they are printed:
# it sends the file with PUT /preview/<name> and the same choices as a
# print, and fetches each page as a small grey picture (GET
# /previews/<file>.pgm). The pages are made the way CUPS makes them for
# the printer: cupsfilter runs CUPS's own filters (texttopdf for text,
# imagetopdf for pictures, pdftopdf for pages a sheet, the page range,
# landscape and scaling) into a PDF, and pdftoppm (poppler) draws its
# pages. cupsfilter needs a PPD: the queue's own when it has one this
# server can read, else a small one made here for the chosen paper, with
# the 4.2 mm margins most printers without a driver have.

PREVIEW_PAGES = 30          # pages drawn at most
PREVIEW_KEEP = 15 * 60      # seconds a preview's pictures are kept
PREVIEW_HELP = """\
  The Print window's preview needs CUPS's filters and poppler here:
    Alpine:          sudo apk add cups cups-filters poppler-utils
    Debian/Ubuntu:   sudo apt install cups cups-filters poppler-utils
    Fedora:          sudo dnf install cups cups-filters poppler-utils
    macOS:           brew install poppler"""
_preview_dir = None


def preview_dir():
    """the folder of the preview pictures; old ones are removed"""
    global _preview_dir
    if _preview_dir is None:
        _preview_dir = tempfile.mkdtemp(prefix='sxpreview-')
    now = time.time()
    for n in os.listdir(_preview_dir):
        f = os.path.join(_preview_dir, n)
        try:
            if now - os.path.getmtime(f) > PREVIEW_KEEP:
                os.unlink(f)
        except OSError:
            pass
    return _preview_dir


def media_points(media):
    """(width, height) in points of an IPP media name such as
    na_letter_8.5x11in or iso_a4_210x297mm; Letter if it has no size"""
    m = re.search(r'_(\d+(?:\.\d+)?)x(\d+(?:\.\d+)?)(in|mm)$', media or '')
    if not m:
        return 612, 792
    k = 72 if m.group(3) == 'in' else 72 / 25.4
    return round(float(m.group(1)) * k), round(float(m.group(2)) * k)


def preview_ppd(w, h):
    """a small PPD for cupsfilter: one paper size, 12-point margins"""
    size = '<</PageSize[%d %d]/ImagingBBox null>>setpagedevice' % (w, h)
    return '\n'.join([
        '*PPD-Adobe: "4.3"', '*FormatVersion: "4.3"', '*FileVersion: "1.0"',
        '*LanguageVersion: English', '*LanguageEncoding: ISOLatin1',
        '*PCFileName: "SXPREV.PPD"', '*Manufacturer: "SX-Linux"',
        '*Product: "(Preview)"', '*ModelName: "SX-Linux preview"',
        '*ShortNickName: "SX-Linux preview"', '*NickName: "SX-Linux preview"',
        '*PSVersion: "(3010.000) 0"', '*LanguageLevel: "3"', '*ColorDevice: True',
        '*DefaultColorSpace: RGB', '*FileSystem: False', '*Throughput: "1"',
        '*LandscapeOrientation: Plus90', '*TTRasterizer: Type42',
        '*OpenUI *PageSize/Media Size: PickOne', '*OrderDependency: 10 AnySetup *PageSize',
        '*DefaultPageSize: Chosen', '*PageSize Chosen/Chosen: "%s"' % size,
        '*CloseUI: *PageSize',
        '*OpenUI *PageRegion: PickOne', '*OrderDependency: 10 AnySetup *PageRegion',
        '*DefaultPageRegion: Chosen', '*PageRegion Chosen/Chosen: "%s"' % size,
        '*CloseUI: *PageRegion',
        '*DefaultImageableArea: Chosen',
        '*ImageableArea Chosen/Chosen: "12 12 %d %d"' % (w - 12, h - 12),
        '*DefaultPaperDimension: Chosen',
        '*PaperDimension Chosen/Chosen: "%d %d"' % (w, h), ''])


def make_preview(path, printer, layout, extra, pw, ph):
    """the pages of a print as PGM files of at most pw x ph pixels in
    preview_dir(); (pages drawn, pages in all, their names) or a short
    reason for the laptop"""
    if WINDOWS:
        return "The preview isn't offered on Windows"
    if not shutil.which('cupsfilter') or not shutil.which('pdftoppm'):
        print('preview: cupsfilter or pdftoppm is missing.\n' + PREVIEW_HELP, file=sys.stderr)
        return "The PC can't make previews: see the server's window"
    media = media_of(printer, extra)
    d = preview_dir()
    stamp = '%x%04x' % (int(time.time()), os.getpid() & 0xffff) + os.urandom(2).hex()
    pdf = os.path.join(d, stamp + '.pdf')
    ppd = '/etc/cups/ppd/%s.ppd' % printer
    tmp_ppd = laid = None
    try:
        if media or not os.access(ppd, os.R_OK):
            # the chosen paper is easiest in a PPD of our own
            tmp_ppd = os.path.join(d, stamp + '.ppd')
            with open(tmp_ppd, 'w') as f:
                f.write(preview_ppd(*media_points(media)))
            ppd = tmp_ppd
        laid = lay_out(path, printer, layout, extra)
        wide = pdf_pages(laid or path) or [0]
        if layout == 'landscape' and not laid and wide[:1] != [1]:
            return "The PC can't print this in landscape: see the server's window"
        opts = []
        args = in_order(wide, extra)        # lp's arguments: -o KEY=VALUE, -P PAGES
        for i in range(0, len(args) - 1, 2):
            opts += ['-o', args[i + 1] if args[i] == '-o' else 'page-ranges=' + args[i + 1]]
        if not cups_filter(laid or path, pdf, ppd, opts):
            return "The PC's filters couldn't lay out the file"
        code, out = run(['pdfinfo', pdf]) if shutil.which('pdfinfo') else (1, '')
        m = re.search(r'^Pages:\s+(\d+)', out, re.M)
        total = int(m.group(1)) if m else 0
        turn = turns(wide, extra)
        names = []
        for size in ((pw, -1), (-1, ph)):
            for n in names:
                os.unlink(os.path.join(d, n))
            code, out = run(['pdftoppm', '-gray', '-scale-to-x', str(size[0]),
                             '-scale-to-y', str(size[1]), '-f', '1', '-l',
                             str(PREVIEW_PAGES), pdf, os.path.join(d, stamp)])
            names = sorted((n for n in os.listdir(d) if n.startswith(stamp + '-')
                            and n.endswith('.pgm')),
                           key=lambda n: int(n[len(stamp) + 1:-4]))
            # a page taller than the box: draw them all again, by height
            if not names or pgm_size(os.path.join(d, names[0]))[1] <= ph:
                break
        if not names:
            print('preview: pdftoppm failed: ' + out[-200:], file=sys.stderr)
            return "The PC couldn't draw the pages"
        for i, n in enumerate(names):
            turn_pgm(os.path.join(d, n), turn(i))
        return len(names), max(total, len(names)), names
    except (OSError, subprocess.SubprocessError) as e:
        print('preview: %s' % e, file=sys.stderr)
        return "The PC couldn't make the preview"
    finally:
        for f in (pdf, tmp_ppd, laid):
            if f and os.path.exists(f):
                os.unlink(f)


def pgm_size(path):
    """(width, height) of a PGM file"""
    with open(path, 'rb') as f:
        head = f.read(64).split()
    return int(head[1]), int(head[2])


# ---------- scanning (--scan) ----------
#
# Scanners that print too (and most network scanners from the last ten
# years) speak eSCL, also called AirScan: plain HTTP with small XML
# documents. GET <base>/ScannerCapabilities says what it can do, POST
# <base>/ScanJobs starts a scan and answers with the job's address, and
# each GET <job>/NextDocument gives one page as a JPEG until a 404 says
# there are no more. The scanner's JPEGs become one PDF here (no extra
# Python packages needed); the laptop's grey preview needs Pillow.

SCAN_SIZES = (('letter', 'Letter', 2550, 3300), ('a4', 'A4', 2480, 3508),
              ('legal', 'Legal', 2550, 4200), ('glass', 'Whole glass', 0, 0))
SCAN_COLOURS = (('Grayscale8', 'Grey'), ('RGB24', 'Colour'))
SCAN_SOURCES = (('Platen', 'Glass'), ('Feeder', 'Document feeder'),
                ('Duplex', 'Feeder, both sides'))
SCAN_EVERY = 300            # seconds the list of scanners is kept
scan_urls = []              # from --scan URL
scan_lock = threading.Lock()       # the list of scanners
scan_job_lock = threading.Lock()   # one scan at a time
scanners_cache = [0.0, []]  # time, [(name, base URL, capabilities)]


def escl_open(url, data=None, timeout=10):
    """a request to a scanner on the LAN: never through a proxy, and an
    https scanner's own certificate is accepted (it signs it itself)"""
    handlers = [urllib.request.ProxyHandler({})]
    if url.startswith('https:'):
        handlers.append(urllib.request.HTTPSHandler(context=ssl._create_unverified_context()))
    req = urllib.request.Request(url, data=data, method='POST' if data else 'GET')
    if data:
        req.add_header('Content-Type', 'text/xml')
    return urllib.request.build_opener(*handlers).open(req, timeout=timeout)


def xall(el, name):
    """the elements called name (any XML namespace) inside el"""
    return [e for e in el.iter() if e.tag.rsplit('}', 1)[-1] == name]


def xtext(el, name, default=''):
    e = xall(el, name)
    return (e[0].text or '').strip() if e else default


def escl_caps(base):
    """what the scanner at base can do, or None"""
    try:
        with escl_open(base + '/ScannerCapabilities', timeout=6) as r:
            root = ET.fromstring(r.read())
    except (OSError, ET.ParseError, ValueError):
        return None
    caps = {'name': xtext(root, 'MakeAndModel') or urllib.parse.urlsplit(base).hostname,
            'sources': {}}
    for tag, src in (('PlatenInputCaps', 'Platen'), ('AdfSimplexInputCaps', 'Feeder'),
                     ('AdfDuplexInputCaps', 'Duplex')):
        for el in xall(root, tag)[:1]:
            def num(n, d):
                try:
                    return int(xtext(el, n, str(d)))
                except ValueError:
                    return d
            ext = [e.text.strip() for e in xall(el, 'DocumentFormatExt') if e.text]
            formats = [e.text.strip() for e in xall(el, 'DocumentFormat') if e.text] + ext
            caps['sources'][src] = {
                'maxw': num('MaxWidth', 2550), 'maxh': num('MaxHeight', 3300),
                'colours': [e.text.strip() for e in xall(el, 'ColorMode') if e.text],
                'formats': formats, 'ext': bool(ext),
                'res': sorted(set(int(e.text) for e in xall(el, 'XResolution')
                                  if e.text and e.text.strip().isdigit()))}
    # some feeders say "both sides" as an option of the one-sided feeder
    if 'Feeder' in caps['sources'] and 'Duplex' not in caps['sources'] and \
            any((e.text or '').strip() == 'Duplex' for e in xall(root, 'AdfOption')):
        caps['sources']['Duplex'] = caps['sources']['Feeder']
    return caps if caps['sources'] else None


def scanner_bases():
    """eSCL addresses to try: --scan URL, then DNS-SD (_uscan, _uscans),
    then the hosts of CUPS's printers (a printer that scans answers at
    http://<it>/eSCL)"""
    bases = list(scan_urls)
    if not WINDOWS and shutil.which('avahi-browse'):
        for svc, scheme in (('_uscan._tcp', 'http'), ('_uscans._tcp', 'https')):
            code, out = run(['timeout', '6', 'avahi-browse', '-rpt', svc])
            for ln in out.splitlines():
                f = ln.split(';')
                if len(f) < 10 or f[0] != '=' or f[2] != 'IPv4':
                    continue
                rs = 'eSCL'
                for t in re.findall(r'"([^"]*)"', f[9]):
                    if t.startswith('rs='):
                        rs = t[3:].strip('/')
                bases.append('%s://%s:%s/%s' % (scheme, f[7], f[8], rs))
    if not WINDOWS and shutil.which('lpstat'):
        code, out = run(['lpstat', '-v'])
        for m in re.finditer(r'device for \S+: (\S+)', out):
            host = urllib.parse.urlsplit(m.group(1)).hostname
            if host and host not in ('localhost', '127.0.0.1'):
                bases.append('http://%s/eSCL' % host)
    return bases


def scanners():
    """[(name, base, caps)] of the scanners found, kept a few minutes"""
    with scan_lock:
        if time.time() - scanners_cache[0] < SCAN_EVERY and scanners_cache[1]:
            return scanners_cache[1]
        found, seen, names = [], set(), set()
        for base in scanner_bases():
            host = urllib.parse.urlsplit(base).hostname or ''
            try:
                addr = socket.gethostbyname(host)
            except OSError:
                addr = host
            if addr in seen:
                continue
            caps = escl_caps(base.rstrip('/'))
            if not caps:
                continue
            seen.add(addr)
            name = re.sub(r'[|\r\n]', ' ', caps['name'])[:40]
            n = 2
            while name in names:
                name = '%s (%d)' % (caps['name'][:36], n)
                n += 1
            names.add(name)
            found.append((name, base.rstrip('/'), caps))
        scanners_cache[:] = [time.time(), found]
        return found


def scan_options(caps):
    """[(key, label, default, [(value, label)])] for the Scan window"""
    srcs = caps['sources']
    first = srcs.get('Platen') or next(iter(srcs.values()))
    opts = []
    have = [(k, n) for k, n in SCAN_SOURCES if k in srcs]
    if len(have) > 1:
        opts.append(('source', 'Source', have[0][0], have))
    colours = [(k, n) for k, n in SCAN_COLOURS if k in first['colours']] or [SCAN_COLOURS[0]]
    opts.append(('colour', 'Colour', colours[0][0], colours))
    res = [r for r in first['res'] if 75 <= r <= 600] or [300]
    best = min(res, key=lambda r: abs(r - 300))
    opts.append(('res', 'Resolution', str(best), [(str(r), '%d dpi' % r) for r in res]))
    maxw = max(c['maxw'] for c in srcs.values())
    maxh = max(c['maxh'] for c in srcs.values())
    sizes = [(k, n) for k, n, w, h in SCAN_SIZES if not w or (w <= maxw + 30 and h <= maxh + 30)]
    opts.append(('size', 'Glass size', 'letter' if ('letter', 'Letter') in sizes else 'glass', sizes))
    opts.append(('format', 'Save as', 'pdf', [('pdf', 'PDF'), ('jpeg', 'JPEG')]))
    return opts


def jpeg_size(data):
    """width, height and colour components of a JPEG"""
    i = 2
    while i + 9 < len(data):
        if data[i] != 0xFF:
            i += 1
            continue
        m = data[i + 1]
        if m == 0xFF:
            i += 1
            continue
        if m in (0x01, 0xD8) or 0xD0 <= m <= 0xD7:
            i += 2
            continue
        if 0xC0 <= m <= 0xCF and m not in (0xC4, 0xC8, 0xCC):
            return (int.from_bytes(data[i + 7:i + 9], 'big'),
                    int.from_bytes(data[i + 5:i + 7], 'big'), data[i + 9])
        i += 2 + int.from_bytes(data[i + 2:i + 4], 'big')
    raise ValueError('not a JPEG')


def make_pdf(pages, dpi):
    """a PDF with one JPEG a page, at its size on paper"""
    objs = [b'', b'']           # the catalog and the page tree, written last
    kids = []

    def add(b):
        objs.append(b)
        return len(objs)
    for jpg in pages:
        w, h, n = jpeg_size(jpg)
        space = {1: b'DeviceGray', 4: b'DeviceCMYK'}.get(n, b'DeviceRGB')
        pw, ph = w * 72.0 / dpi, h * 72.0 / dpi
        img = add(b'<< /Type /XObject /Subtype /Image /Width %d /Height %d /ColorSpace /%s '
                  b'/BitsPerComponent 8 /Filter /DCTDecode /Length %d >>\nstream\n'
                  % (w, h, space, len(jpg)) + jpg + b'\nendstream')
        draw = b'q %.2f 0 0 %.2f 0 0 cm /Im0 Do Q' % (pw, ph)
        content = add(b'<< /Length %d >>\nstream\n' % len(draw) + draw + b'\nendstream')
        kids.append(add(b'<< /Type /Page /Parent 2 0 R /MediaBox [0 0 %.2f %.2f] '
                        b'/Resources << /XObject << /Im0 %d 0 R >> >> /Contents %d 0 R >>'
                        % (pw, ph, img, content)))
    objs[0] = b'<< /Type /Catalog /Pages 2 0 R >>'
    objs[1] = b'<< /Type /Pages /Kids [%s] /Count %d >>' % (
        b' '.join(b'%d 0 R' % k for k in kids), len(kids))
    out = bytearray(b'%PDF-1.4\n%\xe2\xe3\xcf\xd3\n')
    offsets = []
    for i, o in enumerate(objs, 1):
        offsets.append(len(out))
        out += b'%d 0 obj\n' % i + o + b'\nendobj\n'
    xref = len(out)
    out += b'xref\n0 %d\n0000000000 65535 f \n' % (len(objs) + 1)
    out += b''.join(b'%010d 00000 n \n' % o for o in offsets)
    out += b'trailer\n<< /Size %d /Root 1 0 R >>\nstartxref\n%d\n%%%%EOF\n' % (len(objs) + 1, xref)
    return bytes(out)


def grey_preview(jpg, pw, ph):
    """a small grey picture (PGM) of a JPEG page for the laptop, or None
    without Pillow"""
    try:
        from PIL import Image
    except ImportError:
        return None
    try:
        im = Image.open(io.BytesIO(jpg))
        im.draft('L', (pw * 2, ph * 2))     # decode a JPEG at a fraction of its size
        im = im.convert('L')
        im.thumbnail((pw, ph))
    except (OSError, ValueError):
        return None
    return b'P5\n%d %d\n255\n' % im.size + im.tobytes()


class ScanError(Exception):
    """a reason short enough for the laptop's status line"""


def escl_scan(base, caps, o):
    """scan with the choices o; the pages, as the scanner sent them"""
    src = o['source']
    c = caps['sources'][src]
    w, h = next(((sw, sh) for k, n, sw, sh in SCAN_SIZES if k == o['size']), (0, 0))
    if not w:
        w, h = c['maxw'], c['maxh']
    w, h = min(w, c['maxw']), min(h, c['maxh'])
    fmt = 'image/jpeg' if 'image/jpeg' in c['formats'] or not c['formats'] else 'application/pdf'
    try:
        with escl_open(base + '/ScannerStatus', timeout=6) as r:
            st = ET.fromstring(r.read())
        if xtext(st, 'State', 'Idle') not in ('Idle', ''):
            raise ScanError('The scanner is busy. Try again soon.')
        if src != 'Platen':
            print('scan: the feeder says %s' % (xtext(st, 'AdfState') or 'nothing'))
        if src != 'Platen' and 'Empty' in xtext(st, 'AdfState'):
            raise ScanError('Put the pages in the document feeder')
    except (OSError, ET.ParseError):
        pass                            # some scanners have no status page
    # The glass gets the page size as a scan region. The feeder gets only
    # the source, colour, format, resolution and Duplex: Josh's Brother
    # DCP-L2640DW scanned the glass when a feeder request also had a
    # scan region and DocumentFormatExt (as sane-airscan sends it), and
    # pulled the page in with this short one. A feeder scans the whole
    # page anyway. Elements in the eSCL schema's order.
    feeder = src != 'Platen'
    region = ('<pwg:ScanRegions><pwg:ScanRegion>'
              '<pwg:ContentRegionUnits>escl:ThreeHundredthsOfInches</pwg:ContentRegionUnits>'
              '<pwg:XOffset>0</pwg:XOffset><pwg:YOffset>0</pwg:YOffset>'
              '<pwg:Width>%d</pwg:Width><pwg:Height>%d</pwg:Height>'
              '</pwg:ScanRegion></pwg:ScanRegions>' % (w, h))
    ext = '<scan:DocumentFormatExt>%s</scan:DocumentFormatExt>' % fmt
    settings = ('<?xml version="1.0" encoding="UTF-8"?>'
                '<scan:ScanSettings xmlns:pwg="http://www.pwg.org/schemas/2010/12/sm" '
                'xmlns:scan="http://schemas.hp.com/imaging/escl/2011/05/03">'
                '<pwg:Version>2.0</pwg:Version>%s'
                '<pwg:InputSource>%s</pwg:InputSource>'
                '<scan:ColorMode>%s</scan:ColorMode>'
                '<pwg:DocumentFormat>%s</pwg:DocumentFormat>%s'
                '<scan:XResolution>%s</scan:XResolution><scan:YResolution>%s</scan:YResolution>'
                '%s</scan:ScanSettings>' % (
                    '' if feeder else region, 'Feeder' if feeder else 'Platen',
                    o['colour'], fmt, ext if c.get('ext') and not feeder else '',
                    o['res'], o['res'],
                    '<scan:Duplex>%s</scan:Duplex>' % ('true' if src == 'Duplex' else 'false')
                    if feeder else ''))
    print('scan: asking %s/ScanJobs for %s, %s, %s dpi' % (base, 'Feeder' if feeder else 'Platen',
                                                       o['colour'], o['res']))
    try:
        with escl_open(base + '/ScanJobs', settings.encode(), timeout=30) as r:
            job = r.headers.get('Location', '')
    except urllib.error.HTTPError as e:
        if e.code == 503:
            raise ScanError('The scanner is busy. Try again soon.')
        if e.code == 409 and src != 'Platen':
            raise ScanError('Put the pages in the document feeder')
        raise ScanError('The scanner said %d %s' % (e.code, e.reason))
    except OSError as e:
        raise ScanError("Can't reach the scanner (%s)" % getattr(e, 'reason', e))
    if not job:
        raise ScanError("The scanner didn't start the scan")
    job = urllib.parse.urljoin(base + '/', job).rstrip('/')
    pages, end = [], time.time() + 600
    while True:
        if pages and src != 'Platen':
            time.sleep(1)       # Brother feeders want a pause between pages (sane-airscan)
        try:
            with escl_open(job + '/NextDocument', timeout=120) as r:
                pages.append(r.read())
        except urllib.error.HTTPError as e:
            if e.code == 503 and time.time() < end:     # still scanning
                time.sleep(1)
                continue
            if e.code == 404 or pages:                  # no more pages
                break
            raise ScanError('The scanner said %d %s' % (e.code, e.reason))
        except OSError as e:
            if pages:
                break
            raise ScanError('The scan broke off (%s)' % getattr(e, 'reason', e))
        if src == 'Platen':
            try:        # one page; asking again lets the scanner end the job
                escl_open(job + '/NextDocument', timeout=10).close()
            except OSError:
                pass
            break
    return pages, fmt


def save_scan(folder, pages, fmt, o, pw, ph):
    """the pages into FOLDER/scans as a PDF or JPEGs, plus a preview;
    [(file, bytes)] and the preview's name or ''"""
    d = os.path.join(folder, 'scans')
    os.makedirs(d, exist_ok=True)
    base = time.strftime('scan-%y%m%d-%H%M%S')
    stamp, n = base, 0
    while any(f.startswith(stamp + '.') or f.startswith(stamp + '-') for f in os.listdir(d)):
        n += 1                          # a second scan in the same second
        stamp = base + chr(ord('a') + n % 26)
    files = []
    if fmt == 'application/pdf':
        data = [(stamp + ('-%d' % i if len(pages) > 1 else '') + '.pdf', p)
                for i, p in enumerate(pages, 1)]
    elif o['format'] == 'pdf':
        data = [(stamp + '.pdf', make_pdf(pages, int(o['res'])))]
    else:
        data = [(stamp + ('-%d' % i if len(pages) > 1 else '') + '.jpg', p)
                for i, p in enumerate(pages, 1)]
    for name, body in data:
        with open(os.path.join(d, name), 'wb') as f:
            f.write(body)
        files.append((name, len(body)))
    preview = ''
    if fmt == 'image/jpeg':
        pgm = grey_preview(pages[0], pw, ph)
        if pgm:
            preview = stamp + '.pgm'
            with open(os.path.join(d, preview), 'wb') as f:
                f.write(pgm)
    return files, preview



class Handler(http.server.SimpleHTTPRequestHandler):
    github = None               # the URL, with --github
    printing = False            # --print
    scanning = False            # --scan

    def send_text(self, code, text):
        body = text.encode('latin-1', 'replace')
        self.send_response(code)
        self.send_header('Content-Type', 'text/plain')
        self.send_header('Content-Length', str(len(body)))
        self.end_headers()
        self.wfile.write(body)

    def read_body(self, out, limit=None):
        """the request's body into out (chunked or with a length); its size"""
        got = 0
        if self.headers.get('Transfer-Encoding', '').lower() == 'chunked':
            while True:
                line = self.rfile.readline(64)
                size = int(line.split(b';')[0].strip() or b'0', 16)
                if size == 0:
                    self.rfile.readline(64)
                    break
                data = self.rfile.read(size)
                if len(data) != size:
                    raise IOError('cut short')
                out.write(data)
                got += size
                self.rfile.readline(64)  # CRLF after the chunk
                if limit and got > limit:
                    raise IOError('too big')
        else:
            left = int(self.headers.get('Content-Length', '0'))
            if limit and left > limit:
                raise IOError('too big')
            while left > 0:
                data = self.rfile.read(min(left, 65536))
                if not data:
                    raise IOError('cut short')
                out.write(data)
                got += len(data)
                left -= len(data)
        return got

    def do_print(self):
        """PUT /print/<name>?printer=P&copies=N&layout=landscape"""
        if not self.printing:
            self.send_text(404, 'This server does not print (start it with --print)\n')
            return
        url = urllib.parse.urlsplit(self.path)
        q = urllib.parse.parse_qs(url.query)
        name = os.path.basename(urllib.parse.unquote(url.path[len('/print/'):])) or 'file'
        printer = q.get('printer', [''])[0]
        try:
            copies = max(1, min(99, int(q.get('copies', ['1'])[0])))
        except ValueError:
            copies = 1
        layout = q.get('layout', [''])[0]
        names = dict(printers())
        if not printer:
            printer = next((n for n, d in names.items() if d), '')
        if printer not in names:
            self.send_text(404, 'No printer called %s here\n' % (printer or '(default)'))
            return
        ext = os.path.splitext(name)[1][:5]
        fd, path = tempfile.mkstemp(prefix='sxprint-', suffix=ext)
        try:
            with os.fdopen(fd, 'wb') as out:
                got = self.read_body(out, PRINT_MAX)
            with open(path, 'rb') as f:
                text = is_text(f.read(4096))
            extra = lp_options(printer, q.get('o', []), q.get('pages', [''])[0])
            ok, msg = print_file(path, text, printer, copies, layout, extra)
        except (IOError, ValueError) as e:
            ok, msg = False, 'The file did not arrive whole (%s)' % e
            got, extra = 0, []
        finally:
            if not WINDOWS:          # Windows' print program may still read it
                os.unlink(path)
        print('print %s (%d bytes) on %s x%d %s: %s' % (name, got, printer, copies,
                                                       ' '.join(extra), msg))
        self.send_text(200 if ok else 500, msg + '\n')

    def do_preview(self):
        """PUT /preview/<name>?printer=P&layout=landscape&pages=..&o=..&pw=W&ph=H:
        lay the file out as the printer would and answer "N pages of M" and
        a "page|NAME.pgm" line for each page drawn"""
        if not self.printing:
            self.send_text(404, 'This server does not print (start it with --print)\n')
            return
        url = urllib.parse.urlsplit(self.path)
        q = urllib.parse.parse_qs(url.query)
        name = os.path.basename(urllib.parse.unquote(url.path[len('/preview/'):])) or 'file'
        printer = q.get('printer', [''])[0]
        layout = q.get('layout', [''])[0]
        try:
            pw = max(40, min(640, int(q.get('pw', ['360'])[0])))
            ph = max(40, min(480, int(q.get('ph', ['360'])[0])))
        except ValueError:
            pw = ph = 360
        names = dict(printers())
        if not printer:
            printer = next((n for n, d in names.items() if d), '')
        if printer not in names:
            self.send_text(404, 'No printer called %s here\n' % (printer or '(default)'))
            return
        fd, path = tempfile.mkstemp(prefix='sxprint-', suffix=os.path.splitext(name)[1][:5])
        try:
            with os.fdopen(fd, 'wb') as out:
                got = self.read_body(out, PRINT_MAX)
            extra = lp_options(printer, q.get('o', []), q.get('pages', [''])[0])
            r = make_preview(path, printer, layout, extra, pw, ph)
        except (IOError, ValueError) as e:
            r, got = 'The file did not arrive whole (%s)' % e, 0
        finally:
            os.unlink(path)
        if isinstance(r, str):
            print('preview %s: %s' % (name, r))
            self.send_text(500, r + '\n')
            return
        drawn, total, files = r
        print('preview %s (%d bytes) for %s %s: %d pages' % (name, got, printer,
                                                          ' '.join(extra), total))
        self.send_text(200, '%d pages of %d\n' % (drawn, total) +
                       ''.join('page|%s\n' % n for n in files))

    def send_preview_page(self):
        """GET /previews/<name>.pgm: a page of a preview"""
        n = os.path.basename(urllib.parse.unquote(self.path.split('?')[0]))
        f = os.path.join(preview_dir(), n)
        if not self.printing or not n.endswith('.pgm') or not os.path.isfile(f):
            self.send_text(404, 'That preview is gone: make it again\n')
            return
        with open(f, 'rb') as fh:
            body = fh.read()
        self.send_response(200)
        self.send_header('Content-Type', 'image/x-portable-graymap')
        self.send_header('Content-Length', str(len(body)))
        self.end_headers()
        self.wfile.write(body)

    def do_POST(self):
        """POST /scan?scanner=NAME&o=KEY=VALUE...&pw=W&ph=H: scan, keep the
        file in FOLDER/scans and answer with its name for a GET; or a backup's"""
        url = urllib.parse.urlsplit(self.path)
        if url.path != '/scan':
            self.do_backup('POST')
            return
        if not self.scanning:
            self.send_text(404, 'This server does not scan (start it with --scan)\n')
            return
        q = urllib.parse.parse_qs(url.query)
        want = q.get('scanner', [''])[0]
        found = scanners()
        s = next((x for x in found if x[0] == want or not want), None)
        if not s:
            self.send_text(404, 'No scanner called %s here\n' % (want or '(any)'))
            return
        name, base, caps = s
        opts = scan_options(caps)
        o = {k: d for k, lab, d, vals in opts}
        o.setdefault('source', 'Platen' if 'Platen' in caps['sources'] else next(iter(caps['sources'])))
        for kv in q.get('o', []):
            k, _, v = kv.partition('=')
            if any(k == ok and v in [x[0] for x in vals] for ok, lab, d, vals in opts):
                o[k] = v
        try:
            pw = max(16, min(400, int(q.get('pw', ['176'])[0])))
            ph = max(16, min(400, int(q.get('ph', ['228'])[0])))
        except ValueError:
            pw, ph = 176, 228
        if 'Content-Length' in self.headers:
            self.rfile.read(int(self.headers['Content-Length'] or 0))
        try:
            with scan_job_lock:
                pages, fmt = escl_scan(base, caps, o)
            if not pages:
                raise ScanError('The scanner sent no pages')
            files, preview = save_scan(self.directory, pages, fmt, o, pw, ph)
        except ScanError as e:
            print('scan on %s: %s' % (name, e))
            self.send_text(500, '%s\n' % e)
            return
        except (OSError, ValueError) as e:
            print('scan on %s: failed (%s)' % (name, e))
            self.send_text(500, 'The scan failed here (%s)\n' % e)
            return
        n = len(pages)
        print('scan on %s %s: %s' % (name, ' '.join('%s=%s' % kv for kv in sorted(o.items())),
                                     ', '.join(f for f, b in files)))
        self.send_text(200, 'Scanned %d page%s\n' % (n, '' if n == 1 else 's') +
                       ''.join('%s|%d\n' % fb for fb in files) +
                       ('preview|%s\n' % preview if preview else ''))

    def do_PUT(self):
        """a file to print or preview, or a backup"""
        if self.path.startswith('/print/'):
            self.do_print()
            return
        if self.path.startswith('/preview/'):
            self.do_preview()
            return
        self.do_backup('PUT')

    def do_DELETE(self):
        self.do_backup('DELETE')

    def do_backup(self, what):
        """the requests for backups (see the top of this file); False if it isn't one"""
        path = self.path.split('?')[0]
        top = os.path.join(self.directory, 'backups')
        m = re.match(r'^/backups/([^/]+)/([^/]+)$', path)
        if m:
            user, name = m.groups()
            if not BACKUP_USER.match(user):
                self.send_text(400, 'bad user name\n')
                return True
            d = os.path.join(top, 'users', user)
            key = self.headers.get('X-Backup-Key')
            if what == 'GET' and name == 'list.txt' and not key_known(d):
                self.send_text(200, '?|0|%d\n' % len(backup_files(top)) + backup_list(d))
                return True
            try:
                fits = key_fits(d, key)
            except OSError as e:
                self.send_text(500, 'The server can not use its backups folder (%s)\n' % e.strerror)
                return True
            if not fits:
                if key:
                    print(f'backups of {user}: wrong password', file=sys.stderr)
                    time.sleep(1)       # no quick guessing
                self.send_text(401, 'The backup password is wrong\n' if key else
                               'These backups need their password\n')
                return True
            if what == 'GET' and name == 'list.txt':
                self.send_text(200, '?|1|%d\n' % len(backup_files(top)) + backup_list(d))
                return True
            if what == 'POST' and name == 'adopt':
                self.adopt_backups(top, d, user)
                return True
        else:
            m = re.match(r'^/(backups?)/([^/]+)$', path)
            if not m or (m.group(1) == 'backup') != (what == 'PUT'):
                if what != 'GET':
                    self.send_text(404, 'No such thing here\n')
                return False
            d, name = top, m.group(2)
        if what == 'POST' or not name.endswith('.tar') or not BACKUP_NAME.match(name[:-4]):
            self.send_text(400, 'bad backup name\n')
        elif what == 'PUT':
            self.save_backup(d, name[:-4])
        elif not os.path.isfile(os.path.join(d, name)):
            self.send_text(404, 'That backup is not on the server any more\n')
        elif what == 'DELETE':
            self.delete_backup(d, name[:-4])
        else:
            self.send_backup(os.path.join(d, name))
        return True

    def save_backup(self, d, name):
        try:
            os.makedirs(d, exist_ok=True)
            with backup_lock:               # the name is taken from here on
                path = free_name(d, name)
                tmp = path + '.part'
                out = open(tmp, 'wb')
        except OSError as e:
            self.send_text(500, 'The server can not use its backups folder (%s)\n' % e.strerror)
            return
        try:
            with out:
                got = self.read_body(out)
            if got < 1024:
                raise IOError('too short to be a backup')
            os.replace(tmp, path)
        except (IOError, ValueError) as e:
            if os.path.exists(tmp):
                os.unlink(tmp)
            print(f'backup {name}: failed ({e})', file=sys.stderr)
            self.send_text(400, 'the backup did not arrive whole\n')
            return
        print(f'backup saved: {path} ({got // 1024} KB)')
        self.send_text(200, os.path.basename(path)[:-4] + '\n')

    def delete_backup(self, d, name):
        """move it to the deleted folder, so a slip can be undone"""
        path = os.path.join(d, name + '.tar')
        gone = os.path.join(d, 'deleted')
        try:
            os.makedirs(gone, exist_ok=True)
            dest = free_name(gone, name)
            os.replace(path, dest)
        except OSError as e:
            self.send_text(500, 'The server could not delete it (%s)\n' % e.strerror)
            return
        print(f'backup deleted: {path} (kept as {dest})')
        self.send_text(200, 'deleted\n')

    def adopt_backups(self, top, d, user):
        """the backups from before the laptop had users become this user's"""
        n = 0
        try:
            for name in backup_files(top):
                os.replace(os.path.join(top, name + '.tar'), free_name(d, name))
                n += 1
        except OSError as e:
            self.send_text(500, 'The server could not move them (%s)\n' % e.strerror)
            return
        print(f'{n} older backup(s) moved to {d}')
        self.send_text(200, '%d\n' % n)

    def send_backup(self, path):
        try:
            with open(path, 'rb') as f:
                self.send_response(200)
                self.send_header('Content-Type', 'application/x-tar')
                self.send_header('Content-Length', str(os.fstat(f.fileno()).st_size))
                self.end_headers()
                shutil.copyfileobj(f, self.wfile, 65536)
        except ConnectionError:
            print('the laptop went away during a restore', file=sys.stderr)

    def send_head(self):
        """a plain file of FOLDER, but the backups only go out through do_backup"""
        if is_inside(self.translate_path(self.path), os.path.join(self.directory, 'backups')):
            self.send_error(404, 'File not found')
            return None
        return super().send_head()

    def do_GET(self):
        if self.path.startswith('/previews/'):
            self.send_preview_page()
            return
        if self.path.split('?')[0] == '/backups.txt':
            self.send_text(200, backup_list(os.path.join(self.directory, 'backups')))
            return
        if self.path.startswith('/backups/') and self.do_backup('GET'):
            return
        if self.path.split('?')[0] == '/printers.txt':
            if not self.printing:
                self.send_text(404, 'This server does not print (start it with --print)\n')
            else:
                self.send_text(200, ''.join('%s|%d|\n' % (n, d) for n, d in printers()))
            return
        if self.path.split('?')[0] == '/options.txt':
            q = urllib.parse.parse_qs(urllib.parse.urlsplit(self.path).query)
            printer = q.get('printer', [''])[0]
            if not self.printing or printer not in dict(printers()):
                self.send_text(404, 'No such printer here\n')
            else:
                self.send_text(200, ''.join(
                    '%s|%s|%s|%s\n' % (k, lab, d, '|'.join('%s=%s' % c for c in vals))
                    for k, lab, d, vals in printer_options(printer)))
            return
        if self.path.split('?')[0] == '/scanners.txt':
            if not self.scanning:
                self.send_text(404, 'This server does not scan (start it with --scan)\n')
            else:
                self.send_text(200, ''.join('%s|\n' % n for n, b, c in scanners()))
            return
        if self.path.split('?')[0] == '/scanopts.txt':
            q = urllib.parse.parse_qs(urllib.parse.urlsplit(self.path).query)
            want = q.get('scanner', [''])[0]
            s = next((x for x in scanners() if x[0] == want), None) if self.scanning else None
            if not s:
                self.send_text(404, 'No such scanner here\n')
            else:
                self.send_text(200, ''.join(
                    '%s|%s|%s|%s\n' % (k, lab, d, '|'.join('%s=%s' % c for c in vals))
                    for k, lab, d, vals in scan_options(s[2])))
            return
        if self.path.split('?')[0] in ('/index.txt', '/'):
            if self.github:
                github_update(self.directory, self.github)
            text, problems = build_index(self.directory)
            for p in problems:
                print('  skipped', p, file=sys.stderr)
            body = text.encode('latin-1', 'replace')
            self.send_response(200)
            self.send_header('Content-Type', 'text/plain')
            self.send_header('Content-Length', str(len(body)))
            self.end_headers()
            self.wfile.write(body)
            return
        super().do_GET()


def main():
    ap = argparse.ArgumentParser(description='Serve SX-Linux packages to the Store program.')
    ap.add_argument('folder', nargs='?', default='store')
    ap.add_argument('--port', type=int, default=8386)
    ap.add_argument('--github', nargs='?', const=GITHUB_STORE, metavar='URL',
                    help='keep the packages up to date with the nightly build on GitHub')
    ap.add_argument('--print', action='store_true',
                    help="print files the laptop sends on this PC's printers")
    ap.add_argument('--scan', nargs='?', const='', metavar='URL',
                    help="scan for the laptop on this network's scanners (eSCL); URL, such as "
                         "http://PRINTER/eSCL, when one isn't found by itself")
    a = ap.parse_args()
    folder = os.path.abspath(a.folder)
    os.makedirs(folder, exist_ok=True)
    if a.github:
        Handler.github = a.github
        github_update(folder, a.github, force=True)
    if a.print:
        Handler.printing = True
        ps = printers()
        problems = cups_problems()
        if problems:
            print('Printing may not work: ' + '; '.join(problems) + '.\n' + CUPS_HELP)
        print('Printing on: ' + (', '.join(n + (' (default)' if d else '') for n, d in ps)
                                 if ps else 'no printers found'))
        if not WINDOWS and not (shutil.which('cupsfilter') and shutil.which('pdftoppm')):
            print('The Print window shows no preview until cupsfilter and pdftoppm '
                  'are installed.\n' + PREVIEW_HELP)
    if a.scan is not None:
        Handler.scanning = True
        if a.scan:
            scan_urls.append(a.scan.rstrip('/'))
        ss = scanners()
        print('Scanning on: ' + (', '.join(n for n, b, c in ss) if ss else
                                 'no scanners found yet (give one with --scan URL)'))
        try:
            import PIL      # noqa: F401
        except ImportError:
            print('The Scan window shows no preview until Pillow is installed '
                  '(pip install pillow, or apk add py3-pillow on Alpine).')
    text, problems = build_index(folder)
    for p in problems:
        print('  skipped', p)
    print(f'{len(text.splitlines())} package(s) in {folder}')
    try:
        s = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
        s.connect(('192.0.2.1', 9))     # no packet is sent; finds the LAN address
        ip = s.getsockname()[0]
        s.close()
    except OSError:
        ip = '<this PC>'
    print(f'Store server on port {a.port}. In the Store on the laptop, set the server to {ip}:{a.port}')
    handler = lambda *args, **kw: Handler(*args, directory=folder, **kw)
    http.server.ThreadingHTTPServer(('0.0.0.0', a.port), handler).serve_forever()


if __name__ == '__main__':
    main()
