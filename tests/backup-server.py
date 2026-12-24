#!/usr/bin/env python3
"""backup-server.py - checks the backup part of tools/store-server.py.

Usage: python3 tests/backup-server.py

Starts the server on a free port with an empty folder and talks to it as the
laptop does: each user's backups with their password, what a stranger gets,
and the way without users that older laptops use. Prints one line for each
check; the exit status is 1 if one failed. Takes a few seconds, since the
server waits a second after a wrong password.
"""
import http.client
import os
import socket
import subprocess
import sys
import tempfile
import time

SERVER = os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', 'tools', 'store-server.py')
JOSH, AMY = 'a' * 43, 'b./' + 'C' * 40
failed = 0


def check(what, got, want):
    global failed
    ok = got == want
    failed += not ok
    print('ok  ' if ok else 'FAIL', what, '' if ok else 'got %r, wanted %r' % (got, want))


def main():
    with socket.socket() as s:
        s.bind(('127.0.0.1', 0))
        port = s.getsockname()[1]
    folder = tempfile.mkdtemp()
    log = open(os.path.join(folder, 'log'), 'w')
    server = subprocess.Popen([sys.executable, SERVER, folder, '--port', str(port)],
                              stdout=log, stderr=log)

    def ask(what, path, key=None, body=None):
        c = http.client.HTTPConnection('127.0.0.1', port, timeout=20)
        c.request(what, path, body=body, headers={'X-Backup-Key': key} if key else {},
                  encode_chunked=body is not None)
        r = c.getresponse()
        return r.status, r.read()

    def put(path, key, body):
        return ask('PUT', path, key, iter([body[:700], body[700:]]))[0]

    def names(path, key=None):
        code, body = ask('GET', path, key)
        return code, [x.split('|')[0] for x in body.decode().split('\n') if x]

    try:
        for i in range(50):
            try:
                ask('GET', '/index.txt')
                break
            except OSError:
                time.sleep(0.1)
        one, two = b'1' * 2048, b'2' * 2048

        check('no backups yet', ask('GET', '/backups/josh/list.txt'), (200, b'?|0|0\n'))
        check('the list sets no password', os.path.exists(folder + '/backups'), False)
        check('a backup needs a key', put('/backups/josh/x.tar', None, one), 401)
        check('and a real one', put('/backups/josh/x.tar', 'a b', one), 401)
        check('the first backup', put('/backups/josh/261224-1915_h.tar', JOSH, one), 200)
        check('another user', put('/backups/amy/261224-1915_h.tar', AMY, two), 200)
        check('the same minute again', put('/backups/josh/261224-1915_h.tar', JOSH, two), 200)
        check('the list', sorted(names('/backups/josh/list.txt', JOSH)[1][1:]),
              ['261224-1915_h', '261224-1915_h-2'])
        check('the list says there is a password',
              ask('GET', '/backups/josh/list.txt', JOSH)[1][:6], b'?|1|0\n')
        check('one comes back', ask('GET', '/backups/josh/261224-1915_h.tar', JOSH), (200, one))
        check('not the other one', ask('GET', '/backups/josh/261224-1915_h-2.tar', JOSH),
              (200, two))
        for key in (None, AMY):
            who = 'a stranger' if not key else 'another user'
            check(who + ' gets no list', ask('GET', '/backups/josh/list.txt', key)[0], 401)
            check(who + ' gets no backup',
                  ask('GET', '/backups/josh/261224-1915_h.tar', key)[0], 401)
            check(who + ' deletes nothing',
                  ask('DELETE', '/backups/josh/261224-1915_h.tar', key)[0], 401)
            check(who + ' adds nothing', put('/backups/josh/y.tar', key, one), 401)
        for path in ('/backups', '/backups/', '/backups/users', '/backups/users/',
                     '/backups/users/josh/', '/backups/users/josh/261224-1915_h.tar',
                     '/backups/users/josh/password', '//backups/users/josh/password',
                     '/x/../backups/users/josh/password', '/%62ackups/users/josh/password',
                     '/./backups/users/josh/password', '/backups/josh/password',
                     '/backups/../backups/users/josh/password', '/backups/josh/%2e%2e'):
            for what in ('GET', 'HEAD'):
                code = ask(what, path)[0]
                check('%s %s is refused' % (what, path), code in (400, 401, 404), True)
        check('no way up', ask('GET', '/backups/../josh/list.txt', JOSH)[0] in (400, 404), True)
        check('a bad user name', put('/backups/Jo%20sh/x.tar', JOSH, one), 400)
        check('a bad backup name', put('/backups/josh/x%2fy.tar', JOSH, one), 400)
        check('the password is not kept as it came',
              JOSH in open(folder + '/backups/users/josh/password').read(), False)
        check('only for this user', os.stat(folder + '/backups/users/josh').st_mode & 0o777, 0o700)
        check('nor the file', os.stat(folder + '/backups/users/josh/password').st_mode & 0o777,
              0o600)
        check('a short one is no backup', put('/backups/josh/z.tar', JOSH, b'1' * 900), 400)
        check('deleted', ask('DELETE', '/backups/josh/261224-1915_h.tar', JOSH)[0], 200)
        check('it is gone', ask('GET', '/backups/josh/261224-1915_h.tar', JOSH)[0], 404)
        check('but kept', os.listdir(folder + '/backups/users/josh/deleted'),
              ['261224-1915_h.tar'])

        # an older laptop
        check('older: a backup', put('/backup/261201-1200.tar', None, one), 200)
        check('older: the list', names('/backups.txt'), (200, ['261201-1200']))
        check('older: it comes back', ask('GET', '/backups/261201-1200.tar'), (200, one))
        check('older: another', put('/backup/261202-1200.tar', None, two), 200)
        check('older: deleted', ask('DELETE', '/backups/261202-1200.tar')[0], 200)
        check('they are counted', ask('GET', '/backups/josh/list.txt', JOSH)[1][:6], b'?|1|1\n')
        check('a stranger takes none', ask('POST', '/backups/josh/adopt')[0], 401)
        check('they become one user\'s', ask('POST', '/backups/josh/adopt', JOSH), (200, b'1\n'))
        check('and are in nobody else\'s list', names('/backups.txt'), (200, []))
        check('with the others', '261201-1200' in names('/backups/josh/list.txt', JOSH)[1], True)

        # a forgotten password
        os.unlink(folder + '/backups/users/josh/password')
        check('forgotten: the list shows', names('/backups/josh/list.txt')[0], 200)
        check('forgotten: a backup needs one',
              ask('GET', '/backups/josh/261201-1200.tar')[0], 401)
        check('forgotten: the next is it',
              ask('GET', '/backups/josh/261201-1200.tar', AMY), (200, one))
        check('forgotten: the old one is out', ask('GET', '/backups/josh/list.txt', JOSH)[0], 401)
        check('the packages are still served', ask('GET', '/index.txt')[0], 200)
    finally:
        server.terminate()
        server.wait()
    print('%d failed' % failed if failed else 'all ok')
    return 1 if failed else 0


if __name__ == '__main__':
    sys.exit(main())
