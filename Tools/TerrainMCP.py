"""WSF 本地地形 MCP 服务。仅用 Python 3.10+ 标准库，按行交换 JSON-RPC。"""

import argparse
import json
import math
import re
import sys
import time
import uuid
from pathlib import Path


def schemas():
    """显式列出可调用能力，不开放脚本执行或任意对象属性修改。"""
    string = {"type": "string"}
    number = {"type": "number"}
    integer = {"type": "integer"}
    flag = {"type": "boolean"}
    version = dict(string, description="当前关卡上一次成功响应给出的 revision，进入关卡后先调用 describe")
    size = dict(width=integer, height=integer, cellCm=number)
    point = dict(x=number, y=number)
    brush = dict(**point, radiusCm=number, strength=number, falloff=number)
    images = dict(manifest=string, height=string, indices=string, mask0=string, mask1=string, mask=string,
                  channel=integer, minCm=number, maxCm=number, flipX=flag, flipY=flag)
    tools = []

    def add(op, description, params=None, required=(), edit=False):
        properties = dict(revision=version)
        properties.update(params or {})
        mandatory = list(required)
        if edit:
            mandatory.append("revision")
        schema = dict(type="object", properties=properties, required=mandatory, additionalProperties=False)
        tools.append(dict(name="terrain." + op, description=description, inputSchema=schema))

    add("describe", "读取编辑器当前关卡、地形 Actor、状态、尺寸、地表编号表和 revision。空关卡也可查询。")
    add("validate", "校验地形尺寸、地表引用、图层映射和采样数据。")
    add("preview", "返回地形俯视 PNG，图像上方为正 Y。默认叠加植被并按类型返回筛选后实例数，vegetation=false 时关闭。",
        dict(vegetation=flag))
    add("sample", "读取高度、坡度、视觉权重、格心主地表和混合属性、各移动类型通行代价及植被密度。", point, point)
    add("export", "导出至 Saved/WSFTerrain，单传 manifest 文件名即可导出 JSON 和地形图。默认禁止覆盖。",
        dict(**images, overwrite=flag))
    add("resize", "修改格数或格长，固定左下角，缩小时裁剪右侧和上方。", size, edit=True)
    add("apply_palette", "绑定共享地表库，palette 也使用 Content 下的无后缀相对路径。",
        dict(palette=string), ["palette"], True)
    add("vegetation_setup", "设置植被种子或植被库。defaults=true 使用内嵌 Grass、Shrub、Tree，"
        "library 为 Content 下已有植被库无后缀相对路径。两者互斥，保留现有密度层。",
        dict(defaults=flag, library=string, seed=dict(integer, minimum=-(2**31), maximum=2**31-1)), edit=True)
    add("vegetation_clear", "移除指定 type 的整层植被密度，不改变其他类型。", dict(type=string), ["type"], True)
    add("import", "从 Saved/WSFTerrain 导入 manifest 或单项 height/indices/mask0/mask1/mask。"
        "R16 用 width、heightPixels，mask 指定 channel，独立权重默认自动烘焙，旧清单保留已有编号。",
        dict(**images, width=integer, heightPixels=integer, bake=flag,
             replaceLegacyDetail=dict(flag, description="仅当确认用新高度替换旧版细节时设为 true。"),
             only={"enum": ["height", "indices", "weights"]},
             slots=dict(type="array", minItems=8, maxItems=8, items=integer)), edit=True)
    add("bake_surfaces", "由当前权重和底色重新烘焙全图逻辑地表，保留手动覆盖。", edit=True)
    for op, text, extra in [
        ("sculpt", "雕刻，lower 为真时下沉", {"lower": flag}),
        ("flatten", "平整至 targetCm 高度", {"targetCm": number}),
        ("smooth", "平滑笔刷", {}),
        ("paint", "按 slot 涂绘外观并自动混合地表属性，可选 erase 擦除或 smooth 平滑，保留手动覆盖",
         dict(slot=integer, erase=flag, smooth=flag)),
        ("override_surface", "锁定选区玩法地表编号，不改底色与外观权重", dict(slot=integer)),
        ("clear_override", "解除选区手动覆盖，恢复当前权重推导的地表属性", {}),
        ("vegetation", "按植被标识 type 喷刷，density 控制密度上限，可选 erase 擦除或 smooth 平滑",
         dict(type=string, density=dict(number, minimum=0, maximum=1), erase=flag, smooth=flag)),
    ]:
        required = ["x", "y", "radiusCm", *(k for k in extra if k not in ("lower", "erase", "smooth", "density"))]
        add(op, text + "，世界坐标和半径使用厘米，强度和衰减取 0～1。", dict(**brush, **extra), required, True)
    edits = []
    for tool in tools:
        schema = tool["inputSchema"]
        if "revision" not in schema["required"]:
            continue
        props = {k: v for k, v in schema["properties"].items() if k != "revision"}
        props["op"] = {"enum": [tool["name"].split(".")[1]]}
        required = ["op", *(k for k in schema["required"] if k in props)]
        edits.append(dict(type="object", properties=props, required=required, additionalProperties=False))
    # 以下操作不能作为批量步骤。新建和导入也要携带空关卡的版本，以免排队期间用户切换关卡。
    add("create", "在当前空关卡创建内嵌平地，宽高为正整数格数，格长使用厘米，不自动保存。", size, edit=True)
    add("from_template", "复制已有战术地形模板到当前空关卡，不修改模板。template 为 Content 下无后缀相对路径。",
        dict(template=string), ["template"], True)
    add("migrate", "将当前关卡地形 Actor 的旧外部引用迁移为关卡内独立副本，不修改源资产。", edit=True)
    add("batch", "原子提交同一张地图的 1～128 步修改，每步 op 不含 terrain. 前缀。",
        dict(steps=dict(type="array", items={"oneOf": edits}, minItems=1, maxItems=128)), ["steps"], True)
    add("undo", "撤销最近一次当前地形服务编辑。栈顶为其他操作时拒绝。", edit=True)
    add("save", "保存当前关卡，包括关卡内其他修改及外部 Actor。首次保存请在编辑器中操作。", edit=True)
    return tools


