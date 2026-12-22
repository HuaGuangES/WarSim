# Copyright WarSim Team. All Rights Reserved.

"""在独立工程中重建 WarSimFramework 范例，源工程及其资产保持不变。"""

import argparse
import json
import os
import re
import shutil
import subprocess
import sys
from datetime import datetime
from pathlib import Path


ART = Path(__file__).resolve().parent
ROOT = ART.parents[1]
PLUGIN = Path("Plugins/WarSimFramework")
DESCRIPTOR = PLUGIN / "WarSimFramework.uplugin"
EDITOR = Path("Binaries/Win64/UnrealEditor-Cmd.exe")
DOTNET = Path("Binaries/ThirdParty/DotNet/10.0/win-x64/dotnet.exe")
UBT = Path("Binaries/DotNET/UnrealBuildTool/UnrealBuildTool.dll")
STAGES = ("Materials", "Meshes", "Hero", "Data", "SkillLibrary", "Tactics", "Elements", "Maps")
MODELS = ("Figures", "Scenery", "Elements")
HERO_FILES = ("Hero.fbx", "Idle.fbx", "March.fbx", "Charge.fbx")


def options():
    parser = argparse.ArgumentParser(
        description="使用 Blender 和 UE 5.9 生成范例并运行 WarSim.M3。所有结果保留在 Saved/Art03 的新目录中。")
    parser.add_argument("--engine", type=Path, help="UE 的 Engine 目录，默认读取 UE_ENGINE_DIR 或 UE_ROOT")
    parser.add_argument("--blender", type=Path, help="Blender 可执行文件，默认读取 BLENDER_EXE 或 PATH")
    group = parser.add_mutually_exclusive_group()
    group.add_argument("--inputs-only", action="store_true", help="仅生成 Blender 输入和布局，无需安装 UE")
    group.add_argument("--reuse-inputs", type=Path, metavar="DIR",
                       help="指定已有 Inputs 目录，跳过 Blender 和布局生成，在全新工程中重跑 UE 阶段")
    return parser.parse_args()


def require_file(path):
    if not path.is_file():
        raise FileNotFoundError(f"缺少文件 {path}")
    return path


def locate_blender(option):
    selected = option or os.getenv("BLENDER_EXE")
    if selected:
        return require_file(Path(selected).expanduser().resolve())
    program_files = Path(os.getenv("ProgramFiles", "C:/Program Files"))
    steam = Path(os.getenv("ProgramFiles(x86)", "C:/Program Files (x86)")) / "Steam"
    for path in (shutil.which("blender"), Path("D:/Steam/steamapps/common/Blender/blender.exe"),
                 steam / "steamapps/common/Blender/blender.exe",
                 *sorted(program_files.glob("Blender Foundation/Blender 5.*/blender.exe"), reverse=True)):
        if path and Path(path).is_file():
            return Path(path).resolve()
    raise FileNotFoundError("找不到 Blender 5，请使用 --blender 指定 blender.exe。")


def locate_engine(option):
    selected = option or os.getenv("UE_ENGINE_DIR") or os.getenv("UE_ROOT")
    candidates = [Path(selected)] if selected else [
        Path("D:/VibeCode/Litmass/UnrealEngine/Engine"),
        Path("C:/Program Files/Epic Games/UE_5.9/Engine"),
        Path("D:/Epic Games/UE_5.9/Engine"),
    ]
    for candidate in candidates:
        path = candidate.expanduser().resolve()
        if not (path / EDITOR).is_file():
            path = path / "Engine"
        if (path / EDITOR).is_file():
            require_file(path / DOTNET)
            require_file(path / UBT)
            return path
    raise FileNotFoundError("找不到 UnrealEditor-Cmd.exe，请用 --engine 指定 UE 5.9 的 Engine 目录。")


