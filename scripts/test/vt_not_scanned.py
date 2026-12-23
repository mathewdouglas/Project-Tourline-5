"""scripts/release/vt.py without the network: a file VirusTotal knows but never scanned is uploaded
and waited for, and a report without a single verdict never passes as clean."""
import os
from pathlib import Path
import sys
import tempfile

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / 'release'))
import vt

CLEAN = {'last_analysis_stats': {'undetected': 70}, 'last_analysis_results': {}}
EMPTY = {'last_analysis_stats': {'undetected': 0, 'malicious': 0}, 'last_analysis_results': {}}
fails = 0


def case(name, lookup, after, want_upload, want_bad):
    global fails
    uploads = []
    vt.curl = lambda key, args, timeout=120: lookup
    vt.upload = lambda key, path: uploads.append(path) or 'id'
    vt.wait = lambda key, aid, n: after
    bad = vt.scan_one('key', path, 'file', False)
    ok = bool(uploads) == want_upload and bool(bad) == want_bad
    fails += not ok
    print('PASS' if ok else 'FAIL', name)


fd, path = tempfile.mkstemp()
os.write(fd, b'x')
os.close(fd)
try:
    done = {'stats': {'undetected': 70}, 'results': {}}
    case('scanned before: no upload', {'data': {'attributes': CLEAN}}, None, False, False)
    case('known, never scanned: uploaded', {'data': {'attributes': EMPTY}}, done, True, False)
    case('unknown: uploaded', {'error': {'code': 'NotFoundError'}}, done, True, False)
    case('no verdict after the upload: not clean', {'error': {}}, {'stats': {}, 'results': {}}, True, True)
    hit = {'stats': {'malicious': 1, 'undetected': 69}, 'results': {'X': {'category': 'malicious', 'result': 'Y'}}}
    case('a detection fails', {'error': {}}, hit, True, True)
finally:
    os.unlink(path)
sys.exit(1 if fails else 0)
