#!/usr/bin/env python3
"""Generate games/watersort/levels.blood: 100 Easy, Medium and Hard boards.

Easy: three colours, five tubes (three mixed full and two empty), four units of
each colour, unique up to colour renaming and tube reordering, shortest 4-11.
Medium: five colours, seven tubes (five mixed full and two empty), shortest
13-18 pours. Hard: seven colours, nine tubes (seven mixed full and two empty),
shortest 19-24 pours. Every stored solution is verified with breadth-first
search over the real pour rules. Re-run from the repository root:

    python3 tools/watersort/levels.py
"""
import random
from collections import defaultdict, deque
from itertools import permutations, product
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
OUT = ROOT / "games" / "watersort_sim" / "levels.blood"

BLUE, YELLOW, RED = 3, 2, 1
# Canonical colours 0, 1, 2 map to our blue, yellow, red.
COLOR_MAP = (BLUE, YELLOW, RED)
LEVEL_COUNT = 100
# Sums to 100. Levels 1-4 stay below depth 6, so that level 5 is the first at 6.
DEPTH_COUNTS = {4: 2, 5: 2, 6: 16, 7: 20, 8: 24, 9: 20, 10: 12, 11: 4}

# The phone game's Easy Level 5, kept as our level 5.
ORIGINAL_CELLS = (
    (3, 3, 1, 1), (3, 2, 1, 1), (3, 2, 2, 2), (0, 0, 0, 0), (0, 0, 0, 0)
)
ORIGINAL_MOVES = ((2, 4), (1, 3), (0, 3), (1, 4), (1, 0), (2, 0))

# Medium mode: 100 five-colour boards with seven tubes (five mixed full tubes and
# two empty tubes). These ten are hand-kept; seeded random boards fill the rest.
# Each entry is seven 4-cell tubes, bottom to top; colours 1..5 are red, yellow,
# blue, green, purple and 0 is empty.
MEDIUM_SEEDS = (
    ((4, 3, 4, 3), (1, 4, 1, 1), (4, 1, 3, 3), (2, 2, 5, 5), (2, 5, 2, 5), (), ()),
    ((4, 4, 2, 1), (3, 5, 3, 4), (5, 4, 1, 2), (1, 2, 2, 5), (3, 3, 5, 1), (), ()),
    ((5, 2, 4, 2), (3, 4, 4, 5), (2, 4, 5, 3), (1, 3, 1, 5), (2, 3, 1, 1), (), ()),
    ((3, 1, 4, 3), (4, 3, 5, 4), (2, 5, 2, 2), (5, 1, 4, 5), (3, 2, 1, 1), (), ()),
    ((3, 1, 1, 4), (3, 4, 2, 4), (1, 3, 2, 1), (2, 5, 5, 4), (5, 3, 5, 2), (), ()),
    ((4, 3, 1, 3), (3, 5, 1, 4), (2, 5, 1, 1), (2, 3, 4, 2), (4, 5, 2, 5), (), ()),
    ((3, 1, 5, 1), (4, 2, 3, 2), (4, 4, 2, 4), (5, 2, 5, 1), (3, 5, 3, 1), (), ()),
    ((1, 1, 2, 3), (1, 5, 4, 5), (3, 4, 1, 2), (3, 4, 5, 3), (2, 5, 4, 2), (), ()),
    ((4, 2, 5, 2), (1, 3, 5, 2), (4, 1, 3, 1), (4, 2, 5, 3), (4, 1, 3, 5), (), ()),
    ((1, 4, 3, 4), (1, 5, 4, 5), (2, 3, 2, 4), (3, 5, 1, 2), (1, 5, 3, 2), (), ()),
)
# Shortest pours -> levels at that length; sums to 100.
MEDIUM_DEPTH_COUNTS = {13: 8, 14: 14, 15: 24, 16: 26, 17: 18, 18: 10}

# Hard mode: 100 seven-colour boards with nine tubes (seven mixed full tubes and
# two empty tubes); colours 1..7 are red, yellow, blue, green, purple, orange,
# pink and 0 is empty. Shortest pours -> levels at that length; sums to 100.
HARD_DEPTH_COUNTS = {19: 6, 20: 16, 21: 24, 22: 26, 23: 20, 24: 8}


