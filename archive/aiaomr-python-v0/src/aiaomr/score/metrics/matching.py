"""符号节点匹配协议（spec-structural-scoring §5.1.1）：闭集校验 + 最大权二分。

纯数据契约：节点/边都是 dict，本模块不 import 任何实现模块。bbox 模式权重 =
class-aware IoU × 检测分，IoU < T_MATCH 的配对不可行；key 模式给 truth 派生的
note 级 GT 用 `(measure, beat, string, fret)` 精确键。多对一/一对多只在边上体现，
节点匹配本身严格 1:1：chord 是虚拟 onset 节点，k 个 head 各连一条 head→chord 边、
不参与 bbox 匹配（靠匹配后的成员 head 结构配对）；beam_group 一个组节点可有多条
beam-group 边连多个 beam_segment，但每条边仍是一对一端点。
"""

from __future__ import annotations

from dataclasses import dataclass

#: 节点类别闭集（spec §5.1.1，含 chord 虚拟 onset 节点）。
KIND_ORDER = ("head", "stem", "beam_segment", "beam_group", "flag", "rest", "dot",
              "accidental", "tie_arc", "tab_block", "chord")
NODE_KINDS = frozenset(KIND_ORDER)
#: 类别映射（检测 kind → GT kind）：跨类不匹配，近似类（head↔rest）不算命中。
MATCH_CLASS = {kind: kind for kind in KIND_ORDER}
EDGE_TYPES = (
    "head-stem", "stem-beam", "beam-group", "flag-stem", "tab-note",
    "rest-tab", "dot-attach", "tie", "chord-member",
)
EDGE_STATUSES = ("support", "negative", "neutral")
DECISION_STATES = ("accepted", "abstained", "conflict")
#: bbox 模式最小 IoU：低于它的配对视作不可行（spec §5.1.1，初值待真实关系 GT 标定）。
T_MATCH = 0.3
KEY_FIELDS = ("measure", "beat", "string", "fret")
#: 边类型 → (允许的 source kind, 允许的 target kind)，方向写死；tie_arc 只连 tie 边。
EDGE_ENDPOINTS = {
    "head-stem": (frozenset({"head"}), frozenset({"stem"})),
    "stem-beam": (frozenset({"stem"}), frozenset({"beam_segment"})),
    "beam-group": (frozenset({"beam_segment"}), frozenset({"beam_group"})),
    "flag-stem": (frozenset({"flag"}), frozenset({"stem"})),
    "tab-note": (frozenset({"tab_block"}), frozenset({"head"})),
    "rest-tab": (frozenset({"rest"}), frozenset({"tab_block"})),
    "dot-attach": (frozenset({"dot"}), frozenset({"head", "rest"})),
    "tie": (frozenset({"head", "tie_arc"}), frozenset({"head", "tie_arc"})),
    "chord-member": (frozenset({"head"}), frozenset({"chord"})),
}


@dataclass(frozen=True)
class NodeMatch:
    """一次节点匹配的结果；det_to_gt 是检测 id → GT id 的函数（一对多只在边上）。"""

    mode: str
    det_to_gt: dict[str, str]
    gt_to_det: dict[str, tuple[str, ...]]
    unmatched_detect: tuple[str, ...]
    unmatched_gt: tuple[str, ...]
    weights: dict[str, float]
    multi_to_one: dict[str, int]


def _number(value, label: str) -> float:
    if isinstance(value, bool) or not isinstance(value, (int, float)):
        raise ValueError(f"{label} 必须是 0..1 的数值")
    number = float(value)
    if not 0.0 <= number <= 1.0:
        raise ValueError(f"{label} 超出 0..1：{number}")
    return number


def _bbox(raw, label: str):
    if raw is None:
        return None
    if not isinstance(raw, (list, tuple)) or len(raw) != 4:
        raise ValueError(f"{label} 的 bbox 必须是 [x0,y0,x1,y1] 或 null")
    try:
        values = [float(item) for item in raw]
    except (TypeError, ValueError):
        raise ValueError(f"{label} 的 bbox 含非数值") from None
    if values[0] > values[2] or values[1] > values[3]:
        raise ValueError(f"{label} 的 bbox 端点顺序非法：{values}")
    return values


