"""Record a play-through as material for automatic ones (src/core/routelog.cpp), and sum up what was recorded.

  python tools/route.py start GAME_DIR [--docs DIR]   start the game with the recorder. Saves go to GAME_DIR/unsealed/route/docs, not to the real ones, and
                                                      stay there for the next session. --docs: another folder.
  python tools/route.py show SESSION..                sum up sessions (folders GAME_DIR/unsealed/route/<date time>), or all of a GAME_DIR
  python tools/route.py parts SESSION                 the parts between two saved games, for `test`
  python tools/route.py test ROUTES PART,.. [DATA]    load the saved game that the part starts with, fly along the recorded way (src/core/routeplay.cpp), and
                                                      compare cutscenes, fights, and autosaves with the recording. DATA: converted forges (out/pc)
                                                      ROUTES: "epilogue" = tools/routes/epilogue, or a SESSION. PART: numbers, or "all".
                                                      --speed N: the game runs N times faster, except in fights and cutscenes
                                                      --fastfights: the enemies are hit at once, without the Prince's blows. For quick checks of the way;
                                                      not before a release, the fights are hardly tested then
  python tools/route.py export SESSION NAME           write tools/routes/NAME and out/build/NAME-saves.zip from a session
The saved games of tools/routes are not in the repository: the first test downloads them from URL below.
In the game: F8 = mark a place where something looks wrong, with a picture.
"""
import collections, glob, hashlib, io, json, math, os, re, shutil, subprocess, sys, urllib.request, zipfile

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
SPEED = 1  # --speed N
FAST = False  # --fastfights
ROUTES = os.path.join(ROOT, "tools", "routes")
URL = "https://github.com/laymonage/pop-unsealed/releases/download/build-files/%s-saves.zip"  # the pre-release "build-files"
SHA256 = {"epilogue": "120fd4fcb6f4a01d438e3a138fab2776263f286eca587648f0fe2a9a2ee3c2d9"}


def start(game, docs):
    docs = os.path.abspath(docs or os.path.join(game, "unsealed", "route", "docs"))
    os.makedirs(os.path.join(docs, "Prince of Persia", "Save"), exist_ok=True)
    env = dict(os.environ, UNSEALED_TEST_ROUTE="1", UNSEALED_TEST_DOCS=docs)
    exe = next(p for p in (os.path.join(game, n) for n in ("Prince of Persia.exe", "PrinceOfPersia_Launcher.exe")) if os.path.exists(p))
    print("saves:", docs)
    return subprocess.Popen([exe], cwd=game, env=env)


def read(folder): return from_log(folder, [l.rstrip("\n").split("\t") for l in open(os.path.join(folder, "route.tsv"), encoding="utf-8")])


def parts(folder):
    """[(name, from ms, to ms, saved game)]; saves less than 20 s apart are one, and one that was made while a cutscene's scene
    was running (the King's fights) starts none. A part goes on until just after the next save."""
    saves, runs, now = [], [], set()
    for r in read(folder):
        if r[2] == "scene" and r[6] == "cutscene":
            (now.add if r[5] == "3" else now.discard)(r[3])
            runs.append((int(r[0]), bool(now)))
    for f in sorted(os.listdir(os.path.join(folder, "saves"))):
        t = int(f.split(" ")[0])
        if ([x for a, x in runs if a <= t] or [False])[-1]: continue
        if saves and t - saves[-1][0] < 20000: saves[-1] = (saves[-1][0], t, f)
        else: saves.append((t, t, f))
    end = int(read(folder)[-1][0])
    return [("%02d %s" % (i + 1, f.split(" ")[3].split(".")[0]), t, saves[i + 1][1] if i + 1 < len(saves) else end, f) for i, (_, t, f) in enumerate(saves)]


def checkpoints(folder, save=None, place=None):
    """{saved game: where the game puts him after loading it}, learned by the tests and kept next to the recording."""
    f = os.path.join(folder, "checkpoints.json")
    known = json.load(open(f)) if os.path.exists(f) else {}
    if save and known.get(save) != place:
        known[save] = place
        json.dump(known, open(f, "w"), indent=1)
    return known


