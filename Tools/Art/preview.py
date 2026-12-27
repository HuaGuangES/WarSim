# Copyright WarSim Team. All Rights Reserved.

"""启动 UE 范例。默认从检入的资产制作独立运行副本，不修改开发工程。"""

import argparse
import shutil
import subprocess
import sys
from datetime import datetime
from pathlib import Path

sys.dont_write_bytecode = True
import rebuild


def main():
    parser = argparse.ArgumentParser(description="在独立窗口查看 WarSimFramework 范例")
    parser.add_argument("--engine", type=Path, help="UE 5.9 的 Engine 目录")
    parser.add_argument("--project", type=Path, help="复用已编译的工程目录，省略则自动创建和编译独立副本")
    parser.add_argument("--map", choices=("Showcase", "Navigation", "Formation", "Combat", "Hydrology", "Environment",
                                          "Skills", "CampaignMarch", "CityBuild", "Conquest", "GrandBattle", "Live", "Battle", "Campaign", "City", "Elements"), default="Live")
    parser.add_argument("--auto", action="store_true", help="跳过战前选择，立即开战")
    parser.add_argument("--capture", action="store_true", help="以固定帧率离屏运行并保存四帧，结束后自动退出")
    args = parser.parse_args()
    if args.auto and args.map != "Live":
        parser.error("--auto 仅适用于 Live")
    engine = rebuild.locate_engine(args.engine)
    if args.project:
        project = args.project.resolve()
    else:
        project = rebuild.ROOT / "Saved/Art03" / datetime.now().strftime("Preview-%Y%m%d-%H%M%S-%f")
        (project / "Saved").mkdir(parents=True)
        print(f"独立工程目录 {project}", flush=True)
        rebuild.prepare_project(project, rebuild.ART / "Source")
        content = rebuild.PLUGIN / "Content"
        shutil.copytree(rebuild.ROOT / content, project / content)
        rebuild.compile_editor(engine, project)

    name = {"Live": "Battle", "Showcase": "00_Showcase", "Navigation": "01_Navigation", "Formation": "02_Formation",
            "Combat": "03_Combat", "Hydrology": "04_Hydrology",
            "Environment": "05_Environment", "Skills": "06_Skills", "CampaignMarch": "07_Campaign",
            "CityBuild": "08_City", "Conquest": "10_Conquest", "GrandBattle": "09_GrandBattle"}.get(args.map, args.map)
    package = f"Examples/Maps/L_{name}"
    rebuild.require_file(project / rebuild.PLUGIN / "Content" / f"{package}.umap")
    url = f"/WarSimFramework/{package}"
    if args.map == "Live":
        url += "?game=/Script/WarSim.WSFExampleBattleGameMode"
    executable = engine / "Binaries/Win64/UnrealEditor.exe"
    flags = ["-game", "-windowed", "-ResX=1440", "-ResY=900", "-multiprocess", "-nosplash",
             "-ModelContextProtocolPort=8016", f"-Log=Example{args.map}.log"]
    if args.auto:
        flags.append("-WSFAutoBattle")
    if args.capture:
        executable = engine / rebuild.EDITOR
        flags.extend(["-unattended", "-nosound", "-nopause", "-RenderOffscreen", "-benchmark", "-fps=30",
                      "-seconds=5", "-corelimit=6", "-ExecCmds=WSF.CaptureExamples"])
    command = [rebuild.require_file(executable), rebuild.require_file(project / "WarSim.uproject"), url, *flags]
    if args.capture:
        files = [project / "Saved" / f"L_{name}_{frame:03}.png" for frame in (18, 30, 48, 96)]
        stamps = [path.stat().st_mtime_ns if path.exists() else None for path in files]
        rebuild.run(command, project, f"Preview{args.map}")
        for path, stamp in zip(files, stamps):
            if rebuild.require_file(path).stat().st_mtime_ns == stamp:
                raise RuntimeError(f"截图未更新 {path}")
            print(path)
    else:
        subprocess.run(command, cwd=project, check=True)


if __name__ == "__main__":
    try:
        main()
    except (OSError, RuntimeError, ValueError, subprocess.CalledProcessError) as error:
        sys.exit(f"预览中止。{error}")
