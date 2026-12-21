"""Run XBoing scenarios and retain enough information to replay a failure."""

import argparse
import json
import subprocess
import tempfile
import time
from contextlib import suppress
from dataclasses import asdict, dataclass
from pathlib import Path

from game_session import Window, child, desktop, isolated_env

OUTPUT = Path("build/automation")
REFERENCES = Path("tests/golden/automation")


@dataclass(frozen=True)
class Scenario:
    seed: int
    move: int

    def __post_init__(self) -> None:
        if type(self.seed) is not int or not 0 <= self.seed <= 65535:
            raise ValueError("invalid seed")
        if type(self.move) is not int or not 1 <= abs(self.move) <= 100:
            raise ValueError("invalid signed paddle duration")

    def drive(self, build: Path, env: dict[str, str], out: Path) -> list[str]:
        command = [
            str(build / "tests/test_replay_gameplay"),
            "--scenario",
            str(self.seed),
            str(self.move),
        ]
        with (out / "driver.log").open("w") as log:
            subprocess.run(
                command,
                cwd=env["HOME"],
                env=env,
                stdout=log,
                stderr=log,
                timeout=20,
                check=True,
            )
        steps = [
            line
            for line in (out / "driver.log").read_text().splitlines()
            if line.startswith(("START ", "PAUSE ", "BALL ", "SAVE ", "LOAD "))
        ]
        start, paused, ball, saved, loaded = steps
        if not ball.startswith("BALL "):
            raise AssertionError(f"missing ball launch: {steps}")
        _, origin, level, lives = start.split()
        position = int(paused.split()[1])
        if (level, lives) != ("1", "3") or (position - int(origin)) * self.move <= 0:
            raise AssertionError(f"unexpected start or paddle motion: {steps}")
        if (
            saved != f"SAVE {position} {self.seed}"
            or loaded != f"LOAD {position} {self.seed}"
        ):
            raise AssertionError(f"save did not round-trip: {steps}")
        return steps


def wait_message(
    window: Window, name: str, geometry: str, paused: str, match: bool
) -> None:
    deadline = time.monotonic() + 5
    while (window.region(name, geometry) == paused) != match:
        if time.monotonic() >= deadline:
            raise AssertionError(f"pause message did not redraw: {name}")
        time.sleep(0.05)


def check_pause(window: Window) -> None:
    # The message area on the 1280x1024 virtual screen excludes the animated playfield.
    message = "260x58+35+924"
    restored = window.region("restored", message)
    window.key("p")
    window.expect_region("paused", message, REFERENCES / "paused.png")
    paused = window.region("paused", message)
    if paused == restored:
        raise AssertionError("pause message already present before pause")
    window.key("p")
    wait_message(window, "resumed", message, paused, False)
    window.key("p")
    wait_message(window, "paused-again", message, paused, True)
    window.key("p")


def launch(build: Path, env: dict[str, str], out: Path, load: bool) -> None:
    args = [str(build / "xboing"), "-keys"] + (["-load"] if load else [])
    log = out / "game.log"
    with desktop(env, out) as display, child(args, display, log) as process:
        window = Window(process, display, out)
        try:
            if load:
                check_pause(window)
            else:
                window.expect_region(
                    "startup", "215x120+300+5", REFERENCES / "startup.png"
                )
            window.key("q")
            window.expect_region("quit", "336x32+232+435", REFERENCES / "quit.png")
            window.key("y")
            window.key("Return")
            if process.wait(timeout=8) != 0 or "-load failed" in log.read_text():
                raise RuntimeError("game launch, restore or quit failed")
        except Exception:
            if process.poll() is None:
                with suppress(
                    OSError, RuntimeError, subprocess.SubprocessError, ValueError
                ):
                    window.capture("failure")
            raise


def check_evidence_root() -> None:
    if OUTPUT.parent.is_symlink() or OUTPUT.is_symlink():
        raise ValueError("build and build/automation must not be symbolic links")


