"""One rigged GLB in, finished models for several games and programs out.

  python tools/character_pipeline/pipeline.py --profile alice
  python tools/character_pipeline/pipeline.py --source model.glb --name Mira

See docs/CHARACTER_PIPELINE.md.
"""
import argparse
import hashlib
import importlib.util
import json
import os
import re
import shutil
import subprocess
import sys
import threading
import time
import zipfile
from concurrent.futures import FIRST_COMPLETED, ThreadPoolExecutor, wait
from pathlib import Path

HERE = Path(__file__).resolve().parent
REPO = HERE.parents[1]
GENERIC = ("sa", "vc", "pes")
DETAILED = ("mmd", "vrchat", "live2d")
MARKS = "marks"  # not a product: only find the features of the face and draw them
FOLDER = dict(sa="SA", vc="VC", pes="PES2021", mmd="MMD", vrchat="VRChat", live2d="Live2D")
DEFAULT_TRIANGLES = dict(sa=12000, vc=8000, pes=24000, mmd=999999, vrc_pc=62000, vrc_quest=12600)


class Failed(Exception):
    pass


class Stage:
    def __init__(self, name, run, needs=(), makes=(), uses=(), check=None):
        self.name, self.run, self.needs, self.makes = name, run, tuple(needs), tuple(makes)
        self.uses, self.check = tuple(uses), check


def find_blender(given):
    if given:
        found = Path(given)
        if not found.is_file():
            raise Failed(f"找不到 Blender：{found}")
        return found
    on_path = shutil.which("blender")
    if on_path:
        return Path(on_path)
    root = Path(os.environ.get("ProgramFiles", "C:/Program Files")) / "Blender Foundation"
    version = lambda p: [int(x) for x in re.findall(r"\d+", p.parent.name)]
    found = sorted(root.glob("Blender */blender.exe"), key=version)
    if not found:
        raise Failed("找不到 Blender，请用 --blender 指定 blender.exe")
    return found[-1]


# ---- what a check must have printed. Each returns a list of problems.
def number(pattern, text):
    match = re.search(pattern, text)
    if not match:
        raise Failed(f"检查输出里没有找到：{pattern}")
    return float(match[1])


def expect(*rules):
    def check(text):
        problems = []
        for label, pattern, ok in rules:
            value = number(pattern, text)
            if not ok(value):
                problems.append(f"{label} = {value}")
        return problems
    return check


F = r"(-?[\d.]+(?:e[-+]?\d+)?)"
check_dff = expect(
    ("法线与面朝向一致比例", r"this " + F, lambda v: v > .97),
    ("骨架与绑定矩阵误差", r"frames equal bind: " + F, lambda v: v < 1e-3),
    ("绑定姿势误差", r"bind skinning error " + F, lambda v: v < 1e-3))
check_pes = expect(
    ("面朝向（应为 0）", r"winding \(reference pack 0\.0\) " + F, lambda v: v < .03),
    ("骨骼位置误差", r"joints differ " + F, lambda v: v < 1e-3),
    ("绑定姿势误差", r"bind error " + F, lambda v: v < 1e-3))


def check_mmd(text):
    problems = expect(
        ("面朝向（应为 1）", r"want 1\) " + F, lambda v: v > .97),
        ("绑定姿势误差", r"CHECK bind error " + F, lambda v: v < 1e-3),
        ("物理关节最大脱开", r"worst joint gap " + F, lambda v: v < 1))(text)
    if "names over 15 bytes []" not in text:
        problems.append("有超过 15 字节的骨骼或表情名")
    if "morph refs True finite True" not in text:
        problems.append("表情引用或数值有错")
    return problems


def check_vrc(limit):
    def check(text):
        problems = expect(
            ("三角面", r"CHECK tris (\d+)", lambda v: v <= limit),
            ("最多骨骼影响数", r"max influences (\d+)", lambda v: v <= 4),
            ("最小权重和", r"CHECK weight sum " + F, lambda v: v > .999))(text)
        if "missing humanoid bones []" not in text:
            problems.append("缺少人形骨骼")
        return problems
    return check


def check_l2d(text):
    problems = []
    for wanted, label in (("CHECK errors []", "moc3 结构有错"), ("points outside a warp 0", "有顶点落在变形器外"),
                          ("dead []", "有不起作用的参数"), ("files missing []", "缺少文件"),
                          ("unknown parameters set()", "引用了不存在的参数")):
        if wanted not in text:
            problems.append(label)
    return problems