def run(args, project, label):
    """串行启动工具，原始输出留档。进程错误立即中止，不将缺失的输入传给下游。"""
    log = project / "Saved" / f"{label}.txt"
    print(f"正在执行 {label}，输出保存在 {log}", flush=True)
    with log.open("wb") as output:
        result = subprocess.run(args, cwd=project, stdout=output, stderr=subprocess.STDOUT,
                                env=dict(os.environ, MSBUILDDISABLENODEREUSE="1", PYTHONDONTWRITEBYTECODE="1"))
    if result.returncode:
        raise RuntimeError(f"{label} 失败，退出码 {result.returncode}，详见 {log}")


def generate_inputs(blender, project, inputs):
    for name in MODELS:
        folder = inputs / name
        folder.mkdir(parents=True)
        script = require_file(ART / "Blender" / f"{name.lower()}.py")
        run([blender, "--background", "--factory-startup", "-t", "4", "--python-exit-code", "1",
             "--python", script, "--", folder], project, name)
    layouts = inputs / "Layouts"
    layouts.mkdir()
    run([sys.executable, require_file(ART / "layouts.py"), layouts], project, "Layouts")


def check_inputs(inputs):
    for name in (*MODELS, "Layouts"):
        folder = inputs / name
        if not folder.is_dir() or not any(folder.iterdir()):
            raise FileNotFoundError(f"缺少输入或目录为空 {folder}")
    for name in HERO_FILES:
        require_file(inputs / "Figures" / name)
    for name in ("Battle", "Campaign", "City", "Elements"):
        require_file(inputs / "Layouts" / f"{name}.json")
    has_scenario = False
    for layout in (inputs / "Layouts").glob("*.json"):
        data = json.loads(layout.read_text(encoding="utf-8"))
        if ("field" in data) != ("scenario" in data):
            raise ValueError(f"旧版布局缺少场地或剧本，请用 layouts.py 重新生成 {layout}")
        has_scenario |= "scenario" in data
    if not has_scenario:
        raise ValueError("缺少交互布局，请用 layouts.py 重新生成 Layouts 目录")


def prepare_project(project, inputs):
    """工程白名单以外的目录一律不复制，尤其不能带入已存在的包、缓存或构建产物。"""
    for path in (Path("WarSim.uproject"), DESCRIPTOR):
        (project / path).parent.mkdir(parents=True, exist_ok=True)
        shutil.copy2(ROOT / path, project / path)
    for path in (Path("Config"), Path("Source"), PLUGIN / "Source", Path("Tools/Art/Source")):
        shutil.copytree(ROOT / path, project / path)

    # 仅在副本内替换 FBX。这样导入记录相对于资产的路径与正式工程一致。
    source = project / "Tools/Art/Source/Figures"
    source.mkdir(parents=True, exist_ok=True)
    for name in HERO_FILES:
        shutil.copy2(inputs / "Figures" / name, source / name)


def write_manifests(engine, project, modules):
    """UBT 指定模块编译时只产出 DLL。在新副本内登记本次构建的模块，不复制旧工程的二进制。"""
    folder = Path("Binaries/Win64")
    filename = "UnrealEditor.modules"
    manifest = require_file(engine / folder / filename)
    build_id = json.loads(manifest.read_text(encoding="utf-8-sig"))["BuildId"]
    for root, names in ((project, ["WarSim"]), (project / PLUGIN, modules)):
        destination = root / folder / filename
        binaries = {name: require_file(root / folder / f"UnrealEditor-{name}.dll").name for name in names}
        if not destination.exists():
            destination.write_text(json.dumps({"BuildId": build_id, "Modules": binaries}, indent=4), encoding="utf-8")


def compile_editor(engine, project):
    descriptor = json.loads((project / DESCRIPTOR).read_text(encoding="utf-8-sig"))
    modules = [module["Name"] for module in descriptor["Modules"]]
    run([engine / DOTNET, engine / UBT, "WarSimEditor", "Win64", "Development",
         f"-Project={project / 'WarSim.uproject'}", *(f"-Module={name}" for name in modules),
         "-Module=WarSim", "-NoEngineChanges", "-WaitMutex", "-MaxParallelActions=2", "-NoUBA",
         "-NoHotReloadFromIDE"], project, "Build")
    write_manifests(engine, project, modules)


