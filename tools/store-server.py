#!/usr/bin/env python3
"""store-server.py - the SX-Linux software store (from SX-ELKS), served from a PC on the LAN.

Usage:  python3 tools/store-server.py [FOLDER] [--port 8386] [--github] [--print]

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
Packages of your own in FOLDER are kept.

Backups: the Backup program on the laptop (sxbackup) sends a tar file of
its settings and files with PUT /backup/<name>.tar (chunked); it is kept
as FOLDER/backups/<name>.tar. GET /backups.txt lists them
(name|KB|date), and GET /backups/<name>.tar sends one back for a restore.
DELETE /backups/<name>.tar (the Backup program's Delete...) moves it to
FOLDER/backups/deleted/, out of the list; empty that folder by hand.

Printing (only with --print): the laptop's Print window (sxprint) asks
GET /printers.txt for this PC's printers (name|1 for the default|) and
sends a file with PUT /print/<file name>?printer=P&copies=N&layout=landscape,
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
"""
import argparse
import http.server
import io
import os
import re
import shutil
import socket
import subprocess
import sys
import tarfile
import tempfile
import threading
import time
import urllib.parse
import urllib.request

GITHUB_STORE = ('https://github.com/RapidFire770/sx-linux/releases/download/'
                'nightly/sx-linux-store.tar.gz')
GITHUB_EVERY = 600          # seconds between checks
github_lock = threading.Lock()
github_last = [0.0]

SHORT = re.compile(r'^[a-z0-9_-]{1,8}(\.[a-z0-9_-]{1,3})?$')
BACKUP_NAME = re.compile(r'^[A-Za-z0-9_-]{1,24}$')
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
                    if not m.isfile() or not SHORT.match(base) or not base.endswith('.tar'):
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


def backup_list(folder):
    """backups.txt: name|KB|date, newest first"""
    d = os.path.join(folder, 'backups')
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


def print_file(path, text, printer, copies, landscape, extra=()):
    """print one file; (ok, a short message for the laptop)"""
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
    cmd = ['lp', '-d', printer, '-n', str(copies)] + list(extra)
    if landscape:
        cmd += ['-o', 'landscape']
    code, out = run(cmd + [path])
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


class Handler(http.server.SimpleHTTPRequestHandler):
    github = None               # the URL, with --github
    printing = False            # --print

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
        landscape = q.get('layout', [''])[0] == 'landscape'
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
            ok, msg = print_file(path, text, printer, copies, landscape, extra)
        except (IOError, ValueError) as e:
            ok, msg = False, 'The file did not arrive whole (%s)' % e
            got, extra = 0, []
        finally:
            if not WINDOWS:          # Windows' print program may still read it
                os.unlink(path)
        print('print %s (%d bytes) on %s x%d %s: %s' % (name, got, printer, copies,
                                                       ' '.join(extra), msg))
        self.send_text(200 if ok else 500, msg + '\n')

    def do_PUT(self):
        """a backup from the laptop: PUT /backup/<name>.tar, chunked or with a length"""
        if self.path.startswith('/print/'):
            self.do_print()
            return
        m = re.match(r'^/backup/([^/]+)\.tar$', self.path)
        if not m or not BACKUP_NAME.match(m.group(1)):
            self.send_text(400, 'bad backup name\n')
            return
        d = os.path.join(self.directory, 'backups')
        os.makedirs(d, exist_ok=True)
        name = m.group(1)
        path = os.path.join(d, name + '.tar')
        n = 1
        while os.path.exists(path):          # never overwrite a backup
            n += 1
            path = os.path.join(d, '%s-%d.tar' % (name, n))
        tmp = path + '.part'
        got = 0
        try:
            with open(tmp, 'wb') as out:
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

    def do_DELETE(self):
        """DELETE /backups/<name>.tar: move it to backups/deleted, so a slip can be undone"""
        m = re.match(r'^/backups/([^/]+)\.tar$', self.path)
        if not m or not BACKUP_NAME.match(m.group(1)):
            self.send_text(400, 'bad backup name\n')
            return
        d = os.path.join(self.directory, 'backups')
        path = os.path.join(d, m.group(1) + '.tar')
        if not os.path.isfile(path):
            self.send_text(404, 'That backup is not on the server any more\n')
            return
        gone = os.path.join(d, 'deleted')
        os.makedirs(gone, exist_ok=True)
        dest = os.path.join(gone, m.group(1) + '.tar')
        n = 1
        while os.path.exists(dest):
            n += 1
            dest = os.path.join(gone, '%s-%d.tar' % (m.group(1), n))
        try:
            os.replace(path, dest)
        except OSError as e:
            self.send_text(500, 'The server could not delete it (%s)\n' % e.strerror)
            return
        print(f'backup deleted: {path} (kept as {dest})')
        self.send_text(200, 'deleted\n')

    def do_GET(self):
        if self.path.split('?')[0] == '/backups.txt':
            self.send_text(200, backup_list(self.directory))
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
