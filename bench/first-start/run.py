"""First start with Minecraft's own video settings against the launcher's, one game at a time.

python run.py --games GAMES --marrow RUNTIME --probe bench-probe.jar --work DIR --out raw.jsonl [--runs N] [--arms a,b]
GAMES is the launcher's `games` folder and RUNTIME one of its `runtimes/<version>`. DIR/saves/bench is the world.
"""
import argparse, csv, ctypes, json, os, pathlib, shutil, subprocess, time

# The same for every arm: no first-start questions, and no pause or 30 fps cap because nobody plays.
QUIET = 'onboardAccessibility:false\ntutorialStep:none\nnarrator:0\npauseOnLostFocus:false\ninactivityFpsLimit:"minimized"\nsoundCategory_master:0.0\n'
FULL = 'version:5141\nenableVsync:false\nmaxFps:260\ngraphicsPreset:"custom"\nrenderDistance:12\nsimulationDistance:10\nprioritizeChunkUpdates:1\nmaxAnisotropyBit:1\ntextureFiltering:1\ncloudRange:64\n'
LIGHT = 'version:5141\nenableVsync:false\nmaxFps:260\ngraphicsPreset:"fast"\n'
# The launcher's texts, from launcher/own_settings.blood, in the arms full and light.
ARMS = {
    'vanilla': 'version:5141\n',
    'vanilla-uncapped': 'version:5141\nenableVsync:false\nmaxFps:260\n',
    'full': FULL,
    'light': LIGHT,
}

def allowed(rules, os_name='windows'):
    ok = not rules
    for r in rules or []:
        if 'features' in r: return False
        o = r.get('os', {})
        if o.get('name', os_name) != os_name or 'arch' in o: continue
        rng = o.get('versionRange', {})
        if 'max' in rng: continue
        ok = r['action'] == 'allow'
    return ok

def words(args):
    for a in args:
        if isinstance(a, str): yield a
        elif allowed(a.get('rules')):
            v = a['value']
            yield from [v] if isinstance(v, str) else v

def command(o, game_dir, extra, world):
    g = pathlib.Path(o.games)
    v = json.loads((g / 'versions/26.4.1/26.4.1.json').read_text())
    jars = [g / 'libraries' / l['downloads']['artifact']['path'] for l in v['libraries'] if allowed(l.get('rules'))]
    jars = [str(j) for j in dict.fromkeys(jars) if j.exists()] + [str(g / 'versions/26.4.1/26.4.1.jar')]
    known = {'natives_directory': g / 'natives/26.4.1', 'launcher_name': 'marrow-launcher', 'launcher_version': '0.1', 'classpath': os.pathsep.join(jars),
             'version_name': '26.4.1', 'version_type': 'release', 'game_directory': game_dir, 'assets_root': g / 'assets', 'assets_index_name': v['assetIndex']['id'],
             'auth_player_name': 'Tester', 'auth_uuid': '00000000000000000000000000000001', 'auth_access_token': '0', 'auth_xuid': '0', 'clientid': '0'}
    def fill(s):
        for k, x in known.items(): s = s.replace('${%s}' % k, str(x))
        return s
    java = next((g / 'java').glob('*/bin/javaw.exe'))
    m = pathlib.Path(o.marrow)
    c = [str(java)] + [fill(w) for w in words(v['arguments']['default-user-jvm'])] + ['-Xmx6144M'] + [fill(w) for w in words(v['arguments']['jvm'])]
    c += ['-Xss8m', f'-javaagent:{m / "marrow-agent-core.jar"}', f'-Dmarrow.dll={m / "marrow.dll"}', '-Dmarrow.mc=26.4.1', f'-Dmarrow.gamedir={game_dir}', '-Dmarrow.headless=true', '-Dmarrow.perf.idle=false']
    c += extra + [v['mainClass']] + [fill(w) for w in words(v['arguments']['game'])] + ['--width', '1920', '--height', '1080']
    return c + (['--quickPlaySingleplayer', world] if world else [])

def start(o, game_dir, extra, world):
    log = open(game_dir / 'out.log', 'w')
    return subprocess.Popen(command(o, game_dir, extra, world), cwd=game_dir, stdout=log, stderr=log, stdin=subprocess.DEVNULL,
                            env={**os.environ, 'ALSOFT_DRIVERS': 'null'}, creationflags=subprocess.CREATE_NO_WINDOW)

def games_running():
    out = subprocess.run(['tasklist', '/fi', 'imagename eq javaw.exe', '/fo', 'csv', '/nh'], capture_output=True, text=True, check=True).stdout
    return {int(r[1]) for r in csv.reader(out.splitlines()) if len(r) > 1}

