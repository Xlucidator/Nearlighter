#!/usr/bin/env python3
"""Prepare external data and fixed references for the benchmark suite."""

from __future__ import annotations

import argparse
import shutil
import struct
import sys
import urllib.error
import urllib.request
import zipfile
from pathlib import Path
from typing import Any, Dict, List, Set

from utils import (
    display_project_path,
    EvaluationError,
    load_json,
    prepare_build,
    read_pfm,
    read_rgbe,
    render_command,
    resolve_project_path,
    run_logged,
    sha256,
    utc_text,
    validate_render_settings,
    write_json,
    write_pfm,
    write_ppm_preview,
)


CONFIG_PATH = resolve_project_path("benchmark/datasets.json")
LOGS_DIRECTORY = resolve_project_path("benchmark/data/logs")
BUNNY_SCENE = resolve_project_path("benchmark/scenes/stanford_bunny.json")


# ==================================================
# External Data
# ==================================================

def download(dataset: Dict[str, Any], force: bool) -> Path:
    '''Verified, cached, and atomically published external file.'''
    destination = resolve_project_path(dataset["download_path"])
    expected_hash = dataset["download_sha256"]
    if destination.is_file() and not force:
        if sha256(destination) != expected_hash:
            raise EvaluationError(
                f"Cached download has the wrong SHA-256: "
                f"'{display_project_path(destination)}'"
            )
        return destination

    destination.parent.mkdir(parents=True, exist_ok=True)
    temporary = destination.with_name(destination.name + ".tmp")
    request = urllib.request.Request(
        dataset["source_url"], headers={"User-Agent": "Nearlighter/0.1"}
    )
    print(f"Download: {dataset['source_url']}")
    try:
        with urllib.request.urlopen(request, timeout=60) as response:
            with temporary.open("wb") as output:
                shutil.copyfileobj(response, output)
    except (OSError, urllib.error.URLError) as error:
        temporary.unlink(missing_ok=True)
        raise EvaluationError(f"Benchmark download failed: {error}") from error
    if sha256(temporary) != expected_hash:
        temporary.unlink(missing_ok=True)
        raise EvaluationError("Downloaded benchmark file failed SHA-256 validation")
    temporary.replace(destination)
    return destination


def prepare_cornell(dataset: Dict[str, Any], force: bool) -> None:
    '''Official linear reference and its display-only preview.'''
    source = download(dataset, force)
    reference_path = resolve_project_path(dataset["reference_path"])
    preview_path = resolve_project_path(dataset["preview_path"])
    if reference_path.is_file() and not force:
        reference = read_pfm(reference_path)
    else:
        reference = read_rgbe(source)
        write_pfm(reference_path, reference)
    if (reference.width != dataset["expected_width"] or
            reference.height != dataset["expected_height"]):
        raise EvaluationError("Cornell reference dimensions are incorrect")
    if not preview_path.is_file() or force:
        write_ppm_preview(preview_path, reference)

    write_json(
        reference_path.parent / "manifest.json",
        {
            "schema_version": 1,
            "reference_id": reference_path.parent.name,
            "reference_kind": "official_synthetic",
            "created_at": utc_text(),
            "source": {
                "url": dataset["source_url"],
                "download_sha256": dataset["download_sha256"],
                "attribution": dataset["attribution"],
                "terms": dataset["terms"],
            },
            "image": {
                "path": reference_path.name,
                "sha256": sha256(reference_path),
                "width": reference.width,
                "height": reference.height,
                "conversion": "Radiance RGBE to linear RGB PFM",
            },
        },
    )
    print(f"Cornell GT: {display_project_path(reference_path)}")
    print(f"Preview:    {display_project_path(preview_path)}")


def largest_component(neighbors: List[Set[int]]) -> Set[int]:
    '''Keep the bunny surface and discard the detached tetrahedron.'''
    remaining = set(range(len(neighbors)))
    largest: Set[int] = set()
    while remaining:
        seed = remaining.pop()
        component = {seed}
        pending = [seed]
        while pending:
            found = neighbors[pending.pop()] & remaining
            remaining.difference_update(found)
            component.update(found)
            pending.extend(found)
        if len(component) > len(largest):
            largest = component
    return largest