def medium_boards():
    """(depth, cells, moves) for every Medium level, easiest first."""
    buckets = {depth: [] for depth in MEDIUM_DEPTH_COUNTS}
    seen = set()

    def offer(cells):
        state = tuple(tuple(tube) for tube in cells)
        canonical = canon5(state)
        if canonical in seen:
            return
        seen.add(canonical)
        found = shortest(state)
        if found is None:
            return
        depth, moves = found
        if len(buckets.get(depth, ())) < MEDIUM_DEPTH_COUNTS.get(depth, 0):
            buckets[depth].append((depth, cells, moves))

    for cells in MEDIUM_SEEDS:
        offer(cells)
    assert sum(map(len, buckets.values())) == len(MEDIUM_SEEDS)
    rng = random.Random(1)
    units = [color for color in range(1, 6) for _ in range(4)]
    while any(len(buckets[d]) < n for d, n in MEDIUM_DEPTH_COUNTS.items()):
        rng.shuffle(units)
        tubes = tuple(tuple(units[i:i + 4]) for i in range(0, 20, 4))
        if all(len(set(tube)) > 1 for tube in tubes):
            offer(tubes + ((), ()))
    return [level for depth in sorted(buckets) for level in buckets[depth]]


def hard_boards():
    """(depth, cells, moves) for every Hard level, easiest first."""
    buckets = {depth: [] for depth in HARD_DEPTH_COUNTS}
    seen_canon = set()
    seen_boards = set()
    rng = random.Random(7)
    units = [color for color in range(1, 8) for _ in range(4)]
    while any(len(buckets[d]) < n for d, n in HARD_DEPTH_COUNTS.items()):
        rng.shuffle(units)
        tubes = tuple(tuple(units[i:i + 4]) for i in range(0, 28, 4))
        if any(len(set(tube)) == 1 for tube in tubes):
            continue
        state = tubes + ((), ())
        key = tuple(sorted(state))
        if key in seen_boards:
            continue
        seen_boards.add(key)
        found = shortest(state)
        if found is None:
            continue
        depth, moves = found
        if depth not in buckets or len(buckets[depth]) >= HARD_DEPTH_COUNTS[depth]:
            continue
        canonical = canon7(state)
        if canonical in seen_canon:
            continue
        seen_canon.add(canonical)
        buckets[depth].append((depth, state, moves))
    return [level for depth in sorted(buckets) for level in buckets[depth]]


def canon5(state):
    """Canonical form over all 5-colour relabelings and tube reorderings."""
    best = None
    for perm in permutations(range(1, 6)):
        relabeled = tuple(sorted(
            tuple(perm[c - 1] if c else 0 for c in tube) for tube in state
        ))
        if best is None or relabeled < best:
            best = relabeled
    return best


def canon7(state):
    """Canonical form over all 7-colour relabelings and tube reorderings."""
    best = None
    for perm in permutations(range(1, 8)):
        relabeled = tuple(sorted(
            tuple(perm[c - 1] if c else 0 for c in tube) for tube in state
        ))
        if best is None or relabeled < best:
            best = relabeled
    return best


def canon(state):
    best = None
    for perm in permutations(range(3)):
        relabeled = tuple(sorted(tuple(perm[c] for c in tube) for tube in state))
        if best is None or relabeled < best:
            best = relabeled
    return best


def solved(state):
    return any(state) and all(
        len(tube) == 4 and len(set(tube)) == 1 for tube in state if tube
    )


def pours(state):
    out = []
    for src, tube in enumerate(state):
        if not tube:
            continue
        color = tube[-1]
        run = 1
        while run < len(tube) and tube[-1 - run] == color:
            run += 1
        for dst, other in enumerate(state):
            if src == dst or len(other) == 4:
                continue
            if other and other[-1] != color:
                continue
            amount = min(run, 4 - len(other))
            nxt = list(state)
            nxt[src] = tube[:-amount]
            nxt[dst] = other + (color,) * amount
            out.append((tuple(nxt), src, dst))
    return out


def shortest(state):
    """(pours, moves) of a shortest solution, or None if there is none."""
    queue = deque([state])
    seen = {tuple(sorted(state))}
    parent = {}
    goal = None
    while queue:
        current = queue.popleft()
        if solved(current):
            goal = current
            break
        for nxt, src, dst in pours(current):
            key = tuple(sorted(nxt))
            if key not in seen:
                seen.add(key)
                parent[nxt] = (current, src, dst)
                queue.append(nxt)
    if goal is None:
        return None
    path = []
    current = goal
    while current in parent:
        previous, src, dst = parent[current]
        path.append((src, dst))
        current = previous
    path.reverse()
    return len(path), path


