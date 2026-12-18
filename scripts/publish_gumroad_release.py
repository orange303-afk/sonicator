#!/usr/bin/env python3
"""Publish Sonicator release installers to Gumroad cleanly and idempotently.

Targets Sonicator - Intelligent Sample Explorer (QuzwhvY61TR63Hgia8YyZg==),
replaces the 5 platform installers cleanly on rich content page
xNwfoHa_KK4PEPoYxP6juQ==, and preserves sonicator-manual.pdf unless a new
manual PDF is provided in --assets-dir.
"""

from __future__ import annotations

import argparse
import copy
import json
import os
from pathlib import Path
import re
import subprocess
import sys
import tempfile
import urllib.parse
import uuid

DEFAULT_PRODUCT_ID = "QuzwhvY61TR63Hgia8YyZg=="
DEFAULT_PAGE_ID = "xNwfoHa_KK4PEPoYxP6juQ=="
MANUAL_FILENAME = "sonicator-manual.pdf"
VERSION_RE = re.compile(r"^\d+\.\d+\.\d+([.-][A-Za-z0-9.]+)?$")


def expected_installers(version: str) -> list[tuple[str, str]]:
    """Return ordered (filename, display_name) pairs for Sonicator installers."""
    names = [
        f"SONICATOR-{version}-macOS-universal.pkg",
        f"SONICATOR-{version}-macOS-x86_64-10.15.pkg",
        f"SONICATOR-{version}-Windows-x64.msi",
        f"SONICATOR-{version}-Linux-amd64.deb",
        f"SONICATOR-{version}-Linux-x86_64.AppImage",
    ]
    return [(n, n) for n in names]


def run_gumroad(args: list[str]) -> str:
    """Invoke the gumroad CLI in non-interactive mode and return stdout."""
    cmd = ["gumroad", *args, "--non-interactive"]
    proc = subprocess.run(cmd, capture_output=True, text=True, encoding="utf-8")
    if proc.returncode != 0:
        raise RuntimeError(
            f"Command {' '.join(cmd)} failed with exit code {proc.returncode}:\n"
            f"STDOUT:\n{proc.stdout.strip()}\nSTDERR:\n{proc.stderr.strip()}"
        )
    return proc.stdout


def parse_json_output(raw: str, context: str) -> object:
    """Parse JSON from CLI output, raising a contextual error on failure."""
    try:
        return json.loads(raw)
    except json.JSONDecodeError as exc:
        raise RuntimeError(f"Failed to parse JSON from {context}: {exc}\nRaw:\n{raw[:1000]}") from exc


def find_target_page(pages: list[dict], page_id: str) -> dict:
    """Find the target rich-content page dict inside the content array."""
    for page in pages:
        if page.get("page_id") == page_id or page.get("id") == page_id:
            return page
    available = [(p.get("id"), p.get("page_id"), p.get("title")) for p in pages]
    raise RuntimeError(f"Rich content page {page_id!r} not found. Available pages: {available}")


def extract_product_files(product_payload: object) -> list[dict]:
    """Extract product.files list from gumroad products view/update JSON."""
    if not isinstance(product_payload, dict):
        raise RuntimeError(f"Unexpected product payload type: {type(product_payload).__name__}")
    product = product_payload.get("product", product_payload)
    files = product.get("files")
    if not isinstance(files, list):
        raise RuntimeError("Product JSON does not contain a 'files' list")
    return files


def file_tail(entry: dict) -> str:
    """Return URL basename or fallback name for a Gumroad file entry."""
    url_path = urllib.parse.urlparse(str(entry.get("url") or "")).path
    tail = url_path.rsplit("/", 1)[-1]
    return tail or str(entry.get("name") or "")


def is_installer_entry(entry: dict | None) -> bool:
    """Return True if a Gumroad file entry is a SONICATOR installer."""
    if not entry:
        return False
    tail = file_tail(entry)
    name = str(entry.get("name") or "")
    return tail.startswith("SONICATOR-") or name.startswith("SONICATOR-")


