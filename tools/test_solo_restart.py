"""Exercise native solo saves in separate headless processes."""

import argparse
import itertools
import os
from pathlib import Path
import subprocess
import tempfile


def run_case(executable: Path, compressed: bool, keep: bool) -> None:
    run_phases(executable, compressed, keep, "solo_death_survives_a_process_restart",
               ("write", "create", "successor", "revive", "verify", "resume"))


def run_tank_case(executable: Path, compressed: bool) -> None:
    run_phases(executable, compressed, False, "craft_tank_allocations_survive_a_process_restart",
               ("write", "resume", "verify"))


def run_phases(executable: Path, compressed: bool, keep: bool, fixture: str, phases: tuple) -> None:
    env = os.environ.copy()
    env["CDDA_REALTIME_PREVIEW"] = "1"
    for key, value in (("CDDA_TEST_SOLO_KEEP", keep),
                       ("CDDA_TEST_SOLO_COMPRESSED", compressed)):
        if value:
            env[key] = "1"
        else:
            env.pop(key, None)
    with tempfile.TemporaryDirectory(prefix="cdda-solo-restart-") as root:
        env["CDDA_TEST_SOLO_RESTART_DIR"] = root
        for phase in phases:
            print(f"compressed={compressed} keep={keep} phase={phase}", flush=True)
            env["CDDA_TEST_SOLO_RESTART_PHASE"] = phase
            result = subprocess.run(
                [str(executable), fixture,
                 "--rng-seed", "424242", "--drop-world", f"--user-dir={root}/"],
                cwd=Path(__file__).resolve().parents[1], env=env,
                stdout=subprocess.PIPE, stderr=subprocess.STDOUT, timeout=240,
            )
            log = result.stdout.decode("utf-8", errors="replace").replace("\r\n", "\n")
            print(log, flush=True)
            result.check_returncode()
            if "All tests passed" not in log:
                raise RuntimeError("The test executable did not run the restart fixture")


def main() -> None:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("test_executable", type=Path)
    parser.add_argument("--smoke", action="store_true", help="only plain saves with drops")
    parser.add_argument("--craft-tanks", action="store_true", help="test split tank collection instead of death")
    args = parser.parse_args()
    executable = args.test_executable.resolve(strict=True)
    if args.craft_tanks:
        run_tank_case(executable, False)
        if not args.smoke:
            run_tank_case(executable, True)
        return
    for compressed, keep in itertools.product((False, True), repeat=2):
        run_case(executable, compressed, keep)
        if args.smoke:
            break


if __name__ == "__main__":
    main()
