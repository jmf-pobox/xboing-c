"""Private Linux desktop and bounded child processes for game tests."""

import os
import secrets
import select
import subprocess
import time
from collections.abc import Iterator
from contextlib import contextmanager
from pathlib import Path


@contextmanager
def child(
    command: list[str], env: dict[str, str], log: Path, pass_fds: tuple[int, ...] = ()
) -> Iterator[subprocess.Popen]:
    with log.open("ab") as output:
        process = subprocess.Popen(
            command,
            env=env,
            pass_fds=pass_fds,
            stdin=subprocess.DEVNULL,
            stdout=output,
            stderr=subprocess.STDOUT,
        )
        try:
            yield process
        finally:
            if process.poll() is None:
                process.terminate()
                try:
                    process.wait(timeout=3)
                except subprocess.TimeoutExpired:
                    process.kill()
                    process.wait(timeout=3)


def isolated_env(home: Path) -> dict[str, str]:
    share = home / "share"
    share.mkdir()
    (share / "xboing").symlink_to(Path("assets").resolve(), target_is_directory=True)
    return dict(
        PATH=os.environ["PATH"],
        HOME=str(home),
        XDG_DATA_HOME=str(home),
        XDG_CONFIG_HOME=str(home),
        XDG_CACHE_HOME=str(home),
        XDG_DATA_DIRS=str(share),
        XBOING_LEVELS_DIR=str(Path("levels").resolve()),
        XBOING_SOUND_DIR=str(Path("sounds").resolve()),
        TMPDIR=str(home),
        SDL_AUDIODRIVER="dummy",
        SDL_VIDEODRIVER="dummy",
        LC_ALL="C",
    )


@contextmanager
def desktop(env: dict[str, str], out: Path) -> Iterator[dict[str, str]]:
    """Use only the display number allocated by this Xvfb, never the caller's."""
    authority = Path(env["HOME"]) / ".Xauthority"
    authority.touch(mode=0o600, exist_ok=False)
    env = env | {"XAUTHORITY": str(authority)}
    cookie = secrets.token_hex(16)

    def authorize(display: str) -> None:
        subprocess.run(
            ["xauth", "-q"],
            input=f"add {display} . {cookie}\n",
            env=env,
            text=True,
            check=True,
            timeout=5,
        )

    # Xvfb reads the cookie before assigning a number. Clients need that number.
    authorize(":0")
    reader, writer = os.pipe()
    with os.fdopen(reader, "rb") as ready, os.fdopen(writer, "wb") as signal:
        args = [
            "Xvfb",
            "-auth",
            str(authority),
            "-displayfd",
            str(writer),
            "-nolisten",
            "tcp",
            "-screen",
            "0",
            "1280x1024x24",
        ]
        with child(args, env, out / "display.log", (writer,)) as server:
            signal.close()
            if not select.select([ready], [], [], 10)[0]:
                raise TimeoutError("Xvfb startup")
            number = os.read(reader, 32).strip()
            if not number.isdigit() or server.poll() is not None:
                raise RuntimeError("Xvfb failed to allocate a display")
            display = f":{int(number)}"
            authorize(display)
            yield env | dict(
                DISPLAY=display,
                SDL_VIDEODRIVER="x11",
                SDL_RENDER_DRIVER="software",
                LIBGL_ALWAYS_SOFTWARE="1",
            )


class Window:
    def __init__(self, process: subprocess.Popen, env: dict[str, str], out: Path):
        self.env, self.out, self.process = env, out, process
        self.wid = self.tool(
            "xdotool", "search", "--sync", "--onlyvisible", "--pid", str(process.pid)
        ).splitlines()[0]
        self.tool("xdotool", "windowfocus", "--sync", self.wid)

    def tool(self, *args: str) -> str:
        if self.process.poll() is not None:
            raise RuntimeError(f"game exited early: {self.process.returncode}")
        return subprocess.check_output(
            args, env=self.env, timeout=10, text=True
        ).strip()

    def key(self, key: str) -> None:
        if self.tool("xdotool", "getwindowfocus") != self.wid:
            raise RuntimeError("game window lost focus")
        self.tool("xdotool", "key", "--delay", "100", key)

    def region(self, name: str, geometry: str) -> str:
        image = self.capture(name)
        return self.tool(
            "magick", str(image), "-crop", geometry, "+repage", "-format", "%#", "info:"
        )

    def expect_region(self, name: str, geometry: str, reference: Path) -> None:
        deadline = time.monotonic() + 5
        while True:
            image = self.capture(name)
            # Ignore small intensity changes and allow sparse background stars.
            fraction = float(
                self.tool(
                    "magick",
                    str(image),
                    "-crop",
                    geometry,
                    "+repage",
                    str(reference),
                    "-compose",
                    "difference",
                    "-composite",
                    "-colorspace",
                    "Gray",
                    "-threshold",
                    "8%",
                    "-write",
                    str(self.out / f"{name}-diff.png"),
                    "-format",
                    "%[fx:mean]",
                    "info:",
                )
            )
            if fraction <= 0.01:
                return
            if time.monotonic() >= deadline:
                raise AssertionError(
                    f"{name}: {fraction:.2%} of region differs from {reference}"
                )
            time.sleep(0.05)

    def capture(self, name: str) -> Path:
        path = self.out / f"{name}.png"
        deadline = time.monotonic() + 8
        while True:
            with path.open("wb") as output:
                subprocess.run(
                    ["make", "--no-print-directory", "capture-window"],
                    env=self.env | {"XBOING_WINDOW_ID": self.wid},
                    stdout=output,
                    check=True,
                    timeout=10,
                )
            if int(self.tool("magick", str(path), "-format", "%k", "info:")) > 8:
                return path
            if time.monotonic() >= deadline:
                raise TimeoutError(f"blank frame: {name}")
            time.sleep(0.05)