def is_manual_entry(entry: dict | None) -> bool:
    """Return True if a Gumroad file entry is sonicator-manual.pdf."""
    if not entry:
        return False
    tail = file_tail(entry)
    name = str(entry.get("name") or "")
    return tail == MANUAL_FILENAME or name in {MANUAL_FILENAME, "sonicator-manual"}


def has_published_version(
    page: dict,
    version: str,
    files_by_id: dict[str, dict],
) -> tuple[bool, list[str]]:
    """Return (already_published, embedded_filenames) for Sonicator version."""
    expected_names = {fname for fname, _ in expected_installers(version)}
    embedded_names: list[str] = []
    for node in (page.get("description") or {}).get("content") or []:
        if node.get("type") != "fileEmbed":
            continue
        fid = str((node.get("attrs") or {}).get("id") or "")
        entry = files_by_id.get(fid)
        if entry:
            embedded_names.append(file_tail(entry))
    return expected_names.issubset(set(embedded_names)), embedded_names


def write_github_output(key: str, value: str) -> None:
    """Append key=value to GITHUB_OUTPUT when running inside GitHub Actions."""
    output_path = os.environ.get("GITHUB_OUTPUT")
    if not output_path:
        return
    with open(output_path, "a", encoding="utf-8", newline="\n") as fh:
        fh.write(f"{key}={value}\n")


def match_uploaded_files(new_files: list[dict], assets: list[tuple[str, str]]) -> list[str]:
    """Map each expected (filename, display_name) to its newly uploaded file ID."""
    ordered_ids: list[str] = []
    used_ids: set[str] = set()

    for filename, display_name in assets:
        matches: list[dict] = []
        for entry in new_files:
            file_id = entry.get("id")
            if not file_id or file_id in used_ids:
                continue
            url_path = urllib.parse.urlparse(str(entry.get("url") or "")).path
            if url_path.endswith("/" + filename) or entry.get("name") == display_name:
                matches.append(entry)

        if not matches:
            available = [{"id": f.get("id"), "name": f.get("name"), "tail": file_tail(f)} for f in new_files]
            raise RuntimeError(
                f"Could not match newly uploaded file for {filename!r}. New files returned: {json.dumps(available)}"
            )

        chosen_id = str(matches[-1]["id"])
        used_ids.add(chosen_id)
        ordered_ids.append(chosen_id)

    return ordered_ids


def build_updated_content(
    pages: list[dict],
    page_id: str,
    ordered_installer_ids: list[str],
    manual_file_id: str | None,
    files_by_id: dict[str, dict],
) -> list[dict]:
    """Return a deep-copied pages payload with Sonicator installers updated."""
    if len(ordered_installer_ids) != 5:
        raise ValueError(f"Expected 5 installer file IDs, got {len(ordered_installer_ids)}")

    updated_pages = copy.deepcopy(pages)
    page = find_target_page(updated_pages, page_id)
    description = page.setdefault("description", {"type": "doc", "content": []})
    old_nodes: list[dict] = list(description.get("content") or [])

    new_id_set = set(ordered_installer_ids)
    if manual_file_id:
        new_id_set.add(manual_file_id)

    root_embed_uids: dict[str, str] = {}
    preserved_manual_embed: dict | None = None

    for node in old_nodes:
        if node.get("type") != "fileEmbed":
            continue
        attrs = node.get("attrs") or {}
        fid = str(attrs.get("id") or "")
        uid = attrs.get("uid")
        if fid in new_id_set and isinstance(uid, str) and uid:
            root_embed_uids[fid] = uid
        if not manual_file_id and is_manual_entry(files_by_id.get(fid)) and preserved_manual_embed is None:
            preserved_manual_embed = copy.deepcopy(node)

    if manual_file_id:
        manual_embed = {
            "type": "fileEmbed",
            "attrs": {
                "id": manual_file_id,
                "uid": root_embed_uids.get(manual_file_id, str(uuid.uuid4())),
                "collapsed": False,
            },
        }
    elif preserved_manual_embed is not None:
        manual_embed = preserved_manual_embed
    else:
        raise RuntimeError(
            "Safety check failed: sonicator-manual.pdf was neither uploaded nor found on existing Gumroad page"
        )

    installer_embeds = [
        {
            "type": "fileEmbed",
            "attrs": {
                "id": fid,
                "uid": root_embed_uids.get(fid, str(uuid.uuid4())),
                "collapsed": False,
            },
        }
        for fid in ordered_installer_ids
    ]

    preserved_prefix: list[dict] = []
    for node in old_nodes:
        if node.get("type") == "fileEmbed":
            fid = str((node.get("attrs") or {}).get("id") or "")
            entry = files_by_id.get(fid)
            if fid in new_id_set or is_installer_entry(entry) or is_manual_entry(entry):
                continue
        preserved_prefix.append(node)

    if not preserved_prefix or preserved_prefix[0].get("type") != "paragraph":
        new_nodes = [{"type": "paragraph"}, *preserved_prefix, *installer_embeds, manual_embed]
    else:
        new_nodes = [*preserved_prefix, *installer_embeds, manual_embed]

    result_embeds = [n for n in new_nodes if n.get("type") == "fileEmbed"]
    result_ids = [(n.get("attrs") or {}).get("id") for n in result_embeds]
    expected_final_ids = [*ordered_installer_ids, (manual_embed.get("attrs") or {}).get("id")]
    if result_ids != expected_final_ids:
        raise RuntimeError(f"Safety check failed: expected embed IDs {expected_final_ids}, got {result_ids}")

    description["content"] = new_nodes
    return updated_pages


