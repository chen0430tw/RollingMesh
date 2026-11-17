"""Independent-process ENet verification. Only owns/closes the PIDs it starts."""
from pathlib import Path
import argparse
import ctypes as C
import ctypes.wintypes as W
import json
import re
import subprocess
import time

ROOT = Path(__file__).resolve().parents[1]
OUT = ROOT / 'out/profiling/enet'
OUT.mkdir(parents=True, exist_ok=True)
CREATION = getattr(subprocess, 'CREATE_NO_WINDOW', 0)


def text(path):
    return path.read_text(encoding='utf-8', errors='replace') if path.exists() else ''


def wait(processes, predicate, label, seconds=30):
    end = time.monotonic() + seconds
    while time.monotonic() < end:
        result = predicate()
        if result:
            return result
        for p in processes:
            if p.poll() is not None:
                raise RuntimeError(f'{label}: process {p.pid} exited {p.returncode}')
        time.sleep(.05)
    raise RuntimeError(f'{label}: deadline expired')


def launch(args, name):
    log = OUT / f'{name}.log'
    stream = log.open('w', encoding='utf-8')
    try:
        p = subprocess.Popen([str(a) for a in args], cwd=ROOT, stdout=stream, stderr=subprocess.STDOUT,
                             creationflags=CREATION)
    finally:
        stream.close()
    return p, log


def cleanup(processes):
    for p in processes:
        if p.poll() is None:
            p.terminate()
        p.wait(timeout=5)


def headless():
    processes = []
    try:
        server, server_log = launch([ROOT/'build_msvc/enet_server.exe', '--listen=127.0.0.1:0', '--seconds=5'], 'server')
        processes.append(server)
        port = wait(processes, lambda: re.search(r'listen=127\.0\.0\.1:(\d+)', text(server_log)), 'server bind').group(1)
        clients = []
        for i, move in enumerate(('0.3,0', '-0.3,0')):
            p, log = launch([ROOT/'build_msvc/enet_client.exe', f'--connect=127.0.0.1:{port}',
                             '--seconds=2.5', f'--move={move}'], f'client_{i}')
            processes.append(p)
            clients.append((p, log))
        for p, log in clients:
            assert p.wait(timeout=12) == 0, text(log)
            data = text(log)
            assert 'max_players=2' in data and 'graceful=1' in data, data
            assert len(set(re.findall(r'\[enet-player\] id=(\d+)', data))) == 2, data
        assert server.wait(timeout=10) == 0, text(server_log)
        return {'headless': 'passed', 'clients': 2, 'server_log': str(server_log)}
    finally:
        cleanup(processes)


def graphics(stream=False, clock=False):
    user32 = C.windll.user32
    callback = C.WINFUNCTYPE(W.BOOL, W.HWND, W.LPARAM)
    user32.PostMessageW.argtypes = [W.HWND, W.UINT, W.WPARAM, W.LPARAM]
    def window(p):
        found = []
        @callback
        def enum(h, _):
            pid = W.DWORD()
            user32.GetWindowThreadProcessId(h, C.byref(pid))
            name = C.create_unicode_buffer(96)
            user32.GetClassNameW(h, name, 96)
            if pid.value == p.pid and name.value == 'RME_Common_RHI':
                found.append(h)
            return True
        user32.EnumWindows(enum, 0)
        return found[0] if found else None
    processes = []
    try:
        viewer = ROOT/'build_msvc/rhi_viewer.exe'
        common = ['--hidden', '--validation', '--gamepad=0', '--net-report']
        if stream:
            common += ['--stream', '--stream-report']
        if clock:
            common += ['--clock-report']
        host_clock = ['--world-time=3600', '--time-scale=0.5'] if clock else []
        host, host_log = launch([viewer, '--backend=vulkan', '--host=127.0.0.1:0',
                                 '--net-input=0.12,0', f'--capture={OUT/"vulkan.ppm"}', *host_clock, *common], 'vulkan')
        processes.append(host)
        port = wait(processes, lambda: re.search(r'\[net-host\] listen=127\.0\.0\.1:(\d+)', text(host_log)), 'Vulkan host bind', 45).group(1)
        client, client_log = launch([viewer, '--backend=d3d12', f'--connect=127.0.0.1:{port}',
                                     '--net-input=-0.12,0', f'--capture={OUT/"d3d12.ppm"}', *common], 'd3d12')
        processes.append(client)
        wait(processes, lambda: '[net] players=2' in text(host_log) and '[net] players=2' in text(client_log),
             'two rendered clients synchronized', 45)
        time.sleep(.5)
        h = wait(processes, lambda: window(client), 'client window')
        user32.PostMessageW(h, 0x0010, 0, 0)
        assert client.wait(timeout=20) == 0, text(client_log)
        time.sleep(.2)
        h = wait([host], lambda: window(host), 'host window')
        user32.PostMessageW(h, 0x0010, 0, 0)
        assert host.wait(timeout=20) == 0, text(host_log)
        result = {}
        for backend, log in (('vulkan', host_log), ('d3d12', client_log)):
            data = text(log)
            assert '[net-result] max_players=2' in data, data
            assert 'validationErrors=0' in data and '[net] exit=disconnected' in data, data
            image = OUT/f'{backend}.ppm'
            assert image.exists() and image.stat().st_size > 10000
            try:
                from PIL import Image
                Image.open(image).save(OUT/f'{backend}.png')
            except ImportError:
                pass
            result[backend] = dict(max_players=2, validation_errors=0, capture=str(image))
            if clock:
                match = re.search(r'\[clock-sync\] samples=(\d+) rtt=([^ ]+) offset=([^ ]+) error=([^ ]+) scale=([^\r\n]+)', data)
                assert match and int(match[1]) > 0 and abs(float(match[4])) < .1 and float(match[5]) == .5, data
                world = re.search(r'\[world-clock\] world=([^ ]+)', data)
                assert world and float(world[1]) >= 3600, data
                result[backend]['clock'] = dict(samples=int(match[1]), rtt=float(match[2]), error=float(match[4]), scale=float(match[5]), world=float(world[1]))
        return result
    finally:
        # Try a normal window close first; terminate only our unresponsive test processes.
        for p in processes:
            if p.poll() is None:
                h = window(p)
                if h:
                    user32.PostMessageW(h, 0x0010, 0, 0)
        for p in processes:
            if p.poll() is None:
                try:
                    p.wait(timeout=5)
                except subprocess.TimeoutExpired:
                    p.terminate()
        cleanup(processes)


if __name__ == '__main__':
    parser = argparse.ArgumentParser()
    parser.add_argument('--graphics', action='store_true', help='also validate Vulkan host + D3D12 client')
    parser.add_argument('--stream', action='store_true', help='enable RHI asset streaming during graphics verification')
    parser.add_argument('--clock', action='store_true', help='validate shared epoch and slow world time')
    args = parser.parse_args()
    report = headless()
    if args.graphics:
        report['graphics'] = graphics(args.stream, args.clock)
    (OUT/'report.json').write_text(json.dumps(report, indent=2)+'\n', encoding='utf-8')
    print(json.dumps(report, indent=2))