def all_candidates():
    mixed = [t for t in product(range(3), repeat=4) if len(set(t)) > 1]
    boards = set()
    for a in mixed:
        for b in mixed:
            used = [a.count(c) + b.count(c) for c in range(3)]
            if any(n > 4 for n in used):
                continue
            need = [4 - n for n in used]

            def fill(prefix, left):
                if len(prefix) == 4:
                    yield tuple(prefix)
                    return
                for c in range(3):
                    if left[c]:
                        left[c] -= 1
                        yield from fill(prefix + [c], left)
                        left[c] += 1

            for c in fill([], need):
                if len(set(c)) == 1:
                    continue
                boards.add(canon((a, b, c, (), ())))
    return boards


def relabel(tube):
    return tuple(COLOR_MAP[c] for c in tube)


def actual_board(canonical, index):
    """Place mixed tubes left and empties right, rotating tube order per level."""
    if index == 4:
        return ORIGINAL_CELLS
    mixed = [relabel(t) for t in canonical if t]
    rot = index % 3
    ordered = mixed[rot:] + mixed[:rot]
    return tuple(ordered) + ((0, 0, 0, 0), (0, 0, 0, 0))


def map_moves(canonical, moves, index):
    """Translate canonical tube indices into the actual slot order."""
    if index == 4:
        return ORIGINAL_MOVES
    rot = index % 3
    # canonical tube c is mixed[c - 2] for c >= 2, empty[c] for c < 2.
    mixed = [canonical[2 + ((i + rot) % 3)] for i in range(3)]
    actual = [None] * 5
    for i in range(3):
        actual[2 + ((i + rot) % 3)] = i
    actual[0], actual[1] = 3, 4
    return tuple((actual[src], actual[dst]) for src, dst in moves)


def verify(cells, moves, depth):
    state = tuple(tuple(c for c in tube if c) for tube in cells)
    for src, dst in moves:
        legal = [(nxt, s, d) for nxt, s, d in pours(state) if s == src and d == dst]
        assert len(legal) == 1, f"illegal solution move {src}->{dst} in {state}"
        state = legal[0][0]
    assert solved(state), f"solution did not solve {cells}"
    assert len(moves) == depth, f"expected shortest {depth}, got {len(moves)}"


