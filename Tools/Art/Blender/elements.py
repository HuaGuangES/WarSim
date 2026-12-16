# Copyright WarSim Team. All Rights Reserved.
"""按秒驱动的环境几何动画。使用 Blender 后台新进程运行，双横线后传入输出目录。

所有效果在 2 秒内循环 1 次，12 Hz 等间隔采样，最后一帧直接插值到首帧。
使用与场景模型相同的三角面及颜色交换格式，附加 frames 保存绝对顶点位置。
"""

import json
from math import cos, sin, pi, sqrt
from pathlib import Path
import sys

import bpy
from mathutils import Vector, Matrix

sys.dont_write_bytecode = True
sys.path.insert(0, str(Path(__file__).resolve().parent))
from scenery import Model, TAU, GOLD, EMBER, SHALE, display_material, linear

SAMPLES = 24
FOAM = "#E7FAFF"
CREST = "#8DE6F9"
ICE = "#A4EAE8"
BLUE = "#3099BD"
DEEP = "#224969"


def circle(x, y, z, r, n=6):
    return [(x + r * cos(TAU * i / n), y + r * sin(TAU * i / n), z) for i in range(n)]


def ramp(x):
    """两端一阶速度归零，使几何收缩时平稳衔接。"""
    u = max(0, min(1, x))
    return u * u * (3 - 2 * u)


def jewel(m, x, y, z, size, height, color):
    r = size
    m.patch([(x + r, y, z), (x, y + r, z), (x - r, y, z), (x, y - r, z),
             (x, y, z + height), (x, y, z - height)],
            [([i, (i + 1) % 4, 4], color) for i in range(4)]
            + [([(i + 1) % 4, i, 5], color) for i in range(4)])


def fire(m, t):
    """火焰用向上行进的横波驱动，根部收束，末端受风偏移，外焰错开峰值。"""
    a = TAU * t
    m.rings([circle(0, 0, 0, .23, 12), circle(0, 0, .11, .335, 12)], "#C53622", .07)
    for k in range(7):
        core = k == 6
        phase = k * (TAU / 6)
        theta = phase + .18 * sin(phase + a * 2)
        radius = 0 if core else .285 + .017 * sin(a * 4 + phase)
        x, y = radius * cos(theta), radius * sin(theta)
        base = .02 if core else .051
        h = (1.29 if core else .655 + .17 * cos(phase * 3))
        h *= 1 + .113 * sin(a * 3 + phase) + .06 * sin(a * 5 - 2 * phase)
        levels = []
        for p, r in ((0, .62), (.21, 1), (.49, .73), (.74, .41), (1, .038)):
            scale = r * (.322 if core else .167) * (1 + .089 * sin(a * 3 - p * 5 + phase))
            dx = .123 * p * sin(a * 2 - p * 5 + phase)
            dy = .096 * p * sin(a * 3 - p * 6 - phase)
            levels.append(circle(x + dx + p * .084, y + dy, base + p * h, scale))
        colors = ([GOLD, "#FFD73B", "#FFE278", "#FFF6AD"] if core
                  else ["#EA3420", EMBER, "#FF8221", GOLD])
        m.rings(levels, colors, .045)
    # 轻质火星随热流上升。回程时几何缩小，确保顶点不会在一帧内跨越整根火柱。
    for i in range(12):
        age = (t * 2 + i / 12) % 1
        b = i * TAU / 12 + .12 * sin(age * TAU)
        y = sin(age * pi) ** 2
        z = .53 + y * (.79 + .19 * cos(b * 5))
        r = .27 + y * .28
        s = .002 + .029 * y * ramp((.67 - age) * 7)
        jewel(m, r * cos(b), r * sin(b), z, s, 1.76 * s, "#FFD868")


def smoke(m, t):
    """不透明灰团沿同一股上升流错时生长，在顶部解体，逐渐向下风侧偏移。"""
    a = TAU * t
    m.boulder((0, 0, .245), (.246, .23, .245), SHALE, 6, .085)
    palette = ["#465060", "#656C79", "#8A909F", "#B2B6BC"]
    for i in range(4):
        z = .55 + .535 * i + .074 * sin(a - i * 1.53)
        r = .345 + .07 * i
        x = .104 * i + .119 * i * sin(a * 2 - z * 2.3)
        y = .078 * sin(a - z * 2.3)
        m.boulder((x, y, z), (r * 1.05, r, r * 1.12), palette[i], 6, .104)
        for j in range(3):
            phase = TAU * j / 3 + i * 1.5 + .5 * sin(a - z)
            height = z + r * .42 * cos(a * 2 - z + j)
            width = r * (.61 + .19 * sin(a * 2 + j - z))
            m.boulder((x + r * .91 * cos(phase), y + r * .91 * sin(phase), height),
                      (width, width, width), palette[i], 5, .07)
    for i in range(5):
        phase = i * TAU / 5
        f = .5 + .5 * sin(a + phase)
        size = .035 + .099 * (1 - f)
        m.boulder((.49 + .59 * cos(phase) + .33 * f, .48 * sin(phase), 2.41 + f * .59),
                  (size, size, size * 1.16), "#B8BDC6", 5)