def bars(folder, place=None):
    """Where a replay caught a swing bar that he flew past in the recording, learned by the tests like the checkpoints. True if the place is new."""
    f = os.path.join(folder, "bars.json")
    known = json.load(open(f)) if os.path.exists(f) else []
    if not place: return known
    if any(dist(place, p) < 1 for p in known): return False
    json.dump(known + [place], open(f, "w"), indent=1)
    return True


def since_checkpoint(folder, save, t):
    """The game goes on from the last checkpoint and not from where he saved, and what happened in between has to happen again: when he was there last."""
    place = checkpoints(folder).get(save)
    if not place: return t
    there = [int(r[0]) for r in read(folder) if r[2] == "pos" and int(r[0]) <= t and r[7] != "0" and dist(tuple(map(float, r[3:6])), place) < 3]
    return there[-1] if there else t


GROUND = "4"  # movement mode: stands or runs


def from_log(folder, rows):
    """The rows with the launches from energize plates, which an older recording has only in its log."""
    log = os.path.join(folder, "unsealed.log")
    if any(r[2] == "plate" for r in rows) or not os.path.exists(log): return rows
    text = open(log, encoding="utf-8", errors="replace").read()
    first = re.search(r"\[ *(\d+)\] route: recording", text)
    if not first: return rows
    new = [[str(int(t) - int(first[1])), t, "plate", p] for t, p in re.findall(r"\[ *(\d+)\] energize: launch from plate (\w+) by the Prince", text)]
    return sorted(rows + new, key=lambda r: int(r[0]))


