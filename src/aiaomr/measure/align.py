"""几何数字块 ↔ 模型音的单调对齐（A8 对账、弦号分配共用，规格 §2.4、R-14）。

几何定坐标：块按 x 从左到右、音按 beat 顺序。非括号块对新的弹响、括号块对连音后半；
允许一侧缺项（连音后半没有新块、扫描多/少一个块），不硬配。
"""

from __future__ import annotations


def _has_digit(note) -> bool:
    return bool(note.digit if hasattr(note, "digit") else note.get("digit"))


def _is_tied(note) -> bool:
    return bool(
        note.tieFromPrevious
        if hasattr(note, "tieFromPrevious")
        else note.get("tieFromPrevious")
    )


def _match_score(block: dict, note) -> float:
    """几何块与模型音的匹配分：非括号块对新的弹响，括号块对连音后半。"""
    tied_block = bool(block.get("tied"))
    tied_note = _is_tied(note)
    has_digit = _has_digit(note)
    if tied_block:
        if tied_note:
            return 1.2
        return 0.5 if has_digit else 0.2
    if tied_note:
        return 0.1
    return 1.0 if has_digit else 0.1


def pair_blocks_to_notes(notes, blocks: list) -> list[tuple[int, int]]:
    """块↔音的单调对齐（DP 最长路打分），返回 (block_index, note_index) 升序对。

    A8 对账用它建立"模型音 ↔ 几何字形块"的对应，因此这里只做配对，不写弦号。
    """
    n_blocks, n_notes = len(blocks), len(notes)
    if n_blocks == 0:
        return []
    neg = -1e9
    dp = [[neg] * (n_notes + 1) for _ in range(n_blocks + 1)]
    move = [[None] * (n_notes + 1) for _ in range(n_blocks + 1)]
    dp[0][0] = 0.0
    for i in range(1, n_blocks + 1):
        dp[i][0] = dp[i - 1][0] - 0.3
        move[i][0] = "up"
    for j in range(1, n_notes + 1):
        penalty = -0.4 if _is_tied(notes[j - 1]) else -1.0
        dp[0][j] = dp[0][j - 1] + penalty
        move[0][j] = "left"
    for i in range(1, n_blocks + 1):
        for j in range(1, n_notes + 1):
            diagonal = dp[i - 1][j - 1] + _match_score(blocks[i - 1], notes[j - 1])
            up = dp[i - 1][j] - 0.3
            penalty = -0.4 if _is_tied(notes[j - 1]) else -1.0
            left = dp[i][j - 1] + penalty
            best, direction = diagonal, "diag"
            if up > best:
                best, direction = up, "up"
            if left > best:
                best, direction = left, "left"
            dp[i][j] = best
            move[i][j] = direction
    pairs: list[tuple[int, int]] = []
    i, j = n_blocks, n_notes
    while i > 0 or j > 0:
        direction = move[i][j]
        if direction == "diag":
            pairs.append((i - 1, j - 1))
            i, j = i - 1, j - 1
        elif direction == "up":
            i -= 1
        else:
            j -= 1
    pairs.reverse()
    return pairs


def geometry_strings(notes, blocks: list, string_count: int) -> list[int | None]:
    """按几何扫描出的 TAB 数字块给每个音定弦号；缺块的音继承相邻音的弦号。"""
    count = len(notes)
    if not blocks:
        return [None] * count
    if len(blocks) == count and not any(block.get("tied") for block in blocks):
        return [int(block["string"]) for block in blocks]

    pairs = pair_blocks_to_notes(notes, blocks)

    strings: list[int | None] = [None] * count
    for block_index, note_index in pairs:
        strings[note_index] = int(blocks[block_index]["string"])
    last: int | None = None
    for index in range(count):
        if strings[index] is not None:
            last = strings[index]
        elif last is not None:
            strings[index] = last
    first = next((value for value in strings if value is not None), None)
    return [first if value is None else value for value in strings]