def _key(raw, label: str):
    if raw is None:
        return None
    if not isinstance(raw, dict):
        raise ValueError(f"{label} 的 key 必须是对象或 null")
    unknown = set(raw) - set(KEY_FIELDS)
    if unknown:
        raise ValueError(f"{label} 的 key 含未知字段：{sorted(unknown)}")
    result = {}
    for field in KEY_FIELDS:
        value = raw.get(field)
        if value is None:
            continue
        if isinstance(value, bool) or not isinstance(value, int):
            raise ValueError(f"{label} 的 key.{field} 必须是整数")
        result[field] = value
    return result


def validate_nodes(nodes, *, source: str = "detect") -> dict[str, dict]:
    """校验节点闭集/schema，返回 id → 规范化节点。"""
    if not isinstance(nodes, list):
        raise ValueError(f"{source}.nodes 必须是数组")
    result: dict[str, dict] = {}
    for index, node in enumerate(nodes):
        label = f"{source} 第 {index} 个节点"
        if not isinstance(node, dict):
            raise ValueError(f"{label} 必须是对象")
        node_id = node.get("id")
        if not isinstance(node_id, str) or not node_id:
            raise ValueError(f"{label} 缺字符串 id")
        if node_id in result:
            raise ValueError(f"{source} 节点 id 重复：{node_id}")
        kind = node.get("kind")
        if kind not in NODE_KINDS:
            raise ValueError(f"{source} 节点 {node_id} 的 kind 不在闭集内：{kind}")
        score = node.get("score")
        result[node_id] = {
            "id": node_id,
            "kind": kind,
            "bbox": _bbox(node.get("bbox"), f"{source} 节点 {node_id}"),
            "key": _key(node.get("key"), f"{source} 节点 {node_id}"),
            "score": None if score is None else _number(score, f"{source} 节点 {node_id} 的 score"),
            "evidence": node.get("evidence"),
        }
    return result


def validate_edges(edges, nodes_by_id: dict[str, dict], *, source: str = "detect",
                   require_score: bool = True) -> list[dict]:
    """校验边闭集/方向/端点类别；检测边必须带 status+score（禁止 bool-only 边）。"""
    if not isinstance(edges, list):
        raise ValueError(f"{source}.edges 必须是数组")
    result: list[dict] = []
    for index, edge in enumerate(edges):
        label = f"{source} 第 {index} 条关系边"
        if not isinstance(edge, dict):
            raise ValueError(f"{label} 必须是对象（禁止 bool-only 边）")
        edge_type = edge.get("edge_type")
        if edge_type not in EDGE_ENDPOINTS:
            raise ValueError(f"{label} 的 edge_type 不在闭集内：{edge_type}")
        status = edge.get("status")
        if require_score:
            if "status" not in edge or "score" not in edge:
                raise ValueError(f"{label} 缺 status/score（禁止 bool-only 边）")
            if status not in EDGE_STATUSES:
                raise ValueError(f"{label} 的 status 不在闭集内：{status}")
            score = _number(edge["score"], f"{label} 的 score")
        else:
            status = "support" if status is None else status
            if status not in EDGE_STATUSES:
                raise ValueError(f"{label} 的 status 不在闭集内：{status}")
            score = None if edge.get("score") is None else _number(edge["score"], f"{label} 的 score")
        source_id, target_id = edge.get("source_id"), edge.get("target_id")
        for name, value in (("source_id", source_id), ("target_id", target_id)):
            if not isinstance(value, str) or value not in nodes_by_id:
                raise ValueError(f"{label} 的 {name} 引用了不存在的节点：{value}")
        allowed_sources, allowed_targets = EDGE_ENDPOINTS[edge_type]
        source_kind = nodes_by_id[source_id]["kind"]
        target_kind = nodes_by_id[target_id]["kind"]
        if source_kind not in allowed_sources or target_kind not in allowed_targets:
            raise ValueError(
                f"{label} 端点类别不合法：{edge_type} 不允许 {source_kind} -> {target_kind}"
            )
        margin = edge.get("margin")
        if margin is not None:
            if isinstance(margin, bool) or not isinstance(margin, (int, float)):
                raise ValueError(f"{label} 的 margin 必须是数值或 null")
            margin = float(margin)
        result.append({
            "edge_type": edge_type, "source_id": source_id, "target_id": target_id,
            "status": status, "score": score, "margin": margin,
            "evidence": edge.get("evidence"),
        })
    return result


def iou(left, right) -> float:
    """两个 bbox 的 IoU；任一为 null 记 0。"""
    if left is None or right is None:
        return 0.0
    width = max(0.0, min(left[2], right[2]) - max(left[0], right[0]))
    height = max(0.0, min(left[3], right[3]) - max(left[1], right[1]))
    intersection = width * height
    union = ((left[2] - left[0]) * (left[3] - left[1])
             + (right[2] - right[0]) * (right[3] - right[1]) - intersection)
    return intersection / union if union > 0.0 else 0.0


