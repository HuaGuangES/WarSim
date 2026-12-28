"""在已编译的 UE 宿主中串行运行同窗负载。每轮启动独立进程，保留原始日志。"""
import argparse
import subprocess
from pathlib import Path

from AutomationLog import PERFORMANCE
from CompareBattleWindows import read_round


def run(editor, project, output, prefix, rounds):
    output.mkdir(parents=True, exist_ok=True)
    sessions = set()
    settings = "-ini:EditorPerProjectUserSettings:[/Script/UnrealEd.LevelEditorPlaySettings]:NewWindow"
    for i in range(1, rounds + 1):
        log = output / f"{prefix}{i}-{project.stem}.log"
        stdout = log.with_suffix(".stdout")
        if log.exists() or stdout.exists():
            raise FileExistsError(f"保留已有记录，请换前缀或目录。{log}")
        print(f"第 {i} 轮，日志 {log}", flush=True)
        command = [str(editor), str(project), "-d3d12", "-RenderOffscreen", "-NoVSync",
                   settings + "Width=1600", settings + "Height=900",
                   "-NoLiveCoding", "-DisablePlugins=ModelContextProtocol", "-unattended", "-nopause",
                   "-nosplash", "-nosound", "-TestExit=Automation Test Queue Empty",
                   "-ExecCmds=Automation RunTests " + PERFORMANCE + ";Quit",
                   "-abslog=" + str(log), "-stdout", "-FullStdOutLogOutput"]
        # 同时留存标准输出。不要为捕获日志尾行开启逐行强制刷盘，避免干扰计时。
        with stdout.open("xb") as stream:
            subprocess.run(command, check=True, stdout=stream, stderr=subprocess.STDOUT)
        _, hashes = read_round(log, sessions)
        if i == 1:
            expected = hashes
        elif hashes != expected:
            raise ValueError(f"与第一轮的指纹不一致 {hashes}")


if __name__ == "__main__":
    cli = argparse.ArgumentParser(description=__doc__)
    cli.add_argument("editor", type=Path, help="UnrealEditor-Cmd.exe")
    cli.add_argument("project", type=Path, help="已编译的 .uproject")
    cli.add_argument("output", type=Path)
    cli.add_argument("prefix", help="日志组名，例如 Base")
    cli.add_argument("--rounds", type=int, default=3)
    args = cli.parse_args()
    if args.rounds < 3 or not args.prefix.isidentifier():
        cli.error("至少三轮，组名使用标识符")
    run(args.editor.resolve(strict=True), args.project.resolve(strict=True),
        args.output.resolve(), args.prefix, args.rounds)
