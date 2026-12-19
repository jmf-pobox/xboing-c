"""Validate developer tool paths before opening files or running captures."""

from pathlib import Path

REPO_ROOT = Path(__file__).resolve().parents[1]


def project_path(value, *suffixes):
    path = (REPO_ROOT / value).resolve()
    if not path.is_relative_to(REPO_ROOT) or '.git' in path.parts:
        raise ValueError(f'Expected a file inside the project: {value}')
    if suffixes and path.suffix.lower() not in suffixes:
        raise ValueError(f'Expected {" or ".join(suffixes)}: {value}')
    if suffixes and path.exists() and not path.is_file():
        raise ValueError(f'Expected a regular file: {value}')
    return path
