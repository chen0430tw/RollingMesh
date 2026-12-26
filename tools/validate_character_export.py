"""RME Studio's 文件 → 导出角色… window, driven through window messages.

A stand-in for the pipeline (this file with --stub, named by RME_CHARACTER_PIPELINE) answers in
the real one's words without Blender, so this takes seconds. Checked: opening from the menu,
refusals, finding the features, dragging marks (both sides, limits, arrow keys, colours, coat),
what is written to the profile, a failed detection placed by hand, progress and results of an
export, a failing format, stopping (no child left behind), the question before overwriting, what
is there after reopening, and all three languages.
Pictures and report go to out/profiling/character_export/.

  python tools/validate_character_export.py [--real model.glb]   also finds the features of a real model
"""
import json
import os
import subprocess
import sys
import tempfile
import time
from pathlib import Path

if "--stub" in os.environ.get("RME_STUB", ""):
    # ---- the stand-in: same arguments, same lines, small made-up files
    from PIL import Image
    a = dict(zip(sys.argv[1::2], sys.argv[2::2]))
    out, targets = Path(a["--out"]), a["--targets"].split(",")
    profile = json.loads(Path(a["--profile"]).read_text(encoding="utf8"))
    name, marks, mode = profile["name"], profile.get("marks", {}), profile["display"]
    (out / "_work").mkdir(parents=True, exist_ok=True)
    (out / "_work/character.json").unlink(missing_ok=True)
    say = lambda s: print(s, flush=True)
    if mode == "broken":
        print("Python 缺少 numpy", file=sys.stderr)
        sys.exit(2)
    say(f"{mode}：{targets}")
    packs = [t for t in targets if t != "marks"]
    say(f"@plan {3 + len(packs)}")
    say("@done mesh_mmd")
    Image.new("RGBA", (1200, 1200), (250, 220, 200, 255)).save(out / "_work/hi_wide.png")
    say("@done face_photo")
    if mode == "unknown" and "eye" not in marks:
        say("@fail detect\n  失败 detect\nERROR 认不出眼睛。请看图\n  日志：x")
        for t in packs:
            say(f"@fail pack_{t}")
        sys.exit(1)
    cloth = [c for c in ("coat", "skirt") if c not in profile.get("without", [])]
    found = {"eye": [.026, .067, 1.532, 1.568], "mouth": 1.477, "brow": 1.579, "chin": 1.438, **marks}
    (out / "_work/character.json").write_text(json.dumps({"skin": [1, .9, .8], "hair": [.2, .3, .4], "cloth": cloth,
                                                         "hair_bones": [], "marks": found}), encoding="utf8")
    say("@done detect")
    folder = dict(sa="SA", vc="VC", pes="PES2021", mmd="MMD", vrchat="VRChat", live2d="Live2D")
    failed = False
    for t in packs:
        if mode == "slow":
            child = subprocess.Popen([sys.executable, "-c", "import time; time.sleep(60)"])
            (out / "child.pid").write_text(str(child.pid))
            time.sleep(60)
        if mode == "partly" and t == "mmd":
            say(f"@fail pack_{t}\n  失败 mmd\nTraceback (most recent call last):\n  File x\n检查不通过：测试\n  日志：x")
            failed = True
            continue
        (out / (name + folder[t])).mkdir(exist_ok=True)
        (out / (name + folder[t] + ".zip")).write_bytes(b"x")
        Image.new("RGB", (900, 500), (90, 140, 200)).save(out / (name + folder[t] + "-check.png"))
        say(f"@done pack_{t}\n  完成 pack_{t}")
    sys.exit(failed)

import ctypes as C
import ctypes.wintypes as W
from validate_language import CJK, LANG, chinese_left, screenshot
from validate_suite import ROOT, click, find, fresh_settings, item, text, u, wait, write

OUT = ROOT / "out/profiling/character_export"
OUT.mkdir(parents=True, exist_ok=True)
MENU = 2106
SOURCE, NAME, DISPLAY, OUTPUT, DETECT, EXPORT, STOP, STATUS, LOG = 100, 102, 103, 104, 106, 107, 108, 110, 111
PICTURE, CANVAS, COAT, SKIRT, SKIN, HAIR, RESET, HINT, TARGET, STATE = 113, 115, 116, 117, 118, 119, 120, 121, 140, 150
u.IsWindowEnabled.argtypes = u.IsWindowVisible.argtypes = [W.HWND]
u.FindWindowW.argtypes = [W.LPCWSTR, W.LPCWSTR]
u.FindWindowW.restype = W.HWND
KERNEL = C.windll.kernel32
KERNEL.OpenProcess.restype = W.HANDLE
KERNEL.WaitForSingleObject.argtypes = [W.HANDLE, W.DWORD]


