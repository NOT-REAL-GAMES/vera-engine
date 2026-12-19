#!/usr/bin/env python3
"""Combine several model files into one Vera scene pack.

Vera loads one scene per renderer, so a scene made of several models is built
ahead of time: every model is imported with Vera's own importer and the results
are written as a single pack. Skinned and morphing meshes stay actors, which the
engine then places every frame. Static meshes are baked at the model's transform.

usage: compose_scene.py JOB.json

The job file is a JSON object:
  vera_tools  directory holding Vera's asset_import.py and asset_pack.py
  output      pack to write
  result      JSON file to write the per-model layout to
  models      list of {"source": path, "matrix": 16 numbers, row-major}
"""
import json
import sys
from pathlib import Path


def placed(tile, matrix, np, Mesh):
    """A static tile moved by a 4x4 matrix."""
    center, radius, make = tile
    linear = matrix[:3, :3]
    new_center = tuple(float(v) for v in (matrix @ np.append(np.asarray(center, dtype=float), 1.0))[:3])
    scale = float(max(np.linalg.norm(linear, axis=0)))
    normal_matrix = np.linalg.inv(linear).T
    vertex = np.dtype([('p', '<f4', 3), ('n', '<f4', 3), ('uv', '<f4', 2), ('m', '<u4')])

    def generate(level):
        mesh = make(level)
        verts = np.frombuffer(bytes(mesh.verts), dtype=vertex).copy()
        verts['p'] = (verts['p'].astype(float) @ linear.T + matrix[:3, 3]).astype('<f4')
        normals = verts['n'].astype(float) @ normal_matrix.T
        length = np.linalg.norm(normals, axis=1, keepdims=True)
        verts['n'] = (normals / np.where(length > 1e-12, length, 1.0)).astype('<f4')
        mesh.verts = bytearray(verts.tobytes())
        return mesh

    return new_center, float(radius) * scale, generate


def main():
    if len(sys.argv) != 2:
        sys.exit(__doc__)
    job = json.loads(Path(sys.argv[1]).read_text())
    sys.path.insert(0, job['vera_tools'])
    try:
        import numpy as np
        from asset_import import import_scene
        from asset_pack import Mesh, pack
    except ImportError as exc:
        sys.exit(f'{exc}. Install the packages in Vera\'s tools/asset-requirements.txt')

    tiles, actors, layout = [], [], []
    for model in job['models']:
        source = Path(model['source'])
        try:
            model_tiles, model_actors = import_scene(source)
        except (ValueError, KeyError, IndexError, OSError) as exc:
            sys.exit(f'{source}: {exc}')
        matrix = np.asarray(model['matrix'], dtype=float).reshape(4, 4)
        if not np.allclose(matrix, np.eye(4)):
            model_tiles = [placed(tile, matrix, np, Mesh) for tile in model_tiles]
        layout.append({'tiles': len(model_tiles), 'actors': len(model_actors), 'first_actor': len(actors)})
        tiles.extend(model_tiles)
        actors.extend(model_actors)

    output = Path(job['output'])
    pack(output, tiles, actors=actors)
    Path(job['result']).write_text(json.dumps({'models': layout, 'tiles': len(tiles), 'actors': len(actors)}))
    print(f'{output}: {len(job["models"])} models, {len(tiles)} static tiles, {len(actors)} actors, '
          f'{output.stat().st_size:,} bytes')


if __name__ == '__main__':
    main()
