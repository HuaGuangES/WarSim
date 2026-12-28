"""核对 UE 5.9 Win64 BuildPlugin 产物的模块组合和实际二进制文件。"""
import argparse
import json
from pathlib import Path


def read_json(path):
    return json.loads(path.read_text(encoding="utf-8-sig"))


def verify(label, actual, expected):
    if set(actual) != expected:
        raise ValueError(f"{label} 缺少 {sorted(expected - set(actual))}，多出 {sorted(set(actual) - expected)}")
    print(f"{label} 通过 {len(expected)} 个模块")


def require_product(folder, name):
    path = (folder / name).resolve()
    if not path.is_relative_to(folder.resolve()) or not path.is_file() or not path.stat().st_size:
        raise ValueError(f"无效的编译产物 {path}")


def check(package):
    descriptor = read_json(package / "WarSimFramework.uplugin")
    all_modules = {item["Name"] for item in descriptor["Modules"]}
    runtime = all_modules - {"WSFEditor"}
    if len(all_modules) != 11 or "WSFEditor" not in all_modules or "WSFSandbox" not in runtime:
        raise ValueError("打包插件缺少预期的正式、编辑器或开发调试模块")

    binaries = package / "Binaries/Win64"
    editor = read_json(binaries / "UnrealEditor.modules")["Modules"]
    for dll in editor.values():
        require_product(binaries, dll)
    verify("Editor", editor, all_modules)

    # BuildPlugin 保留模块源码，不能通过搜索源码名判断 Shipping 是否真的剔除了沙盒。
    game = package / "Intermediate/Build/Win64/x64/UnrealGame"
    for config, expected in [("Development", runtime), ("Shipping", runtime - {"WSFSandbox"})]:
        directory = game / config
        modules = set()
        for entry in directory.glob("*/*.precompiled"):
            outputs = read_json(entry)["OutputFiles"]
            if not outputs or entry.stem != entry.parent.name:
                raise ValueError(f"无效的预编译清单 {entry}")
            for obj in outputs:
                require_product(entry.parent, obj)
            modules.add(entry.stem)
        if config == "Shipping" and any("WSFSandbox" in str(p.relative_to(directory)) for p in directory.rglob("*.obj")):
            raise ValueError("Shipping 目录含沙盒目标文件")
        verify(config, modules, expected)

    source = Path(__file__).resolve().parents[2] / "Plugins/WarSimFramework/Source"
    shipped = package / "Source"
    expected_files = {p.relative_to(source) for p in source.rglob("*") if p.is_file()}
    files = {p.relative_to(shipped) for p in shipped.rglob("*") if p.is_file()}
    if not expected_files or expected_files != files:
        raise ValueError(f"与当前源码清单不符，差异 {sorted(expected_files ^ files)}")
    for path in files:
        # Git 导出和本地工作树可能按不同的换行约定落盘。
        if (source / path).read_bytes().replace(b"\r\n", b"\n") != (shipped / path).read_bytes().replace(b"\r\n", b"\n"):
            raise ValueError(f"插件包内源码内容不一致 {path}")
    if any(p.suffix.lower() in {".umap", ".uasset", ".uexp", ".ubulk"} for p in package.rglob("*")):
        raise ValueError("插件含非预期的项目资产")
    print(f"{len(files)} 个源码与构建文件匹配，无项目资产")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("package", type=Path, help="BuildPlugin 的 -Package 输出目录")
    check(parser.parse_args().package)