def alive(pid):
    h = KERNEL.OpenProcess(0x100000, False, pid)
    if not h:
        return False
    running = KERNEL.WaitForSingleObject(h, 0) == 258
    KERNEL.CloseHandle(W.HANDLE(h))
    return running


class Studio:
    def __init__(self, folder):
        self.log = folder / "studio.log"
        with self.log.open("w", encoding="utf8") as f:
            self.p = subprocess.Popen([str(ROOT / "build_msvc/rme_studio.exe"), "--backend=d3d12", f"--project={folder / 'project'}",
                                       "--gamepad=0", "--audio-offline", "--discard-on-close"], stdout=f, stderr=subprocess.STDOUT)
        self.shell = wait(self.p, lambda: find(self.p).get("RME_EditorSuite"), "editor")
        wait(self.p, lambda: find(self.p, self.shell).get("RME_Gui"), "panels")

    def open(self):
        u.SendMessageW(self.shell, 0x111, MENU, 0)
        self.w = wait(self.p, lambda: find(self.p).get("RME_CharacterExport"), "window")
        assert u.IsWindowVisible(self.w)
        self.canvas = item(self.w, CANVAS)
        return self

    def close(self):
        u.PostMessageW(self.shell, 0x10, 0, 0)
        assert self.p.wait(20) == 0

    def fill(self, source, name, display, output):
        for i, v in ((SOURCE, source), (NAME, name), (DISPLAY, display), (OUTPUT, output)):
            write(self.w, i, v)

    def idle(self, limit=300):
        end = time.monotonic() + limit
        while u.IsWindowEnabled(item(self.w, STOP)):
            assert self.p.poll() is None and time.monotonic() < end, "still running"
            time.sleep(.03)
        return text(item(self.w, STATUS))

    def run(self, button):
        click(self.w, button)
        return self.idle()

    def enabled(self, i):
        return bool(u.IsWindowEnabled(item(self.w, i)))

    def checked(self, i):
        return u.SendMessageW(item(self.w, i), 0xF0, 0, 0) == 1

    def tick(self, i):  # what a click does: the box changes itself, then tells its parent
        u.SendMessageW(item(self.w, i), 0xF5, 0, 0)

    def only(self, *targets):
        for i in range(6):
            u.SendMessageW(item(self.w, TARGET + i), 0xF1, i in targets, 0)

    # the close-up that is shown after a detection, see CharacterExport::Impl::whole
    def view(self, marks):
        r = W.RECT()
        u.GetClientRect(self.canvas, C.byref(r))
        aspect = r.right / r.bottom
        s = r.bottom / max(marks["brow"] - marks["chin"] + .10, .30 / aspect)
        mid = (marks["chin"] + marks["brow"]) / 2 + .015
        self.scale = s
        return lambda x, z: (round(r.right / 2 + x * s), round(r.bottom / 2 - (z - mid) * s))

    def mouse(self, m, p, keys=0):
        u.SendMessageW(self.canvas, m, keys, (p[1] << 16) | (p[0] & 0xffff))

    def drag(self, a, b):
        self.mouse(0x201, a, 1)
        self.mouse(0x200, ((a[0] + b[0]) // 2, (a[1] + b[1]) // 2), 1)
        self.mouse(0x200, b, 1)
        self.mouse(0x202, b)

    def key(self, k):
        u.SendMessageW(self.canvas, 0x100, k, 0)


def near(a, b, tolerance=.0012):
    return abs(a - b) <= tolerance


def main():
    os.environ["RME_CHARACTER_PIPELINE"], os.environ["RME_STUB"] = str(Path(__file__).resolve()), "--stub"
    os.environ["RME_PYTHON"] = sys.executable
    fresh_settings()
    tmp = Path(tempfile.mkdtemp(prefix="rme_character_"))
    model = tmp / "米拉 模型.glb"
    model.write_bytes(b"glTF")
    out = tmp / "输出 文件夹"
    report, profile = {}, lambda n="Mira": json.loads((out / f"{n}-profile.json").read_text(encoding="utf8"))
    s = Studio(tmp)
    try:
        s.open()
        # ---- refusals
        assert not s.enabled(STOP) and not s.enabled(SKIN)
        assert "GLB" in s.run(DETECT)
        s.fill(model, "米拉", "", out)
        assert "英文名" in s.run(DETECT) and not out.exists()
        s.fill(model, "Mira", "broken", out)
        assert s.run(DETECT).startswith("没有开始：Python 缺少 numpy")
        report["refusals"] = "ok"

        # ---- finding the features, then correcting them
        s.fill(model, "Mira", '米"拉', out)
        assert s.run(DETECT).startswith("识别完成"), text(item(s.w, STATUS))
        assert profile() == {"name": "Mira", "display": '米"拉', "source": model.as_posix()}
        start = {"eye": [.026, .067, 1.532, 1.568], "mouth": 1.477, "brow": 1.579, "chin": 1.438}
        at = s.view(start)
        assert s.checked(COAT) and s.checked(SKIRT) and s.enabled(COAT)
        time.sleep(.1)
        screenshot(s.w, OUT / "marks.png")
        s.drag(at(0, 1.477), at(0, 1.487))            # mouth up 1 cm
        s.drag(at(-.067, 1.55), at(-.075, 1.55))      # outer edge, on the mirrored side
        s.drag(at(.045, 1.532), at(.045, 1.524))      # lower edge
        s.drag(at(0, 1.438), at(0, 1.60))             # chin may not pass the mouth
        s.drag(at(.18, 1.45), at(.19, 1.46))          # beside the marks: only moves the view
        s.drag(at(.19, 1.46), at(.18, 1.45))
        assert "标记已改" in text(item(s.w, HINT))
        time.sleep(.1)
        screenshot(s.w, OUT / "dragged.png")
        s.tick(COAT)
        s.run(DETECT)
        got = profile()
        e = got["marks"]["eye"]
        assert near(got["marks"]["mouth"], 1.487) and near(e[0], .026) and near(e[1], .075) and near(e[2], 1.524) and near(e[3], 1.568), got
        assert near(got["marks"]["chin"], got["marks"]["mouth"] - .004) and "brow" not in got["marks"], got
        assert got["without"] == ["coat"] and s.enabled(COAT) and not s.checked(COAT) and s.checked(SKIRT)
        # arrow keys move what was touched last
        at = s.view({**start, **got["marks"]})
        s.mouse(0x201, at(0, got["marks"]["mouth"]), 1)
        s.mouse(0x202, at(0, got["marks"]["mouth"]))
        s.key(0x26), s.key(0x26)
        # a colour from the picture
        click(s.w, SKIN)
        s.mouse(0x201, at(.1, 1.5), 1)
        s.tick(COAT)
        s.run(DETECT)
        again = profile()
        assert near(again["marks"]["mouth"], got["marks"]["mouth"] + .001, 1e-6) and "without" not in again
        assert again["marks"]["skin"] == [.9804, .8627, .7843], again
        click(s.w, RESET)
        s.idle()
        assert set(profile()) == {"name", "display", "source"} and not s.enabled(RESET)
        report["marks"] = "ok"

        # ---- not recognised: placed by hand
        s.fill(model, "Una", "unknown", tmp / "una")
        assert "拖到正确位置" in s.run(DETECT)
        time.sleep(.1)
        screenshot(s.w, OUT / "unknown.png")
        at = s.view({"brow": 1.61, "chin": 1.45})
        s.drag(at(.055, 1.565), at(.050, 1.555))
        assert s.run(DETECT).startswith("识别完成")
        own = json.loads((tmp / "una/Una-profile.json").read_text(encoding="utf8"))["marks"]
        assert set(own) == {"eye"} and near(own["eye"][0], .025) and near(own["eye"][2], 1.53), own
        report["placed by hand"] = "ok"

        # ---- exporting
        s.fill(model, "Mira", "partly", out)
        s.only(3, 4, 5)
        assert "有步骤失败" in s.run(EXPORT) and "检查不通过：测试" in text(item(s.w, STATUS))
        states = [text(item(s.w, STATE + i)) for i in (3, 4, 5)]
        assert states == ["失败", "完成", "完成"], states
        assert u.SendMessageW(item(s.w, PICTURE), 0x146, 0, 0) == 3
        u.SendMessageW(item(s.w, PICTURE), 0x14E, 1, 0)
        u.SendMessageW(s.w, 0x111, (1 << 16) | PICTURE, 0)
        assert "检查图" in text(item(s.w, HINT)) and not s.enabled(COAT)
        time.sleep(.1)
        screenshot(s.w, OUT / "exported.png")
        s.fill(model, "Mira", "米拉", out)
        assert s.run(EXPORT) == "导出完成" and (out / "MiraMMD.zip").is_file()
        assert [text(item(s.w, STATE + i)) for i in (3, 4, 5)] == ["完成"] * 3
        report["export"] = "ok"

        # ---- stopping ends the helper programs as well
        s.fill(model, "Slow", "slow", tmp / "slow")
        click(s.w, EXPORT)
        pid = tmp / "slow/child.pid"
        wait(s.p, lambda: pid.is_file() and pid.read_text(), "child")
        assert not s.enabled(EXPORT) and s.enabled(STOP)
        child = int(pid.read_text())
        assert alive(child)
        click(s.w, STOP)
        assert s.idle(10).startswith("已停止")
        time.sleep(.3)
        assert not alive(child)
        report["stop"] = "ok"

        # ---- another model into the same folder is asked about first
        other = tmp / "other.glb"
        other.write_bytes(b"glTF")
        before = (out / "Mira-profile.json").read_bytes()
        for answer in (7, 6):  # no, yes
            s.fill(other, "Mira", "", out)
            u.PostMessageW(s.w, 0x111, EXPORT, 0)
            box = wait(s.p, lambda: find(s.p).get("#32770"), "question")
            u.SendMessageW(box, 0x111, answer, 0)
            wait(s.p, lambda: not find(s.p).get("#32770"), "answer")
            time.sleep(.3)
            s.idle()
            assert ((out / "Mira-profile.json").read_bytes() == before) == (answer == 7)
        report["overwriting"] = "ok"

        # ---- languages
        for lang in ("en", "ja", "zh"):
            u.SendMessageW(s.shell, 0x111, LANG[lang], 0)
            shown = [text(item(s.w, i)) for i in (*range(105, 111), 112, 114, *range(116, 122), *range(140, 146), *range(160, 166))]
            shown.append(text(s.w))
            if lang != "zh":
                left = chinese_left(shown, lang)
                assert not left, left
            if lang == "en":
                assert not [t for t in shown if CJK.search(t)], shown
            time.sleep(.6)  # buttons fade from one text to the other
            screenshot(s.w, OUT / f"{lang}.png")
        report["languages"] = "ok"

        # ---- closing only hides it; a new start finds the corrections again
        u.SendMessageW(s.w, 0x10, 0, 0)
        assert not u.IsWindowVisible(s.w)
        s.open().close()
        kept = tmp / "una/Una-profile.json"  # what was added by hand stays, too
        kept.write_text(kept.read_text(encoding="utf8").replace('"name"', '"jaw": 0.7, "triangles": {"sa": 9000}, "name"'), encoding="utf8")
        s = Studio(tmp).open()
        u.SendMessageW(item(s.w, NAME), 0x7, 0, 0)
        s.fill(model, "Una", "", tmp / "una")
        u.SendMessageW(s.w, 0x111, (0x200 << 16) | NAME, 0)  # leaving the field
        assert text(item(s.w, DISPLAY)) == "unknown" and s.enabled(RESET)
        assert s.run(DETECT).startswith("识别完成")
        own = json.loads(kept.read_text(encoding="utf8"))
        assert own["jaw"] == .7 and own["triangles"] == {"sa": 9000} and set(own["marks"]) == {"eye"}, own
        # closing Studio in the middle of an export ends it, too
        s.fill(model, "Slow", "slow", tmp / "slow")
        pid.unlink()
        click(s.w, EXPORT)
        wait(s.p, lambda: pid.is_file() and pid.read_text(), "child")
        child = int(pid.read_text())
        s.close()
        time.sleep(.3)
        assert not alive(child)
        report["reopened"] = "ok"

        if "--real" in sys.argv:
            for k in ("RME_CHARACTER_PIPELINE", "RME_STUB", "RME_PYTHON"):
                os.environ.pop(k)
            s = Studio(tmp).open()
            s.fill(Path(sys.argv[sys.argv.index("--real") + 1]).resolve(), "Real", "", tmp / "real")
            began = time.monotonic()
            status = s.run(DETECT)
            screenshot(s.w, OUT / "real.png")
            assert status.startswith("识别完成"), text(item(s.w, LOG))
            report["real model"] = f"{time.monotonic() - began:.0f} s"
            s.close()
    finally:
        if s.p.poll() is None:
            s.p.kill()
        (OUT / "report.json").write_text(json.dumps(report, indent=1, ensure_ascii=False), encoding="utf8")
        print(json.dumps(report, ensure_ascii=False))


if __name__ == "__main__":
    main()
