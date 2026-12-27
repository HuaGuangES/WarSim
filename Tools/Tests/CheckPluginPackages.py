"""在干净宿主中由 UE PythonScript 命令行运行。只读检查资产注册表，不加载或重存关卡。"""
import json
from pathlib import Path

import unreal


def absolute(path):
    return Path(unreal.Paths.convert_relative_path_to_full(path))


def audit():
    mount = "/WarSimFramework"
    plugin = absolute(unreal.Paths.project_plugins_dir()) / mount[1:]
    content = plugin / "Content"
    descriptor = json.loads((plugin / "WarSimFramework.uplugin").read_text(encoding="utf-8-sig"))
    editor_modules = {"/Script/" + item["Name"] for item in descriptor["Modules"] if item["Type"] == "Editor"}
    # 以磁盘为准建立预期集合，避免漏挂载时把空注册表当作零依赖通过。
    expected = {mount + "/" + path.relative_to(content).with_suffix("").as_posix()
                for path in content.rglob("*") if path.suffix.lower() in {".uasset", ".umap"}}
    registry = unreal.AssetRegistryHelpers.get_asset_registry()
    registry.scan_paths_synchronous([mount], force_rescan=True)
    registered = {str(item.package_name) for item in registry.get_assets_by_path(mount, recursive=True)}
    errors = [f"未注册 {name}" for name in sorted(expected - registered)]
    if not expected:
        errors.append("插件内容目录为空")
    if not any(name.startswith(mount + "/Examples/Maps/") for name in expected):
        errors.append("缺少范例地图")
    edges = {}
    external = set()
    # 分开检查游戏与编辑器引用，只有游戏引用禁止指向本插件的编辑器模块。
    for game in (True, False):
        for hard in (True, False):
            options = unreal.AssetRegistryDependencyOptions()
            options.set_editor_property("include_hard_package_references", hard)
            options.set_editor_property("include_soft_package_references", not hard)
            options.set_editor_property("include_game_package_references", game)
            options.set_editor_property("include_editor_only_package_references", not game)
            group = ("game" if game else "editor") + ("_hard" if hard else "_soft")
            edges[group] = links = {}
            for package in sorted(expected & registered):
                refs = sorted(str(ref) for ref in registry.get_dependencies(package, options) or [])
                if refs:
                    links[package] = refs
                for ref in refs:
                    if ref.startswith(mount + "/"):
                        if ref not in expected:
                            errors.append(f"{group} 插件包缺失 {package} -> {ref}")
                    elif ref.startswith("/Game/") or ref in {"/Script/WarSim", "/Script/TP_Blank"}:
                        errors.append(f"{group} 依赖宿主 {package} -> {ref}")
                    elif game and ref in editor_modules:
                        errors.append(f"{group} 依赖编辑器 {package} -> {ref}")
                    else:
                        external.add(ref)
    counts = {key: sum(map(len, value.values())) for key, value in edges.items()}
    if not counts["game_hard"]:
        errors.append("未读取到任何运行时硬引用，请检查扫描方式")
    # 从目录沿游戏包引用遍历。独立陈列地图或按路径动态取用的资源允许不在图中，
    # 留下清单供打包阶段对照，不能把注册表可达性当成最终入包清单。
    maps = {mount + "/" + p.relative_to(content).with_suffix("").as_posix() for p in content.rglob("*.umap")}
    entry = mount + "/Examples/Maps/L_00_Showcase"
    if entry not in maps:
        errors.append(f"缺少目录 {entry}")
    pending = [entry]
    reachable = set()
    while pending:
        name = pending.pop()
        if name in reachable or name not in expected:
            continue
        reachable.add(name)
        for group in ("game_hard", "game_soft"):
            pending.extend(edges[group].get(name, []))
    report = {"packages": sorted(expected), "external": sorted(external), "edges": edges, "errors": errors,
              "entry": entry, "reachable_maps": sorted(reachable & maps),
              "other_maps": sorted(maps - reachable), "other_packages": sorted(expected - reachable)}
    output = absolute(unreal.Paths.project_saved_dir()) / "WSFPackageDependencies.json"
    output.write_text(json.dumps(report, ensure_ascii=False, indent=2), encoding="utf-8")
    unreal.log(f"WSFPackageDependencies packages={len(expected)} counts={counts} "
               f"reachable={len(reachable)} maps={len(reachable & maps)}/{len(maps)} errors={len(errors)}")
    if errors:
        raise RuntimeError("\n".join(errors))


if __name__ == "__main__":
    audit()
