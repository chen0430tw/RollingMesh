"""Run a copied sample package outside the source tree on both RHI backends."""
import argparse
import hashlib
import json
import shutil
import subprocess
import tempfile
from pathlib import Path

from PIL import Image


def validate(package, output):
    package = package.resolve()
    output.mkdir(parents=True, exist_ok=True)
    isolated = Path(tempfile.mkdtemp(prefix='rme_package_')) / '独立 游戏目录'
    shutil.copytree(package, isolated)
    report = {'package': str(isolated), 'checks': [], 'complete': False}

    def check(value, name):
        report['checks'].append({'name': name, 'passed': bool(value)})
        if not value:
            raise RuntimeError(name)
        print('PASS', name, flush=True)

    def launch(backend, name, *extra):
        capture = output / (name + '.ppm')
        mask = output / (name + '.mask.ppm')
        command = [str(isolated / 'rhi_viewer.exe'), '--play', '--hidden',
                   '--validation', '--backend=' + backend, '--frames=12',
                   '--capture=' + str(capture), '--capture-mask=' + str(mask), *extra]
        result = subprocess.run(command, cwd=output, capture_output=True, timeout=90)
        (output / (name + '.out')).write_bytes(result.stdout)
        (output / (name + '.err')).write_bytes(result.stderr)
        log = result.stdout.decode('utf-8', 'replace')
        check(result.returncode == 0 and 'validationErrors=0' in log,
              name + ' starts without GPU validation errors')
        check('[runtime] content=' in log and 'Fox.glb' not in log,
              name + ' uses packaged content')
        image = Image.open(capture).convert('RGB')
        check(image.width >= 320 and image.height >= 240, name + ' captures the standalone viewport')
        image.save(output / (name + '.png'))
        matte = Image.open(mask).convert('RGB')
        check(matte.size == ((image.width + 1) // 2, (image.height + 1) // 2),
              name + ' exports the matching half-resolution mask')
        check(matte.getchannel('G').getextrema() == (6, 6),
              name + ' keeps the required mask channel equal to six')
        return log

    try:
        manifest = json.loads((isolated / 'manifest.json').read_text(encoding='utf-8'))
        check(all((isolated / name).is_file() and
                  hashlib.sha256((isolated / name).read_bytes()).hexdigest() == digest
                  for name, digest in manifest.items()), 'copied package matches its SHA256 manifest')
        for backend in ('d3d12', 'vulkan'):
            save = isolated / 'out' / (backend + '.rmegame')
            launch(backend, backend + '_save', '--save-game=' + str(save), '--play-input=0,1')
            check(save.is_file(), backend + ' writes a game save in the copied package')
            launch(backend, backend + '_load', '--load-game=' + str(save))
        report['complete'] = True
    finally:
        (output / 'report.json').write_text(json.dumps(report, indent=2, ensure_ascii=False), encoding='utf-8')
        print('Retained isolated package:', isolated)


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    root = Path(__file__).resolve().parents[1]
    parser.add_argument('--package', type=Path, default=root / 'out/game')
    parser.add_argument('--output', type=Path, default=root / 'out/profiling/package')
    args = parser.parse_args()
    validate(args.package, args.output.resolve())
