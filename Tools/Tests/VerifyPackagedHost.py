"""核对 WSF 全量范例包的实际 IoStore 清单，再运行独立 Development 游戏验证跨图。"""
import argparse
import csv
import re
import subprocess
from pathlib import Path


def inventory(unreal_pak, game, content, output, campaign=False):
    """只认容器中的实际导出包，不能由烘焙目录或编辑器注册表推断交付结果。"""
    marker = "/Plugins/WarSimFramework/Content/"
    expected = {path.relative_to(content).as_posix() for path in content.rglob("*")
                if path.suffix in {".umap", ".uasset"}}
    found = set()
    has_campaign = False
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
                if name.endswith("/WarSim/Content/Campaign/L_TwoPasses.umap") and row["ChunkType"] == "ExportBundleData":
                    has_campaign = True
                if marker in name and row["ChunkType"] == "ExportBundleData":
                    found.add(name.split(marker, 1)[1])
    if campaign and not has_campaign:
        raise ValueError("宿主战役地图没有写入容器")
    if not expected or not found or expected != found:
        raise ValueError(f"范例包清单不符，缺少 {sorted(expected-found)}，多出 {sorted(found-expected)}")
    print(f"容器核对 {len(found)} 个包，其中 {sum(x.endswith('.umap') for x in found)} 张地图", flush=True)


TESTS = ("WarSim.M2.Sandbox.DirectoryMaps", "WarSim.Interactive.ExperimentDirectory",
         "WarSim.Interactive.Conquest")


CAMPAIGN = tuple("WarSim.Interactive.ContinuousCampaign" + suffix
                 for suffix in ("", "Defeat", "Reject", "Supply"))
GRAND = "WarSim.Packaged.GrandBattleWindows"


def verify(log, campaign=False):
    text = log.read_text(encoding="utf-8-sig", errors="replace")
    results = re.findall(r"Test Completed\. Result=\{(\w+)\}.*?Path=\{([^}]+)\}", text)
    expected = TESTS + CAMPAIGN + (GRAND,) if campaign else TESTS
    if sorted(results) != sorted(("Success", test) for test in expected) or "TEST COMPLETE. EXIT CODE: 0" not in text:
        raise RuntimeError(f"独立程序测试未全部通过 {results}，检查 {log}")
    checks = [r"目录负载 \| 返回 19 次 GC 后 \| 旧对象 0/[1-9]\d* 旧面板 0/[1-9]\d*",
              r"目录负载 \| 重试 10 次", r"战略往返 \| 遭遇 .+ 战斗步 [1-9]\d+ 幸存",
              r"目录开战 \| 夜间 0 人数 1602 步数 30 重试 0", r"目录开战 \| 夜间 1 人数 1602 步数 30 重试 0"]
    if campaign:
        # 跨图测试也会主动打开战略地图。必须单独核对进程首次加载的地图，防止默认入口退回空图。
        opening = re.search(r"LogLoad: LoadMap: ([^?\s]+)", text)
        if not opening or opening[1] != "/Game/Campaign/L_TwoPasses":
            raise ValueError("独立游戏没有从宿主连续战役启动")
        checks += [r"两次遭遇完成，战后基础产粮", r"接敌快照逐字节不变", r"预计接敌 .*断粮减速"]
        for day in "昼夜":
            for speed in "124":
                checks.append(rf"{day} {speed}x \| 121-420 \| 帧 [1-9]\d*")
    for pattern in checks:
        if not re.search(pattern, text):
            raise ValueError(f"未找到验收记录 {pattern}，检查 {log}")
    print("独立游戏通过地图判定、目录回收、昼夜会战和战略战报往返")


def run(unreal_pak, game, content, output, campaign=False):
    output.mkdir(parents=True, exist_ok=False)
    inventory(unreal_pak, game, content, output, campaign)
    # 使用宿主默认地图启动，交互测试按前缀选择全部分支。空白工程继续使用原有目录入口。
    startup = ["-WSFStepWindow", "-WSFMeasureUnit"] if campaign else ["/WarSimFramework/Examples/Maps/L_00_Showcase"]
    tests = TESTS + (CAMPAIGN[0], GRAND) if campaign else TESTS
    # 直接启动归档的实际游戏进程，以便等待退出并核验返回值。外层启动器会提前返回。
    binary = game / "Binaries/Win64" / (game.name + ".exe")
    log = output / "Packaged.log"
    with (output / "Packaged.stdout").open("wb") as stream:
        result = subprocess.run([str(binary), *startup,
                                 "-d3d12", "-RenderOffscreen", "-NoVSync", "-windowed", "-ResX=1600", "-ResY=900",
                                 "-nosplash", "-unattended", "-nopause", "-nosound", f"-abslog={log}",
                                 "-stdout", "-FullStdOutLogOutput", "-TestExit=Automation Test Queue Empty",
                                 "-ExecCmds=Automation RunTests " + "+".join(tests) + ";Quit"],
                                cwd=binary.parent, stdout=stream, stderr=subprocess.STDOUT, timeout=600)
    verify(log, campaign)
    result.check_returncode()


if __name__ == "__main__":
    cli = argparse.ArgumentParser(description=__doc__)
    cli.add_argument("unreal_pak", type=Path, help="UnrealPak.exe 路径")
    cli.add_argument("game", type=Path, help="归档中含 Binaries 和 Content 的游戏目录")
    cli.add_argument("content", type=Path, help="待验收版本的 WarSimFramework/Content")
    cli.add_argument("output", type=Path, help="保存日志和容器清单的新目录")
    cli.add_argument("--campaign", action="store_true", help="额外验证 WarSim 默认入口、连续战役与昼夜会战")
    args = cli.parse_args()
    run(args.unreal_pak.resolve(strict=True), args.game.resolve(strict=True),
        args.content.resolve(strict=True), args.output.resolve(), args.campaign)