def hands(rows):
    """{index of the first row: (index behind the last, place)}: the rings he pulled (up a wall, still at the top, down the same way) and the cranks he turned."""
    found, i, stand = {}, 0, None
    at = [(k, r[6], tuple(map(float, r[3:6])), int(r[0]), "n" in r[8]) for k, r in enumerate(rows) if r[2] == "pos"]
    while i < len(at):
        mode = at[i][1]
        if mode == GROUND: stand = at[i][2]
        j = i + 1
        if mode not in ("10", "11", "34"): i = j; continue
        while j < len(at) and at[j][1] == mode: j += 1
        run = [q[2] for q in at[i:j]]
        place = None
        if mode == "11" and run[0][2] - run[-1][2] > 6:  # from the ledge that he let go
            axis = min((0, 1), key=lambda k: max(p[k] for p in run) - min(p[k] for p in run))  # the wall is across it, on the other side than where he jumped from, or goes next
            off = next((q[2][axis] - run[0][axis] for q in at[max(i - 12, 0):i][::-1] + at[j:] if abs(q[2][axis] - run[0][axis]) > 1.5), 1)
            side = math.pi * (off > 0) if axis == 0 else math.copysign(math.pi / 2, -off)
            place = run[0] + (9, side, 0, 0, run[-1][2])
        elif stand and mode != "11" and not any(q[4] for q in at[i:j]):
            if mode == "10":
                top = max(p[2] for p in run)
                still = [q[3] for q in at[i:j] if top - q[2][2] < .3]
                side = max(math.hypot(p[0] - run[-1][0], p[1] - run[-1][1]) for p in run[len(run) // 3:])
                if still[-1] - still[0] >= 350 and side < .3 and top - run[0][2] > 1.5 and abs(run[0][2] - run[-1][2]) < 1:
                    place = stand + (5, math.atan2(run[-1][1] - stand[1], run[-1][0] - stand[0]), 0, 0, 0)
            else:
                for _ in range(5):  # the first ones can be the last step towards the handle
                    x, y = middle(run)
                    far = [math.hypot(p[0] - x, p[1] - y) for p in run]
                    if max(far) - min(far) < .06 or len(run) < 6: break
                    run = run[1:]
                angles = [math.atan2(p[1] - y, p[0] - x) for p in run]
                turn = math.degrees(sum(math.remainder(b - a, 2 * math.pi) for a, b in zip(angles, angles[1:])))
                if abs(turn) > 20 and .9 < math.hypot(run[0][0] - x, run[0][1] - y) < 1.5: place = stand + (6, math.atan2(y - stand[1], x - stand[0]), x, y, turn)
        if place: found[at[i][0]] = (at[j - 1][0] + 1, place)
        i = j
    for k, r in enumerate(rows):  # energize plates that he took from solid ground: from there to the end of the flight
        if r[2] != "plate": continue
        t = int(r[0])
        ground = [q for q in at if t - 3000 < q[3] <= t and q[1] == GROUND and not q[4]]
        wall = [q for q in at if t - 3000 < q[3] <= t and q[1] == "10"]
        flight = [q for q in at if t < q[3] < t + 9000]
        while flight and flight[0][1] != "14": flight.pop(0)
        end = next((q for q in flight if q[1] != "14"), None)
        if ground and wall and end:
            g, w = ground[-1], wall[-1]
            found[g[0]] = (end[0], g[2] + (7, math.atan2(w[2][1] - g[2][1], w[2][0] - g[2][0]), 0, 0, 0))
    return found


def middle(run):
    """Of the circle through the places (least squares: x^2 + y^2 = a x + b y + c)"""
    x0, y0 = run[0][:2]
    m = [[0.] * 4 for _ in range(3)]
    for p in run:
        v = (p[0] - x0, p[1] - y0, 1)
        s = v[0] ** 2 + v[1] ** 2
        for i in range(3):
            for j in range(3): m[i][j] += v[i] * v[j]
            m[i][3] += v[i] * s
    for i in range(3):
        k = max(range(i, 3), key=lambda k: abs(m[k][i])); m[i], m[k] = m[k], m[i]
        if abs(m[i][i]) < 1e-9: return x0, y0
        for k in range(3):
            if k != i: f = m[k][i] / m[i][i]; m[k] = [a - f * b for a, b in zip(m[k], m[i])]
    return x0 + m[0][3] / m[0][0] / 2, y0 + m[1][3] / m[1][1] / 2


def without_detours(rows):
    """The rows without the ways that led back to the same ground and on which nothing happened: no scene started for the first time, no fight, no crank,
    no plate, and no autosave."""
    seen, blocks, ground = set(), [], []
    used = [i for i, (_, p) in hands(rows).items() if p[3] != 9]
    for i, r in enumerate(rows):
        if r[2] == "scene" and r[5] in "23" and r[3] not in seen: seen.add(r[3]); blocks.append(i)
        elif r[2] == "duel" or r[2] == "save" and "Autosave" in r[3]: blocks.append(i)
        elif i in used: blocks.append(i)
        elif r[2] == "pos":
            if r[6] in ("14", "34") or r[7] == "0" or set("cp") & set(r[8]): blocks.append(i)
            elif r[6] == GROUND and "n" not in r[8]: ground.append((i, tuple(map(float, r[3:6]))))
    out, i, k = [], 0, 0
    while i < len(rows):
        out.append(rows[i])
        while k < len(ground) and ground[k][0] < i: k += 1
        if k < len(ground) and ground[k][0] == i:
            end = next((b for b in blocks if b > i), len(rows))
            back = [(j, q) for j, q in ground[k + 1:] if j < end and dist(q, ground[k][1]) < 1.5]
            if back and max((dist(q, ground[k][1]) for q in (tuple(map(float, r[3:6])) for r in rows[i:back[-1][0]] if r[2] == "pos")), default=0) > 5: i = back[-1][0]
        i += 1
    return out


def way(rows, caught=()):
    """[(x, y, z, kind)], kinds in src/core/routeplay.cpp: along the solid ground, in hops between the platforms, and a stop where a fight or a cutscene began."""
    out, gap, state, scene, ground, saved, fought, fresh = [], [], None, False, False, False, False, False
    calls, called = False, set()  # an enemy was called just now; where he was then
    inside = 0  # the last place is still in front of the trigger, the next two are in it
    before = None
    musts, seen, last = set(), set(), None  # places in the air where a trigger did something: an enemy appeared, a scene started for the first time

    def hops():
        """The way between two platforms, one place each 10 m, without its loops."""
        path = []
        for p in gap:
            near = [i for i, q in enumerate(path) if dist(p, q) < 5]
            if near and not musts.intersection(path[near[0] + 1:]): del path[near[0] + 1:]
            path.append(p)
        keep = []
        for p in path:
            if any(dist(p, q) < 3 for q in (caught if p in musts else bars)): continue  # he would grab it and not let go any more
            if p in musts or dist(p, (keep or [out[-1] if out else p])[-1]) > 10: keep.append(p)
        # through a trigger he moves (kind 0), put on its other side he would miss a thin one
        way = [p + (0 if p in musts and dist(p, q) < 12 and not any(passes(q, p, c) for c in caught) else 2,) for q, p in zip([out[-1] if out else (0, 0, 0)] + keep, keep)]
        # he may only have touched the edge of the trigger, which does not count each time (part 2 of ps3_full): also 1.5 m to each side
        around = [(0, 0), (1.5, 0), (-1.5, 0), (0, 1.5), (0, -1.5), (0, 0)]
        return [q for p in way for q in [p] + [(p[0] + x, p[1] + y, p[2], 2) for x, y in around if p[:3] in called]]

    def back(i):
        """Where he stood on the platform of place i, away from bars that he would grab."""
        for q in out[i::-1]:
            if q[3] not in (0, 3) or abs(q[2] - out[i][2]) > 2 or dist(q, out[i]) > 12: break
            if not any(dist(q, c) < 3 for c in caught): return q[:3]
        return out[i][:3]

    def stop(p=None):
        """He waits here for a fight or a cutscene. The last place is still in front of its trigger: go on to where he was when it had started, or, if the
        scene has moved him by then, a bit farther the same way."""
        nonlocal floor
        if p and last:
            if dist(p, last) > 4:
                on = [b + 2 * (b - a) for a, b in zip(before or last, last)]
                p = (on[0], on[1], max(on[2], p[2]) if abs(p[2] - last[2]) < 4 else last[2])  # not into the floor
            gap.append(last); musts.add(last)
            gap.append(p); musts.add(p)
        if gap: out.extend(hops() + [gap[-1] + (3,)])
        gap.clear()
        if out and out[-1][3] >= 5: out.append(out[-1][:3] + (3,))
        if out and out[-1][3] == 3: out.append(out[-1][:3] + (1,))  # land first
        if out: out[-1] = out[-1] if out[-1][3] == 1 else out[-1][:3] + (1,)
        if out: floor = out[-1][:3]  # he stands there: not back to a platform from before it

    rows = without_detours(rows)
    bars = {tuple(map(float, r[3:6])) for r in rows if r[2] == "pos" and r[6] == "13"} | set(map(tuple, caught))
    used, until, shaft, floor = hands(rows), 0, False, None
    ready, wait = {}, []  # scenes that became ready on this way and started a second or more after that; those he now has to stand still for
    for r in rows:
        if r[2] == "scene" and r[5] == "1": ready[r[3]] = [int(r[0]), False]
        if r[2] == "scene" and r[5] == "2" and r[3] in ready and int(r[0]) - ready[r[3]][0] > 1000: ready[r[3]][1] = True
    chained = []  # scenes that started by themselves as soon as they were ready, when another one was over
    over = next((i for i, r in enumerate(rows) if r[2] == "pos" and max(abs(float(v)) for v in r[3:6]) < 1), 0)  # the credits put him there
    ending = max((i for i, r in enumerate(rows[:over]) if r[2] == "scene" and r[5] == "3" and r[6] == "cutscene"), default=len(rows))
    for i, r in enumerate(rows):
        if r[2] == "scene" and r[5] == "2" and r[6] != "cutscene" and r[3] in ready and 0 <= int(r[0]) - ready[r[3]][0] < 100 and r[3] not in chained: chained.append(r[3])
        if i in used:
            until, place = used[i]
            if not out or place[3] == 9 or dist(place, out[-1]) > 4: out.extend(hops())
            gap.clear()
            if place[3] == 9: shaft = True  # in the air he is saved in there, only sliding he is not: straight to the next platform
            else:
                if place[3] == 7 and out and out[-1][3] == 7 and dist(place, out[-1]) < 5: out.pop()  # another try at the same plate
                out.append(place)
            ground = False
        if i < until and place[3] == 7 and r[2] == "scene":  # the flight takes him through it
            if r[5] in "23": seen.add(r[3])
            if r[3] in wait: wait.remove(r[3])
            scene = True
            continue
        if i < until and r[2] == "pos":
            last = tuple(map(float, r[3:6]))
            continue
        if r[2] == "scene" and r[5] == "1" and ready[r[3]] == [int(r[0]), True] and out: wait.append(r[3])
        if r[2] == "scene" and r[5] == "2" and r[3] in wait: wait.remove(r[3])
        if wait and ground:
            out.extend(out[-1][:3] + (8, s) for s in wait)
            wait.clear()
        if r[2] == "duel":
            if r[3] == "0" and state != "0": stop(); ground = False
            if r[3] == "3" and last and not ground: gap.append(last); musts.add(last); inside, calls = 2, True
            state = r[3]
        if r[2] == "scene" and r[6] == "cutscene" and r[5] == "3": fresh = True  # after a pause the recording shows the same scene once more
        if r[2] == "scene" and r[5] in "23" and r[3] not in seen:
            seen.add(r[3])
            if last and not ground and not scene and state != "0": gap.append(last); musts.add(last); inside = 2
        if r[2] != "pos": continue
        p, mode, flags = tuple(map(float, r[3:6])), r[6], r[8]
        if "c" in flags and not scene and fresh and state != "0":
            if out and i > ending: out.extend(out[-1][:3] + (8, s) for s in chained)  # after this cutscene they cannot start any more, and he is quicker than in the recording
            stop(p)
            ground = False
        scene = "c" in flags
        fresh = fresh and not scene
        before, last = last, p
        if not scene: fought = False
        fought |= r[7] == "0"
        if scene and not fought and "p" not in flags and out and mode in ("4", "8", "9", "10", "13") and 0.5 < dist(p, out[-1]) < 6: out.append(p + (4,))
        if scene or "p" in flags or r[7] == "0" or mode == "15":
            ground = False
            saved |= mode == "15" and not scene
            continue
        if saved:  # a try that ended with a rescue: go on from where he was put back, without the try, but keep what it started
            saved = False
            near = [i for i, q in enumerate(out) if dist(p, q) < 3]
            if near:
                tried = out[near[-1] + 1:] + [q + (2,) for q in gap]
                del out[near[-1] + 1:]
                while out and out[-1][3] == 7: out.pop()  # the plate from which that try went
                gap.clear()
                out.extend(q for q in tried if q[3] in (1, 5, 6, 8) or q[:3] in musts)
        if mode == GROUND: shaft = False
        if mode == GROUND and "n" not in flags:
            if not ground or (out and dist(p, out[-1]) > 4):
                out.extend(hops())
                high = next((i for i in range(len(out) - 1, -1, -1) if floor and dist(out[i], floor) < 1), len(out))  # places less than 0.5 m apart are left out
                if floor and max([floor[2]] + [q[2] for q in out[high:]]) - p[2] > 8: out.append((back(high) if high < len(out) else floor) + (3,))  # out of the air so deep it is a deadly fall, straight from solid ground it is not
                out.append(p + (3,))
                gap.clear()
            elif dist(p, out[-1]) > 0.5: out.append(p + (0,))
            ground, floor = True, p
        else:
            if not shaft or inside: gap.append(p)
            if inside:
                musts.add(p)
                inside -= 1
                if calls: called.add(p); calls = False
            ground = False
    return out + hops()


def passes(p, q, c):
    """Whether the straight way from p to q leads through the 3 m around c."""
    return any(dist([a + (b - a) * k / 10 for a, b in zip(p[:3], q[:3])], c) < 3 for k in range(11))


def dist(p, q): return sum((a - b) ** 2 for a, b in zip(p[:3], q[:3])) ** .5


def events(rows):
    """What must happen again: cutscenes in the order they start, how many fights started, how many autosaves. Not the enemies that were left behind before
    one started, and not the enemies of a fight: in an arena with two spawners the next one comes from the other as long as they disappear without being beaten,
    so their number is different each time (Hammam: 2 in the recording, 4 in a test)."""
    scenes = [r[3] for r in rows if r[2] == "scene" and r[5] == "3" and r[6] == "cutscene"]
    fights, on = 0, False
    for r in rows:
        if r[2] != "duel": continue
        if r[3] == "0" and not on: fights += 1
        on = r[3] == "0" or (on and r[3] != "1")
    return {"cutscenes": scenes, "fights": fights, "autosaves": sum(r[2] == "save" and "Autosave" in r[3] for r in rows)}


def started(rows):
    """All scenes that started, also the small ones: each quarter turn of a crank starts one. Not those of a crank that was turned back: every crank had to go
    counterclockwise, and the replay goes there directly. And not the small ones in a fight: they depend on how it goes."""
    run, back = set(), set()
    pos = [(int(r[0]), r[6], tuple(map(float, r[3:6]))) for r in rows if r[2] == "pos"]
    fight = False
    for r in rows:
        if r[2] == "duel": fight = r[3] == "0"
        if r[2] != "scene" or r[5] != "3" or (fight and r[6] != "cutscene"): continue
        run.add(r[3])
        t = int(r[0])
        near = [p for p in pos if t - 300 <= p[0] <= t + 1800]
        if len(near) < 4 or any(p[1] != "34" for p in near): continue
        turn = [p[2] for p in pos if p[1] == "34" and abs(p[0] - t) < 6000]
        x, y = middle(turn)
        a = [math.atan2(p[2][1] - y, p[2][0] - x) for p in near]
        if sum(math.remainder(q - p, 2 * math.pi) for p, q in zip(a, a[1:])) < -.5: back.add(r[3])
    return run - back


def recorded(folder, part):
    """What a test needs of a part of a session: (name, saved game, places, what must happen, small scenes, energize plates)"""
    all_parts = parts(folder)
    name, a, b, save = all_parts[part - 1]
    start = since_checkpoint(folder, save, a)
    rows = [r for r in read(folder) if start <= int(r[0]) <= b and not (r[2] == "save" and a - 2000 < int(r[0]) <= a)]  # without this save itself
    # What comes after the checkpoint from which the next part starts belongs to that one: here he can stop too early for it.
    end = since_checkpoint(folder, all_parts[part][3], all_parts[part][1]) if part < len(all_parts) else b
    used = {i for i, (_, p) in hands(rows).items() if p[3] == 7}  # energize plates: those that the replay uses must launch him
    plates = {next(r[3] for r in rows[i:] if r[2] == "plate") for i in used}
    return name, os.path.join(folder, "saves", save), way(rows, bars(folder)), events(rows), started([r for r in rows if int(r[0]) <= end]), plates


def exported(folder, part):
    """The same from tools/routes: the first line is a comment for routeplay.cpp, the others are its places."""
    f = glob.glob(os.path.join(glob.escape(folder), "%02d *.txt" % part))[0]
    first, *lines = open(f, encoding="utf-8").read().splitlines()
    head = json.loads(first[1:])
    places = [(float(x), float(y), float(z), int(kind), *more) for x, y, z, kind, *more in map(str.split, lines)]
    want = {k: head[k] for k in ("cutscenes", "fights", "autosaves")}
    return os.path.basename(f)[:-4], os.path.join(saves_of(os.path.basename(folder)), head["save"]), places, want, set(head["scenes"]), set(head["plates"])


def lines_of(places):
    return "".join("%.2f %.2f %.2f %d" % p[:4] + "".join(" " + (v if isinstance(v, str) else "%.3f" % v) for v in p[4:]) + "\n" for p in places)


def saves_of(name):
    """The folder with the saved games of tools/routes/NAME, downloaded if they are not there (or not the ones of this version)."""
    path = os.path.join(ROOT, "out", "build", name + "-saves.zip")
    data = open(path, "rb").read() if os.path.exists(path) else b""
    if hashlib.sha256(data).hexdigest() != SHA256[name]:
        with urllib.request.urlopen(URL % name, timeout=60) as r: data = r.read()
        if (got := hashlib.sha256(data).hexdigest()) != SHA256[name]: sys.exit("not the expected file: SHA-256 %s, %d bytes" % (got, len(data)))
        os.makedirs(os.path.dirname(path), exist_ok=True)
        open(path, "wb").write(data)
    folder = path[:-4]
    shutil.rmtree(folder, ignore_errors=True)
    zipfile.ZipFile(io.BytesIO(data)).extractall(folder)
    return folder


def export(folder, name):
    to, buf = os.path.join(ROUTES, name), io.BytesIO()
    shutil.rmtree(to, ignore_errors=True)
    os.makedirs(to)
    with zipfile.ZipFile(buf, "w") as z:  # stored, with a fixed date: the same bytes everywhere
        for part in range(1, len(parts(folder)) + 1):
            title, save, places, want, scenes, plates = recorded(folder, part)
            file = os.path.basename(save).split(" ", 1)[1]
            head = dict(want, save=file, scenes=sorted(scenes), plates=sorted(plates))
            open(os.path.join(to, title + ".txt"), "w", encoding="utf-8", newline="\n").write("# " + json.dumps(head) + "\n" + lines_of(places))
            info = zipfile.ZipInfo(file)
            info.create_system = 0
            z.writestr(info, open(save, "rb").read())
    path = os.path.join(ROOT, "out", "build", name + "-saves.zip")
    os.makedirs(os.path.dirname(path), exist_ok=True)
    open(path, "wb").write(buf.getvalue())
    print("%s: %d bytes, SHA-256 %s" % (path, len(buf.getvalue()), hashlib.sha256(buf.getvalue()).hexdigest()))


def test(folder, part, data="out/pc"):
    session = os.path.exists(os.path.join(folder, "route.tsv"))
    name, save, places, want, scenes, plates = (recorded if session else exported)(folder, int(part))
    tag = "route_%02d" % int(part)
    work = os.path.join(ROOT, "out", "pctest", tag)
    shutil.rmtree(work, ignore_errors=True)
    os.makedirs(os.path.join(work, "save"))
    shutil.copyfile(save, os.path.join(work, "save", os.path.basename(save).split(" ", 1)[1] if session else os.path.basename(save)))
    open(os.path.join(work, "way.txt"), "w").write(lines_of(places))
    length = sum(dist(p, q) for p, q in zip(places, places[1:]) if q[3] < 2 or q[3] == 4)
    hop = sum(p[3] in (2, 3) for p in places)
    secs = int(90 + length / 5 + 2 * hop + 12 * sum(p[3] == 1 for p in places) + 90 * want["fights"] + 25 * len(want["cutscenes"]) + 25 * sum(p[3] >= 5 for p in places))
    print("part %s: %d m on foot, %d hops, at most %d s, expected %s" % (name, length, hop, secs, want), flush=True)
    import games
    routes = os.path.join(games.GOG, "unsealed", "route")
    before = set(glob.glob(os.path.join(routes, "2*")))
    env = dict(os.environ, NAME=tag, DATA=data, SAVES=os.path.relpath(os.path.join(work, "save"), ROOT).replace("\\", "/"), SECS=str(secs), SKIP="500", FAST="1",
               UNSEALED_TEST_ROUTE="1", UNSEALED_TEST_REPLAY=os.path.join(work, "way.txt"), UNTIL="replay: (done|STUCK)|AV at",
               INI=",Menu.FastTransitions=2,Trainer.OneHitKill=1,Trainer.NoDamage=1" + os.environ.get("INI", ""))
    if SPEED > 1: env["UNSEALED_TEST_SPEED"] = str(SPEED)
    if FAST: env["UNSEALED_TEST_HIT"] = "500"
    bash = os.environ.get("BASH_EXE") or r"C:\Program Files\Git\bin\bash.exe"
    out = subprocess.run([bash, "tools/scenarios/from_save.sh", "--comboafter", "replay: starts", "--mash", "L*0.05", "--combowhile", "replay:~waits for a (fight|message)", "--combo", "0-%d:L*0.1 L*0.1 0x45*0.1 L*0.1 0x20*0.1" % secs], cwd=ROOT, env=env, capture_output=True, text=True).stdout
    new = sorted(set(glob.glob(os.path.join(routes, "2*"))) - before)
    if not new:  # it did not start: the reason is in the output of pctest.py, and the log would be that of the run before
        said = open(os.path.join(ROOT, "out", "pctest", tag + ".txt"), encoding="utf-8", errors="replace").read()
        sys.exit("NOT RUN: " + said[-600:])
    log = open(os.path.join(ROOT, "out", "pctest", tag + ".log"), encoding="utf-8", errors="replace").read()
    if session and (m := re.search(r"replay: starts at (\S+) (\S+) (\S+)", log)):
        save, place = os.path.basename(save), [float(x) for x in m.groups()]
        if dist(place, checkpoints(folder).get(save) or (1e9, 0, 0)) > 3: print("checkpoint learned: %s; run this part again if it fails" % place)
        checkpoints(folder, save, place)
    if session and (m := re.search(r"replay: STUCK on a bar at (\S+) (\S+) (\S+),", log)) and bars(folder, [float(x) for x in m.groups()]):
        print("he caught a bar at %s %s %s: learned, once more" % m.groups(), flush=True)
        return test(folder, part, data)
    shutil.move(new[-1], os.path.join(work, "session"))
    got = events(read(os.path.join(work, "session")))
    rows = read(os.path.join(work, "session"))
    missing = scenes - {r[3] for r in rows if r[2] == "scene" and r[5] in "23"}  # a short one can go from 2 to 4 within a frame
    lost = plates - {r[3] for r in rows if r[2] == "plate"}
    if lost: print("plates that did not launch him:", *sorted(lost))
    ok = got == want and not missing and not lost and "replay: done" in log and "AV at" not in log and "code 0x00000000" in out
    print("got", got, "- scenes missing: %s - rescues on the way:" % (" ".join(sorted(missing)) or "none"), log.count("put behind the goo"))
    for l in log.splitlines():
        if re.search("replay: (ok|FAILED|starts|done|STUCK|ring|crank|plate|GIVES UP|scene .* ready)|AV at", l): print("  ", l[:150])
    print("exit:", (re.findall("QUIT.*", out) or ["?"])[0])
    print("PASS" if ok else "FAIL", name)
    return ok


def clock(ms): return "%d:%02d:%02d" % (ms // 3600000, ms // 60000 % 60, ms // 1000 % 60)


def show(folder):
    rows = read(folder)
    print("==", os.path.basename(folder), "length", clock(int(rows[-1][0])) if rows else "empty")
    count = collections.Counter(r[2] for r in rows)
    print("  ", ", ".join("%d %s" % (n, k) for k, n in count.items()))
    last, dist, jumps = None, collections.Counter(), 0
    for r in rows:
        t, kind, v = int(r[0]), r[2], r[3:]
        if kind == "pos":
            p = tuple(map(float, v[:3]))
            if last:
                d = sum((a - b) ** 2 for a, b in zip(p, last)) ** .5
                how = "noclip" if "n" in v[5] else "cutscene" if "c" in v[5] else "played"
                if d > 8:
                    jumps += 1
                    print("  %s  put from %.0f %.0f %.0f to %.0f %.0f %.0f (%s)" % ((clock(t),) + last + p + (how,)))
                else: dist[how] += d
            last = p
        elif kind == "scene" and v[3] == "cutscene" and v[2] == "3": print("  %s  cutscene %s" % (clock(t), v[0]))
        elif kind == "duel": print("  %s  fight state %s, enemy %s" % (clock(t), v[0], v[1]))
        elif kind in ("save", "mark"): print("  %s  %s %s at %s" % (clock(t), kind, v[0], last and "%.0f %.0f %.0f" % last))
    print("   metres:", ", ".join("%.0f %s" % (d, k) for k, d in dist.items()), "- put elsewhere:", jumps)


if __name__ == "__main__":
    a = sys.argv[1:]
    if "--fastfights" in a: FAST = True; a.remove("--fastfights")
    if "--speed" in a: SPEED = int(a[a.index("--speed") + 1]); del a[a.index("--speed"):a.index("--speed") + 2]
    if len(a) >= 2 and a[0] == "start": start(a[1], a[a.index("--docs") + 1] if "--docs" in a else None)
    elif len(a) >= 2 and a[0] == "show":
        for f in a[1:]:
            for s in [f] if os.path.exists(os.path.join(f, "route.tsv")) else sorted(map(os.path.dirname, glob.glob(os.path.join(f, "unsealed", "route", "*", "route.tsv")))): show(s)
    elif len(a) == 2 and a[0] == "parts":
        rows = read(a[1])
        for name, t0, t1, _ in parts(a[1]): print("%-14s %s - %s  %s" % (name, clock(t0), clock(t1), events([r for r in rows if t0 < int(r[0]) <= t1])))
    elif len(a) >= 3 and a[0] == "test":
        folder = a[1] if os.path.exists(a[1]) else os.path.join(ROUTES, a[1])
        count = len(parts(folder)) if os.path.exists(os.path.join(folder, "route.tsv")) else len(glob.glob(os.path.join(glob.escape(folder), "*.txt")))
        ok = [test(folder, n, *a[3:4]) for n in (range(1, count + 1) if a[2] == "all" else a[2].split(","))]
        sys.exit(not all(ok))
    elif len(a) == 3 and a[0] == "export": export(a[1], a[2])
    else: sys.exit(__doc__)