def cpu_times():
    idle, kernel, user = ctypes.c_uint64(), ctypes.c_uint64(), ctypes.c_uint64()
    ctypes.windll.kernel32.GetSystemTimes(ctypes.byref(idle), ctypes.byref(kernel), ctypes.byref(user))
    return idle.value, kernel.value + user.value

def cpu_percent(a, b): return round(100 * (1 - (b[0] - a[0]) / (b[1] - a[1])), 1)

def quiet_moment(limit, busiest):
    """Waits until no other game runs and others leave the processor alone, and says how busy it was then."""
    end = time.time() + limit
    while time.time() < end:
        if not games_running():
            a = cpu_times(); time.sleep(2)
            busy = cpu_percent(a, cpu_times())
            if busy <= busiest and not games_running(): return busy
        time.sleep(0.3)
    raise SystemExit('the computer never was quiet')

def trial(o, arm, n):
    d = pathlib.Path(o.work) / f'run-{arm}-{n}'
    shutil.rmtree(d, ignore_errors=True); d.mkdir(parents=True)
    shutil.copytree(pathlib.Path(o.work) / 'saves/bench', d / 'saves/bench', ignore=shutil.ignore_patterns('session.lock'))
    (d / 'options.txt').write_text(ARMS[arm] + QUIET, newline='\n')
    out = d / 'trial.json'
    p = {'world': 'bench', 'waitChunks': 'true', 'waitChunksTimeoutMs': '60000', 'settleMs': '1000', 'warmup': '60', 'durationMs': str(o.ms), 'recordT0': 'true', 'time': '6000', 'width': '1920', 'height': '1080', 'panDegPerSec': '30', 'out': str(out), 'verifyPng': str(d / 'view.png')}
    before = quiet_moment(o.until - time.time(), o.busiest)
    a, began, others = cpu_times(), time.time(), set()
    game = start(o, d, [f'-javaagent:{o.probe}'] + [f'-Dbench.probe.{k}={v}' for k, v in p.items()], 'bench')
    while game.poll() is None and time.time() - began < 180:
        others |= games_running() - {game.pid}
        time.sleep(3)
    code = game.returncode if game.poll() is not None else 'timeout'
    game.kill()
    around = {'arm': arm, 'run': n, 'cpu_before': before, 'cpu_during': cpu_percent(a, cpu_times()), 'other_games': len(others), 'seconds': round(time.time() - began, 1)}
    if not out.exists(): return {**around, 'error': str(code)}
    got = json.loads(out.read_text())
    frames = got.pop('frame_ns')
    keep = d / 'options.txt'
    after = [l for l in keep.read_text().splitlines() if l.split(':')[0] in SETTINGS]
    return {**around, 'options_after': after, 'frame_us': [f // 1000 for f in frames], **got}

SETTINGS = ('version enableVsync maxFps graphicsPreset renderDistance simulationDistance renderClouds cloudRange particles entityDistanceScaling mipmapLevels biomeBlendRadius ao '
            'entityShadows cutoutLeaves improvedFog improvedTransparency weatherRadius maxAnisotropyBit textureFiltering prioritizeChunkUpdates menuBackgroundBlurriness').split()

if __name__ == '__main__':
    a = argparse.ArgumentParser()
    for k in ('games', 'marrow', 'probe', 'work', 'out'): a.add_argument('--' + k, required=True)
    a.add_argument('--runs', type=int, default=5); a.add_argument('--first', type=int, default=1); a.add_argument('--minutes', type=int, default=60); a.add_argument('--busiest', type=int, default=60); a.add_argument('--ms', type=int, default=15000); a.add_argument('--arms', default=','.join(ARMS))
    o = a.parse_args()
    o.until, arms = time.time() + o.minutes * 60, o.arms.split(',')
    # Every round plays each arm once and starts with another, so that a busier time falls on all of them.
    for n in range(o.first, o.first + o.runs):
        for arm in arms[n % len(arms):] + arms[:n % len(arms)]:
            r = trial(o, arm, n)
            with open(o.out, 'a', newline='\n') as f: f.write(json.dumps(r) + '\n')
            print(arm, n, {k: r.get(k) for k in ('error', 'cpu_before', 'cpu_during', 'other_games', 'seconds', 'avg_fps', 'p50_ms', 'p1_low_fps', 'chunk_wait_ms', 't0_world_join_ms', 'loaded_chunks', 'effective_render_distance', 'effective_simulation_distance', 'effective_graphics_preset', 'rss_mb_peak')}, flush=True)
