"""汇总至少三轮同窗对照。先核查完整性和逐帧指纹，再报告中位数与最坏轮次。"""
import argparse
import re
from pathlib import Path
from statistics import median

from AutomationLog import PERFORMANCE, read_log


def read_metrics(path, text, *, windows_only=False):
    """只计控制器汇总，避免把工作线程输出重复算入。实包仅运行六个窗口。"""
    runs = {}
    hashes = {}

    def record(name, values):
        if name in runs or len(values) != 3:
            raise ValueError(f"{path} 重复或不完整的采样 {name}")
        runs[name] = values

    for line in text.splitlines():
        if "LogAutomationController: " not in line:
            continue
        line = line.split("LogAutomationController: ", 1)[1]
        window = re.match(r"固定窗口 \| (昼|夜) ([124])x \| 121-420 \| 帧 (\d+) \| (.*)", line)
        if window:
            day, speed, frames, values = window.groups()
            if int(frames) < 1:
                raise ValueError(f"{path} 空窗口")
            for name in ("步", "帧", "CPU", "GPU", "同步"):
                item = re.search(rf"(?:^| ){name} (\S+)", values)
                if not item:
                    raise ValueError(f"{path} 缺少 {day}{speed}x {name}")
                if item[1] != "NA":
                    if not re.fullmatch(r"[\d.]+/[\d.]+/\d+", item[1]):
                        raise ValueError(f"{path} 指标格式错误 {item[1]}")
                    record(f"{day}{speed}x {name}", tuple(map(float, item[1].split("/"))))
        sim = re.match(r"1600 人长测 (\S+ [串并]行) \| 2700 步 .*?P99 ([\d.]+) ms，峰值 ([\d.]+) ms \| 超时 (\d+)", line)
        if sim:
            record(sim[1], tuple(map(float, sim.groups()[1:])))
        digest = re.match(r"1600 人长测 (\S+) 串并行 2700 步逐帧一致，序列指纹 ([0-9a-fA-F]{16})\b", line)
        if digest:
            if digest[1] in hashes:
                raise ValueError(f"{path} 重复指纹 {digest[1]}")
            hashes[digest[1]] = digest[2]

    expected = {f"{d}{s}x {m}" for d in "昼夜" for s in "124" for m in ("步", "帧", "同步")}
    cases = set() if windows_only else {"混战", "远射", "狭道"}
    expected.update(f"{d} {s}行" for d in cases for s in "串并")
    if expected - runs.keys() or set(hashes) != cases:
        raise ValueError(f"{path} 缺少 {expected - runs.keys()} 或指纹不完整")
    return runs, hashes


def read_round(path, sessions):
    text, _, session = read_log(path, PERFORMANCE)
    if session in sessions:
        raise ValueError(f"{path} 重复使用测试会话 {session}")
    sessions.add(session)
    return read_metrics(path, text)


def main():
    cli = argparse.ArgumentParser(description=__doc__)
    cli.add_argument("folder", type=Path)
    cli.add_argument("prefix", nargs="+", help="各组前缀，例如 Base Opt")
    cli.add_argument("--host", default="WarSim")
    cli.add_argument("--rounds", type=int, default=3)
    args = cli.parse_args()
    if args.rounds < 3:
        cli.error("至少三轮")
    baseline = None
    sessions = set()
    for prefix in args.prefix:
        group = []
        for i in range(1, args.rounds + 1):
            path = args.folder / f"{prefix}{i}-{args.host}.log"
            metrics, hashes = read_round(path, sessions)
            if baseline is None:
                baseline = hashes
                print("2700 步串并行逐帧一致", hashes)
            if baseline != hashes:
                raise ValueError(f"{path} 指纹变化 {hashes}")
            group.append(metrics)
        print(f"\n{prefix} {len(group)} 轮 | P99 中位 ms | P99 范围 ms | 峰值 ms | 超 1/30 秒总次数")
        for key in group[0]:
            if any(key not in data for data in group):
                print(key, "缺少采样")
                continue
            p99, peak, slow = zip(*(data[key] for data in group))
            print(f"{key} | {median(p99):.3f} | {min(p99):.3f}~{max(p99):.3f} | {max(peak):.3f} | {sum(slow):.0f}")


if __name__ == "__main__":
    main()