def exercise(
    build: Path, mode: str, case: Scenario, expected: list[str] | None = None
) -> list[str]:
    check_evidence_root()
    OUTPUT.mkdir(parents=True, exist_ok=True)
    out = Path(tempfile.mkdtemp(prefix=f"{mode}-", dir=OUTPUT))
    record = dict(version=1, mode=mode, **asdict(case))
    if expected is not None:
        record["steps"] = expected
    trace = out / "scenario.json"
    trace.write_text(json.dumps(record) + "\n")
    print(f"{mode}: {out}", flush=True)
    try:
        with tempfile.TemporaryDirectory() as home:
            env = isolated_env(Path(home).resolve())
            steps = [] if mode == "smoke" else case.drive(build, env, out)
            if expected is not None and steps != expected:
                raise AssertionError(
                    f"replay diverged: expected {expected}, got {steps}"
                )
            record["steps"] = steps
            trace.write_text(json.dumps(record) + "\n")
            if mode != "properties":
                if mode == "gameplay":
                    (profile,) = Path(home).resolve().glob("scenario-data-*")
                    env["XDG_DATA_HOME"] = str(profile)
                launch(build, env, out, mode == "gameplay")
            return steps
    except Exception as error:
        (out / "failure.json").write_text(json.dumps({"error": str(error)}) + "\n")
        print(f"Reproduce: nix run .#replay -- {trace}", flush=True)
        raise


def replay(build: Path, path: Path) -> None:
    check_evidence_root()
    # Select an existing recording from the evidence directory. Never open a
    # caller-supplied path or follow links to a different profile.
    for trace in OUTPUT.glob("*/scenario.json"):
        if (
            trace.absolute() == path.absolute()
            and not trace.parent.is_symlink()
            and not trace.is_symlink()
        ):
            break
    else:
        raise ValueError("expected build/automation/<run>/scenario.json")
    if not trace.is_file() or trace.stat().st_size > 4096:
        raise ValueError("expected a small scenario JSON file")
    data = json.loads(trace.read_text())
    if (
        not isinstance(data, dict)
        or set(data) - {"version", "mode", "seed", "move", "steps"}
        or not {"seed", "move"} <= data.keys()
        or type(data.get("version")) is not int
        or data.get("version") != 1
        or data.get("mode") not in ("smoke", "gameplay", "properties")
        or not isinstance(data.get("steps", []), list)
        or not all(isinstance(line, str) for line in data.get("steps", []))
    ):
        raise ValueError("invalid scenario")
    exercise(
        build, data["mode"], Scenario(data["seed"], data["move"]), data.get("steps")
    )


def properties(build: Path) -> None:
    from hypothesis import given, settings, strategies as st

    @settings(max_examples=16, deadline=None, derandomize=True, database=None)
    @given(st.integers(0, 65535), st.integers(1, 100), st.booleans())
    def round_trip(seed: int, duration: int, left: bool) -> None:
        exercise(build, "properties", Scenario(seed, -duration if left else duration))

    round_trip()


def main() -> None:
    parser = argparse.ArgumentParser()
    parser.add_argument("build", type=Path)
    parser.add_argument(
        "mode", choices=["smoke", "gameplay", "properties", "stress", "replay"]
    )
    parser.add_argument("trace", nargs="?", type=Path)
    args = parser.parse_args()
    build = args.build.resolve()
    if args.mode == "replay" and args.trace:
        replay(build, args.trace)
    elif args.trace or args.mode == "replay":
        parser.error("only replay takes a scenario JSON file")
    elif args.mode == "properties":
        properties(build)
    elif args.mode == "stress":
        previous = None
        for _ in range(5):
            previous = exercise(build, "gameplay", Scenario(42, -20), previous)
    else:
        exercise(build, args.mode, Scenario(42, -20))


if __name__ == "__main__":
    main()