def write_bunny_ply(archive_path: Path, dataset: Dict[str, Any], output: Path) -> None:
    '''Convert the pinned McGuire OBJ to a closed, position-only triangle mesh.'''
    vertices = []
    triangles = []
    neighbors: List[Set[int]] = []
    with zipfile.ZipFile(archive_path) as archive:
        with archive.open(dataset["archive_member"]) as source:
            for line in source:
                if line.startswith(b"v "):
                    x, y, z = map(float, line.split()[1:])
                    vertices.append((x, y, z))
                    neighbors.append(set())
                elif line.startswith(b"f "):
                    # UV seams and split normals do not split geometric vertices.
                    a, b, c = (int(token.split(b"/", 1)[0]) - 1 for token in line.split()[1:])
                    if min(a, b, c) < 0 or max(a, b, c) >= len(vertices):
                        raise EvaluationError("Bunny OBJ position index out of range")
                    triangles.append((a, b, c))
                    for u, v in ((a, b), (b, c), (c, a)):
                        if u == v or v in neighbors[u]:
                            raise EvaluationError("Bunny OBJ has a repeated or collapsed edge")
                        neighbors[u].add(v)

    # A closed, consistently wound surface traverses each edge once in each direction.
    if any(u not in neighbors[v] for u, row in enumerate(neighbors) for v in row):
        raise EvaluationError("Bunny OBJ has an open boundary")
    keep = largest_component(neighbors)
    indices = {old: new for new, old in enumerate(sorted(keep))}
    faces = [(indices[a], indices[b], indices[c]) for a, b, c in triangles if a in keep]
    if (len(indices) != dataset["expected_vertices"] or
            len(faces) != dataset["expected_triangles"]):
        raise EvaluationError("Stanford Bunny geometry counts are incorrect")

    # Preserve source vertex and face order so the PLY hash is reproducible.
    with output.open("wb") as stream:
        stream.write((
            "ply\nformat binary_little_endian 1.0\n"
            f"element vertex {len(indices)}\n"
            "property float x\nproperty float y\nproperty float z\n"
            f"element face {len(faces)}\n"
            "property list uchar int vertex_indices\nend_header\n"
        ).encode("ascii"))
        for old in indices:
            stream.write(struct.pack("<3f", *vertices[old]))
        for face in faces:
            stream.write(struct.pack("<B3i", 3, *face))


def prepare_bunny_mesh(dataset: Dict[str, Any], force: bool) -> Path:
    '''Verify both the upstream archive and the derived mesh, including cached files.'''
    archive_path = download(dataset, force)
    mesh_path = resolve_project_path(dataset["mesh_path"])
    if not mesh_path.is_file() or force:
        mesh_path.parent.mkdir(parents=True, exist_ok=True)
        temporary = mesh_path.with_name(mesh_path.name + ".tmp")
        try:
            write_bunny_ply(archive_path, dataset, temporary)
            if sha256(temporary) != dataset["mesh_sha256"]:
                raise EvaluationError("Converted Stanford Bunny failed SHA-256 validation")
            temporary.replace(mesh_path)
        except (OSError, KeyError, ValueError, zipfile.BadZipFile) as error:
            raise EvaluationError(f"Failed to convert Stanford Bunny: {error}") from error
        finally:
            temporary.unlink(missing_ok=True)
    elif sha256(mesh_path) != dataset["mesh_sha256"]:
        raise EvaluationError("Cached Stanford Bunny failed SHA-256 validation. Rerun with --force.")
    print(
        f"Stanford Bunny: {display_project_path(mesh_path)} "
        f"({dataset['expected_vertices']} vertices, {dataset['expected_triangles']} triangles)"
    )
    return mesh_path


# ==================================================
# Bunny Regression Reference
# ==================================================