def validate_local_assets(assets_dir: Path, version: str) -> tuple[list[tuple[Path, str]], Path | None]:
    """Verify the 5 required installers exist and detect optional sonicator-manual.pdf."""
    installers = expected_installers(version)
    resolved: list[tuple[Path, str]] = []
    missing: list[str] = []

    for filename, display_name in installers:
        path = assets_dir / filename
        if not path.is_file() or path.stat().st_size == 0:
            missing.append(str(path))
        else:
            resolved.append((path, display_name))

    if missing:
        raise FileNotFoundError("Missing or empty Sonicator release assets:\n- " + "\n- ".join(missing))

    manual_path = assets_dir / MANUAL_FILENAME
    resolved_manual = manual_path if manual_path.is_file() and manual_path.stat().st_size > 0 else None
    return resolved, resolved_manual


def parse_args(argv: list[str]) -> argparse.Namespace:
    parser = argparse.ArgumentParser(description="Publish Sonicator installers to Gumroad.")
    parser.add_argument("--version", required=True, help="Release version (with or without leading 'v').")
    parser.add_argument("--assets-dir", help="Directory containing the Sonicator release assets.")
    parser.add_argument("--product-id", default=DEFAULT_PRODUCT_ID, help="Gumroad product ID.")
    parser.add_argument("--page-id", default=DEFAULT_PAGE_ID, help="Gumroad rich content page ID.")
    parser.add_argument("--force", action="store_true", help="Re-upload even if this version is already live.")
    parser.add_argument("--dry-run", action="store_true", help="Validate assets and transform without uploading.")
    parser.add_argument("--check-only", action="store_true", help="Only check if version is already published.")
    return parser.parse_args(argv)