def max_weight_matching(weights: list[list[float]]) -> list[tuple[int, int]]:
    """最大权二分（匈牙利算法，O(n^3)）；weights[i][j] = 0 表示该配对不可行。"""
    rows = len(weights)
    cols = len(weights[0]) if rows else 0
    if not rows or not cols:
        return []
    size = max(rows, cols)
    best = max(max(row) for row in weights)
    cost = [[0.0] * size for _ in range(size)]
    for row in range(size):
        values = weights[row] if row < rows else []
        for col in range(size):
            weight = values[col] if col < len(values) else 0.0
            cost[row][col] = best - weight
    infinity = float("inf")
    row_potential = [0.0] * (size + 1)
    col_potential = [0.0] * (size + 1)
    column_match = [0] * (size + 1)
    previous = [0] * (size + 1)
    for row in range(1, size + 1):
        column_match[0] = row
        current = 0
        minimum = [infinity] * (size + 1)
        used = [False] * (size + 1)
        while True:
            used[current] = True
            current_row = column_match[current]
            delta, next_column = infinity, 0
            for column in range(1, size + 1):
                if used[column]:
                    continue
                reduced = (cost[current_row - 1][column - 1]
                           - row_potential[current_row] - col_potential[column])
                if reduced < minimum[column]:
                    minimum[column] = reduced
                    previous[column] = current
                if minimum[column] < delta:
                    delta, next_column = minimum[column], column
            for column in range(size + 1):
                if used[column]:
                    row_potential[column_match[column]] += delta
                    col_potential[column] -= delta
                else:
                    minimum[column] -= delta
            current = next_column
            if column_match[current] == 0:
                break
        while current:
            next_column = previous[current]
            column_match[current] = column_match[next_column]
            current = next_column
    pairs = []
    for column in range(1, size + 1):
        row = column_match[column]
        if row and row <= rows and column <= cols and weights[row - 1][column - 1] > 0.0:
            pairs.append((row - 1, column - 1))
    return sorted(pairs)


def _x_center(node: dict) -> float:
    bbox = node["bbox"]
    return (bbox[0] + bbox[2]) / 2.0 if bbox else 0.0


def has_note_key(node: dict) -> bool:
    """key 模式只匹配声明了 note 级键（至少 measure/beat）的节点；空 key 视为没有。"""
    key = node["key"]
    return key is not None and "measure" in key and "beat" in key


def _match_key(det_map: dict[str, dict], gt_map: dict[str, dict]) -> dict[str, str]:
    """key 模式：同类别 + (measure,beat,string,fret) 全等；同键多候选按 x/score 定序。"""
    det_groups: dict[tuple, list[str]] = {}
    gt_groups: dict[tuple, list[str]] = {}
    for node_map, groups in ((det_map, det_groups), (gt_map, gt_groups)):
        for node_id in sorted(node_map):
            node = node_map[node_id]
            if not has_note_key(node):
                continue
            key = (MATCH_CLASS[node["kind"]],
                   tuple(node["key"].get(field) for field in KEY_FIELDS))
            groups.setdefault(key, []).append(node_id)
    pairs: dict[str, str] = {}
    for group_key in sorted(gt_groups):
        det_ids = det_groups.get(group_key)
        if not det_ids:
            continue
        gt_ids = sorted(gt_groups[group_key], key=lambda item: (_x_center(gt_map[item]), item))
        det_ids = sorted(det_ids, key=lambda item: (
            -(det_map[item]["score"] or 0.0), _x_center(det_map[item]), item))
        for det_id, gt_id in zip(det_ids, gt_ids):
            pairs[det_id] = gt_id
    return pairs


def _match_bbox(det_map: dict[str, dict], gt_map: dict[str, dict], t_match: float):
    pairs: dict[str, str] = {}
    weights: dict[str, float] = {}
    classes = ({MATCH_CLASS[node["kind"]] for node in det_map.values()}
               & {MATCH_CLASS[node["kind"]] for node in gt_map.values()})
    for match_class in sorted(classes - {"chord"}):
        det_ids = sorted(item for item in det_map
                         if MATCH_CLASS[det_map[item]["kind"]] == match_class)
        gt_ids = sorted(item for item in gt_map
                        if MATCH_CLASS[gt_map[item]["kind"]] == match_class)
        matrix = [[0.0] * len(gt_ids) for _ in det_ids]
        for row, det_id in enumerate(det_ids):
            for column, gt_id in enumerate(gt_ids):
                overlap = iou(det_map[det_id]["bbox"], gt_map[gt_id]["bbox"])
                if overlap >= t_match:
                    score = det_map[det_id]["score"]
                    matrix[row][column] = overlap * (1.0 if score is None else score)
        for row, column in max_weight_matching(matrix):
            if matrix[row][column] > 0.0:
                pairs[det_ids[row]] = gt_ids[column]
                weights[det_ids[row]] = matrix[row][column]
    return pairs, weights


