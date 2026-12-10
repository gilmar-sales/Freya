#!/usr/bin/env python3
"""Generates rig.gltf, the minimal skinned fixture used by the import tests.

Run from any directory:  python generate_rig.py
The output is committed, so the script is only needed to regenerate it.

Scene (glTF nodes, Y up, meters):

  rig_root  T(0,1,0)                      not a joint, transforms only
  |- spine  T(0,0.5,0)                    joint 0 (skin)
  |  `- head  T(0,1,0)                    joint 1 (skin)
  |     `- hat_offset  T(0,0.25,0) Rx(90)  intermediate node, no geometry
  |        `- Hat                          rigid mesh (material 2)
  |- Body    skinned mesh, two primitives: spine (mat 0), head (mat 1)
  `- controls  T(5,0,0)                    group, not in the skin
     `- ctrl_quad                          rigid mesh (material 0), no joint

Bind pose: spine (0,1.5,0), head (0,2.5,0). Animation "Wave" rotates spine
about Z from 0 to 90 degrees over 1 second.
"""

import base64
import json
import math
import pathlib
import struct

HERE = pathlib.Path(__file__).resolve().parent
SQRT_HALF = math.sqrt(0.5)


class Buffer:
    def __init__(self):
        self.data = bytearray()
        self.views = []
        self.accessors = []

    def add(self, values, component, kind, count, minmax=False):
        """Append one accessor. `values` is a flat list of numbers."""
        fmt = {5126: "<f", 5123: "<H"}[component]
        while len(self.data) % 4:
            self.data.append(0)
        offset = len(self.data)
        for v in values:
            self.data += struct.pack(fmt, v)
        view = {
            "buffer": 0,
            "byteOffset": offset,
            "byteLength": len(self.data) - offset,
        }
        self.views.append(view)
        accessor = {
            "bufferView": len(self.views) - 1,
            "componentType": component,
            "count": count,
            "type": kind,
        }
        if minmax:
            width = {"SCALAR": 1, "VEC2": 2, "VEC3": 3, "VEC4": 4}[kind]
            accessor["min"] = [min(values[i::width]) for i in range(width)]
            accessor["max"] = [max(values[i::width]) for i in range(width)]
        self.accessors.append(accessor)
        return len(self.accessors) - 1


def translation_matrix(x, y, z):
    # Column-major: translation lives in the last four floats.
    return [1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, x, y, z, 1]


def build():
    buf = Buffer()

    def prim_positions(points):
        flat = [c for p in points for c in p]
        return buf.add(flat, 5126, "VEC3", len(points), minmax=True)

    def prim_indices():
        return buf.add([0, 1, 2], 5123, "SCALAR", 3)

    def prim_weights(joint):
        joints = [joint, 0, 0, 0] * 3
        weights = [1.0, 0.0, 0.0, 0.0] * 3
        j = buf.add(joints, 5123, "VEC4", 3)
        w = buf.add(weights, 5126, "VEC4", 3)
        return j, w

    # Body, spine part (joint 0) and head part (joint 1).
    body_a_pos = prim_positions(
        [(-0.2, 1.5, 0.0), (0.2, 1.5, 0.0), (0.0, 1.8, 0.0)])
    body_a_joints, body_a_weights = prim_weights(0)
    body_a_idx = prim_indices()

    body_b_pos = prim_positions(
        [(-0.2, 2.5, 0.0), (0.2, 2.5, 0.0), (0.0, 2.8, 0.0)])
    body_b_joints, body_b_weights = prim_weights(1)
    body_b_idx = prim_indices()

    # Rigid meshes are in their node's local space.
    hat_pos = prim_positions([(0.0, 0.0, 0.0), (0.1, 0.0, 0.0),
                              (0.0, 0.1, 0.0)])
    hat_idx = prim_indices()

    ctrl_pos = prim_positions([(0.0, 0.0, 0.0), (0.5, 0.0, 0.0),
                               (0.0, 0.5, 0.0)])
    ctrl_idx = prim_indices()

    # Inverse bind matrices for spine (bind 0,1.5,0) and head (0,2.5,0).
    ibm = buf.add(
        translation_matrix(0, -1.5, 0) + translation_matrix(0, -2.5, 0),
        5126, "MAT4", 2)

    # Animation: spine rotates 0 -> 90 degrees about Z over one second.
    anim_times = buf.add([0.0, 1.0], 5126, "SCALAR", 2, minmax=True)
    anim_quats = buf.add(
        [0.0, 0.0, 0.0, 1.0, 0.0, 0.0, SQRT_HALF, SQRT_HALF],
        5126, "VEC4", 2)

    nodes = [
        {"name": "rig_root", "translation": [0, 1, 0], "children": [1, 3, 6]},
        {"name": "spine", "translation": [0, 0.5, 0], "children": [2]},
        {"name": "head", "translation": [0, 1, 0], "children": [4]},
        {"name": "Body", "mesh": 0, "skin": 0},
        {"name": "hat_offset", "translation": [0, 0.25, 0],
         "rotation": [SQRT_HALF, 0, 0, SQRT_HALF], "children": [5]},
        {"name": "Hat", "mesh": 1},
        {"name": "controls", "translation": [5, 0, 0], "children": [7]},
        {"name": "ctrl_quad", "mesh": 2},
    ]

    meshes = [
        {"name": "Body", "primitives": [
            {"attributes": {"POSITION": body_a_pos, "JOINTS_0": body_a_joints,
                            "WEIGHTS_0": body_a_weights},
             "indices": body_a_idx, "material": 0},
            {"attributes": {"POSITION": body_b_pos, "JOINTS_0": body_b_joints,
                            "WEIGHTS_0": body_b_weights},
             "indices": body_b_idx, "material": 1},
        ]},
        {"name": "Hat", "primitives": [
            {"attributes": {"POSITION": hat_pos}, "indices": hat_idx,
             "material": 2},
        ]},
        {"name": "ctrl_quad", "primitives": [
            {"attributes": {"POSITION": ctrl_pos}, "indices": ctrl_idx,
             "material": 0},
        ]},
    ]

    def material(name, color):
        return {"name": name, "pbrMetallicRoughness": {
            "baseColorFactor": color, "metallicFactor": 0.0,
            "roughnessFactor": 1.0}}

    materials = [
        material("mat_spine", [1.0, 0.0, 0.0, 1.0]),
        material("mat_head", [0.0, 1.0, 0.0, 1.0]),
        material("mat_hat", [0.0, 0.0, 1.0, 1.0]),
    ]

    doc = {
        "asset": {"version": "2.0", "generator": "Freya rig fixture"},
        "scene": 0,
        "scenes": [{"nodes": [0]}],
        "nodes": nodes,
        "meshes": meshes,
        "materials": materials,
        "skins": [{"joints": [1, 2], "inverseBindMatrices": ibm}],
        "animations": [{
            "name": "Wave",
            "samplers": [{"input": anim_times, "output": anim_quats,
                          "interpolation": "LINEAR"}],
            "channels": [{"sampler": 0,
                          "target": {"node": 1, "path": "rotation"}}],
        }],
        "accessors": buf.accessors,
        "bufferViews": buf.views,
        "buffers": [{
            "byteLength": len(buf.data),
            "uri": "data:application/octet-stream;base64,"
            + base64.b64encode(bytes(buf.data)).decode("ascii"),
        }],
    }
    return doc


if __name__ == "__main__":
    out = HERE / "rig.gltf"
    out.write_text(json.dumps(build(), indent=2) + "\n", encoding="utf-8")
    print(f"wrote {out}")
