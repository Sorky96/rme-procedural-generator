"""Process lifecycle shared by the private G1 RME runners."""

import subprocess


def build_probe(command, repo, output):
    try:
        subprocess.run(command, cwd=repo, check=True)
    except subprocess.CalledProcessError as error:
        raise SystemExit(f"Probe build failed (exit {error.returncode}). See {output / 'build.log'}.") from None


def wait_for_probe(process, timeout, output):
    try:
        return process.wait(timeout=timeout)
    except subprocess.TimeoutExpired:
        process.kill()
        process.wait()
        raise SystemExit(
            f"Probe timed out after {timeout} s. Killed RME (PID {process.pid}). See logs in {output}."
        ) from None


def read_report(path, code):
    if not path.is_file():
        raise SystemExit(f"RME exited with code {code} without writing {path}. See logs in {path.parent.parent}.")
    return path.read_text(encoding="utf-8")
