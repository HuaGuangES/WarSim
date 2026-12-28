"""UE 5.9 单机自动化日志。区分全量套件、三轮对照和独立游戏窗口。"""
import re
from collections import Counter
from pathlib import Path


FULL = "WarSim.M1+WarSim.M2+WarSim.Performance"
WINDOW = "WarSim.Performance.BattleWindows"
PERFORMANCE = "+".join([WINDOW] + ["WarSim.M2.Battle.Endurance." + case
                                   for case in ("LongRange", "Mixed", "Passages")])


def session_id(text):
    sessions = re.findall(r"LogAutomationController: Sending StartTestSession to ([0-9A-Fa-f]{32})", text)
    if len(sessions) != 1:
        raise ValueError(f"期望单个测试会话，实际 {sessions}")
    return sessions[0]


def read_log(path, suite):
    text = path.read_text(encoding="utf-8-sig", errors="replace")
    session = session_id(text)
    # UE 有时在退出时漏写日志尾行。标准输出必须来自同一会话，且不能掩盖已记录的失败。
    stdout = path.with_suffix(".stdout")
    if (path.suffix == ".log" and "TEST COMPLETE." not in text and stdout.exists()
            and not re.search(r"Result=\{(?!Success\})", text)):
        text = stdout.read_text(encoding="utf-8-sig", errors="replace")
        if session_id(text) != session:
            raise ValueError(f"{path} 与标准输出的测试会话不一致")
        print(f"{path} 缺少退出标记，使用同次完整输出 {stdout}")
    if re.findall(r"TEST COMPLETE\. EXIT CODE: (\S+)", text) != ["0"]:
        raise ValueError(f"{path} 未正常完成")

    found = re.findall(r"Found (\d+) automation tests based on '([^']+)'", text)
    names = re.findall(r"LogAutomationCommandLine: Display:\s*(WarSim\.[^\s]+)", text)
    results = re.findall(r"Test Completed\. Result=\{([^}]+)\} Name=\{.*?\} Path=\{([^}]+)\}", text)
    completed = Counter(name for _, name in results)
    failed = [name for result, name in results if result != "Success"]
    if (not results or found != [(str(len(names)), suite)] or len(set(names)) != len(names)
            or Counter(names) != completed or failed):
        raise ValueError(f"{path} 发现 {found}，列出 {len(names)} 项，完成 {len(results)} 项，"
                         f"未通过 {failed}，少执行 {Counter(names) - completed}，多执行 {completed - Counter(names)}")
    if suite != FULL and set(names) != set(suite.split("+")):
        raise ValueError(f"{path} 要求 {suite}，实际执行 {names}")
    return text, set(names), session


def declared_tests(root: Path):
    """当前仓库所有用例均用单个字面量声明。出现新注册方式时需同步扩展提取规则。"""
    names = []
    for path in root.rglob("*.cpp"):
        source = path.read_text(encoding="utf-8-sig")
        names.extend(re.findall(r'IMPLEMENT_SIMPLE_AUTOMATION_TEST\s*\(\s*\w+\s*,\s*"(WarSim\.[^"]+)"', source))
    if not names or len(names) != len(set(names)):
        raise ValueError(f"{root} 无用例或含重名用例")
    return set(names)