def wave(m, radius, width, z, h, color, segments=18):
    """一条截面近似三角形的闭合环浪。内外沿共用圆心，不能用填实的棱台代替。"""
    points, faces = [], []
    for i in range(segments):
        angle = TAU * i / segments
        for distance, height in ((radius - width, z), (radius + width, z), (radius, z + h)):
            points.append((distance * cos(angle), distance * sin(angle), height))
        for j in range(3):
            k = (j + 1) % 3
            a, b = 3 * i, 3 * ((i + 1) % segments)
            faces.append(([a + j, b + j, b + k, a + k], color))
    m.patch(points, faces)


def splash(m, t):
    """水冠先冲起再向外翻卷。脱离水面的水滴走抛物线，回落后由扩散的环浪接替。"""
    t = (t + .25) % 1
    m.rings([circle(0, 0, 0, .795, 16), circle(0, 0, .044, .868, 16)], BLUE)
    # 连续的扇贝状水唇覆盖水柱之间的空隙，浪峰的相位与八股水柱对齐。
    levels = []
    strength = ramp(t * 5.7) * ramp((.65 - t) * 2.41)
    for radius, height in ((.43, .028), (.46, .181), (.56, .321)):
        ring = []
        for j in range(32):
            angle = TAU * j / 32
            rise = 1 + .36 * cos(angle * 8) + .12 * sin(angle * 3)
            r = radius * (.91 + .09 * rise)
            ring.append((r * cos(angle), r * sin(angle), .029 + strength * height * rise + height * .084))
        levels.append(ring)
    m.rings(levels, [BLUE, "#4EBDE5"])
    for i in range(2):
        age = (t + .5 * i) % 1
        size = sin(age * pi) ** 2
        radius = .5 + .864 * ramp(age * 1.47) * ramp((1 - age) * 4)
        wave(m, radius, .005 + size * .064, .006, .011 + .112 * size, CREST)
    for i in range(8):
        angle = TAU * i / 8
        age = (t + .04 * cos(angle * 3)) % 1
        pulse = ramp(age * 5.7) * ramp((.65 - age) * 2.41)
        with m.group((0, 0, 0), angle):
            levels = []
            for z, w, lean in ((0, .218, 0), (.37, .197, .046), (.7, .14, .171),
                               (.93, .089, .295), (1, .05, .36)):
                width = w * (.37 + .63 * pulse)
                height = z * (.062 + (.74 + .21 * cos(3 * angle)) * pulse)
                levels.append(circle(.339 + pulse * lean, 0, .021 + height, width, 5))
            m.rings(levels, [BLUE, "#47C4E4", CREST, FOAM])
            for j in range(2):
                u = (age + j * .095) % 1
                # 以一个固定周期结束水平位移，回程压缩到水盘内部。
                life = min(1, u / .67)
                x = .56 + (.72 + .061 * sin(angle * 5)) * life * ramp((1 - u) * 3)
                h = 4 * life * (1 - life) * (1.34 - .43 * j + .24 * sin(angle * 3))
                r = .003 + .091 * sin(life * pi) * (1 - .4 * j)
                jewel(m, x, .12 * j, .029 + h, r, r * 1.54, FOAM if j == 0 else CREST)


def clip(points, x, y, edge):
    """根据相邻冰块种子的垂直平分线切凸多边形，保留朝向当前种子的一侧。"""
    result = []
    for i, a in enumerate(points):
        b = points[(i + 1) % len(points)]
        da = a[0] * x + a[1] * y - edge
        db = b[0] * x + b[1] * y - edge
        if da <= 0:
            result.append(a)
        if (da <= 0) != (db <= 0):
            t = da / (da - db)
            result.append((a[0] + (b[0] - a[0]) * t, a[1] + (b[1] - a[1]) * t))
    return result


def ice_cells():
    """同一份不规则分片同时服务结冰与破冰，保证两种状态在交接帧能够吻合。"""
    seeds = [(-.188, .094), (.372, -.255)]
    seeds += [((.875 + .096 * sin(i)) * cos(i * TAU / 8),
               (.9 + .139 * cos(i * 4)) * sin(i * TAU / 8)) for i in range(8)]
    for i, (x, y) in enumerate(seeds):
        vertices = [(a, b) for a, b, _ in circle(0, 0, 0, 1.24, 19)]
        for j, (u, v) in enumerate(seeds):
            if i != j:
                vertices = clip(vertices, u - x, v - y, (u * u + v * v - x * x - y * y) * .5)
        yield x, y, vertices


