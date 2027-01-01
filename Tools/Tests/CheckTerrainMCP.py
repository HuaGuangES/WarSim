"""验证本机运行中的 UE 与真实 stdio MCP 握手、编辑回读、撤销及图像。"""

import argparse
import base64
import json
import subprocess
import sys
import uuid
from pathlib import Path


def main():
    parser = argparse.ArgumentParser(description="在空白试验关卡进入 WSF 地形编辑模式后单独运行")
    parser.add_argument("--save", action="store_true", help="保存当前试验关卡及其中全部修改")
    parser.add_argument("--inspect", action="store_true", help="只读回查当前关卡")
    args = parser.parse_args()
    service = Path(__file__).resolve().parents[1] / "TerrainMCP.py"
    child = subprocess.Popen([sys.executable, "-B", str(service)], stdin=subprocess.PIPE, stdout=subprocess.PIPE)
    count = 0
    revision = None

    def rpc(method, **params):
        nonlocal count
        count += 1
        message = dict(jsonrpc="2.0", id=count, method=method, params=params)
        child.stdin.write(json.dumps(message).encode("ascii") + b"\n")
        child.stdin.flush()
        response = json.loads(child.stdout.readline())
        assert response["id"] == count and "result" in response, response
        return response["result"]

    def call(op, fail=False, **fields):
        nonlocal revision
        if revision:
            fields.setdefault("revision", revision)
        result = rpc("tools/call", name="terrain." + op, arguments=fields)
        assert result["isError"] == fail, (op, result["content"][0]["text"])
        if fail:
            return
        value = json.loads(result["content"][0]["text"])
        revision = value["revision"]
        if op == "preview":
            assert base64.b64decode(result["content"][1]["data"]).startswith(b"\x89PNG\r\n\x1a\n")
        return value

    try:
        rpc("initialize", protocolVersion="2025-06-18", clientInfo={"name": "WSF-check", "version": "1"})
        names = {tool["name"] for tool in rpc("tools/list")["tools"]}
        assert "terrain.render" not in names
        assert len(names) == 24 and {"terrain.vegetation", "terrain.from_template", "terrain.migrate",
                                    "terrain.override_surface", "terrain.clear_override", "terrain.bake_surfaces"} <= names
        initial = call("describe")
        if args.inspect:
            print(initial)
            if initial["state"] in ("legacy", "owned"):
                call("preview")
            return
        if initial["state"] != "empty" or (args.save and initial["dirty"]):
            raise RuntimeError("试验只在无地形的关卡运行，使用 --save 前请先保存其他关卡改动")
        call("create", fail=True, asset="Terrain/Trial")
        call("create", fail=True, revision="wrong-level")
        call("from_template", fail=True, template="../outside")
        created = call("create", width=33, height=17, cellCm=100)
        assert created["state"] == "owned" and created["level"] == initial["level"] and created["actor"]
        assert created["dirty"] and created["objectPath"].startswith(created["actor"] + ".")
        assert created["autoLod"] and created["renderScale"] == 2 and not created["hasLegacyDetail"]
        before = revision
        call("create", fail=True)
        call("sculpt", x=0, y=0, radiusCm=100, strength=1)
        assert call("sample", x=0, y=0)["heightCm"] == 50
        call("resize", fail=True, revision=before, width=20)
        # 拼错参数或使用过时的模式开关必须报错。末步校验失败要保留已有高度、宽度和撤销记录。
        call("paint", fail=True, x=0, y=0, radiusCm=100, slot=1, weights=True)
        typo = dict(x=0, y=0, radiusCm=100, slot=1, weight=True)
        call("paint", fail=True, **typo)
        call("batch", fail=True, steps=[dict(op="resize", width=22), dict(op="paint", **typo)])
        call("batch", fail=True, steps=[dict(op="sculpt", x=0, y=0)])
        call("batch", fail=True, steps=[dict(op="resize", height=True)])
        call("batch", fail=True, steps=[dict(op="resize", width=22), dict(op="paint", x=0, y=0, radiusCm=100, slot=900)])
        assert call("describe")["width"] == 33
        call("undo")
        assert revision == before
        call("batch", steps=[dict(op="resize", width=48), dict(op="flatten", x=0, y=0, radiusCm=200, targetCm=120),
                             dict(op="paint", x=0, y=0, radiusCm=100, slot=2, strength=0.75, falloff=0)])
        surface = call("sample", x=0, y=0)
        assert surface["slot"] == 2 and len(surface["surfaceMix"]) == 2 and surface["surfaceMode"] == "auto"
        assert surface["surfaceMix"] == surface["visualMix"] and len(surface["traversalCosts"]) == 4
        call("override_surface", x=0, y=0, radiusCm=150, slot=1, strength=1)
        call("bake_surfaces")
        locked = call("sample", x=0, y=0)
        assert locked["slot"] == 1 and locked["visualMix"] == surface["visualMix"] and len(locked["surfaceMix"]) == 1
        call("clear_override", x=0, y=0, radiusCm=150, strength=1)
        assert call("sample", x=0, y=0)["surfaceMix"] == surface["surfaceMix"]
        call("smooth", x=0, y=0, radiusCm=250)
        call("render", fail=True, bChunked=True, renderScale=4)
        call("vegetation_setup", fail=True, library="../outside")
        call("vegetation_setup", defaults=True, seed=853)
        checkpoint = revision
        spray = dict(type="Grass", x=0, y=0, radiusCm=400, strength=1)
        call("batch", fail=True, steps=[dict(op="vegetation", **spray), dict(op="vegetation_clear", type="Missing")])
        assert call("describe")["revision"] == checkpoint
        call("vegetation", **spray)
        assert call("sample", x=0, y=0)["density"]["Grass"] == 1
        call("vegetation", erase=True, **spray)
        assert call("sample", x=0, y=0)["density"]["Grass"] == 0
        call("undo")
        assert "Grass" in call("preview")["instances"]
        call("vegetation_clear", type="Grass")
        assert call("describe")["revision"] == checkpoint
        call("vegetation", **spray)
        manifest = "mcp_" + uuid.uuid4().hex + ".json"
        exchange = Path(call("export", manifest=manifest)["exchange"])
        bad = exchange / (manifest + ".png")
        bad.write_bytes(b"invalid")
        try:
            checkpoint = revision
            call("batch", fail=True, steps=[dict(op="import", manifest=manifest, onyl="weights")])
            call("import", fail=True, height=bad.name)
            call("import", fail=True, height="../outside.png")
            assert call("describe")["revision"] == checkpoint
        finally:
            bad.unlink(missing_ok=True)
        call("import", manifest=manifest)
        assert call("sample", x=0, y=0)["surfaceMix"] == surface["surfaceMix"]
        call("validate")
        if args.save:
            saved = call("save")
            if saved["dirty"]:
                raise RuntimeError("保存后当前关卡仍有未提交改动")
        print(f"通过 {count} 次请求，试验关卡 {created['level']}，交换清单 {manifest}，保存 {args.save}")
    finally:
        child.stdin.close()
        child.wait(timeout=5)


if __name__ == "__main__":
    main()