def main():
    boards = all_candidates()
    by_depth = defaultdict(list)
    depths = {}
    paths = {}
    for board in sorted(boards):
        depth, path = shortest(board)
        depths[board] = depth
        paths[board] = path
        by_depth[depth].append(board)
    assert {d: len(v) for d, v in sorted(by_depth.items())} == {
        4: 6, 5: 42, 6: 113, 7: 197, 8: 254, 9: 216, 10: 119, 11: 25
    }

    original = canon(tuple(tuple({BLUE: 0, YELLOW: 1, RED: 2}[c] for c in t if c) for t in ORIGINAL_CELLS))
    assert depths[original] == 6

    chosen = []
    for depth, count in sorted(DEPTH_COUNTS.items()):
        pool = by_depth[depth]
        if depth == 6:
            assert original in pool
            pool = [b for b in pool if b != original]
            count -= 1
        n = len(pool)
        picks = [pool[(k * n) // count] for k in range(count)]
        if depth == 6:
            picks = [original] + picks
        assert len(picks) == DEPTH_COUNTS[depth]
        chosen.extend((depth, b) for b in picks)

    assert len(chosen) == LEVEL_COUNT
    assert len({b for _, b in chosen}) == LEVEL_COUNT
    assert original in [b for _, b in chosen]
    assert any(b == original and i == 4 for i, (_, b) in enumerate(chosen))

    levels = []
    all_moves = []
    all_depths = []
    for index, (depth, canonical) in enumerate(chosen):
        actual = actual_board(canonical, index)
        moves = map_moves(canonical, paths[canonical], index)
        verify(actual, moves, depth)
        levels.append(actual)
        all_moves.extend(src * 5 + dst for src, dst in moves)
        all_depths.append(depth)

    medium = []
    medium_depths = []
    medium_packed = []
    for depth, cells, moves in medium_boards():
        verify(cells, moves, depth)
        medium.append(cells)
        medium_depths.append(depth)
        medium_packed.extend(src * 7 + dst for src, dst in moves)

    hard = []
    hard_depths = []
    hard_packed = []
    for depth, cells, moves in hard_boards():
        verify(cells, moves, depth)
        hard.append(cells)
        hard_depths.append(depth)
        hard_packed.extend(src * 9 + dst for src, dst in moves)

    lines = []
    lines.append("/// 100 Easy boards (4-11 pours), 100 Medium (13-18) and 100 Hard (19-24).")
    lines.append("/// Generated and verified by tools/watersort/levels.py.")
    lines.append("/// Easy: 5 tubes, 3 colours (20 cells).")
    lines.append("/// Medium: 7 tubes, 5 colours (28 cells).")
    lines.append("/// Hard: 9 tubes, 7 colours (36 cells).")
    lines.append("/// Each tube is four cells from bottom to top:")
    lines.append("/// 0 empty, 1 red, 2 yellow, 3 blue, 4 green, 5 purple, 6 orange, 7 pink.")
    lines.append("/// Easy: 3 mixed full + 2 empty. Medium: 5 + 2. Hard: 7 + 2.")
    lines.append("namespace watersort_sim;")
    lines.append("")
    lines.append(f"priv const LEVEL_COUNT: u64 = {LEVEL_COUNT}")
    lines.append("")
    lines.append(f"priv const LEVEL_CELLS: [u8; {LEVEL_COUNT * 20}] = [")
    for index, (depth, cells) in enumerate(zip(all_depths, levels)):
        flat = [cell for tube in cells for cell in tube]
        if index:
            lines.append("")
        lines.append(f"    // {index + 1:03d}: {depth} pours")
        for start in range(0, 20, 10):
            chunk = ", ".join(str(v) for v in flat[start:start + 10])
            comma = "," if start + 10 < 20 or index + 1 < LEVEL_COUNT else ""
            lines.append(f"    {chunk}{comma}")
    lines.append("]")
    lines.append("")
    lines.append("/// Move history lengths for the stored shortest solutions.")
    lines.append(f"priv const SOLUTION_LENGTHS: [u8; {LEVEL_COUNT}] = [")
    for start in range(0, LEVEL_COUNT, 10):
        chunk = ", ".join(str(v) for v in all_depths[start:start + 10])
        comma = "," if start + 10 < LEVEL_COUNT else ""
        lines.append(f"    {chunk}{comma}")
    lines.append("]")
    lines.append("")
    lines.append("/// Shortest solutions, each move packed as from * 5 + to.")
    lines.append(f"priv const SOLUTION_MOVES: [u8; {len(all_moves)}] = [")
    offset = 0
    for index, length in enumerate(all_depths):
        chunk = ", ".join(str(v) for v in all_moves[offset:offset + length])
        offset += length
        comma = "," if index + 1 < LEVEL_COUNT else ""
        lines.append(f"    {chunk}{comma}  // {index + 1:03d}")
    lines.append("]")
    lines.append("")
    lines.append("priv fn level_cells(index: u64) -> [u8; 20] {")
    lines.append("    let cells: [u8; 20] = [0; 20]")
    lines.append("    if index >= LEVEL_COUNT { return cells }")
    lines.append("    let base = index * 20")
    lines.append("    for i in 0..20u64 { cells[i] = LEVEL_CELLS[base + i] }")
    lines.append("    cells")
    lines.append("}")
    lines.append("")
    lines.append("/// Medium-mode levels: five colours (red, yellow, blue, green,")
    lines.append("/// purple), five mixed full tubes and two empty tubes in a seven-tube row.")
    lines.append(f"priv const MEDIUM_LEVEL_COUNT: u64 = {len(medium)}")
    lines.append("")
    lines.append(f"priv const MEDIUM_LEVEL_CELLS: [u8; {len(medium) * 28}] = [")
    for index, (depth, cells) in enumerate(zip(medium_depths, medium)):
        flat = [cell for tube in cells for cell in (tuple(tube) + (0,) * (4 - len(tube)))]
        assert len(flat) == 28
        if index:
            lines.append("")
        lines.append(f"    // {index + 1:03d}: {depth} pours")
        for start in range(0, 28, 14):
            chunk = ", ".join(str(v) for v in flat[start:start + 14])
            comma = "," if start + 14 < 28 or index + 1 < len(medium) else ""
            lines.append(f"    {chunk}{comma}")
    lines.append("]")
    lines.append("")
    lines.append("/// Move history lengths for the stored shortest Medium solutions.")
    lines.append(f"priv const MEDIUM_SOLUTION_LENGTHS: [u8; {len(medium)}] = [")
    for start in range(0, len(medium), 10):
        chunk = ", ".join(str(v) for v in medium_depths[start:start + 10])
        comma = "," if start + 10 < len(medium) else ""
        lines.append(f"    {chunk}{comma}")
    lines.append("]")
    lines.append("")
    lines.append("/// Shortest Medium solutions, each move packed as from * 7 + to.")
    lines.append(f"priv const MEDIUM_SOLUTION_MOVES: [u8; {len(medium_packed)}] = [")
    offset = 0
    for index, length in enumerate(medium_depths):
        chunk = ", ".join(str(v) for v in medium_packed[offset:offset + length])
        offset += length
        comma = "," if index + 1 < len(medium) else ""
        lines.append(f"    {chunk}{comma}  // {index + 1:03d}")
    lines.append("]")
    lines.append("")
    lines.append("priv fn medium_level_cells(index: u64) -> [u8; 28] {")
    lines.append("    let cells: [u8; 28] = [0; 28]")
    lines.append("    if index >= MEDIUM_LEVEL_COUNT { return cells }")
    lines.append("    let base = index * 28")
    lines.append("    for i in 0..28u64 { cells[i] = MEDIUM_LEVEL_CELLS[base + i] }")
    lines.append("    cells")
    lines.append("}")
    lines.append("")
    lines.append("/// Hard-mode levels: seven colours (red, yellow, blue, green,")
    lines.append("/// purple, orange, pink), seven mixed full tubes and two empty tubes")
    lines.append("/// in a nine-tube row.")
    lines.append(f"priv const HARD_LEVEL_COUNT: u64 = {len(hard)}")
    lines.append("")
    lines.append(f"priv const HARD_LEVEL_CELLS: [u8; {len(hard) * 36}] = [")
    for index, (depth, cells) in enumerate(zip(hard_depths, hard)):
        flat = [cell for tube in cells for cell in (tuple(tube) + (0,) * (4 - len(tube)))]
        assert len(flat) == 36
        if index:
            lines.append("")
        lines.append(f"    // {index + 1:03d}: {depth} pours")
        for start in range(0, 36, 18):
            chunk = ", ".join(str(v) for v in flat[start:start + 18])
            comma = "," if start + 18 < 36 or index + 1 < len(hard) else ""
            lines.append(f"    {chunk}{comma}")
    lines.append("]")
    lines.append("")
    lines.append("/// Move history lengths for the stored shortest Hard solutions.")
    lines.append(f"priv const HARD_SOLUTION_LENGTHS: [u8; {len(hard)}] = [")
    for start in range(0, len(hard), 10):
        chunk = ", ".join(str(v) for v in hard_depths[start:start + 10])
        comma = "," if start + 10 < len(hard) else ""
        lines.append(f"    {chunk}{comma}")
    lines.append("]")
    lines.append("")
    lines.append("/// Shortest Hard solutions, each move packed as from * 9 + to.")
    lines.append(f"priv const HARD_SOLUTION_MOVES: [u8; {len(hard_packed)}] = [")
    offset = 0
    for index, length in enumerate(hard_depths):
        chunk = ", ".join(str(v) for v in hard_packed[offset:offset + length])
        offset += length
        comma = "," if index + 1 < len(hard) else ""
        lines.append(f"    {chunk}{comma}  // {index + 1:03d}")
    lines.append("]")
    lines.append("")
    lines.append("priv fn hard_level_cells(index: u64) -> [u8; 36] {")
    lines.append("    let cells: [u8; 36] = [0; 36]")
    lines.append("    if index >= HARD_LEVEL_COUNT { return cells }")
    lines.append("    let base = index * 36")
    lines.append("    for i in 0..36u64 { cells[i] = HARD_LEVEL_CELLS[base + i] }")
    lines.append("    cells")
    lines.append("}")
    lines.append("")
    OUT.write_text("\n".join(lines))
    print(f"wrote {OUT.relative_to(ROOT)}: {len(levels)} easy levels, "
          f"{len(all_moves)} easy moves, depths {min(all_depths)}..{max(all_depths)}")
    print(f"medium levels: {len(medium)}, depths {medium_depths}, "
          f"{len(medium_packed)} moves")
    print(f"hard levels: {len(hard)}, depths {hard_depths}, "
          f"{len(hard_packed)} moves")


if __name__ == "__main__":
    main()
