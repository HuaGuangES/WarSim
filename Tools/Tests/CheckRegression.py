"""核对完整自动化日志，防止用例消失、重复执行或战斗结果悄悄变化。"""
import argparse
import re
from collections import Counter
from pathlib import Path

from CompareBattleWindows import read_run


def read_suite(path):
    text = path.read_text(encoding="utf-8-sig", errors="replace")
    counts = re.findall(r"Found (\d+) automation tests based on 'WarSim\.M1\+WarSim\.M2\+WarSim\.Performance'", text)
    results = re.findall(r"Test Completed\. Result=\{([^}]+)\} Name=\{.*?\} Path=\{([^}]+)\}", text)
    failed = [name for result, name in results if result != "Success"]
    names = Counter(name for _, name in results)
    duplicates = [name for name, count in names.items() if count > 1]
    if not results or counts != [str(len(results))] or failed or duplicates:
        raise ValueError(f"{path} 发现 {counts}，完成 {len(results)}，未通过 {failed}，重复 {duplicates}")

    # 完整宿主有六个绘制窗口，单独导出的插件也应保留窗口和三种长测。
    _, hashes = read_run(path)
    return set(names), hashes


def check(log, baseline):
    names, hashes = read_suite(log)
    print(f"{log} 通过 {len(names)}，长测指纹 {hashes}")
    if baseline:
        old, expected = read_suite(baseline)
        if old - names:
            raise ValueError(f"缺少基准用例 {sorted(old - names)}")
        if expected != hashes:
            raise ValueError(f"长测指纹与 {baseline} 不一致，预期 {expected}")
        print(f"基准 {len(old)} 项全部保留，新增 {sorted(names - old)}")


if __name__ == "__main__":
    cli = argparse.ArgumentParser(description=__doc__)
    cli.add_argument("log", type=Path, help="本轮 D3D12 完整自动化日志")
    cli.add_argument("--baseline", type=Path, help="同一宿主上一轮通过的完整日志")
    args = cli.parse_args()
    check(args.log, args.baseline)
