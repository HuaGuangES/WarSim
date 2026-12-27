"""从指定 Git 提交导出插件，装入 UE 原版 TP_Blank，供发布候选验收。"""
import argparse
import io
import json
import shutil
import subprocess
from pathlib import Path
from zipfile import ZipFile


ROOT = Path(__file__).resolve().parents[2]
PLUGIN = Path("Plugins/WarSimFramework")


def git(*args):
    return subprocess.check_output(["git", *args], cwd=ROOT)


def prepare(engine, destination, revision):
    template = engine / "Templates/TP_Blank"
    project = Path("TP_Blank.uproject")
    settings = json.loads((template / project).read_text(encoding="utf-8-sig"))
    commit = git("rev-parse", "--verify", "--end-of-options", revision + "^{commit}").decode().strip()
    # 限定到版本库的插件目录。工作区中未提交的资产、宿主配置和旧的构建产物不随包进入。
    archive = git("archive", "--format=zip", commit, "--", PLUGIN.as_posix())
    with ZipFile(io.BytesIO(archive)) as source:
        files = [item for item in source.infolist() if not item.is_dir()]
        for item in files:
            path = Path(item.filename).relative_to(PLUGIN)
            if ".." in path.parts or path.parts[0] in {"Binaries", "Intermediate", "Saved", "DerivedDataCache"}:
                raise ValueError(f"插件含非发布文件 {item.filename}")
        if (PLUGIN / "WarSimFramework.uplugin").as_posix() not in source.namelist():
            raise ValueError("提交缺少插件描述文件")
        # 目标必须为新目录。保留模板的所有配置和代码，仅在工程描述中启用插件。
        destination.mkdir(parents=True, exist_ok=False)
        for name in ("Config", "Source"):
            shutil.copytree(template / name, destination / name)
        (destination / "Content").mkdir()
        settings.setdefault("Plugins", []).append({"Name": "WarSimFramework", "Enabled": True})
        (destination / project).write_text(json.dumps(settings, indent=4) + "\n", encoding="utf-8")
        source.extractall(destination, members=files)
        for item in files:
            if (destination / item.filename).read_bytes() != source.read(item):
                raise ValueError(f"导出内容不一致 {item.filename}")
    print(f"{commit} · 插件 {len(files)} 个文件 · {destination / project}")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("engine", type=Path, help="包含 Engine 和 Templates 的 UE 根目录")
    parser.add_argument("destination", type=Path, help="新建的独立测试工程目录")
    parser.add_argument("--revision", default="HEAD", help="待验收的提交，默认 HEAD")
    args = parser.parse_args()
    prepare(args.engine.resolve(strict=True), args.destination.resolve(), args.revision)
