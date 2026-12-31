"""验证本机运行中的 UE 与真实 stdio MCP 握手、编辑回读、撤销及图像。"""

import argparse
import base64
import json
import subprocess
import sys
import uuid
from pathlib import Path


def main():
    parser = argparse.ArgumentParser(description="启动编辑器并开启地形 MCP 后单独运行")
    parser.add_argument("--save", action="store_true", help="在 Content 中保留刚创建的试用资产")
    parser.add_argument("--asset", help="只读回查另一进程保存的场地，使用无后缀相对路径")
    args = parser.parse_args()
    service = Path(__file__).resolve().parents[1] / "TerrainMCP.py"
    child = subprocess.Popen([sys.executable, "-B", str(service)], stdin=subprocess.PIPE, stdout=subprocess.PIPE)
    count = 0
    asset = args.asset or ("Terrain/Trial_" + uuid.uuid4().hex)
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
        if revision and op != "create":
            fields.setdefault("revision", revision)
        result = rpc("tools/call", name="terrain." + op, arguments=dict(asset=asset, **fields))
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
        assert len(names) == 20 and {"terrain.vegetation", "terrain.vegetation_setup", "terrain.vegetation_clear"} <= names
        if args.asset:
            print(call("describe"))
            call("preview")
            return
        call("create", width=33, height=17, cellCm=100)
        before = revision
        call("create", fail=True)
        call("sculpt", x=0, y=0, radiusCm=100, strength=1)
        assert call("sample", x=0, y=0)["heightCm"] == 50
        call("resize", fail=True, revision=before, width=20)
        # 外部拼错 weights 时不能走默认逻辑涂绘。末步校验失败要保留已有高度、宽度和撤销记录。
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
                             dict(op="paint", x=0, y=0, radiusCm=100, slot=2)])
        assert call("sample", x=0, y=0)["slot"] == 2
        call("smooth", x=0, y=0, radiusCm=250)
        call("render", bChunked=True, renderScale=2)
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
        call("validate")
        if args.save:
            call("save")
        print(f"通过 {count} 次请求，试用场地 {asset}，交换清单 {manifest}，保存 {args.save}")
    finally:
        child.stdin.close()
        child.wait(timeout=5)


if __name__ == "__main__":
    main()