def check_vtube(text):
    return [] if "missing [] unknown parameters []" in text else ["VTube Studio 配置引用了不存在的文件或参数"]


def check_core(text):
    problems = expect(("与官方结果的位置差（像素）", r"difference px \[\(np\.float64\(" + F, lambda v: v < 2))(text)
    for wanted, label in (("consistency 1", "官方一致性检查未通过"), ("OK poses", "官方 Core 没有跑完"),
                          ("ids same True params same True", "编号不一致"), ("same triangles True", "三角形不一致")):
        if wanted not in text:
            problems.append(label)
    return problems


def check_psd(text):
    found = re.findall(r"max difference (\d+)", text)
    return [] if found and set(found) == {"0"} else ["PSD 图层读回不一致"]


def moving(kinds):
    names = dict(hair="双马尾", light="丝带和呆毛", stiff="鬓发", hairs="头发", coat="外套", skirt="裙子")
    return "、".join(v for k, v in names.items() if k in kinds) or "没有（没找到会飘的头发或衣摆）"


class Pipeline:
    def __init__(self, args, profile):
        self.args, self.profile = args, profile
        self.name = profile["name"]
        self.id = self.name.lower()
        self.out, self.work = args.out.resolve(), args.out.resolve() / "_work"
        self.source = profile["source"]
        self.blender = find_blender(args.blender)
        self.lock = threading.Lock()
        self.stages = {}
        self.done, self.warnings = {}, []
        core = args.refs / "live2dcubismcore.min.js"
        self.core = core if core.is_file() and shutil.which("node") else None
        self.env = dict(os.environ, PYTHONIOENCODING="utf-8", PYTHONUTF8="1", RMC_SOURCE=str(self.source),
                        RMC_WORK=str(self.work), RMC_OUT=str(self.out), RMC_REFS=str(args.refs), RMC_NAME=self.name,
                        RMC_ID=self.id, RMC_DISPLAY=profile["display"],
                        RMC_PROFILE=json.dumps(profile, default=str, ensure_ascii=False), RMC_SA_REFERENCE=str(args.sa_reference), RMC_CUBISM_CORE=str(self.core or ""))

    def report(self, *words):
        """Lines for a program that shows the progress (RME Studio): @plan 41, @start sa, @done sa, @skip sa, @fail sa."""
        if getattr(self.args, "progress", False):
            print("@" + " ".join(str(w) for w in words), flush=True)

    # ---- running programs
    def call(self, log, command):
        run = subprocess.run([str(c) for c in command], env=self.env, cwd=self.work, stdout=subprocess.PIPE,
                             stderr=subprocess.STDOUT, timeout=1200)
        text = run.stdout.decode("utf8", "replace")
        with open(log, "a", encoding="utf8") as f:
            f.write(text)
        if run.returncode:
            raise Failed("\n".join(text.strip().splitlines()[-12:]))
        return text

    def python(self, script, *a):
        return lambda log: self.call(log, [sys.executable, HERE / script, *a])

    def blend(self, script, *a):
        return lambda log: self.call(log, [self.blender, "-b", "--factory-startup", "-noaudio", "--python-exit-code",
                                           "1", "--python", HERE / script, "--", *a])

    def add(self, name, run, **k):
        self.stages[name] = Stage(name, run, **k)

    def folder(self, target):
        return self.out / (self.name + FOLDER[target])

    def detect(self, log):
        text = self.python("detail/detect.py")(log)
        shutil.copyfile(self.work / "marks.png", self.out / f"{self.name}-marks.png")
        self.warnings += self.facts("character.json").get("notes", [])
        return text

    # ---- text files that go with a model
    def text(self, template, target, **values):
        body = (HERE / "templates" / template).read_text(encoding="utf8")
        for key, value in dict(name=self.name, display=self.profile["display"], **values).items():
            body = body.replace("{" + key + "}", str(value))
        target.parent.mkdir(parents=True, exist_ok=True)
        target.write_text(body, encoding="utf8", newline="\n")

    def pack(self, target):
        def run(log):
            folder = self.folder(target)
            if target == "pes":
                self.text("pes_setup.py", folder / "setup.py")
                self.text("pes.md", folder / "说明.md", tris=f"{self.profile['triangles']['pes']:,}")
            elif target in DETAILED:
                self.text(f"{target}.md", folder / "说明.md", **getattr(self, "about_" + target)())
            part = self.out / (folder.name + ".zip.part")
            with zipfile.ZipFile(part, "w", zipfile.ZIP_DEFLATED, compresslevel=6) as z:
                for f in sorted(folder.rglob("*")):
                    if f.is_file():
                        z.write(f, f.relative_to(self.out))
            part.replace(self.out / (folder.name + ".zip"))
            return ""
        return run

    def facts(self, name):
        return json.loads((self.work / name).read_text(encoding="utf8"))

    def notes(self, target, *own):
        return "".join(f"- {n}\n" for n in [*own, *self.profile.get("notes", {}).get(target, [])])

    def about_mmd(self):
        f = self.facts("mmd_facts.json")
        kinds, own = set(f["kinds"]), []
        if "skirt" in kinds:
            own.append("裙子前面跟着大腿抬起（隐藏的「スカート補助」骨）。踢腿超过水平时，裙子会翻起来，可能露出一点里面的深色部分。")
        if kinds:
            own.append("头发或衣摆太飘或太硬，可以在 PMX Editor 里改对应关节（髪、コート、スカート）的弹簧数值。")
        return dict(tested=self.profile.get("tested", {}).get("mmd", "**没有在 MMD 本体里试过。**"),
                    faces=f"{f['faces']:,}", texture=4096 if (self.work / "look.png").is_file() else 2048, moving=moving(kinds), notes=self.notes("mmd", *own).strip() or "- 没有发现。")

    def about_vrchat(self):
        f = self.facts("vrc/facts.json")
        own = ["Quest 版裙子没有物理，跟着大腿动，抬腿时大腿会露出来。"] if "skirt" in f["kinds"] else []
        pc, quest = f["vrc_pc"], f["vrc_quest"]
        return dict(pc_tris=f"{pc['tris']:,}", quest_tris=f"{quest['tris']:,}", pc_bones=pc["bones"],
                    quest_bones=quest["bones"], height=f["height"], notes=self.notes("vrchat", *own))

    def about_live2d(self):
        f = self.facts("l2d/facts.json")
        has = set(f["has"])
        parts = ["刘海"] + [label for label, names in (
            ("呆毛", {"ahoge"}), ("丝带", {"ribbonL"}), ("双马尾（各两段）", {"tailR"}),
            ("外套", {"coatL", "coatR", "coatback"}), ("裙子", {"skirt"})) if has & names]
        if "tailL" in has and "tailR" not in has:
            parts.insert(1, "后发（两段）")
        tested = "只用自带程序检查过，没有用官方 Cubism Core 验证。"
        if self.core:
            tested = (f"已用官方 Cubism Core（Web 版）实际加载：一致性检查通过，{f['meshes']} 个部件、{f['params']} 个参数正确，"
                      "各姿势下官方算出的顶点位置与设计值相差不到 2 像素。官方 Core 只用于测试，没有放进这个压缩包。")
        tested += "\n\n" + self.profile.get("tested", {}).get(
            "live2d", "**还没有在 VTube Studio 或 Cubism Viewer 里打开过。**")
        return dict(textures=f["textures"], moving="、".join(parts), tested=tested, notes=self.notes("live2d"))

    # ---- the graph
    def plan(self, targets):
        P, W, tri = self, self.work, self.profile["triangles"]
        meshes = {"sa": ["sa"], "vc": ["vc", "sa"], "pes": ["pes"], "mmd": ["mmd"],
                  "vrchat": ["mmd", "vrc_pc", "vrc_quest"], "live2d": ["mmd"], MARKS: ["mmd"]}
        wanted = {m for t in targets for m in meshes[t]}
        if self.profile.get("jaw") or self.profile.get("detail") == "alice":
            wanted.add("mmd")  # the face is measured on the full mesh
        for m in sorted(wanted):
            P.add(f"mesh_{m}", P.blend("generic/reduce.py", W / m, tri.get(m, DEFAULT_TRIANGLES[m])),
                  makes=[W / f"{m}.npz", W / f"{m}.png"], uses=["generic/reduce.py"])
        solid = [m for m in ("sa", "vc", "pes", "mmd", "vrc_pc", "vrc_quest") if f"mesh_{m}" in P.stages]
        P.styled = bool(set(targets) - {"live2d", MARKS}) and bool(self.profile.get("jaw") or self.profile.get("detail") == "alice")
        look = ["look"] if P.styled else []
        if P.styled or set(targets) & {*DETAILED, MARKS}:
            P.add("face_photo", P.blend("detail/face_photo.py", W / "hi"), uses=["detail/face_photo.py"],
                  makes=[W / "hi_face.png", W / "hi_wide.png", W / "hi_depth.npz"])
            P.add("detect", P.detect, needs=["face_photo", "mesh_mmd"],
                  makes=[W / "character.json", W / "hi_std.png", P.out / f"{P.name}-marks.png"],
                  uses=["detail/detect.py", "detail/canon.py", "detail/standard_marks.json"])
        if P.styled:  # pointed chin and, for the standard figure, the repainted texture
            P.add("look", P.python("detail/look.py", *solid), needs=["detect", *(f"mesh_{m}" for m in solid)],
                  makes=[W / f"look_{m}.npz" for m in solid if self.profile.get("jaw")]
                  + [W / n for n in ("look.png", "hi_look.png") if self.profile.get("detail") == "alice"],
                  uses=["detail/look.py", "detail/l2d_art.py", "detail/l2d_clean.py", "detail/canon.py", "detail/mmdface.py"])
        elif set(targets) - {"live2d", MARKS} and not getattr(self.args, "plan", False):  # nothing of an earlier setting may stay
            for f in W.glob("*look*"):
                if f.name in ("look.png", "hi_look.png") or f.name.startswith("look_") and f.suffix == ".npz":
                    f.unlink()
        last = {}
        for t in ("sa", "vc"):
            if t in targets:
                made = [P.folder(t) / f"{P.id}.dff", P.folder(t) / f"{P.id}.txd"]
                P.add(t, P.python(f"generic/{t}.py"), needs=[f"mesh_{t}", *look], makes=made,
                      uses=[f"generic/{t}.py", "generic/dffread.py"])
                P.add(f"check_{t}", P.python("generic/check_dff.py", P.folder(t).name), needs=[t, "mesh_sa"],
                      makes=[P.out / (P.folder(t).name + "-check.png")], check=check_dff,
                      uses=["generic/check_dff.py", "generic/dffread.py"])
                last[t] = [f"check_{t}"]
        if "pes" in targets:
            P.add("pes", P.python("generic/pes.py"), needs=["mesh_pes", *look], uses=["generic/pes.py", "generic/pesfmt.py"],
                  makes=[P.folder("pes") / f"livecpk/{P.name}PES2021/Asset/model/character/boots/k2180/#Win/boots.fpk"])
            P.add("check_pes", P.python("generic/check_pes.py"), needs=["pes"], check=check_pes,
                  makes=[P.out / (P.folder("pes").name + "-check.png")], uses=["generic/check_pes.py"])
            last["pes"] = ["check_pes"]
        face = ["detail/canon.py", "detail/rig.py", "detail/mmdface.py"]
        if "mmd" in targets:
            (W / "mmd_shots").mkdir(exist_ok=True)
            P.add("mmd", P.python("detail/mmd.py"), needs=["mesh_mmd", "detect", *look], uses=[*face, "detail/mmd.py"],
                  makes=[P.folder("mmd") / f"{P.name}.pmx"])
            P.add("check_mmd", P.blend("detail/check_mmd.py", W / "mmd_shots/c_"), needs=["mmd"], check=check_mmd,
                  uses=["detail/check_mmd.py", "detail/pmxread.py"], makes=[W / "mmd_shots/c_f7.png"])
            P.add("sheet_mmd", P.python("detail/sheet_mmd.py", W / "mmd_shots/c_", P.out / f"{P.name}MMD-check.png"),
                  needs=["check_mmd"], makes=[P.out / f"{P.name}MMD-check.png"], uses=["detail/sheet_mmd.py"])
            last["mmd"] = ["sheet_mmd"]
        if "vrchat" in targets:
            assets, shots = P.folder("vrchat") / f"Assets/{P.name}", W / "vrc_shots"
            assets.mkdir(parents=True, exist_ok=True)
            shots.mkdir(exist_ok=True)
            P.add("vrc", P.python("detail/vrc.py"), needs=["mesh_mmd", "mesh_vrc_pc", "mesh_vrc_quest", "detect", *look],
                  makes=[W / "vrc/vrc_pc.npz", W / "vrc/vrc_quest.npz"], uses=[*face, "detail/vrc.py"])

            def textures(log):
                for n in (f"{P.name}_Body.png", f"{P.name}_Face.png"):
                    shutil.copy(W / "vrc" / n, assets / n)
                f = P.facts("vrc/facts.json")
                P.text("AvatarSetup.cs", assets / f"Editor/{P.name}Setup.cs", eye_y=f["eye_y"], eye_z=f["eye_z"])
                return ""
            P.add("vrc_textures", textures, needs=["vrc"], uses=["templates/AvatarSetup.cs"],
                  makes=[assets / f"{P.name}_Body.png", assets / f"{P.name}_Face.png", assets / f"Editor/{P.name}Setup.cs"])
            for stem, file, prefix, limit in (("vrc_pc", f"{P.name}_PC", "p_", 70000), ("vrc_quest", f"{P.name}_Quest", "q_", 15000)):
                P.add(f"{stem}_fbx", P.blend("detail/vrc_fbx.py", stem, assets / f"{file}.fbx"), needs=["vrc_textures"],
                      makes=[assets / f"{file}.fbx"], uses=["detail/vrc_fbx.py"])
                P.add(f"check_{stem}", P.blend("detail/check_vrc.py", assets / f"{file}.fbx", shots / prefix, limit),
                      needs=[f"{stem}_fbx"], makes=[shots / f"{prefix}b4.png"], uses=["detail/check_vrc.py"],
                      check=check_vrc(limit))
            P.add("sheet_vrc", P.python("detail/sheet_vrc.py", shots, P.out / f"{P.name}VRChat-check.png"),
                  needs=["check_vrc_pc", "check_vrc_quest"], makes=[P.out / f"{P.name}VRChat-check.png"],
                  uses=["detail/sheet_vrc.py"])
            last["vrchat"] = ["sheet_vrc"]
        if "live2d" in targets:
            L, model = W / "l2d", P.folder("live2d") / P.name
            P.add("l2d_split", P.python("detail/l2d_split.py"), needs=["mesh_mmd", "detect"], makes=[L / "split.npz"],
                  uses=[*face, "detail/l2d_split.py"])
            for part, made in (("lo", "r_under.png"), ("hi", "h_head.png")):
                P.add(f"l2d_render_{part}", P.blend("detail/l2d_render.py", part), needs=["l2d_split"], makes=[L / made],
                      uses=["detail/l2d_render.py"])
            P.add("l2d_layers", P.python("detail/l2d_layers.py"), needs=["l2d_render_lo", "l2d_render_hi", "detect"],
                  makes=[L / "layers.npz"], uses=["detail/l2d_layers.py", "detail/l2d_clean.py", "detail/l2d_art.py", "detail/mmdface.py", "detail/canon.py"])
            P.add("l2d", P.python("detail/l2d_build.py"), needs=["l2d_layers"], uses=["detail/l2d_build.py", "detail/canon.py"],
                  makes=[model / f"{P.name}.moc3", model / f"{P.name}.model3.json"])
            P.add("l2d_psd", P.python("detail/l2d_psd.py"), needs=["l2d_layers"], uses=["detail/l2d_psd.py", "detail/canon.py"],
                  makes=[P.folder("live2d") / f"{P.name}_layers.psd"])
            P.add("check_l2d_psd", P.python("detail/check_psd.py"), needs=["l2d_psd"], check=check_psd,
                  uses=["detail/check_psd.py"])
            picture = P.out / f"{P.name}Live2D-check.png"
            P.add("check_l2d", P.python("detail/check_l2d.py", L / "own.png" if P.core else picture), needs=["l2d"],
                  makes=[L / "own.png" if P.core else picture], check=check_l2d, uses=["detail/check_l2d.py"])
            P.add("check_l2d_physics", P.python("detail/check_l2d_physics.py"), needs=["l2d"],
                  uses=["detail/check_l2d_physics.py"])
            P.add("l2d_icon", P.python("detail/l2d_icon.py"), needs=["l2d"], check=check_vtube,
                  makes=[model / "icon.jpg", model / f"{P.name}.vtube.json"],
                  uses=["detail/l2d_icon.py", "detail/check_l2d.py", "templates/vtube.json"])
            last["live2d"] = ["check_l2d", "check_l2d_psd", "check_l2d_physics", "l2d_icon"]
            if P.core:
                P.add("check_l2d_core", P.python("detail/check_l2d_core.py", picture), needs=["l2d"], makes=[picture],
                      uses=["detail/check_l2d_core.py", "detail/check_l2d.py", "detail/core_run.js"], check=check_core)
                last["live2d"].append("check_l2d_core")
            else:
                P.warnings.append("没有官方 Cubism Core 或 Node，Live2D 只用自带程序检查")
        for t in (t for t in targets if t != MARKS):
            uses = [f"templates/{n}" for n in {"pes": ("pes.md", "pes_setup.py")}.get(
                t, (f"{t}.md",) if t in DETAILED else ())]
            P.add(f"pack_{t}", P.pack(t), needs=last[t], uses=uses, makes=[P.out / (P.folder(t).name + ".zip")])

    # ---- unchanged stages are skipped
    def key(self, stage):
        h = hashlib.sha256()
        s = self.source.stat()
        # meshes and pictures do not depend on what was corrected by hand: a new mark must not redo them
        plain = stage.uses and all(u.startswith("generic/") or u == "detail/face_photo.py" for u in stage.uses)
        profile = {k: v for k, v in self.profile.items() if not (plain and k in ("marks", "without", "jaw", "display")
                                                                     or k in ("notes", "tested") and not stage.name.startswith("pack_"))}
        h.update(json.dumps([str(self.source), s.st_size, s.st_mtime_ns, profile, str(self.blender)],
                            default=str, sort_keys=True).encode())
        for u in stage.uses:
            h.update((HERE / u).read_bytes())
        for r in (self.args.sa_reference, *sorted(self.args.refs.glob("*"))):
            if r.is_file():
                h.update(f"{r}{r.stat().st_size}{r.stat().st_mtime_ns}".encode())
        for n in stage.needs:
            h.update(self.done[n].encode())
        return h.hexdigest()

    def execute(self, stage):
        key, stamp, log = self.key(stage), self.work / "stamps" / stage.name, self.work / "logs" / f"{stage.name}.log"
        if not self.args.force and stamp.is_file() and stamp.read_text() == key and all(p.exists() for p in stage.makes):
            return key, None
        stamp.unlink(missing_ok=True)
        log.write_text("", encoding="utf8")
        start = time.time()
        text = stage.run(log)
        missing = [str(p) for p in stage.makes if not p.exists() or p.stat().st_mtime < start - 2]
        if missing:
            raise Failed("没有写出：" + "，".join(missing))
        problems = stage.check(text) if stage.check else []
        if problems:
            raise Failed("检查不通过：" + "；".join(problems))
        stamp.write_text(key)
        return key, time.time() - start

    def run(self):
        for d in ("stamps", "logs"):
            (self.work / d).mkdir(parents=True, exist_ok=True)
        waiting, running, failed, start = dict(self.stages), {}, {}, time.time()
        self.report("plan", len(self.stages))
        with ThreadPoolExecutor(self.args.jobs) as pool:
            while waiting or running:
                for name in [n for n, s in waiting.items() if any(x in failed for x in s.needs)]:
                    failed[name] = None
                    del waiting[name]
                    self.report("fail", name)
                for name in [n for n, s in waiting.items() if all(x in self.done for x in s.needs)]:
                    self.report("start", name)
                    running[pool.submit(self.execute, waiting.pop(name))] = name
                if not running:
                    continue
                for f in wait(running, return_when=FIRST_COMPLETED).done:
                    name = running.pop(f)
                    try:
                        self.done[name], seconds = f.result()
                        self.report("skip" if seconds is None else "done", name)
                        print(f"  {'跳过' if seconds is None else '完成'} {name}" + (f"  {seconds:.1f} 秒" if seconds else ""), flush=True)
                    except Exception as e:
                        failed[name] = str(e)
                        self.report("fail", name)
                        print(f"  失败 {name}\n{e}\n  日志：{self.work / 'logs' / (name + '.log')}", flush=True)
        print(f"用时 {time.time() - start:.0f} 秒")
        return failed