def _chord_members(edges, kinds: dict[str, str]) -> dict[str, set[str]]:
    members: dict[str, set[str]] = {}
    for edge in edges:
        if edge.get("edge_type") != "chord-member":
            continue
        source_id, target_id = edge.get("source_id"), edge.get("target_id")
        if source_id not in kinds or target_id not in kinds:
            continue
        source_class = MATCH_CLASS[kinds[source_id]]
        target_class = MATCH_CLASS[kinds[target_id]]
        if target_class == "chord" and source_class == "head":
            members.setdefault(target_id, set()).add(source_id)
        elif source_class == "chord" and target_class == "head":
            members.setdefault(source_id, set()).add(target_id)
    return members


def _match_chords(det_map, gt_map, det_to_gt, det_edges, gt_edges):
    """chord 不参与 bbox 匹配：按“已匹配成员 head 的交集”做最大权二分。"""
    det_chords = sorted(item for item in det_map
                        if MATCH_CLASS[det_map[item]["kind"]] == "chord")
    gt_chords = sorted(item for item in gt_map
                       if MATCH_CLASS[gt_map[item]["kind"]] == "chord")
    if not det_chords or not gt_chords:
        return {}, {}
    det_members = _chord_members(det_edges, {item: node["kind"] for item, node in det_map.items()})
    gt_members = _chord_members(gt_edges, {item: node["kind"] for item, node in gt_map.items()})
    matrix = [[0.0] * len(gt_chords) for _ in det_chords]
    for row, det_chord in enumerate(det_chords):
        mapped = {det_to_gt[head] for head in det_members.get(det_chord, ()) if head in det_to_gt}
        if not mapped:
            continue
        for column, gt_chord in enumerate(gt_chords):
            matrix[row][column] = float(len(mapped & gt_members.get(gt_chord, set())))
    pairs: dict[str, str] = {}
    weights: dict[str, float] = {}
    for row, column in max_weight_matching(matrix):
        if matrix[row][column] > 0.0:
            pairs[det_chords[row]] = gt_chords[column]
            weights[det_chords[row]] = matrix[row][column]
    return pairs, weights


def match_nodes(detect_nodes, gt_nodes, *, mode: str = "bbox", t_match: float = T_MATCH,
                detect_edges=(), gt_edges=()) -> NodeMatch:
    """节点匹配入口；bbox 模式需要 edges 才能给 chord 做结构匹配（不给则 chord 不匹配）。"""
    if mode not in ("bbox", "key"):
        raise ValueError(f"未知匹配模式：{mode}")
    det_map = validate_nodes(detect_nodes, source="detect")
    gt_map = validate_nodes(gt_nodes, source="gt")
    if mode == "key":
        pairs = _match_key(det_map, gt_map)
        weights: dict[str, float] = {}
        multi_to_one = {"chordStructural": 0, "beamGroupFanIn": 0}
    else:
        pairs, weights = _match_bbox(det_map, gt_map, t_match)
        chord_pairs, chord_weights = _match_chords(det_map, gt_map, pairs, detect_edges, gt_edges)
        pairs.update(chord_pairs)
        weights.update(chord_weights)
        multi_to_one = {"chordStructural": len(chord_pairs), "beamGroupFanIn": 0}
    unmatched_detect = tuple(sorted(set(det_map) - set(pairs)))
    unmatched_gt = tuple(sorted(set(gt_map) - set(pairs.values())))
    reverse: dict[str, list[str]] = {}
    for det_id, gt_id in pairs.items():
        reverse.setdefault(gt_id, []).append(det_id)
    return NodeMatch(
        mode=mode,
        det_to_gt=pairs,
        gt_to_det={gt_id: tuple(sorted(det_ids)) for gt_id, det_ids in reverse.items()},
        unmatched_detect=unmatched_detect,
        unmatched_gt=unmatched_gt,
        weights=weights,
        multi_to_one=multi_to_one,
    )
