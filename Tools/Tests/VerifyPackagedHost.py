"""核对 WSF 全量范例包的实际 IoStore 清单，再运行独立 Development 游戏验证跨图。"""
import argparse
import csv
import re
import subprocess
from pathlib import Path


def inventory(unreal_pak, game, content, output):
    """只认容器中的实际导出包，不能由烘焙目录或编辑器注册表推断交付结果。"""
    marker = "/Plugins/WarSimFramework/Content/"
    expected = {path.relative_to(content).as_posix() for path in content.rglob("*")
                if path.suffix in {".umap", ".uasset"}}
    found = set()
    for toc in sorted((game / "Content/Paks").glob("*.utoc")):
        if toc.stem == "global":
            continue
        path = output / (toc.stem + ".csv")
        log = path.with_suffix(".log")
        with log.open("wb") as stream:
            subprocess.run([str(unreal_pak), f"-ListContainer={toc}", f"-Csv={path}", "-unattended"],
                           stdout=stream, stderr=subprocess.STDOUT, check=True, timeout=120)
        if ": Error:" in log.read_text(encoding="utf-8", errors="replace"):
            raise RuntimeError(f"容器工具报告错误，检查 {log}")
        with path.open(encoding="utf-8-sig", newline="") as stream:
            for row in csv.DictReader(stream, skipinitialspace=True):
                name = row["Filename"].replace("\\", "/")
                if marker in name and row["ChunkType"] == "ExportBundleData":
                    found.add(name.split(marker, 1)[1])
    if not expected or not found or expected != found:
        raise ValueError(f"范例包清单不符，缺少 {sorted(expected-found)}，多出 {sorted(found-expected)}")
    print(f"容器核对 {len(found)} 个包，其中 {sum(x.endswith('.umap') for x in found)} 张地图", flush=True)


TESTS = ("WarSim.M2.Sandbox.DirectoryMaps", "WarSim.Interactive.ExperimentDirectory",
         "WarSim.Interactive.Conquest")


def verify(log):
    text = log.read_text(encoding="utf-8-sig", errors="replace")
    results = re.findall(r"Test Completed\. Result=\{(\w+)\}.*?Path=\{([^}]+)\}", text)
    if sorted(results) != sorted(("Success", test) for test in TESTS) or "TEST COMPLETE. EXIT CODE: 0" not in text:
        raise RuntimeError(f"独立程序测试未全部通过 {results}，检查 {log}")
    checks = [r"目录负载 \| 返回 19 次 GC 后 \| 旧对象 0/[1-9]\d* 旧面板 0/[1-9]\d*",
              r"目录负载 \| 重试 10 次", r"战略往返 \| 遭遇 .+ 战斗步 [1-9]\d+ 幸存",
              r"目录开战 \| 夜间 0 人数 1602 步数 30 重试 0", r"目录开战 \| 夜间 1 人数 1602 步数 30 重试 0"]
    for pattern in checks:
        if not re.search(pattern, text):
            raise ValueError(f"未找到验收记录 {pattern}，检查 {log}")
    print("独立游戏通过地图判定、目录回收、昼夜会战和战略战报往返")


def run(unreal_pak, game, content, output):
    output.mkdir(parents=True, exist_ok=False)
    inventory(unreal_pak, game, content, output)
    # 直接启动归档的实际游戏进程，以便等待退出并核验返回值。外层启动器会提前返回。
    binary = game / "Binaries/Win64" / (game.name + ".exe")
    log = output / "Packaged.log"
    with (output / "Packaged.stdout").open("wb") as stream:
        result = subprocess.run([str(binary), "/WarSimFramework/Examples/Maps/L_00_Showcase",
                                 "-d3d12", "-RenderOffscreen", "-NoVSync", "-windowed", "-ResX=1600", "-ResY=900",
                                 "-nosplash", "-unattended", "-nopause", "-nosound", f"-abslog={log}",
                                 "-stdout", "-FullStdOutLogOutput", "-TestExit=Automation Test Queue Empty",
                                 "-ExecCmds=Automation RunTests " + "+".join(TESTS) + ";Quit"],
                                cwd=binary.parent, stdout=stream, stderr=subprocess.STDOUT, timeout=600)
    verify(log)
    result.check_returncode()


if __name__ == "__main__":
    cli = argparse.ArgumentParser(description=__doc__)
    cli.add_argument("unreal_pak", type=Path, help="UnrealPak.exe 路径")
    cli.add_argument("game", type=Path, help="归档中含 Binaries 和 Content 的游戏目录")
    cli.add_argument("content", type=Path, help="待验收版本的 WarSimFramework/Content")
    cli.add_argument("output", type=Path, help="保存日志和容器清单的新目录")
    args = cli.parse_args()
    run(args.unreal_pak.resolve(strict=True), args.game.resolve(strict=True),
        args.content.resolve(strict=True), args.output.resolve())
