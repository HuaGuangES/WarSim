"""汇总至少三轮同窗对照。先核查完整性和逐帧指纹，再报告中位数与最坏轮次。"""
import argparse
import re
from pathlib import Path
from statistics import median


def read_run(path):
    text = path.read_text(encoding="utf-8-sig", errors="replace")
    if "TEST COMPLETE. EXIT CODE: 0" not in text or "Result={Fail}" in text:
        raise ValueError(f"{path} 未正常完成")
    runs = {}
    hashes = {}
    for line in text.splitlines():
        if "LogAutomationController: " not in line:
            continue
        line = line.split("LogAutomationController: ", 1)[1]
        window = re.match(r"固定窗口 \| (昼|夜) ([124])x \| 121-420 \| 帧 (\d+) \| (.*)", line)
        if window:
            day, speed, frames, values = window.groups()
            if int(frames) < 1:
                raise ValueError("空窗口")
            for name in ("步", "帧", "CPU", "GPU", "同步"):
                item = re.search(rf"(?:^| ){name} (\S+)", values)[1]
                if item != "NA":
                    runs[f"{day}{speed}x {name}"] = tuple(map(float, item.split("/")))
        sim = re.match(r"1600 人长测 (\S+ [串并]行) \| 2700 步 .*?P99 ([\d.]+) ms，峰值 ([\d.]+) ms \| 超时 (\d+)", line)
        if sim:
            runs[sim[1]] = tuple(map(float, sim.groups()[1:]))
        digest = re.match(r"1600 人长测 (\S+) 串并行 2700 步逐帧一致，序列指纹 (\w+)", line)
        if digest:
            hashes[digest[1]] = digest[2]
    expected = {f"{d}{s}x {m}" for d in "昼夜" for s in "124" for m in ("步", "帧")}
    expected.update(f"{d} {s}行" for d in ("混战", "远射", "狭道") for s in "串并")
    if expected - runs.keys() or set(hashes) != {"混战", "远射", "狭道"}:
        raise ValueError(f"{path} 缺少 {expected - runs.keys()} 或指纹")
    return runs, hashes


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
    for prefix in args.prefix:
        group = []
        for i in range(1, args.rounds + 1):
            path = args.folder / f"{prefix}{i}-{args.host}.log"
            metrics, hashes = read_run(path)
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