def main(argv: list[str]) -> int:
    args = parse_args(argv)
    version = args.version.strip().lstrip("v")
    if not VERSION_RE.match(version):
        print(f"Invalid version {args.version!r}; expected X.Y.Z", file=sys.stderr)
        return 2

    if not args.check_only and not args.assets_dir:
        print("--assets-dir is required unless --check-only is set", file=sys.stderr)
        return 2

    pages_raw = run_gumroad(["products", "content", "get", args.product_id])
    pages = parse_json_output(pages_raw, "gumroad products content get")
    if not isinstance(pages, list):
        raise RuntimeError(f"Expected list from content get, got {type(pages).__name__}")
    target_page = find_target_page(pages, args.page_id)

    view_raw = run_gumroad(["products", "view", args.product_id, "--json"])
    view_payload = parse_json_output(view_raw, "gumroad products view")
    before_files = extract_product_files(view_payload)
    before_files_by_id = {str(f["id"]): f for f in before_files if f.get("id")}

    published, embedded_names = has_published_version(target_page, version, before_files_by_id)
    if args.check_only:
        write_github_output("already_published", "true" if published else "false")
        if published:
            print(f"Gumroad already has Sonicator {version} installers ({len(embedded_names)} embeds).")
        else:
            print(f"Gumroad does not yet have Sonicator {version}; current embeds: {embedded_names}")
        return 0

    if published and not args.force and not args.dry_run:
        write_github_output("already_published", "true")
        print(f"Gumroad already has Sonicator {version}; skipping.")
        return 0

    write_github_output("already_published", "false")
    resolved_installers, resolved_manual = validate_local_assets(Path(args.assets_dir), version)

    if args.dry_run:
        mock_ids = [f"dry-run-inst-{i + 1}" for i in range(len(resolved_installers))]
        mock_manual_id = "dry-run-manual" if resolved_manual else None
        simulated = build_updated_content(
            pages, args.page_id, mock_ids, mock_manual_id, before_files_by_id
        )
        embeds = [
            n for n in find_target_page(simulated, args.page_id)["description"]["content"] if n.get("type") == "fileEmbed"
        ]
        print(
            f"[DRY RUN] Verified {len(resolved_installers)} installers"
            f"{' + manual PDF' if resolved_manual else ' (preserving existing manual PDF)'} for Sonicator {version}."
        )
        print(f"[DRY RUN] Simulated {len(embeds)} fileEmbed nodes on page {args.page_id}.")
        return 0

    before_file_ids = set(before_files_by_id.keys())
    upload_pairs = list(resolved_installers)
    if resolved_manual is not None:
        upload_pairs.append((resolved_manual, MANUAL_FILENAME))

    update_args = ["products", "update", args.product_id, "--page", args.page_id, "--json"]
    for path, display_name in upload_pairs:
        update_args.extend(["--file", str(path), "--file-name", display_name])

    print(f"Uploading {len(upload_pairs)} assets for Sonicator {version} to Gumroad...")
    run_gumroad(update_args)

    after_raw = run_gumroad(["products", "view", args.product_id, "--json"])
    after_payload = parse_json_output(after_raw, "gumroad products view (after upload)")
    after_files = extract_product_files(after_payload)
    after_files_by_id = {str(f["id"]): f for f in after_files if f.get("id")}
    new_files = [f for f in after_files if str(f.get("id") or "") not in before_file_ids]

    expected_pairs = expected_installers(version)
    ordered_installer_ids = match_uploaded_files(new_files, expected_pairs)
    manual_file_id = (
        match_uploaded_files(new_files, [(MANUAL_FILENAME, MANUAL_FILENAME)])[0]
        if resolved_manual is not None
        else None
    )

    refetched_raw = run_gumroad(["products", "content", "get", args.product_id])
    refetched_pages = parse_json_output(refetched_raw, "gumroad products content get (post-upload)")
    if not isinstance(refetched_pages, list):
        raise RuntimeError(f"Expected list from post-upload content get, got {type(refetched_pages).__name__}")

    updated_pages = build_updated_content(
        refetched_pages, args.page_id, ordered_installer_ids, manual_file_id, after_files_by_id
    )

    with tempfile.NamedTemporaryFile(
        mode="w", suffix=".json", prefix="gumroad-content-", encoding="utf-8", delete=False
    ) as tmp:
        json.dump(updated_pages, tmp, indent=2)
        tmp.write("\n")
        tmp_path = Path(tmp.name)

    try:
        run_gumroad(["products", "content", "set", args.product_id, str(tmp_path), "--dry-run"])
        run_gumroad(["products", "content", "set", args.product_id, str(tmp_path), "--yes"])
    finally:
        tmp_path.unlink(missing_ok=True)

    verified_raw = run_gumroad(["products", "content", "get", args.product_id])
    verified_pages = parse_json_output(verified_raw, "gumroad products content get (verify)")
    if not isinstance(verified_pages, list):
        raise RuntimeError("Unexpected response from post-set verification")
    ok, final_names = has_published_version(
        find_target_page(verified_pages, args.page_id), version, after_files_by_id
    )
    if not ok:
        raise RuntimeError(f"Verification failed after content set: embeds={final_names}")

    print(f"Published Sonicator {version} to Gumroad: {final_names}")
    return 0


if __name__ == "__main__":
    raise SystemExit(main(sys.argv[1:]))
