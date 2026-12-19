"""
Generates 4 lightweight, centered, stylized low-poly rock GLB models
for Isometric3DRPG in assets/models/nature/rock_01.glb .. rock_04.glb.

Properties:
- Perfectly centered on X/Z at (0, 0) with bottom resting at Y = 0.
- Hard flat-shaded facets with subtle natural stone + ambient shading vertex colors.
- Zero external dependencies (pure Python stdlib glTF 2.0 binary writer).
"""

import json
import math
import os
import struct
import random


def vec_sub(a, b):
    return (a[0] - b[0], a[1] - b[1], a[2] - b[2])


def vec_cross(a, b):
    return (
        a[1] * b[2] - a[2] * b[1],
        a[2] * b[0] - a[0] * b[2],
        a[0] * b[1] - a[1] * b[0],
    )


def vec_norm(v):
    l = math.sqrt(v[0] * v[0] + v[1] * v[1] + v[2] * v[2])
    if l < 1e-8:
        return (0.0, 1.0, 0.0)
    return (v[0] / l, v[1] / l, v[2] / l)


def vec_len(v):
    return math.sqrt(v[0] * v[0] + v[1] * v[1] + v[2] * v[2])


def make_icosahedron():
    t = (1.0 + math.sqrt(5.0)) / 2.0
    raw_verts = [
        (-1, t, 0), (1, t, 0), (-1, -t, 0), (1, -t, 0),
        (0, -1, t), (0, 1, t), (0, -1, -t), (0, 1, -t),
        (t, 0, -1), (t, 0, 1), (-t, 0, -1), (-t, 0, 1),
    ]
    verts = [vec_norm(v) for v in raw_verts]
    faces = [
        (0, 11, 5), (0, 5, 1), (0, 1, 7), (0, 7, 10), (0, 10, 11),
        (1, 5, 9), (5, 11, 4), (11, 10, 2), (10, 7, 6), (7, 1, 8),
        (3, 9, 4), (3, 4, 2), (3, 2, 6), (3, 6, 8), (3, 8, 9),
        (4, 9, 5), (2, 4, 11), (6, 2, 10), (8, 6, 7), (9, 8, 1),
    ]
    return verts, faces


def subdivide(verts, faces):
    verts = list(verts)
    midpoint_cache = {}

    def get_mid(i1, i2):
        key = (min(i1, i2), max(i1, i2))
        if key in midpoint_cache:
            return midpoint_cache[key]
        v1, v2 = verts[i1], verts[i2]
        mid = vec_norm(((v1[0] + v2[0]) * 0.5, (v1[1] + v2[1]) * 0.5, (v1[2] + v2[2]) * 0.5))
        idx = len(verts)
        verts.append(mid)
        midpoint_cache[key] = idx
        return idx

    new_faces = []
    for a, b, c in faces:
        ab = get_mid(a, b)
        bc = get_mid(b, c)
        ca = get_mid(c, a)
        new_faces.extend([
            (a, ab, ca),
            (b, bc, ab),
            (c, ca, bc),
            (ab, bc, ca),
        ])
    return verts, new_faces