def floes(m, t, broken):
    """底部深色水面承托浮冰。碎片在上升时向外翻，落水时缩至水下，再从水面结出。"""
    m.rings([circle(0, 0, 0, 1.222, 19), circle(0, 0, .034, 1.234, 19)], DEEP)
    for i, (x, y, verts) in enumerate(ice_cells()):
        angle = i * TAU / 10
        flight = (t + .185 - .06 * sin(3 * angle)) % 1 if broken else 0
        u = min(1, flight / .61)
        rise = 4 * u * (1 - u)
        scale = 1 - .98 * ramp((flight - .285) * 3.5) * ramp((.998 - flight) * 4.38)
        h = .181 + .017 * cos(i * 4)
        top = [ICE, "#75C6D8", "#B5E4EB", "#89D6EA"][i % 4]
        distance = max(.23, sqrt(x * x + y * y))
        factor = 1 + .174 * rise / distance
        # 翻转轴取冰片中心半径的法线，飞行时内缘略高于外缘。
        tilt = Matrix.Rotation(rise * (.99 + .19 * sin(angle * 3)), 3, Vector((-y, x, 0)))
        z = .013 + rise * (.784 + .146 * cos(3 * angle))
        z += .009 * sin(TAU * t + i)
        levels = []
        for height, ratio in ((0, .955), (.69, .984), (1, .871)):
            layer = []
            for vx, vy in verts:
                local = Vector(((vx - x) * ratio, (vy - y) * ratio, height * h))
                p = tilt @ local * scale
                layer.append((x * factor + p.x, y * factor + p.y, max(.002, z + p.z)))
            levels.append(layer)
        m.rings(levels, [BLUE, top])
        if broken:
            speed = sin(u * pi)
            radius = .008 + .081 * speed
            jewel(m, x * 1.24, y * 1.24, .015 + speed * (1.225 + .24 * sin(angle)),
                  radius, radius * 1.57, FOAM)
        else:
            # 交替拉伸的四角星反射冰面亮斑，不改变材质和面色。
            pulse = (.5 + .5 * cos(TAU * t + angle * 2)) ** 5
            # 星面用中心点扇形三角化，避免重叠平面在远景和阴影下闪烁。
            r = .01 + pulse * .123
            points = [(x, y, z + h + .011), (x, y, z + h + .035)]
            faces = []
            for j in range(8):
                distance = r if j % 2 == 0 else .271 * r
                u = j * TAU / 8
                points.append((x + distance * cos(u), y + distance * sin(u), z + h + .024))
                a, b = j + 2, (j + 1) % 8 + 2
                faces += [([a, b, 1], "#FFFFFF"), ([b, a, 0], FOAM)]
            m.patch(points, faces)


def ice(m, t):
    floes(m, t, False)


def fracture(m, t):
    floes(m, t, True)


def bake(root, build, material):
    """采样期间拓扑、面色和索引均不得改变。第 24 个间隔的终点复用基帧。"""
    name = build.__name__.capitalize()
    model = Model(name)
    build(model, 0)
    mesh = model.save(root)
    mesh.materials.append(material)
    obj = bpy.data.objects.new(name, mesh)
    bpy.context.scene.collection.objects.link(obj)
    frames = [model.points]
    for index in range(1, SAMPLES + 1):
        current = Model(name)
        build(current, index / SAMPLES)
        assert current.faces == model.faces and len(current.points) == len(model.points), name
        assert min(p[2] for p in current.points) == 0, (name, index)
        for a, b, c, _ in current.faces:
            i, j, k = (Vector(current.points[p]) for p in (a, b, c))
            assert (j - i).cross(k - i).length > 1e-8, (name, index, a, b, c)
        if index == SAMPLES:
            for first, last in zip(model.points, current.points):
                assert (Vector(first) - Vector(last)).length < .00003, (name, first, last)
        else:
            frames.append(current.points)

    # 使用绝对形态键，每相邻两帧线性插值，与运行时的两行纹理采样一致。
    for index, points in enumerate(frames + [model.points]):
        key = obj.shape_key_add(name="Pose_%02d" % index, from_mix=False)
        key.interpolation = 'KEY_LINEAR'
        key.data.foreach_set("co", [c for p in points for c in p])
    keys = mesh.shape_keys
    keys.use_relative = False
    for i, key in enumerate(keys.key_blocks):
        keys.eval_time = key.frame
        keys.keyframe_insert(data_path="eval_time", frame=i + 1)
    data = {"name": name, "vertices": model.points, "faces": model.faces, "frames": frames}
    (root / (name + ".json")).write_text(json.dumps(data, separators=(",", ":")) + "\n",
                                         encoding="utf-8")
    return obj


