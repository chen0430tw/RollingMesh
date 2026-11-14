"""Fetch the pinned Gene MMD sample; verify Git blob hashes, preserve local edits."""
import hashlib
import json
from pathlib import Path
from urllib.request import urlopen

ROOT = Path(__file__).resolve().parents[1]
DEST = ROOT / 'vulkan/assets/MMD/Gene'
manifest = json.loads(Path(__file__).with_name('mmd_gene_manifest.json').read_text())

def digest(data):
    return hashlib.sha1(b'blob ' + str(len(data)).encode() + b'\0' + data).hexdigest()

def main():
    for name, expected in manifest['files'].items():
        path = DEST / name
        if path.exists():
            if digest(path.read_bytes()) != expected:
                raise RuntimeError('Preserving modified local asset: ' + str(path))
            print('Verified', name)
            continue
        url = 'https://raw.githubusercontent.com/mmdagent-ex/gene/' + manifest['commit'] + '/' + name
        with urlopen(url, timeout=60) as response:
            data = response.read()
        if digest(data) != expected:
            raise RuntimeError('Hash mismatch: ' + name)
        path.parent.mkdir(parents=True, exist_ok=True)
        with path.open('xb') as output:
            output.write(data)
        print('Downloaded', name)
    print('Gene ready. Keep and follow the author README and attribution.')

if __name__ == '__main__':
    main()