def sculpt_rock(verts, faces, rng, scale_xyz, shear_x, shear_z, flatten_top, facet_planes, base_color, top_color):
    """Sculpts a unit sphere mesh into a crisp stylized faceted rock."""
    new_verts = []
    for vx, vy, vz in verts:
        x, y, z = vx, vy, vz
        # Mild organic displacement before flattening.
        wobble = (
            1.0
            + 0.14 * math.sin(x * 3.1 + rng.uniform(-0.2, 0.2))
            + 0.12 * math.cos(z * 2.9 + y * 1.7)
        )
        x *= wobble
        y *= wobble
        z *= wobble

        # Apply silhouette scaling & slight slant.
        x = x * scale_xyz[0] + y * shear_x
        z = z * scale_xyz[2] + y * shear_z
        y = y * scale_xyz[1]

        # Flatten top slightly if requested.
        if flatten_top and y > flatten_top:
            y = flatten_top + (y - flatten_top) * 0.25

        # Slice with random clipping planes to create crisp stylized rock faces.
        for nx, ny, nz, d in facet_planes:
            dist = x * nx + y * ny + z * nz
            if dist > d:
                push = (dist - d) * 0.72
                x -= nx * push
                y -= ny * push
                z -= nz * push

        new_verts.append((x, y, z))

    # Flatten bottom slightly and ground Y min to 0, center X/Z to 0.
    min_x = min(v[0] for v in new_verts)
    max_x = max(v[0] for v in new_verts)
    min_y = min(v[1] for v in new_verts)
    max_y = max(v[1] for v in new_verts)
    min_z = min(v[2] for v in new_verts)
    max_z = max(v[2] for v in new_verts)

    cx = (min_x + max_x) * 0.5
    cz = (min_z + max_z) * 0.5
    height = max_y - min_y
    flat_cut = min_y + height * 0.18

    grounded = []
    for x, y, z in new_verts:
        if y < flat_cut:
            y = flat_cut
        grounded.append((x - cx, y - flat_cut, z - cz))

    # Recompute exact horizontal centering after flat cut.
    min_x = min(v[0] for v in grounded)
    max_x = max(v[0] for v in grounded)
    min_y = min(v[1] for v in grounded)
    min_z = min(v[2] for v in grounded)
    max_z = max(v[2] for v in grounded)
    cx = (min_x + max_x) * 0.5
    cz = (min_z + max_z) * 0.5
    grounded = [(x - cx, y - min_y, z - cz) for x, y, z in grounded]

    # Expand to flat-shaded triangles with vertex colors.
    positions = []
    normals = []
    colors = []
    indices = []

    max_y_final = max(v[1] for v in grounded) or 1.0
    for a, b, c in faces:
        va, vb, vc = grounded[a], grounded[b], grounded[c]
        n = vec_norm(vec_cross(vec_sub(vb, va), vec_sub(vc, va)))
        # Ensure outward winding relative to rock center.
        fc = ((va[0] + vb[0] + vc[0]) / 3.0, (va[1] + vb[1] + vc[1]) / 3.0 - max_y_final * 0.35, (va[2] + vb[2] + vc[2]) / 3.0)
        if n[0] * fc[0] + n[1] * fc[1] + n[2] * fc[2] < 0:
            vb, vc = vc, vb
            n = (-n[0], -n[1], -n[2])

        # Stylized ambient/top-face shading baked into vertex colors.
        up_factor = max(0.0, min(1.0, (n[1] - 0.15) / 0.75))
        height_factor = max(0.0, min(1.0, ((va[1] + vb[1] + vc[1]) / 3.0) / max_y_final))
        ao = 0.72 + 0.28 * height_factor
        jitter = rng.uniform(-0.025, 0.025)

        r = max(0.0, min(1.0, (base_color[0] * (1.0 - up_factor) + top_color[0] * up_factor) * ao + jitter))
        g = max(0.0, min(1.0, (base_color[1] * (1.0 - up_factor) + top_color[1] * up_factor) * ao + jitter))
        b_col = max(0.0, min(1.0, (base_color[2] * (1.0 - up_factor) + top_color[2] * up_factor) * ao + jitter))

        base_idx = len(positions)
        for v in (va, vb, vc):
            positions.append(v)
            normals.append(n)
            colors.append((r, g, b_col, 1.0))
        indices.extend([base_idx, base_idx + 1, base_idx + 2])

    return positions, normals, colors, indices


def merge_meshes(parts):
    positions, normals, colors, indices = [], [], [], []
    for p, n, c, idx in parts:
        offset = len(positions)
        positions.extend(p)
        normals.extend(n)
        colors.extend(c)
        indices.extend(i + offset for i in idx)
    return positions, normals, colors, indices


def write_glb(path, positions, normals, colors, indices):
    pos_bytes = b"".join(struct.pack("<fff", *v) for v in positions)
    norm_bytes = b"".join(struct.pack("<fff", *v) for v in normals)
    col_bytes = b"".join(struct.pack("<ffff", *c) for c in colors)
    idx_bytes = b"".join(struct.pack("<H", i) for i in indices)

    def pad4(b):
        rem = len(b) % 4
        return b + (b"\x00" * (4 - rem) if rem else b"")

    pos_off = 0
    pos_len = len(pos_bytes)
    norm_off = pos_off + len(pad4(pos_bytes))
    norm_len = len(norm_bytes)
    col_off = norm_off + len(pad4(norm_bytes))
    col_len = len(col_bytes)
    idx_off = col_off + len(pad4(col_bytes))
    idx_len = len(idx_bytes)

    bin_data = pad4(pos_bytes) + pad4(norm_bytes) + pad4(col_bytes) + pad4(idx_bytes)

    min_p = [min(v[i] for v in positions) for i in range(3)]
    max_p = [max(v[i] for v in positions) for i in range(3)]

    gltf = {
        "asset": {"version": "2.0", "generator": "Isometric3DRPG rock generator"},
        "scene": 0,
        "scenes": [{"nodes": [0]}],
        "nodes": [{"mesh": 0, "name": "Rock"}],
        "materials": [{
            "name": "StylizedRock",
            "pbrMetallicRoughness": {
                "baseColorFactor": [1.0, 1.0, 1.0, 1.0],
                "metallicFactor": 0.0,
                "roughnessFactor": 0.92,
            },
        }],
        "meshes": [{
            "name": "RockMesh",
            "primitives": [{
                "attributes": {
                    "POSITION": 0,
                    "NORMAL": 1,
                    "COLOR_0": 2,
                },
                "indices": 3,
                "material": 0,
            }],
        }],
        "buffers": [{"byteLength": len(bin_data)}],
        "bufferViews": [
            {"buffer": 0, "byteOffset": pos_off, "byteLength": pos_len, "target": 34962},
            {"buffer": 0, "byteOffset": norm_off, "byteLength": norm_len, "target": 34962},
            {"buffer": 0, "byteOffset": col_off, "byteLength": col_len, "target": 34962},
            {"buffer": 0, "byteOffset": idx_off, "byteLength": idx_len, "target": 34963},
        ],
        "accessors": [
            {
                "bufferView": 0, "componentType": 5126, "count": len(positions),
                "type": "VEC3", "min": min_p, "max": max_p,
            },
            {
                "bufferView": 1, "componentType": 5126, "count": len(normals),
                "type": "VEC3",
            },
            {
                "bufferView": 2, "componentType": 5126, "count": len(colors),
                "type": "VEC4",
            },
            {
                "bufferView": 3, "componentType": 5123, "count": len(indices),
                "type": "SCALAR",
            },
        ],
    }

    json_bytes = json.dumps(gltf, separators=(",", ":")).encode("utf-8")
    json_pad = (4 - (len(json_bytes) % 4)) % 4
    json_chunk = json_bytes + (b" " * json_pad)

    total_len = 12 + 8 + len(json_chunk) + 8 + len(bin_data)

    os.makedirs(os.path.dirname(path), exist_ok=True)
    with open(path, "wb") as f:
        f.write(struct.pack("<4sII", b"glTF", 2, total_len))
        f.write(struct.pack("<I4s", len(json_chunk), b"JSON"))
        f.write(json_chunk)
        f.write(struct.pack("<I4s", len(bin_data), b"BIN\x00"))
        f.write(bin_data)


