"""V 行模式 review 重排几何回归检查（可重复脚本）。

用法（先跑一遍 CLI 生成 dump/review，再执行本脚本）：
    build\\ninja\\src\\cli\\aiaomr.exe run --input assessment\\V\\bass\\da_shi_sui_xiong_kou\\images \
        --out build\\tmp\\rvfix\\out --dump build\\tmp\\rvfix\\dump --review \
        --review-root build\\tmp\\rvfix\\review --review-group V --until measure \
        --class V --strings 4 --song da_shi_sui_xiong_kou
    .venv\\Scripts\\python.exe src\\cli\\tests\\review_relayout_geometry.py \
        --dump build\\tmp\\rvfix\\dump --review build\\tmp\\rvfix\\review \
        --group V --song da_shi_sui_xiong_kou

断言（全部从 dump 的 skeleton 数据确定性推导，不依赖任何 item bbox 启发式）：
1. 行划分：review 页按 skeleton systems 顺序分组；行矩形 = band ∪ 该 system 的 measure 框
   ∪ 签名字形/拍号事件框，页高上限 = 本页行宽 × 1.5（上限不是目标高度，行不拆开）。
2. 每个 measure 的 review "measure" item bbox 必须等于 mapping：measure.box 平移到目标行
   （容差 1px）。这能抓住"行归错/平移错"的漂移。
3. 每个签名字形 item 必须在 mapping 后的位置出现。
4. 每个 staff.json beam 的 bbox 必须等于 quad 经 staff_image 偏移 + 行 mapping 后的 bbox。
5. 逐 system 归属：用 staff.json / measure.json dump 统计每个 system 应有多少
   staff_ellipse/staff_line/beam/flag/glyph/staff_tie/tab_digit/tie/tab_mute/slide/measure item，
   再统计 review 中"中心落在该 system 目标行（dest page + y 区间）"的同类 item 数并逐一比对；
   任何 item 被映射到别的行/页都会使计数不一致而失败。另抽样校验 notehead 期望中心落在行内。
6. 每页 measure index 范围跨页严格递增（review 页按排序后行序输出）。
   多小节休止格（multi_rest_count>1）下游按契约不产出 staff/TAB item，脚本只打 INFO、不判失败。

退出码 0 = 通过；非 0 = 有断言失败（打印前若干条失败明细）。
"""
import argparse
import json
import math
import os
import sys

import cv2


def load_json(path):
    with open(path, encoding='utf-8') as f:
        return json.load(f)


def lround(value):
    """与 C++ std::lround 对齐（非负 half-up）；避免 Python round 的 banker's rounding。"""
    return int(math.floor(value + 0.5))


def unite(a, b):
    return [min(a[0], b[0]), min(a[1], b[1]), max(a[2], b[2]), max(a[3], b[3])]


def relayout_needed(skeleton):
    """与 C++ review_needs_row_relayout 相同口径：skeleton 顺序 vs (page, band.y) 自然顺序。"""
    systems = skeleton['systems']
    if len(systems) < 2:
        return False
    natural = sorted(range(len(systems)),
                     key=lambda i: (systems[i]['page'], systems[i]['band'][1]))
    return natural != list(range(len(systems)))


