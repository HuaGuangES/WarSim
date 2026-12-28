"""核对完整自动化日志，防止用例消失、重复执行或战斗结果悄悄变化。"""
import argparse
from pathlib import Path

from AutomationLog import FULL, WINDOW, declared_tests, read_log
from CompareBattleWindows import read_metrics

ROOT = Path(__file__).resolve().parents[2]


def read_suite(path, *, game=False):
    text, names, _ = read_log(path, WINDOW if game else FULL)
    metrics, hashes = read_metrics(path, text, windows_only=game)
    if game:
        for name, values in metrics.items():
            print(f"{name} P99、峰值及超时次数 {values}")
    return names, hashes


def check(log, baseline, host):
    names, hashes = read_suite(log, game=host == "game")
    print(f"{log} 通过 {len(names)}", f"长测指纹 {hashes}" if hashes else "六个窗口完整")
    if host in ("main", "blank"):
        expected = declared_tests(ROOT / "Plugins/WarSimFramework/Source")
        if host == "main":
            expected.update(declared_tests(ROOT / "Source"))
        if names != expected:
            raise ValueError(f"与当前源码不一致，缺少 {sorted(expected - names)}，多出 {sorted(names - expected)}")
        print(f"与当前源码声明的 {len(expected)} 项完全一致")
    if baseline:
        old, expected = read_suite(baseline)
        if old - names:
            raise ValueError(f"缺少基准用例 {sorted(old - names)}")
        if expected != hashes:
            raise ValueError(f"长测指纹与 {baseline} 不一致，预期 {expected}")
        print(f"基准 {len(old)} 项全部保留，新增 {sorted(names - old)}")


if __name__ == "__main__":
    cli = argparse.ArgumentParser(description=__doc__)
    cli.add_argument("log", type=Path, help="本轮 D3D12 自动化日志")
    cli.add_argument("--baseline", type=Path, help="同一宿主上一轮通过的完整日志")
    cli.add_argument("--host", choices=["main", "blank", "game"],
                     help="核对当前主宿主、独立插件源码测试名单，或验证独立游戏的六个窗口。省略时读取历史全量日志")
    args = cli.parse_args()
    if args.host == "game" and args.baseline:
        cli.error("实包只运行窗口用例，无法与全量基准对照")
    check(args.log, args.baseline, args.host)