def studio(scene, objects):
    """各效果在正交相机前独立居中，保留源网格实际尺寸，以便在 Blender 时间轴上审片。"""
    camera = bpy.data.objects.new("Camera", bpy.data.cameras.new("Camera"))
    scene.collection.objects.link(camera)
    camera.data.type = 'ORTHO'
    camera.data.ortho_scale = 16
    camera.location = (15, 0, 12.2)
    camera.rotation_euler = (Vector((0, 0, .68)) - camera.location).to_track_quat('-Z', 'Y').to_euler()
    scene.camera = camera
    ink = bpy.data.materials.new("Caption")
    nodes = ink.node_tree.nodes
    glow = nodes.new('ShaderNodeEmission')
    glow.inputs["Color"].default_value = linear("#DDECEC")
    ink.node_tree.links.new(glow.outputs[0], nodes.get('Material Output').inputs[0])
    for i, obj in enumerate(objects):
        obj.location = ((.3, 1.034, -.22, -.733, -.43)[i], (i - 2) * 3.17, 0)
        font = bpy.data.curves.new(obj.name, type='FONT')
        font.body = obj.name.upper()
        font.align_x = 'CENTER'
        font.align_y = 'CENTER'
        font.size = .14
        font.offset = .0015
        font.space_character = 1.285
        font.materials.append(ink)
        text = bpy.data.objects.new("Title_" + obj.name, font)
        scene.collection.objects.link(text)
        text.location = (5.52, obj.location.y, 2.877)
        text.rotation_euler = camera.rotation_euler
        text.visible_shadow = False

    plane = bpy.data.meshes.new("Backdrop")
    plane.from_pydata([(-20, -20, -.01), (20, -20, -.01), (20, 20, -.01), (-20, 20, -.01)],
                      [], [(0, 1, 2, 3)])
    paper = bpy.data.materials.new("Slate")
    paper.node_tree.nodes['Principled BSDF'].inputs["Base Color"].default_value = linear("#223C45")
    plane.materials.append(paper)
    scene.collection.objects.link(bpy.data.objects.new("Backdrop", plane))

    for i, (dir_x, dir_y, power, color) in enumerate(((3, -3, 3.1, (1, .937, .816)),
                                                      (-4, 3, 2.17, (.668, .784, 1)))):
        light = bpy.data.lights.new("Key" if not i else "Rim", 'SUN')
        light.energy = power
        light.angle = .164
        light.color = color
        sun = bpy.data.objects.new(light.name, light)
        scene.collection.objects.link(sun)
        sun.rotation_euler = Vector((-dir_x, -dir_y, -4)).to_track_quat('-Z', 'Y').to_euler()
    scene.world = bpy.data.worlds.new("World")
    scene.world.node_tree.nodes["Background"].inputs["Color"].default_value = (.494, .645, .862, 1)
    scene.render.engine = 'CYCLES'
    scene.cycles.samples = 12
    scene.cycles.max_bounces = 2
    scene.cycles.use_denoising = True
    scene.render.resolution_x = 1920
    scene.render.resolution_y = 472
    scene.render.resolution_percentage = 100
    scene.render.image_settings.file_format = 'PNG'
    scene.view_settings.view_transform = 'AgX'
    scene.view_settings.look = 'AgX - Medium High Contrast'
    for screen in bpy.data.screens:
        for area in screen.areas:
            if area.type == 'VIEW_3D':
                area.spaces.active.shading.color_type = 'VERTEX'
                area.spaces.active.region_3d.view_perspective = 'CAMERA'


def main():
    if not bpy.app.background or "--" not in sys.argv:
        raise RuntimeError("请在 Blender 后台新进程中运行，并在双横线后传入输出目录。")
    output = Path(sys.argv[sys.argv.index("--") + 1]).resolve()
    output.mkdir(parents=True, exist_ok=True)
    bpy.ops.wm.read_factory_settings(use_empty=True)
    bpy.context.preferences.filepaths.save_version = 0
    scene = bpy.context.scene
    scene.frame_start = 1
    scene.frame_end = SAMPLES
    scene.render.fps = 12
    material = display_material()
    effects = [bake(output, build, material) for build in (fire, smoke, splash, ice, fracture)]
    studio(scene, effects)
    scene.frame_set(1)
    scene.render.filepath = "//Elements.png"
    bpy.ops.wm.save_as_mainfile(filepath=str(output / "Elements.blend"), compress=True)
    bpy.ops.render.render(write_still=True)


if __name__ == "__main__":
    main()
