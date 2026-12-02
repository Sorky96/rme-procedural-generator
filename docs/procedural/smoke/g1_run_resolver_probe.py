"""Run the real loaded-client G1 resolver in a new private RME profile. No map files are opened."""
import argparse
import hashlib
import json
import os
from pathlib import Path
import re
import shutil
import subprocess
import sys

sys.path.insert(0, str(Path(__file__).resolve().parent))
from g1_probe_process import build_probe, read_report, wait_for_probe

parser = argparse.ArgumentParser(description=__doc__)
parser.add_argument('--preview', action='store_true', help='Run the owned sandbox/diff probe instead of resolver-only checks')
parser.add_argument('--surface', action='store_true', help='Run the surface v2 resolver and border probe')
parser.add_argument('--series', action='store_true', help='Run I52 production candidate dialog selection/Place/Undo/Redo')
parser.add_argument('--learn', action='store_true', help='Run I56 open map learning and generator Place/Undo/Redo')
parser.add_argument('--commit', action='store_true', help='Include atomic terrain history assertions; no GUI preview or G1 E2E claim')
parser.add_argument('--capacity', type=int, choices=(500, 1000, 2000), help='Opt-in large synthetic multi-floor Preview/Place/Undo/Redo probe')
parser.add_argument('--visible', action='store_true', help='Show the private GUI normally for editor/selection tests requiring focus')
for name in ('output', 'profile_data', 'config'):
    parser.add_argument(name, type=lambda value: Path(value).resolve())
args = parser.parse_args()
if args.learn and (args.capacity or args.commit or args.preview or args.surface or args.series):
    parser.error('--learn runs independently of the other probes')
if args.capacity and (args.commit or args.preview or args.surface or args.series):
    parser.error('--capacity runs independently of the other probes')
if args.series and (args.commit or args.preview or args.surface):
    parser.error('--series runs independently of the other probes')
if args.commit:
    args.preview = True
repo = Path(__file__).resolve().parents[3]
if not (args.output.is_relative_to(repo / 'local-data/procedural-smoke') or args.output.is_relative_to(repo / 'scratchpad')):
    parser.error('A private output inside local-data/procedural-smoke or scratchpad is required')
args.output.mkdir(parents=True, exist_ok=False)
build_probe([sys.executable, str(Path(__file__).with_name('g1_build_input_probe.py')),
              str(args.output), '--source', str(repo / ('tests/test_procedural_learning_dialog.cpp' if args.learn else 'tests/test_procedural_candidate_dialog.cpp' if args.series else 'tests/test_procedural_capacity.cpp' if args.capacity else 'tests/test_procedural_preview.cpp' if args.preview else 'tests/test_procedural_surface_resolver.cpp' if args.surface else 'tests/test_procedural_resolver.cpp')),
                '--application-entry'], repo, args.output)
run = args.output / 'run'
data = run / 'data'
data.mkdir(parents=True)
if args.series:
    profiles = Path('C:/repo/remeres-map-editor-redux-master/local-data/procedural-smoke/g4-profiles/10.98-v10')
    for name in ('m06', 'm19'):
        shutil.copy2(profiles / f'{name}.profile', run / f'{name}.profile')
source_files = [args.profile_data / 'clients.toml', args.profile_data / 'menubar.xml']
source_files += [path for path in (args.profile_data / '1098').rglob('*') if path.is_file()]
original = {str(path): hashlib.sha256(path.read_bytes()).hexdigest() for path in source_files}
shutil.copytree(args.profile_data / '1098', data / '1098')
for path in source_files[:2]:
    shutil.copy2(path, data / path.name)
config = args.config.read_text(encoding='utf-8')
config = re.sub(r'^recent_edited_map_path = .*?$', "recent_edited_map_path = ''", config, flags=re.M)
config = re.sub(r'^recent_files = \[[\s\S]*?^\]', 'recent_files = []', config, flags=re.M)
settings = {
    'data_directory': "'" + data.as_posix() + "/'", 'use_custom_data_directory': '1',
    'indirectory_installation': '1', 'only_one_instance': 'false', 'welcome_dialog': 'false',
    'use_updater': 'false', 'goto_website_on_boot': 'false',
}
for key, value in settings.items():
    config, count = re.subn(r'^' + key + r' = .*?$', key + ' = ' + value, config, flags=re.M)
    if count != 1:
        raise RuntimeError('Expected one private setting: ' + key)