def build_rows(skeleton, page_sizes, relayout):
    systems = skeleton['systems']
    rects = {s['index']: list(s['band']) for s in systems}
    for measure in skeleton['measures']:
        rects[measure['system']] = unite(rects[measure['system']], measure['box'])
    for glyph in skeleton['meta'].get('signature_glyphs', []):
        if glyph['system'] in rects:
            rects[glyph['system']] = unite(rects[glyph['system']], glyph['box'])
    for event in skeleton['meta'].get('time_sig_events', []):
        if event['system'] in rects:
            rects[event['system']] = unite(rects[event['system']], event['box'])
    for system in systems:
        image = page_sizes.get(system['page'])
        if image is None:
            continue
        rect = rects[system['index']]
        rect = [max(rect[0], 0), max(rect[1], 0), min(rect[2], image[1]),
                min(rect[3], image[0])]
        rects[system['index']] = rect
    if not relayout:
        # 不触发行重排（P/S、本来有序的 V）：review 页 = purified 来源页，坐标不平移。
        return [{'system': system['index'], 'page': system['page'],
                 'rect': rects[system['index']], 'dest_page': system['page'], 'y0': 0}
                for system in systems if system['index'] in rects]
    pages_with_systems = sorted({s['page'] for s in systems})
    # 与 C++ kReviewPageHeightRatio 同口径：页高上限 = 本页行宽 × 1.5（上限不是目标高度）。
    ratio = 1.5
    rows = []
    dest_page, dest_y, rows_in_page, page_width = 0, 0, 0, 0
    for system in systems:
        image = page_sizes.get(system['page'])
        if image is None:
            continue
        rect = rects[system['index']]
        height = rect[3] - rect[1]
        height_cap = lround(page_width * ratio)
        if rows_in_page > 0 and dest_y + height > height_cap:
            dest_page += 1
            dest_y = 0
            rows_in_page = 0
            page_width = 0
        rows.append({'system': system['index'], 'page': system['page'], 'rect': rect,
                     'dest_page': dest_page, 'y0': dest_y})
        dest_y += height
        rows_in_page += 1
        page_width = max(page_width, rect[2] - rect[0])
    return rows


def map_point(x, y, row, relayout):
    """把源页坐标映射到 review 页坐标；不重排时原样返回。"""
    if not relayout:
        return x, y
    return x - row['rect'][0], y - row['rect'][1] + row['y0']


def map_size(width, height):
    return width, height


def staff_local_offset(dump_dir, measure_index):
    """Template-match dumped staff.png inside crop.png -> staff_image offset in crop coords."""
    skeleton_dir = os.path.join(dump_dir, 'skeleton')
    crop = cv2.imread(os.path.join(skeleton_dir, f'measure_{measure_index}.crop.png'))
    staff = cv2.imread(os.path.join(skeleton_dir, f'measure_{measure_index}.staff.png'))
    if crop is None or staff is None:
        return None
    if staff.shape[0] > crop.shape[0] or staff.shape[1] > crop.shape[1]:
        return None
    result = cv2.matchTemplate(crop, staff, cv2.TM_CCOEFF_NORMED)
    _min, maximum, _min_loc, max_loc = cv2.minMaxLoc(result)
    if maximum < 0.95:
        return None
    return max_loc


