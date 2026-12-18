#!/usr/bin/env python3
"""fake-escl.py - a pretend network scanner (eSCL, as printers that scan
speak it), to try the store server's --scan and the laptop's Scan window
without a scanner.

Usage:  python3 tests/fake-escl.py [--port 8399] [--feeder N] [--busy]

It answers GET /eSCL/ScannerCapabilities (a glass, and a document feeder
with N pages in it, 0 = none), GET /eSCL/ScannerStatus, POST
/eSCL/ScanJobs and GET /eSCL/ScanJobs/<n>/NextDocument, which sends a
made-up page as a JPEG of the size, resolution and colour asked for, then
404 when there are no more. --busy answers 503 to every scan. Point the
store server at it with --scan http://127.0.0.1:8399/eSCL. Needs Pillow.
"""
import argparse
import http.server
import io
import re

from PIL import Image, ImageDraw

CAPS = '''<?xml version="1.0" encoding="UTF-8"?>
<scan:ScannerCapabilities xmlns:scan="http://schemas.hp.com/imaging/escl/2011/05/03"
 xmlns:pwg="http://www.pwg.org/schemas/2010/12/sm">
<pwg:Version>2.63</pwg:Version><pwg:MakeAndModel>Pretend Scanner 100</pwg:MakeAndModel>
<scan:Platen><scan:PlatenInputCaps>%s</scan:PlatenInputCaps></scan:Platen>
%s
</scan:ScannerCapabilities>'''
INPUT = '''<scan:MinWidth>16</scan:MinWidth><scan:MaxWidth>2550</scan:MaxWidth>
<scan:MinHeight>16</scan:MinHeight><scan:MaxHeight>%d</scan:MaxHeight>
<scan:SettingProfiles><scan:SettingProfile><scan:ColorModes>
<scan:ColorMode>BlackAndWhite1</scan:ColorMode><scan:ColorMode>Grayscale8</scan:ColorMode>
<scan:ColorMode>RGB24</scan:ColorMode></scan:ColorModes>
<scan:DocumentFormats><pwg:DocumentFormat>application/pdf</pwg:DocumentFormat>
<pwg:DocumentFormat>image/jpeg</pwg:DocumentFormat></scan:DocumentFormats>
<scan:SupportedResolutions><scan:DiscreteResolutions>
<scan:DiscreteResolution><scan:XResolution>100</scan:XResolution><scan:YResolution>100</scan:YResolution></scan:DiscreteResolution>
<scan:DiscreteResolution><scan:XResolution>200</scan:XResolution><scan:YResolution>200</scan:YResolution></scan:DiscreteResolution>
<scan:DiscreteResolution><scan:XResolution>300</scan:XResolution><scan:YResolution>300</scan:YResolution></scan:DiscreteResolution>
<scan:DiscreteResolution><scan:XResolution>600</scan:XResolution><scan:YResolution>600</scan:YResolution></scan:DiscreteResolution>
<scan:DiscreteResolution><scan:XResolution>1200</scan:XResolution><scan:YResolution>1200</scan:YResolution></scan:DiscreteResolution>
</scan:DiscreteResolutions></scan:SupportedResolutions>
</scan:SettingProfile></scan:SettingProfiles>'''
STATUS = '''<?xml version="1.0" encoding="UTF-8"?>
<scan:ScannerStatus xmlns:scan="http://schemas.hp.com/imaging/escl/2011/05/03"
 xmlns:pwg="http://www.pwg.org/schemas/2010/12/sm">
<pwg:Version>2.63</pwg:Version><pwg:State>Idle</pwg:State>%s</scan:ScannerStatus>'''

state = {'jobs': {}, 'n': 0, 'feeder': 0, 'busy': False}