(run / 'config.toml').write_text(config, encoding='utf-8')
(run / '.g1-resolver-probe').write_text('Private synthetic map, no map file input', encoding='utf-8')
if args.capacity:
    (run / 'capacity-side.txt').write_text(str(args.capacity), encoding='utf-8')
shutil.copytree(repo / 'build-ninja/assets', args.output / 'assets')
env = os.environ.copy()
env['PATH'] = str(repo / 'build-ninja') + os.pathsep + env.get('PATH', '')
startup = subprocess.STARTUPINFO()
startup.dwFlags |= subprocess.STARTF_USESHOWWINDOW
startup.wShowWindow = 1 if args.visible else 0
with (args.output / 'stdout.log').open('w', encoding='utf-8') as stdout, \
        (args.output / 'stderr.log').open('w', encoding='utf-8') as stderr:
    process = subprocess.Popen([str(args.output / 'snapshot_probe.exe')], cwd=run, env=env,
                               stdout=stdout, stderr=stderr, startupinfo=startup)
    (args.output / 'probe-pid.txt').write_text(str(process.pid), encoding='utf-8')
    code = wait_for_probe(process, 1800 if args.surface or args.capacity or args.series or args.learn else 180, args.output)
report = read_report(run / 'resolver-probe.log', code)
unchanged = all(hashlib.sha256(Path(path).read_bytes()).hexdigest() == value for path, value in original.items())
stderr_empty = (args.output / 'stderr.log').stat().st_size == 0
stderr_lines = [line for line in (args.output / 'stderr.log').read_text(encoding='utf-8', errors='replace').splitlines() if line.strip()]
# Match the full suite's existing tolerance for hidden-window wx SetFocus warnings.
capacity_stderr_ok = bool(args.capacity or args.series or args.learn) and all("'SetFocus' failed" in line for line in stderr_lines)
passed = code == 0 and unchanged and (stderr_empty or capacity_stderr_ok) and ('LEARNING_DIALOG_PASS\n' if args.learn else 'CANDIDATE_DIALOG_PASS\n' if args.series else 'CAPACITY_PASS\n' if args.capacity else 'PREVIEW_PASS\n' if args.preview else 'RESOLVER_PASS\n') in report and 'FAILED\t' not in report
if args.commit:
    passed = passed and all(marker in report for marker in (
        'TERRAIN_RESERVATION_FAILURES_PASS\t', 'TERRAIN_COMMIT_FAILURES_PASS\t', 'TERRAIN_SURFACE_HISTORY_FAILURES_PASS\t',
        'TERRAIN_COMMIT_SIZE_PASS\t100\t', 'TERRAIN_COMMIT_SIZE_PASS\t500\t', 'TERRAIN_SELECTED_COMMIT_PASS\t'))
verification = {'passed': passed, 'exit_code': code, 'input_assets_unchanged': unchanged,
                'scope': ('real loaded-client open-map learning, local save, normal offer, I54 feedback and Place/Undo/Redo; synthetic maps, automated controls, no manual visual/keyboard claim' if args.learn else
                          'real loaded-client production dialog controls/handlers, candidate selection and Place/Undo/Redo; synthetic maps, automated events, no manual visual/keyboard claim' if args.series else
                          'real loaded-client capacity preparation and Place/Undo/Redo with production dialog budgets; synthetic empty map, no native dialog interaction' if args.capacity else
                          'real loaded-client owned preview and atomic Commit/Undo/Redo core; no GUI preview/Commit wiring or G1 E2E' if args.commit else
                          'real loaded-client owned DrawOperations sandbox/diff; no commit/GUI-preview or G1 E2E' if args.preview else
                          'real loaded-client Surface v2 preparation, validation, Place/Undo/Redo and automated generator dialog cases on synthetic maps' if args.surface else
                          'real loaded-client placements at 100x100/500x500; no drawing/commit or G1 E2E'),
                'report': report, 'source_assets': original,
                'stderr_empty': stderr_empty}
if args.capacity:
    verification['capacity_side'] = args.capacity
    verification['known_focus_warnings'] = sum("'SetFocus' failed" in line for line in stderr_lines)
(args.output / 'verification.json').write_text(json.dumps(verification, indent=2), encoding='utf-8')
print(json.dumps({key: value for key, value in verification.items() if key != 'source_assets'}, indent=2))
if not passed:
    raise SystemExit(f'Resolver probe failed (RME exit {code}). See {args.output / "verification.json"} and stderr.log.')