def find_annotations(review_root, group, song, stage):
    path = os.path.join(review_root, group, song, 'json',
                        f'annotations.{stage}.review.json')
    return load_json(path)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--dump', required=True, help='CLI --dump 根目录')
    parser.add_argument('--review', required=True, help='CLI --review-root/group 的父目录')
    parser.add_argument('--group', default='V')
    parser.add_argument('--song', required=True)
    parser.add_argument('--stage', default='measure')
    parser.add_argument('--tolerance', type=int, default=1)
    args = parser.parse_args()

    skeleton = load_json(os.path.join(args.dump, 'skeleton', 'skeleton.json'))
    page_sizes = {}
    purify = os.path.join(args.dump, 'purify')
    for name in os.listdir(purify):
        if name.endswith('.purified.png'):
            index = int(name.split('_')[1].split('.')[0]) - 1
            image = cv2.imread(os.path.join(purify, name))
            page_sizes[index] = image.shape
    # V 一律按行重新分页（purify 页是长条）；P/S 仍一页对一页。
    relayout = args.group == 'V' or relayout_needed(skeleton)
    rows = build_rows(skeleton, page_sizes, relayout)
    if not rows:
        print('FAIL: empty row plan')
        return 1
    row_by_system = {row['system']: row for row in rows}
    measures = {m['index']: m for m in skeleton['measures']}
    annotations = find_annotations(args.review, args.group, args.song, args.stage)

    measure_items = {}
    for item in annotations['items']:
        if item['kind'] != 'measure':
            continue
        label = str(item['label'])
        if not label.startswith('M'):
            continue
        # 标签可能是 M<cell>、M<cell> p<printed>、M<cell> x<multi_rest>；定位仍按 cell。
        measure_items[int(label[1:].split(' ', 1)[0])] = item

    failures = []
    checked = 0
    for index, measure in measures.items():
        item = measure_items.get(index)
        if item is None:
            failures.append(f'measure {index}: missing review item')
            continue
        row = row_by_system[measure['system']]
        box = measure['box']
        mapped_x, mapped_y = map_point(box[0], box[1], row, relayout)
        expected = (mapped_x, mapped_y, box[2] - box[0], box[3] - box[1])
        x0, y0, x1, y1 = item['bbox']
        actual = (x0, y0, x1 - x0, y1 - y0)
        tol = args.tolerance
        if any(abs(a - b) > tol for a, b in zip(actual, expected)):
            failures.append(f'measure {index}: actual={actual} expected={expected}')
        checked += 1

    signature_failures = 0
    for glyph in skeleton['meta'].get('signature_glyphs', []):
        row = row_by_system.get(glyph['system'])
        if row is None:
            continue
        expected_x, expected_y = map_point(glyph['box'][0], glyph['box'][1], row,
                                           relayout)
        kind = ('signature_clef' if glyph['kind'] == 'clef'
                else ('signature_time' if glyph['kind'] == 'time' else 'signature_key'))
        found = any(
            item['kind'] == kind and item['image'].startswith(
                f'page_{row["dest_page"] + 1:03d}')
            and abs(item['bbox'][0] - expected_x) <= args.tolerance
            and abs(item['bbox'][1] - expected_y) <= args.tolerance
            for item in annotations['items'])
        if not found:
            signature_failures += 1
    if signature_failures:
        failures.append(f'signature glyphs not at expected position: {signature_failures}')

    # beab bbox 回归：staff.json 的 quad 按 staff_image 偏移 + 行映射平移后必须与 review 的
    # beam bbox 一致。旧实现把未平移的 quad[0] 与平移后的点混进 min/max，bbox 会跨整页，
    # 进而让行重排把 beam 归到错误行（画到相邻行空白区），本断言专门抓这个失败模式。
    staff_path = os.path.join(args.dump, 'staff', 'staff.json')
    staff_cells = {}
    if os.path.exists(staff_path):
        staff_cells = {cell['index']: cell for cell in load_json(staff_path)['cells']}
    beams_by_page = {}
    for item in annotations['items']:
        if item['kind'] == 'beam':
            beams_by_page.setdefault(item['image'], []).append(item)
    beam_checked = 0
    for index, cell in staff_cells.items():
        measure = measures.get(index)
        if measure is None or not cell.get('beams'):
            continue
        offset = staff_local_offset(args.dump, index)
        if offset is None:
            continue
        row = row_by_system[measure['system']]
        box = measure['box']
        shift_x, shift_y = map_point(box[0] + offset[0], box[1] + offset[1], row,
                                     relayout)
        page_name = f'page_{row["dest_page"] + 1:03d}.measure.review.png'
        page_beams = beams_by_page.get(page_name, [])
        for beam in cell['beams']:
            quad_x = [point[0] for point in beam['quad']]
            quad_y = [point[1] for point in beam['quad']]
            expected = (min(quad_x) + shift_x, min(quad_y) + shift_y,
                        max(quad_x) + shift_x, max(quad_y) + shift_y)
            tolerance = max(2, args.tolerance)
            matched = any(
                all(abs(item['bbox'][axis] - expected[axis]) <= tolerance
                    for axis in range(4))
                for item in page_beams)
            if not matched:
                failures.append(f'beam measure {index}: expected bbox '
                                f'{tuple(lround(v) for v in expected)} not found on '
                                f'{page_name}')
            beam_checked += 1

    # 逐 system 归属回归（覆盖全部 systems）：用 dump 的 staff.json / measure.json 统计每个
    # system 应有的 staff/TAB/measure item 数，再与 review 中"落在该 system 目标行（dest page +
    # y 区间）"的同类 item 数比对。item 被映射到别的行/页 -> 该类计数对不上，本断言即失败。
    # 另外：多小节休止格（multi_rest_count>1）下游按契约不产出 staff/TAB item，期望为 0，
    # 脚本会把它列为 INFO（这是数据驱动，不是重排丢 item）。
    placement_checked = 0
    empty_rows = []
    data_empty_multirest = []
    measure_dump = {}
    measure_dump_path = os.path.join(args.dump, 'measure', 'measure.json')
    if os.path.exists(measure_dump_path):
        measure_dump = {cell['index']: cell
                        for cell in load_json(measure_dump_path)['measures']}
    rests_dump = {}
    rests_dump_path = os.path.join(args.dump, 'measure', 'rests.json')
    if os.path.exists(rests_dump_path):
        rests_dump = {cell['index']: cell
                      for cell in load_json(rests_dump_path)['rests']}
    rows_by_dest = {}
    for row in rows:
        rows_by_dest.setdefault(row['dest_page'], []).append(row)
    page_of_item = lambda item: int(item['image'].split('_')[1].split('.')[0]) - 1
    actual_per_system = {}
    outside_row = 0
    for item in annotations['items']:
        if item['kind'] in ('content', 'seam'):
            continue
        center_y = (item['bbox'][1] + item['bbox'][3]) / 2.0
        row = None
        for candidate in rows_by_dest.get(page_of_item(item), []):
            row_top = candidate['y0'] if relayout else candidate['rect'][1]
            height = candidate['rect'][3] - candidate['rect'][1]
            if row_top <= center_y < row_top + height:
                row = candidate
                break
        if row is None:
            outside_row += 1
            continue
        kinds = actual_per_system.setdefault(row['system'], {})
        kinds[item['kind']] = kinds.get(item['kind'], 0) + 1
    if outside_row:
        failures.append(f'{outside_row} items outside any review row (wrong page/offset)')
    evidence_kind_map = {'tab_digit': 'tab_digit', 'tab_tie': 'tie',
                         'tab_mute': 'tab_mute', 'tab_slide': 'slide'}
    for system in skeleton['systems']:
        system_index = system['index']
        system_measures = [m['index'] for m in skeleton['measures']
                           if m['system'] == system_index]
        if not system_measures:
            continue
        expected = {'measure': len(system_measures)}
        for measure_index in system_measures:
            cell = staff_cells.get(measure_index)
            if cell is not None:
                expected['staff_ellipse'] = expected.get('staff_ellipse', 0) + \
                    len(cell.get('noteheads', []))
                expected['staff_line'] = expected.get('staff_line', 0) + \
                    len(cell.get('stems', []))
                expected['beam'] = expected.get('beam', 0) + len(cell.get('beams', []))
                expected['flag'] = expected.get('flag', 0) + len(cell.get('flags', []))
                expected['glyph'] = expected.get('glyph', 0) + \
                    len(cell.get('accidentals', [])) + len(cell.get('dots', []))
                # 连接线按 kind 分：tie→staff_tie、slur→staff_slur（review item 同名）。
                for connector in cell.get('connectors', []):
                    connector_kind = 'staff_slur' if connector.get('kind') == 'slur' \
                        else 'staff_tie'
                    expected[connector_kind] = expected.get(connector_kind, 0) + 1
                for _slide in cell.get('slides', []):
                    expected['slide'] = expected.get('slide', 0) + 1
            cell_measure = measure_dump.get(measure_index)
            if cell_measure is not None:
                for evidence in cell_measure.get('evidence', []):
                    review_kind = evidence_kind_map.get(evidence['kind'])
                    if review_kind is None:
                        continue
                    expected[review_kind] = expected.get(review_kind, 0) + 1
            cell_rests = rests_dump.get(measure_index)
            if cell_rests is not None:
                # 休止附点也是 review 的 glyph item（rest.dot_boxes）。
                rest_dots = sum(len(rest.get('dot_boxes', []))
                                for rest in cell_rests.get('rests', []))
                if rest_dots:
                    expected['glyph'] = expected.get('glyph', 0) + rest_dots
        actual = actual_per_system.get(system_index, {})
        if not any(count > 0 for count in expected.values()):
            empty_rows.append(system_index)
        for kind, count in expected.items():
            got = actual.get(kind, 0)
            if got != count:
                failures.append(f'system {system_index}: {kind} count {got} != '
                                f'expected {count} (row placement)')
            placement_checked += 1
        # 抽样几何：该 system 前 5 个 notehead 的期望椭圆中心必须落在目标行 y 区间内。
        row = row_by_system[system_index]
        row_height = row['rect'][3] - row['rect'][1]
        for measure_index in system_measures:
            cell = staff_cells.get(measure_index)
            if cell is None or not cell.get('noteheads'):
                continue
            measure = measures[measure_index]
            offset = staff_local_offset(args.dump, measure_index)
            if offset is None:
                continue
            for head in cell['noteheads'][:5]:
                # notehead box = [x, y, w, h]（staff.json 用 w/h 格式）
                center_x = measure['box'][0] + offset[0] + head['box'][0] + head['box'][2] / 2.0
                center_y = measure['box'][1] + offset[1] + head['box'][1] + head['box'][3] / 2.0
                mapped_x, mapped_y = map_point(center_x, center_y, row, relayout)
                row_top = row['y0'] if relayout else row['rect'][1]
                if not (row_top <= mapped_y <= row_top + row_height):
                    failures.append(f'system {system_index} measure {measure_index}: '
                                    f'notehead mapped y {mapped_y:.1f} outside row '
                                    f'[{row_top}, {row_top + row_height}]')
            break
    for measure in skeleton['measures']:
        if measure.get('multi_rest_count', 1) > 1:
            data_empty_multirest.append(
                {'measure': measure['index'], 'printed': measure.get('printed', 0),
                 'multi_rest_count': measure['multi_rest_count']})

    page_ranges = {}
    for index, item in measure_items.items():
        page = item['image']
        page_ranges.setdefault(page, []).append(index)
    previous_max = None
    for page in sorted(page_ranges):
        low, high = min(page_ranges[page]), max(page_ranges[page])
        if previous_max is not None and low <= previous_max:
            failures.append(f'{page}: measure index range not increasing '
                            f'({low} <= previous max {previous_max})')
            break
        previous_max = high

    print(f'rows={len(rows)} measures={checked} pages={len(page_ranges)} '
          f'beams={beam_checked} systems={len(skeleton["systems"])} '
          f'placement_checks={placement_checked} stage={args.stage} '
          f'failures={len(failures)}')
    if empty_rows:
        print(f'  INFO systems with no dump-derived items: {empty_rows}')
    for info in data_empty_multirest:
        # 契约：多小节休止显示格下游不读 staff/TAB，review 无叠加是数据驱动，不是重排问题。
        print(f'  INFO multi_rest cell measure={info["measure"]} printed={info["printed"]} '
              f'count={info["multi_rest_count"]}: expected no staff/TAB overlays')
    for message in failures[:10]:
        print('  FAIL', message)
    if failures:
        return 1
    print('PASS: relayout geometry consistent with deterministic system mapping')
    return 0


if __name__ == '__main__':
    sys.exit(main())
