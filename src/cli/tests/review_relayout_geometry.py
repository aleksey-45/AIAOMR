"""V 行模式 review 重排几何回归检查（可重复脚本）。

用法（先跑一遍 CLI 生成 dump/review，再执行本脚本）：
    build\\ninja\\src\\cli\\aiaomr.exe run --input assessment\\V\\da_shi_sui_xiong_kou\\images \
        --out build\\tmp\\rvfix\\out --dump build\\tmp\\rvfix\\dump --review \
        --review-root build\\tmp\\rvfix\\review --review-group V --until measure \
        --class V --strings 4 --song da_shi_sui_xiong_kou
    .venv\\Scripts\\python.exe src\\cli\\tests\\review_relayout_geometry.py \
        --dump build\\tmp\\rvfix\\dump --review build\\tmp\\rvfix\\review \
        --group V --song da_shi_sui_xiong_kou

断言（全部从 dump 的 skeleton 数据确定性推导，不依赖任何 item bbox 启发式）：
1. 行划分：review 页按 skeleton systems 顺序分组；行矩形 = band ∪ 该 system 的 measure 框
   ∪ 签名字形/拍号事件框，目标页高 = 带系统来源页高度中位数（下限 4000px）。
2. 每个 measure 的 review "measure" item bbox 必须等于 mapping：measure.box 平移到目标行
   （容差 1px）。这能抓住"行归错/平移错"的漂移。
3. 每个签名字形 item 必须在 mapping 后的位置出现。
4. 每页 measure index 范围跨页严格递增（review 页按排序后行序输出）。

退出码 0 = 通过；非 0 = 有断言失败（打印前若干条失败明细）。
"""
import argparse
import json
import os
import sys

import cv2


def load_json(path):
    with open(path, encoding='utf-8') as f:
        return json.load(f)


def unite(a, b):
    return [min(a[0], b[0]), min(a[1], b[1]), max(a[2], b[2]), max(a[3], b[3])]


def build_rows(skeleton, page_sizes):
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
    pages_with_systems = sorted({s['page'] for s in systems})
    heights = sorted(page_sizes[p][0] for p in pages_with_systems if p in page_sizes)
    target = max(4000, heights[len(heights) // 2]) if heights else 4000
    rows = []
    dest_page, dest_y, rows_in_page = 0, 0, 0
    for system in systems:
        image = page_sizes.get(system['page'])
        if image is None:
            continue
        rect = rects[system['index']]
        rect = [max(rect[0], 0), max(rect[1], 0), min(rect[2], image[1]),
                min(rect[3], image[0])]
        height = rect[3] - rect[1]
        if rows_in_page > 0 and dest_y + height > target:
            dest_page += 1
            dest_y = 0
            rows_in_page = 0
        rows.append({'system': system['index'], 'page': system['page'], 'rect': rect,
                     'dest_page': dest_page, 'y0': dest_y})
        dest_y += height
        rows_in_page += 1
    return rows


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
    rows = build_rows(skeleton, page_sizes)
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
        measure_items[int(item['label'][1:])] = item

    failures = []
    checked = 0
    for index, measure in measures.items():
        item = measure_items.get(index)
        if item is None:
            failures.append(f'measure {index}: missing review item')
            continue
        row = row_by_system[measure['system']]
        box = measure['box']
        expected = (box[0] - row['rect'][0], box[1] - row['rect'][1] + row['y0'],
                    box[2] - box[0], box[3] - box[1])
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
        expected_x = glyph['box'][0] - row['rect'][0]
        expected_y = glyph['box'][1] - row['rect'][1] + row['y0']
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
        shift_x = box[0] + offset[0] - row['rect'][0]
        shift_y = box[1] + offset[1] - row['rect'][1] + row['y0']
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
                                f'{tuple(round(v) for v in expected)} not found on '
                                f'{page_name}')
            beam_checked += 1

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
          f'beams={beam_checked} stage={args.stage} failures={len(failures)}')
    for message in failures[:10]:
        print('  FAIL', message)
    if failures:
        return 1
    print('PASS: relayout geometry consistent with deterministic system mapping')
    return 0


if __name__ == '__main__':
    sys.exit(main())