TOOLS = schemas()
BY_NAME = {tool["name"]: tool["inputSchema"] for tool in TOOLS}


def exchange(root, payload, timeout):
    """每个请求有独立文件名，编辑器只会拾取完整文件。超时不自动重试写操作。"""
    control = root / "Saved" / "WSFTerrainMCP"
    active = control / "active"
    def current_session():
        try:
            return active.read_text(encoding="utf-8-sig").strip()
        except FileNotFoundError:
            return None

    session = current_session()
    if not session:
        raise ValueError("请进入 WSF 地形编辑模式。运行或模拟期间本地 MCP 自动暂停。")
    if not re.fullmatch("[a-fA-F0-9]{32}", session):
        raise ValueError("地形会话无效，请退出并重新进入 WSF 地形编辑模式")
    stem = control / session / uuid.uuid4().hex
    part, request, reply = (stem.with_suffix(ext) for ext in (".part", ".request", ".response"))
    data = json.dumps(payload, ensure_ascii=False, allow_nan=False).encode("utf-8")
    if len(data) > 1024 * 1024:
        raise ValueError("请求超过 1 MiB，大图请通过导入传递")
    try:
        part.write_bytes(data)
        part.replace(request)
    except FileNotFoundError as error:
        raise ValueError("地形模式已退出或切换，请重新进入后调用 describe") from error
    deadline = time.monotonic() + timeout
    while time.monotonic() < deadline:
        if reply.is_file():
            result = json.loads(reply.read_text(encoding="utf-8-sig"))
            reply.unlink(missing_ok=True)
            return result
        # 同帧切出再进入可能看不到空档，必须比较会话号。不能把旧笔画转发到新会话。
        if current_session() != session:
            request.unlink(missing_ok=True)
            raise ValueError("地形会话已结束，请重新进入后调用 describe 核对结果，不要重复提交。")
        time.sleep(.05)
    request.unlink(missing_ok=True)
    raise ValueError("编辑器响应超时，可能正在处理。请先 describe 核对版本，不要重复提交。")