def main():
    a = argparse.ArgumentParser(description="一个绑好骨骼的 GLB → GTA SA/VC、PES 2021、MMD、VRChat、Live2D")
    a.add_argument("--profile", help="profiles 里的角色名，或一个 json 文件")
    a.add_argument("--source", type=Path, help="GLB 文件（Mixamo 骨骼名，一张颜色贴图）")
    a.add_argument("--name", help="英文名，用在文件夹和文件名里")
    a.add_argument("--display", help="说明文件里显示的名字")
    a.add_argument("--targets", default="all", help="逗号分隔：" + ",".join(GENERIC + DETAILED) + "，或 all；marks 只识别五官")
    a.add_argument("--out", type=Path, help="输出目录，默认 out/exports/characters/<名字>")
    a.add_argument("--refs", type=Path, default=REPO / "out/profiling/character_refs", help="参考骨架数据所在目录")
    a.add_argument("--sa-reference", type=Path, default=REPO / "vulkan/assets/GTA3IMG/ALI4.dff", help="San Andreas 原版人物 DFF")
    a.add_argument("--blender")
    a.add_argument("--jobs", type=int, default=3, help="同时运行的步骤数")
    a.add_argument("--force", action="store_true", help="全部重做")
    a.add_argument("--progress", action="store_true", help="另外输出 @ 开头的进度行，给 RME Studio 用")
    a.add_argument("--plan", action="store_true", help="只列出步骤")
    args = a.parse_args()
    profile = {}
    if args.profile:
        p = Path(args.profile) if args.profile.endswith(".json") else HERE / "profiles" / f"{args.profile}.json"
        if not p.is_file():
            raise Failed(f"没有这个角色配置：{p}")
        profile = json.loads(p.read_text(encoding="utf8"))
    if profile.get("detail") and (args.source or args.name):
        raise Failed("这个配置里有只适合它自己模型的修补，不能换 --source 或 --name。别的模型直接给出 --source 和 --name 就行")
    if args.source:
        profile["source"] = args.source
    if args.name:
        profile["name"] = args.name
    if not profile.get("source") or not profile.get("name"):
        raise Failed("请给出 --profile，或同时给出 --source 和 --name")
    if not re.fullmatch(r"[A-Za-z][A-Za-z0-9_]{0,19}", profile["name"]):
        raise Failed("--name 只能用英文字母、数字和下划线，字母开头，最多 20 个字符")
    profile["display"] = args.display or profile.get("display") or profile["name"]
    profile["triangles"] = {**DEFAULT_TRIANGLES, **profile.get("triangles", {})}
    source = Path(profile["source"])
    profile["source"] = source = source if source.is_absolute() else ((Path.cwd() if args.source else REPO) / source)
    if not source.is_file() or source.suffix.lower() not in (".glb", ".gltf"):
        raise Failed(f"找不到 GLB 文件：{source}")
    targets = list(GENERIC + DETAILED) if args.targets == "all" else list(dict.fromkeys(args.targets.split(",")))
    for t in targets:
        if t not in (*GENERIC, *DETAILED, MARKS):
            raise Failed(f"没有这个目标：{t}")
    for t, f in (("sa", args.sa_reference), ("vc", args.sa_reference), ("vc", args.refs / "vcdata.ms"), ("pes", args.refs / "pesbones.json")):
        if t in targets and not f.is_file():
            raise Failed(f"{t} 需要参考文件：{f}")
    lacking = [n for n, m in (("numpy", "numpy"), ("scipy", "scipy"), ("pillow", "PIL")) if not importlib.util.find_spec(m)]
    if lacking:
        raise Failed(f"Python 缺少 {'、'.join(lacking)}，请运行：\"{sys.executable}\" -m pip install {' '.join(lacking)}")
    args.refs, args.sa_reference = args.refs.resolve(), args.sa_reference.resolve()
    args.out = args.out or REPO / "out/exports/characters" / profile["name"]
    p = Pipeline(args, profile)
    p.work.mkdir(parents=True, exist_ok=True)
    p.plan(targets)
    print(f"{profile['display']}：{', '.join(targets)}（{len(p.stages)} 步）→ {p.out}", flush=True)
    if args.plan:
        for s in p.stages.values():
            print(f"  {s.name}" + (f"  ← {', '.join(s.needs)}" if s.needs else ""))
        return 0
    failed = p.run()
    for w in p.warnings:
        print("注意：" + w)
    for t in targets:
        last, made = ("detect", p.out / f"{p.name}-marks.png") if t == MARKS else ("pack_" + t, p.folder(t))
        print(f"  {'×' if last in failed else '√'} {t}: {made}")
    return 1 if failed else 0


if __name__ == "__main__":
    sys.stdout.reconfigure(encoding="utf8")
    try:
        sys.exit(main())
    except Failed as e:
        print(e, file=sys.stderr)
        sys.exit(2)
