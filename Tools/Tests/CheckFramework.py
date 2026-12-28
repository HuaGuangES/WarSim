"""在编辑器编译前检查独立插件、空白宿主和资产引用边界。只读源码与配置。"""
import json
import re
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
PLUGIN = ROOT / "Plugins/WarSimFramework"
SOURCE = PLUGIN / "Source"


def audit():
    issues = []
    manifest = json.loads((PLUGIN / "WarSimFramework.uplugin").read_text(encoding="utf-8-sig"))
    modules = {entry["Name"]: entry["Type"] for entry in manifest["Modules"]}
    builds = {path.stem.split(".")[0]: path for path in SOURCE.rglob("*.Build.cs")}
    if set(modules) != set(builds) or len(modules) != len(manifest["Modules"]):
        issues.append("插件模块与构建文件不一致")
    # 沙盒含开发包离屏窗口用例，须保留 Development 并在 Shipping 排除。
    sandbox = next((item for item in manifest["Modules"] if item["Name"] == "WSFSandbox"), {})
    excluded = sandbox.get("TargetConfigurationDenyList", [])
    if sandbox.get("Type") != "Runtime" or "Shipping" not in excluded or "Development" in excluded:
        issues.append("沙盒应保留开发包入口并从 Shipping 排除")
    for name, path in builds.items():
        if path != SOURCE / name / (name + ".Build.cs"):
            issues.append(f"{name} 未处于插件 Source 的直接子目录")
        if name in {"WSFSandbox", "WSFEditor"}:
            continue
        text = path.read_text(encoding="utf-8-sig")
        if re.search(r'"(?:WSFSandbox|WSFEditor|WarSim|UnrealEd)"', text):
            issues.append(f"{name} 反向依赖宿主、调试或编辑器模块")

    for folder in (PLUGIN / "Content", ROOT / "Content"):
        for path in folder.rglob("*"):
            if path.is_file() and path.suffix.lower() in {".umap", ".uasset", ".uexp", ".ubulk"}:
                issues.append(str(path.relative_to(ROOT)))
    # 纯净性测试自身会包含禁止路径作为反例，排除测试目录后另查关卡加载和演示依赖。
    for folder in (SOURCE, ROOT / "Source", ROOT / "Config"):
        for path in folder.rglob("*"):
            if path.suffix.lower() not in {".h", ".cpp", ".cs", ".ini", ".inl"}:
                continue
            text = path.read_text(encoding="utf-8-sig")
            patterns = [r'/WarSimFramework/Examples/', r'#include\s+"(?:Demo|Examples)/',
                        r'WSFExperimentDirectory|WSFMarchTestScene|WSFBuildExamplesCommandlet']
            if "Tests" not in path.parts:
                patterns.append(r'["\x27]/(?:Game|WarSimFramework)/')
            if any(re.search(pattern, text, re.I) for pattern in patterns):
                issues.append(f"存在宿主或范例依赖 {path.relative_to(ROOT)}")
    config = (ROOT / "Config/DefaultEngine.ini").read_text(encoding="utf-8-sig")
    for key, value in (("GameDefaultMap", "/Engine/Maps/Entry"), ("GlobalDefaultGameMode", "/Script/Engine.GameModeBase")):
        if re.findall(rf"^{key}=(.*)$", config, re.M) != [value]:
            issues.append(f"空白宿主的 {key} 不符合约定")
    if issues:
        raise SystemExit("\n".join(issues))
    print(f"通过。{len(modules)} 个模块，空白入口，无项目资产和范例依赖。")


if __name__ == "__main__":
    audit()
