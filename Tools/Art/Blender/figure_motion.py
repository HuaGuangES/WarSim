# Copyright WarSim Team. All Rights Reserved.
"""以固定关节层级定义六段原地动作。直接采样父子变换，蒙皮和 VAT 共享同一条运动链。"""

from math import cos, sin, pi, radians
from mathutils import Vector, Matrix, Euler


CLIPS = ('Idle', 'March', 'Charge', 'Attack', 'Stagger', 'Dead')
SAMPLES = 8


def eased(t):
    """三次平滑步进，受击和倒地的起落点均不产生速度跳变。"""
    t = min(1.0, max(0.0, t))
    return t * t * (3.0 - 2.0 * t)


def sample(f, clip, index):
    """返回从绑定姿态到当前姿态的全局变换及当前顶点。

    循环动作不重复尾帧，倒地只播放一次，尾部留出两个静止样本。
    腿部采用交叉摆动，前脚踏地时对侧肘前摆。Y 轴旋转正值令直立身体前倾。
    """
    if clip == 'Dead':
        index = min(6, index)
    t = index / SAMPLES
    a = t * 2 * pi
    marching = clip == 'March'
    charging = clip == 'Charge'
    walking = marching or charging
    wind = sin(a) if walking else 0
    stride = 1.0 if charging else .68 if marching else 0
    swing = sin(a) * (1.0 - cos(a)) if clip == 'Attack' else 0
    impact = sin(pi*t)**2 if clip == 'Attack' else 0
    recoil = sin(pi * eased(t*1.38)) if clip == 'Stagger' else 0
    fall = eased(index/6) if clip == 'Dead' else 0
    breathing = sin(a) if clip == 'Idle' else 0
    mounted = f.name == 'Cavalry'
    rotations = {}

    def set_turn(key, x=0, y=0, z=0):
        rotations[key] = Euler(tuple(map(radians, (x, y, z)))).to_matrix().to_4x4()

    if mounted:
        # 鞍和骑手由躯干带动。斜对角蹄序用于慢步，快步时前后腿成组交替。
        set_turn('Barrel', x=2*wind, y=2.8*wind-recoil*5, z=wind)
        set_turn('Mask', y=3*breathing-4*wind-10*recoil)
        set_turn('Tail', y=9*breathing+stride*14, z=12*cos(a)*(1-fall))
        for s, side in ((1, 'L'), (-1, 'R')):
            for front in (True, False):
                pair = ('Fore' if front else 'Rear')+side
                angle = a + (0 if front else pi) + ((.62 if charging else pi) if s < 0 else 0)
                step = sin(angle)*stride
                off_ground = max(0, cos(angle))*stride
                sign = 1 if front else -1
                set_turn('Leg'+pair, y=-27*step-21*off_ground*sign)
                set_turn('Cannon'+pair, y=48*off_ground*sign)
    else:
        set_turn('Hips', x=wind*2, y=2*breathing-7*recoil, z=-wind*7*stride)
        for s, side in ((1, 'L'), (-1, 'R')):
            forward = wind*s*stride
            bend = stride*(5+max(0, s*cos(a))*56)+13*impact+recoil*20
            set_turn('Thigh'+side, y=-37*forward-bend*.53-3*s)
            set_turn('Shin'+side, y=bend)
            set_turn('Foot'+side, y=30*forward-bend*.44+3*s)
    lean = 12 if charging else 4 if marching else 0
    set_turn('Chest', x=wind*stride*2.5, y=lean+impact*14-recoil*18+1.7*breathing,
             z=wind*17*stride+swing*31-7*recoil)
    set_turn('Mantle', y=9*stride+3*sin(a-.6)*(1-fall)+impact*7, z=4*cos(a)*(1-fall))
    set_turn('Head', y=-lean*.71-8*impact+7*recoil-1.6*breathing, z=-wind*7-swing*14)
    for s, side in ((1, 'L'), (-1, 'R')):
        travel = 6 if mounted else 25
        if s > 0 and f.name in ('Guard', 'Infantry', 'Archer'):
            travel *= .38
        # 倒地时上臂先外展、再向后收，腕部随地面放平，避免让前臂独自托起躯干。
        settle = fall if not mounted else 0
        set_turn('Arm'+side, x=s*(3+10*recoil+37*settle), y=s*wind*stride*travel
                 +s*swing*23-16*impact-7*recoil+breathing*2+59*settle, z=s*(.7*breathing-15*settle))
        set_turn('Forearm'+side, y=-7+4*wind*s-21*recoil+17*impact-49*settle)

    # 局部旋转始终以自身关节为中心。优先计算父节点，再把每个顶点变换一次。
    set_turn('Root', x=89*fall if mounted else 0, y=6*fall if mounted else 90*fall)
    world = {}
    unit = Matrix.Identity(4)
    for name, (parent, p) in f.joints.items():
        local = Matrix.Translation(p) @ rotations.get(name, unit) @ Matrix.Translation(-p)
        world[name] = world.get(parent, unit) @ local
    vertices = [world[joint] @ v for joint, v in zip(f.owners, f.vertices)]
    # 以最低点补偿足底高度，根节点只在倒地时有微小水平位移，避免叠加战场行军距离。
    vertical = -min(v.z for v in vertices)
    if charging:
        vertical += max(0.0, cos(2*a)) * .034
    elif not walking and not fall:
        vertical += 0.003
    offset = Vector((-.42*fall if not mounted else 0, .43*fall if mounted else 0, vertical))
    for v in vertices:
        v += offset
    correction = Matrix.Translation(offset)
    return {key: correction @ m for key, m in world.items()}, vertices