def page(settings, n):
    """a page with a frame, a title and grey bars, as asked for"""
    def tag(name, default):
        m = re.search(r'<[a-z]+:%s>([^<]*)<' % name, settings)
        return m.group(1) if m else default
    dpi = int(tag('XResolution', '300'))
    w = int(tag('Width', '2550')) * dpi // 300
    h = int(tag('Height', '3300')) * dpi // 300
    mode = 'RGB' if tag('ColorMode', 'Grayscale8') == 'RGB24' else 'L'
    im = Image.new(mode, (w, h), 'white')
    d = ImageDraw.Draw(im)
    u = dpi // 4
    d.rectangle([u, u, w - u, h - u], outline='black', width=max(1, dpi // 50))
    d.text((2 * u, 2 * u), 'Page %d' % n, fill='black')
    for i in range(8):
        d.rectangle([2 * u, (4 + i) * u * 2, w - 2 * u, (5 + i) * u * 2 - u // 2],
                    fill=(0, 0, 200) if mode == 'RGB' and i == 3 else (i * 32,) * (3 if mode == 'RGB' else 1))
    d.ellipse([w // 3, h * 2 // 3, w * 2 // 3, h * 2 // 3 + w // 3], outline='black', width=max(1, dpi // 30))
    out = io.BytesIO()
    im.save(out, 'JPEG', quality=80, dpi=(dpi, dpi))
    return out.getvalue()


class Handler(http.server.BaseHTTPRequestHandler):
    def reply(self, code, body=b'', ctype='text/xml', extra=()):
        self.send_response(code)
        self.send_header('Content-Type', ctype)
        self.send_header('Content-Length', str(len(body)))
        for k, v in extra:
            self.send_header(k, v)
        self.end_headers()
        self.wfile.write(body)

    def do_GET(self):
        if self.path == '/eSCL/ScannerCapabilities':
            adf = ''
            if state['feeder']:
                adf = '<scan:Adf><scan:AdfSimplexInputCaps>%s</scan:AdfSimplexInputCaps></scan:Adf>' % (INPUT % 4200)
            self.reply(200, (CAPS % (INPUT % 3508, adf)).encode())
        elif self.path == '/eSCL/ScannerStatus':
            adf = ''
            if state['feeder']:
                adf = '<scan:AdfState>ScannerAdf%s</scan:AdfState>' % (
                    'Loaded' if state['left'] else 'Empty')
            self.reply(200, (STATUS % adf).encode())
        else:
            m = re.match(r'^/eSCL/ScanJobs/(\d+)/NextDocument$', self.path)
            job = state['jobs'].get(m.group(1)) if m else None
            if not job or not job['left']:
                self.reply(404)
                return
            job['left'] -= 1
            job['done'] += 1
            if job['feeder']:
                state['left'] -= 1
            self.reply(200, page(job['settings'], job['done']), 'image/jpeg')

    def do_POST(self):
        body = self.rfile.read(int(self.headers.get('Content-Length', '0'))).decode()
        if self.path != '/eSCL/ScanJobs':
            self.reply(404)
            return
        if state['busy']:
            self.reply(503)
            return
        feeder = '<pwg:InputSource>Feeder' in body
        if feeder and not state['left']:
            self.reply(409)
            return
        print(body)
        state['n'] += 1
        state['jobs'][str(state['n'])] = {'settings': body, 'done': 0, 'feeder': feeder,
                                          'left': state['left'] if feeder else 1}
        self.reply(201, extra=[('Location', '/eSCL/ScanJobs/%d' % state['n'])])


def main():
    ap = argparse.ArgumentParser(description='A pretend eSCL scanner.')
    ap.add_argument('--port', type=int, default=8399)
    ap.add_argument('--feeder', type=int, default=0, help='pages in the document feeder')
    ap.add_argument('--busy', action='store_true')
    a = ap.parse_args()
    state.update(feeder=a.feeder > 0, left=a.feeder, busy=a.busy)
    http.server.ThreadingHTTPServer(('127.0.0.1', a.port), Handler).serve_forever()


if __name__ == '__main__':
    main()
