"""Emit Linux scanner commands for every tracked C file in the X11 archive."""

import json
from pathlib import Path
import shlex
import subprocess


def compile_flags(flags, name):
    if name.startswith("audio/"):
        # SGI's <audio.h> is an SDK header, distinct from "include/audio.h".
        flags = [
            "-iquote./include" if flag == "-I./include" else flag for flag in flags
        ]
        flags = [flag for flag in flags if not flag.startswith("-DAUDIO_FILE=")]
        flags.append(f'-DAUDIO_FILE="{name}"')
    return [*flags, "-c", name]


def archive_commands():
    archive = Path(__file__).resolve().parents[1] / "original"
    # Read the real flags without generating version.c, audio.c or objects.
    recipe = subprocess.check_output(
        ["make", "--no-print-directory", "-Bn", "main.o", "CC=gcc"],
        cwd=archive,
        text=True,
    )
    command = shlex.split(recipe)
    if command[:1] != ["gcc"] or command[-4:] != ["-c", "main.c", "-o", "main.o"]:
        raise ValueError("Unexpected archive compile recipe")
    headers = archive.parent / "build/sonar/headers"
    flags = [
        "/usr/bin/gcc",
        *command[1:-4],
        "-std=gnu17",
        "-iquote.",
        "-isystem",
        str(headers),
        "-isystem",
        str(headers / "X11"),
    ]
    # The normal build links only one audio backend. Analyze all alternatives
    # and the standalone test programs, without counting generated aliases.
    files = subprocess.check_output(
        ["git", "ls-files", "-z", "*.c"], cwd=archive, text=True
    ).split("\0")
    return [
        {
            "directory": str(archive),
            "file": name,
            "arguments": compile_flags(flags, name),
        }
        for name in files
        if name
    ]


if __name__ == "__main__":
    print(json.dumps(archive_commands()))