def prepare_bunny_reference(
    dataset: Dict[str, Any], mesh_path: Path, force: bool,
    skip_build: bool
) -> None:
    '''High-SPP Nearlighter regression baseline for the closed bunny.'''
    reference_path = resolve_project_path(dataset["reference_path"])
    preview_path = resolve_project_path(dataset["preview_path"])
    settings = validate_render_settings(dataset["reference_render"])
    manifest_path = reference_path.parent / "manifest.json"
    scene_hash = sha256(BUNNY_SCENE)
    if reference_path.is_file() and preview_path.is_file() and not force:
        manifest = load_json(manifest_path)
        if (manifest.get("scene_sha256") != scene_hash or
                manifest.get("source_mesh", {}).get("sha256") != dataset["mesh_sha256"] or
                manifest.get("render_settings") != settings or
                manifest.get("image", {}).get("sha256") != sha256(reference_path)):
            raise EvaluationError("Cached Bunny reference does not match its inputs. Rerun with --force.")
        reference = read_pfm(reference_path)
        if (reference.width != settings["width"] or
                reference.height != settings["height"]):
            raise EvaluationError("Stanford Bunny reference dimensions are incorrect")
        print(f"Bunny reference: {display_project_path(reference_path)}")
        return

    executable = prepare_build(
        resolve_project_path("build/release"), "Release", LOGS_DIRECTORY,
        skip_build, True,
    )
    reference_path.parent.mkdir(parents=True, exist_ok=True)
    temporary_reference = reference_path.with_name(reference_path.name + ".tmp")
    temporary_preview = preview_path.with_name(preview_path.name + ".tmp")
    run_logged(
        render_command(
            executable, BUNNY_SCENE, settings,
            temporary_preview, temporary_reference, show_progress=True,
        ),
        LOGS_DIRECTORY / "stanford_bunny_reference.log",
    )
    reference = read_pfm(temporary_reference)
    if (reference.width != settings["width"] or
            reference.height != settings["height"]):
        raise EvaluationError(
            "Generated Stanford Bunny reference dimensions are incorrect"
        )
    temporary_reference.replace(reference_path)
    temporary_preview.replace(preview_path)
    write_json(
        manifest_path,
        {
            "schema_version": 1,
            "reference_id": reference_path.parent.name,
            "reference_kind": "nearlighter_regression_baseline",
            "created_at": utc_text(),
            "scene": display_project_path(BUNNY_SCENE),
            "scene_sha256": scene_hash,
            "source_mesh": {
                "path": display_project_path(mesh_path),
                "sha256": sha256(mesh_path),
                "url": dataset["source_url"],
                "download_sha256": dataset["download_sha256"],
                "archive_member": dataset["archive_member"],
                "conversion": "Largest closed OBJ component, position indices only, binary little-endian PLY",
                "attribution": dataset["attribution"],
                "terms": dataset["terms"],
                "terms_url": dataset["terms_url"],
            },
            "render_settings": settings,
            "image": {
                "path": reference_path.name,
                "sha256": sha256(reference_path),
            },
        },
    )
    print(f"Bunny reference: {display_project_path(reference_path)}")


# ==================================================
# Command-line Workflow
# ==================================================

def parse_arguments() -> argparse.Namespace:
    '''Benchmark preparation options.'''
    parser = argparse.ArgumentParser(
        description="Download benchmark data and prepare references."
    )
    parser.add_argument(
        "--skip-bunny-reference", action="store_true",
        help="download data without building the Nearlighter Bunny baseline",
    )
    parser.add_argument(
        "--skip-build", action="store_true",
        help="reuse the existing Release executable for the Bunny baseline",
    )
    parser.add_argument(
        "--force", action="store_true",
        help="redownload data and replace prepared references",
    )
    return parser.parse_args()


def main() -> int:
    '''Complete explicit benchmark preparation workflow.'''
    arguments = parse_arguments()
    datasets = load_json(CONFIG_PATH)["datasets"]
    prepare_cornell(datasets["cornell_box_synthetic"], arguments.force)
    bunny_dataset = datasets["stanford_bunny"]
    mesh_path = prepare_bunny_mesh(bunny_dataset, arguments.force)
    if not arguments.skip_bunny_reference:
        prepare_bunny_reference(
            bunny_dataset, mesh_path, arguments.force, arguments.skip_build
        )
    return 0


if __name__ == "__main__":
    try:
        sys.exit(main())
    except EvaluationError as error:
        print(f"ERROR: {error}", file=sys.stderr)
        sys.exit(1)