def validate_tests(log, text):
    """用引擎实际发现的测试集合核对完成事件，防止只跑出子集或未发现测试也返回成功。"""
    discovery = re.search(r"Found (\d+) automation tests based on 'WarSim\.M3'", text)
    cases = re.findall(r"Test Completed\. Result=\{([^}]+)\}.*?Path=\{(WarSim\.M3\.[^}]+)\}", text)
    expected = int(discovery.group(1)) if discovery else 0
    passed = {name for result, name in cases if result == "Success"}
    required = {"WarSim.M3.Examples." + name for name in (
        "Data", "Elements", "HeroAnimation", "LiveBattle", "Maps", "ReimportSources", "VertexAnimation")}
    required.update("WarSim.M3.Navigation." + name for name in ("Clearance", "Gates", "Input", "Push", "Terrain", "Variant", "Overlay"))
    if not required.issubset(passed):
        raise RuntimeError(f"缺少范例必测项或未通过 {sorted(required - passed)}，详见 {log}")
    if not expected or len(cases) != expected or len(passed) != expected or "TEST COMPLETE. EXIT CODE: 0" not in text:
        raise RuntimeError(f"M3 验收未通过，发现 {expected} 项，完成 {len(cases)} 项，成功 {len(passed)} 项，详见 {log}")
    print(f"WarSim.M3 全部 {expected} 项通过。")


def build_content(engine, project, inputs):
    editor = [engine / EDITOR, project / "WarSim.uproject", "-NullRHI", "-multiprocess", "-corelimit=4",
              "-ModelContextProtocolPort=8016", "-unattended", "-nopause", "-nosplash", "-nosound"]
    for stage in STAGES:
        folder = project / "Tools/Art/Source" if stage == "Hero" else inputs
        log = project / "Saved/Logs" / f"Art{stage}.log"
        run([*editor, "-run=WSFEditor.WSFBuildExamples", f"-Stage={stage}", f"-Input={folder}",
             f"-Log={log.name}"], project, f"Art{stage}")
        text = log.read_text(encoding="utf-8-sig", errors="replace")
        if "Success - 0 error(s)" not in text or "WSFBuildExamplesCommandlet" not in text:
            raise RuntimeError(f"{stage} 未正常完成，详见 {log}")

    log = project / "Saved/Logs/ArtTests.log"
    run([*editor, "-WSFTestGC", "-TestExit=Automation Test Queue Empty",
         "-ExecCmds=Automation RunTests WarSim.M3;Quit", f"-Log={log.name}"], project, "ArtTests")
    validate_tests(log, log.read_text(encoding="utf-8-sig", errors="replace"))


def main():
    args = options()
    engine = None if args.inputs_only else locate_engine(args.engine)
    blender = None if args.reuse_inputs else locate_blender(args.blender)
    project = ROOT / "Saved/Art03" / datetime.now().strftime("Rebuild-%Y%m%d-%H%M%S-%f")
    project.mkdir(parents=True)
    (project / "Saved").mkdir()
    print(f"本次工作目录 {project}", flush=True)
    inputs = args.reuse_inputs.resolve() if args.reuse_inputs else project / "Inputs"
    if not args.reuse_inputs:
        generate_inputs(blender, project, inputs)
    check_inputs(inputs)
    print(f"可复用的输入目录 {inputs}", flush=True)
    if not args.inputs_only:
        prepare_project(project, inputs)
        compile_editor(engine, project)
        build_content(engine, project, inputs)
        print(f"范例资产位于 {project / PLUGIN / 'Content'}")


if __name__ == "__main__":
    try:
        main()
    except (OSError, RuntimeError, ValueError) as error:
        sys.exit(f"重建中止。{error}")