def validate_input(value, schema, path="参数"):
    """在入队前校验工具声明所用的字段、类型与取值约束，批处理逐步复用对应操作的声明。"""
    if "oneOf" in schema:
        op = value.get("op") if isinstance(value, dict) else None
        choice = next((entry for entry in schema["oneOf"] if op in entry["properties"]["op"]["enum"]), None)
        if choice is None:
            raise ValueError(f"{path} 缺少 op 或不支持该操作")
        validate_input(value, choice, path)
        return
    kind = schema.get("type")
    if kind == "object":
        if not isinstance(value, dict):
            raise ValueError(f"{path} 应为对象")
        fields = schema["properties"]
        unknown = value.keys() - fields.keys()
        if unknown:
            raise ValueError(f"{path} 包含未知字段 " + ", ".join(sorted(unknown)))
        missing = set(schema["required"]) - value.keys()
        if missing:
            raise ValueError(f"{path} 缺少 " + ", ".join(sorted(missing)))
        for key, item in value.items():
            validate_input(item, fields[key], f"{path}.{key}")
    elif kind == "array":
        if not isinstance(value, list) or not schema["minItems"] <= len(value) <= schema["maxItems"]:
            raise ValueError(f"{path} 应为长度 {schema['minItems']}～{schema['maxItems']} 的数组")
        for index, item in enumerate(value, 1):
            validate_input(item, schema["items"], f"{path} 第 {index} 项")
    elif "enum" in schema:
        if isinstance(value, bool) or value not in schema["enum"]:
            raise ValueError(f"{path} 不在允许值内")
    elif kind in ("number", "integer"):
        if (type(value) not in (int, float) or (isinstance(value, float) and not math.isfinite(value))
                or (kind == "integer" and isinstance(value, float) and not value.is_integer())
                or not schema.get("minimum", -math.inf) <= value <= schema.get("maximum", math.inf)):
            raise ValueError(f"{path} 数值无效")
    elif (kind == "string" and not isinstance(value, str)) or (kind == "boolean" and not isinstance(value, bool)):
        raise ValueError(f"{path} 参数类型错误")


def call_tool(params, root, timeout):
    try:
        name = params["name"]
        args = params.get("arguments", {})
        schema = BY_NAME[name]
        validate_input(args, schema)
        result = exchange(root, dict(**args, op=name.split(".")[1]), timeout)
        image = result.pop("png", None)
        content = [dict(type="text", text=json.dumps(result, ensure_ascii=False))]
        if image:
            content.append(dict(type="image", data=image, mimeType="image/png"))
        return dict(content=content, isError=not result.get("ok"))
    except (OSError, ValueError, TypeError, KeyError) as error:
        return dict(content=[dict(type="text", text=str(error))], isError=True)


def respond(req, root, timeout):
    if "id" not in req:
        return None
    reply = dict(jsonrpc="2.0", id=req["id"])
    method = req.get("method")
    params = req.get("params", {})
    if method == "initialize":
        versions = ("2025-11-25", "2025-06-18", "2025-03-26", "2024-11-05")
        version = params.get("protocolVersion")
        reply["result"] = dict(protocolVersion=version if version in versions else versions[0],
                               capabilities=dict(tools={"listChanged": False}),
                               serverInfo=dict(name="wsf-terrain", version="1.0"))
    elif method == "ping":
        reply["result"] = {}
    elif method == "tools/list":
        reply["result"] = {"tools": TOOLS}
    elif method == "tools/call":
        reply["result"] = call_tool(params, root, timeout)
    else:
        reply["error"] = dict(code=-32601, message="不支持的方法")
    return reply


def main():
    parser = argparse.ArgumentParser(description="WSF 地形工具 MCP 标准输入输出适配器")
    parser.add_argument("--project", type=Path, default=Path(__file__).resolve().parents[1])
    parser.add_argument("--timeout", type=float, default=90)
    options = parser.parse_args()
    for line in sys.stdin.buffer:
        try:
            reply = respond(json.loads(line), options.project.resolve(), options.timeout)
        except (ValueError, TypeError, AttributeError):
            reply = dict(jsonrpc="2.0", id=None, error=dict(code=-32700, message="JSON 请求无效"))
        if reply:
            print(json.dumps(reply, separators=(",", ":"), allow_nan=False), flush=True)


if __name__ == "__main__":
    main()