def random_planes(rng, count, min_d, max_d):
    planes = []
    for _ in range(count):
        n = vec_norm((rng.uniform(-1, 1), rng.uniform(-0.2, 1.0), rng.uniform(-1, 1)))
        planes.append((n[0], n[1], n[2], rng.uniform(min_d, max_d)))
    return planes


def build_variant(idx, out_dir):
    rng = random.Random(1000 + idx * 97)
    base_v, base_f = subdivide(*make_icosahedron())

    # Warm natural stone palettes (slight moss/sun tint on top faces).
    palettes = [
        ((0.40, 0.39, 0.37), (0.62, 0.61, 0.56)),  # warm limestone boulder
        ((0.36, 0.38, 0.41), (0.58, 0.60, 0.62)),  # cool slate crag
        ((0.42, 0.39, 0.35), (0.57, 0.60, 0.50)),  # mossy flat slab
        ((0.38, 0.37, 0.36), (0.60, 0.59, 0.55)),  # twin pebble cluster
    ]
    base_col, top_col = palettes[idx]

    if idx == 0:
        # Broad chunky boulder
        p, n, c, i = sculpt_rock(
            base_v, base_f, rng,
            scale_xyz=(0.40, 0.34, 0.36), shear_x=0.04, shear_z=-0.02,
            flatten_top=0.22,
            facet_planes=random_planes(rng, 7, 0.24, 0.34),
            base_color=base_col, top_color=top_col,
        )
    elif idx == 1:
        # Taller angled crag rock
        p, n, c, i = sculpt_rock(
            base_v, base_f, rng,
            scale_xyz=(0.30, 0.48, 0.28), shear_x=0.07, shear_z=0.04,
            flatten_top=None,
            facet_planes=random_planes(rng, 8, 0.22, 0.33),
            base_color=base_col, top_color=top_col,
        )
    elif idx == 2:
        # Wide flat layered slab
        p, n, c, i = sculpt_rock(
            base_v, base_f, rng,
            scale_xyz=(0.44, 0.22, 0.34), shear_x=-0.03, shear_z=0.03,
            flatten_top=0.14,
            facet_planes=random_planes(rng, 6, 0.23, 0.35),
            base_color=base_col, top_color=top_col,
        )
    else:
        # Compact clustered double stone
        p1, n1, c1, i1 = sculpt_rock(
            base_v, base_f, rng,
            scale_xyz=(0.28, 0.28, 0.26), shear_x=0.03, shear_z=-0.02,
            flatten_top=0.18,
            facet_planes=random_planes(rng, 6, 0.20, 0.28),
            base_color=base_col, top_color=top_col,
        )
        p1 = [(x - 0.12, y, z - 0.05) for x, y, z in p1]

        p2, n2, c2, i2 = sculpt_rock(
            base_v, base_f, rng,
            scale_xyz=(0.19, 0.17, 0.18), shear_x=-0.02, shear_z=0.02,
            flatten_top=0.10,
            facet_planes=random_planes(rng, 5, 0.14, 0.21),
            base_color=(0.35, 0.34, 0.33), top_color=(0.54, 0.56, 0.48),
        )
        p2 = [(x + 0.16, y, z + 0.10) for x, y, z in p2]

        p, n, c, i = merge_meshes([(p1, n1, c1, i1), (p2, n2, c2, i2)])

    out_path = os.path.join(out_dir, f"rock_{idx + 1:02d}.glb")
    write_glb(out_path, p, n, c, i)
    size_kb = os.path.getsize(out_path) / 1024.0
    print(f"Generated {out_path} ({len(i) // 3} tris, {size_kb:.1f} KB)")


def main():
    out_dir = os.path.join("assets", "models", "nature")
    for idx in range(4):
        build_variant(idx, out_dir)


if __name__ == "__main__":
    main()
