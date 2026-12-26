// T14 per-row ink ownership + shared-structure cut（实现；契约见 row_ownership.hpp 与
// docs/archive/reports/20261223_t14e_ownership_result.md）。只依赖 common、OpenCV 之外的内部
// 灰度/图像算子；不做 I/O、不改公共 API。
#include "row_ownership.hpp"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <limits>
#include <optional>
#include <utility>
#include <vector>

namespace aiaomr::purify::detail {
namespace {

// ---- 纯几何容差（均由 staff space deg 派生；不是页面 px 常量）----------------
constexpr double kTouchBandDeg = 0.45;      // 低音/高音/rest 触带判定
constexpr double kNearSideDeg = 0.80;       // 无锚定 gap ink 的近侧兜底
constexpr double kLedgerResidualDeg = 0.16; // ledger 线落在 1..6 个 staff space 的残差
constexpr int kLedgerMaxSpaces = 6;
constexpr double kLineBandDeg = 0.16; // staff/TAB 线厚/抗锯齿带（half band）
constexpr int kMinComponentArea = 3;

struct RowG {
    int orig{0}; // ScoreSystem.rows 下标（含 kDrop / kNumber）
    bool staff{true};
    double deg{10.0};
    std::vector<float> lines; // 净化页坐标
    int top{0};               // band-local 坐标（含端点）
    int bottom{0};
};

struct BarRun {
    int y0{0}; // band-local，含端点
    int y1{0};
    std::vector<int> rows; // R 下标
};

struct Bar {
    int x{0}; // 净化页 x
    int x0{0};
    int x1{0};
    std::vector<BarRun> runs;
};

struct Comp {
    std::vector<int> pix;           // band-local idx = ly*W + x
    int x0{0}, y0{0}, x1{0}, y1{0}; // band-local，含端点
    int area{0};
    int thick_n{0};
    double cx{0.0}, cy{0.0};
    std::vector<std::pair<int, int>> led; // (band-local y, run width px)
    bool arc{false};
    bool pure_ledger{false};
    std::vector<int> core;       // per R
    std::vector<int> thick_core; // per R
};

enum Kind : int { kUnset = 0, kRow = 1, kShared = 2, kDecor = 3 };
struct Lab {
    int kind{kUnset};
    int owner{-1};          // R 的 orig 下标（kRow）
    std::vector<int> touch; // R 的 orig 下标（kShared）
    // true = 未决 gap ink 的 shared 兜底：按行 band 切片（每行只拿自己 y 的那段）；
    // 真实跨行音乐符号（core 跨行 / arc 多 owner）保持整段复制给 touch 行的 T14 语义。
    bool band_clip{false};
};

struct Feat {
    double deg{10.0};
    std::vector<int> core;  // per R
    std::vector<int> tcore; // per R
    int thick{0};
    bool arc{false};
    bool pure_ledger{false};
    std::vector<std::pair<int, int>> led;
};

inline int clamp_int(int v, int lo, int hi) {
    return std::max(lo, std::min(hi, v));
}

inline bool x_overlap(const Comp& a, const Comp& b, double pad_px) {
    return static_cast<double>(a.x0) - pad_px <= static_cast<double>(b.x1) &&
           static_cast<double>(b.x0) - pad_px <= static_cast<double>(a.x1);
}

inline double vert_dist(const Comp& a, const Comp& b) {
    if (a.y1 <= b.y0) {
        return static_cast<double>(b.y0 - a.y1);
    }
    if (b.y1 <= a.y0) {
        return static_cast<double>(a.y0 - b.y1);
    }
    return 0.0;
}

double median_of(std::vector<double> values) {
    if (values.empty()) {
        return 10.0;
    }
    std::sort(values.begin(), values.end());
    const std::size_t n = values.size();
    return n % 2 == 1 ? values[n / 2] : 0.5 * (values[n / 2 - 1] + values[n / 2]);
}

} // namespace

bool compute_row_cut(const common::Image& image, const GrayImage& gray, float dark_cut,
                     const ScoreSystem& system, RowCutResult& out) {
    out = RowCutResult{};
    if (image.width <= 0 || image.height <= 0 || image.channels <= 0 || gray.width != image.width ||
        gray.height != image.height || system.rows.empty()) {
        return false;
    }
    const int W = image.width;
    const int H = image.height;
    const int cut = clamp_int(static_cast<int>(std::lround(dark_cut)), 1, 255);

    // ---- 行几何：只有含 >=2 条线位的 staff/TAB 行参与（kNumber 无几何，不算行）----
    std::vector<RowG> R;
    int staff_rows = 0;
    for (int oi = 0; oi < static_cast<int>(system.rows.size()); ++oi) {
        const RowLine& rl = system.rows[static_cast<std::size_t>(oi)];
        if (rl.kind == common::RowKind::kNumber || rl.lines.size() < 2) {
            continue;
        }
        RowG g;
        g.orig = oi;
        g.staff = rl.kind == common::RowKind::kStaff;
        g.lines = rl.lines;
        const double span = static_cast<double>(rl.lines.back() - rl.lines.front());
        g.deg = span / static_cast<double>(rl.lines.size() - 1);
        if (!(g.deg > 1.0)) {
            g.deg = system.deg > 1.0f ? static_cast<double>(system.deg) : 10.0;
        }
        R.push_back(std::move(g));
        if (R.back().staff) {
            ++staff_rows;
        }
    }
    if (staff_rows < 2) {
        return false; // legacy 1 staff(+TAB)：T14 不改动
    }
    std::sort(R.begin(), R.end(), [](const RowG& a, const RowG& b) {
        return a.lines.empty() || b.lines.empty() ? a.orig < b.orig
                                                  : a.lines.front() < b.lines.front();
    });

    std::vector<double> degs;
    degs.reserve(R.size());
    for (const RowG& r : R) {
        degs.push_back(r.deg);
    }
    const double deg = std::max(4.0, median_of(degs));
    // 工作窗：band 只按固定留白收边（底≈末线+1.2deg、顶≈首线-(2.5+1.2)deg），低音/高音加线、
    // 符干、梁常长在 band 外，只按 band 裁会在 CC 之前就切掉（M47 低音头中心≈3783 在 band 底
    // 3760 之下）。上下各扩 kLedgerMaxSpaces 个线距，让“与原 band 内 ink 相交并延伸出去”的
    // 自己的 component 完整进入 CC/归属；与 band 分离的括线/踏板/下一系统编号/邻系统 ink
    // 在归属前按“不触原 band”剔除（见 own-ink 过滤），行裁片仍只由归属分量决定。
    int band_top = 0;
    int band_bottom = H;
    if (!system.band.empty()) {
        band_top = clamp_int(system.band.y, 0, H);
        band_bottom = clamp_int(system.band.y1(), 0, H);
    }
    if (band_bottom - band_top < 2) {
        band_top = 0;
        band_bottom = H;
    }
    const int own_ink_reach = std::max(1, static_cast<int>(std::lround(kLedgerMaxSpaces * deg)));
    const int wy0 = std::max(0, band_top - own_ink_reach);
    const int wy1 = std::min(H, band_bottom + own_ink_reach);
    const int bh = wy1 - wy0;
    const int band_local_top = band_top - wy0;
    const int band_local_bottom = band_bottom - wy0;
    const std::size_t N = static_cast<std::size_t>(W) * static_cast<std::size_t>(bh);
    const auto idx = [W](int x, int ly) {
        return static_cast<std::size_t>(ly) * static_cast<std::size_t>(W) +
               static_cast<std::size_t>(x);
    };
    for (RowG& r : R) {
        r.top = clamp_int(static_cast<int>(std::lround(r.lines.front())) - wy0, 0, bh - 1);
        r.bottom = clamp_int(static_cast<int>(std::lround(r.lines.back())) - wy0, 0, bh - 1);
    }
    const int line_half = std::max(1, static_cast<int>(std::lround(kLineBandDeg * deg)));
    // 竖 run 只有横跨整行谱带（start 在该行 top、end 在该行 bottom 之外）才算覆盖该行：
    // 单根 staff 线的小 run 或只跨半行的符干都不算。
    const auto run_covers_row = [&](const std::pair<int, int>& run, int ri) {
        const int margin = std::max(2, static_cast<int>(std::lround(0.2 * R[ri].deg)));
        return run.first <= R[ri].top + margin && run.second >= R[ri].bottom - margin;
    };
    std::vector<int> orig_to_r(system.rows.size(), -1);
    for (int ri = 0; ri < static_cast<int>(R.size()); ++ri) {
        orig_to_r[static_cast<std::size_t>(R[ri].orig)] = ri;
    }

    // ---- 二值墨迹（band-local）------------------------------------------------
    std::vector<uint8_t> dark(N, 0);
    for (int ly = 0; ly < bh; ++ly) {
        const int y = wy0 + ly;
        for (int x = 0; x < W; ++x) {
            dark[idx(x, ly)] = gray.at(x, y) < cut ? 1 : 0;
        }
    }

    // ---- staff/TAB 线像素：线带内长横 run 才是线；不整行擦除（保留符头跨线部分）----
    std::vector<int16_t> line_owner(N, static_cast<int16_t>(-1));
    const int line_run_min = std::max(8, static_cast<int>(std::lround(3.0 * deg)));
    for (int ri = 0; ri < static_cast<int>(R.size()); ++ri) {
        const RowG& r = R[ri];
        for (const float line : r.lines) {
            const int center = static_cast<int>(std::lround(line)) - wy0;
            for (int ly = center - line_half; ly <= center + line_half; ++ly) {
                if (ly < 0 || ly >= bh) {
                    continue;
                }
                int x = 0;
                while (x < W) {
                    while (x < W && dark[idx(x, ly)] == 0) {
                        ++x;
                    }
                    const int run_start = x;
                    while (x < W && dark[idx(x, ly)] != 0) {
                        ++x;
                    }
                    if (x - run_start >= line_run_min) {
                        for (int xx = run_start; xx < x; ++xx) {
                            const std::size_t p = idx(xx, ly);
                            if (line_owner[p] < 0) {
                                line_owner[p] = static_cast<int16_t>(ri);
                            }
                        }
                    }
                }
            }
        }
    }

    // ---- 共享小节线：竖 run 覆盖本 system 全部行；单列 + 按行切片 -----------------
    std::vector<std::pair<int, int>> column_runs;
    const auto column_runs_at = [&](int x, std::vector<std::pair<int, int>>& runs) {
        runs.clear();
        int ly = 0;
        while (ly < bh) {
            while (ly < bh && dark[idx(x, ly)] == 0) {
                ++ly;
            }
            if (ly >= bh) {
                break;
            }
            int start = ly;
            int gap = 0;
            int end = ly;
            ly += 1;
            while (ly < bh) {
                if (dark[idx(x, ly)] != 0) {
                    gap = 0;
                    end = ly;
                } else {
                    ++gap;
                    if (gap > 1) {
                        break;
                    }
                }
                ++ly;
            }
            runs.emplace_back(start, end);
        }
    };
    // 内容 x 范围：staff/TAB 线位处有长横墨迹的列（排除左侧乐器名/brace 之外孤立墨点）。
    // 只认属于长横 run 的线像素（line_owner）：左侧横跨两行的 brace 与谱线相交处只是短 run，
    // 若不这样排除会把 content_x0 拉进 header/brace 区（brace 随后被当成跨行 shared 分量）。
    std::vector<int> hits(W, 0);
    int total_line_points = 0;
    for (const RowG& r : R) {
        for (const float line : r.lines) {
            const int center = static_cast<int>(std::lround(line)) - wy0;
            ++total_line_points;
            for (int x = 0; x < W; ++x) {
                bool on = false;
                for (int dy = -1; dy <= 1 && !on; ++dy) {
                    const int ly = center + dy;
                    if (ly >= 0 && ly < bh && line_owner[idx(x, ly)] >= 0) {
                        on = true;
                    }
                }
                if (on) {
                    ++hits[static_cast<std::size_t>(x)];
                }
            }
        }
    }
    int content_x0 = 0;
    int content_x1 = W - 1;
    if (total_line_points > 0) {
        const int need = static_cast<int>(std::ceil(0.6 * total_line_points));
        int first = -1;
        int last = -1;
        for (int x = 0; x < W; ++x) {
            if (hits[static_cast<std::size_t>(x)] >= need) {
                if (first < 0) {
                    first = x;
                }
                last = x;
            }
        }
        if (first >= 0) {
            content_x0 = first;
            content_x1 = last;
        }
    }
    std::vector<int> bar_hits;
    for (int x = content_x0; x <= content_x1; ++x) {
        column_runs_at(x, column_runs);
        // 共享小节线必须是同一条竖 run 连续覆盖全部行（含行间 gap）；上下谱表各自对齐的
        // 符干/独立竖段拼起来不算（否则两行 stem 恰好同 x 会被误当成小节线）。
        bool all = false;
        for (const auto& run : column_runs) {
            bool covers_all = true;
            for (int ri = 0; ri < static_cast<int>(R.size()); ++ri) {
                if (!run_covers_row(run, ri)) {
                    covers_all = false;
                    break;
                }
            }
            if (covers_all) {
                all = true;
                break;
            }
        }
        if (all) {
            bar_hits.push_back(x);
        }
    }
    std::vector<Bar> bars;
    for (std::size_t k = 0; k < bar_hits.size();) {
        std::size_t e = k + 1;
        while (e < bar_hits.size() && bar_hits[e] - bar_hits[e - 1] <= 3) {
            ++e;
        }
        Bar bar;
        bar.x0 = bar_hits[k];
        bar.x1 = bar_hits[e - 1];
        bar.x = (bar.x0 + bar.x1) / 2;
        for (std::size_t p = k; p < e; ++p) {
            column_runs_at(bar_hits[p], column_runs);
            for (const auto& run : column_runs) {
                int found = -1;
                for (int b = 0; b < static_cast<int>(bar.runs.size()); ++b) {
                    if (std::abs(bar.runs[static_cast<std::size_t>(b)].y0 - run.first) <= 6 &&
                        std::abs(bar.runs[static_cast<std::size_t>(b)].y1 - run.second) <= 6) {
                        found = b;
                        break;
                    }
                }
                if (found < 0) {
                    BarRun br;
                    br.y0 = run.first;
                    br.y1 = run.second;
                    bar.runs.push_back(std::move(br));
                    found = static_cast<int>(bar.runs.size()) - 1;
                }
                BarRun& br = bar.runs[static_cast<std::size_t>(found)];
                for (int ri = 0; ri < static_cast<int>(R.size()); ++ri) {
                    if (run_covers_row(run, ri) &&
                        std::find(br.rows.begin(), br.rows.end(), ri) == br.rows.end()) {
                        br.rows.push_back(ri);
                    }
                }
            }
        }
        bars.push_back(std::move(bar));
        k = e;
    }
    std::vector<uint8_t> bar_mask(N, 0);
    for (const Bar& bar : bars) {
        for (const BarRun& run : bar.runs) {
            for (int x = bar.x0; x <= bar.x1; ++x) {
                for (int ly = run.y0 - 1; ly <= run.y1 + 1; ++ly) {
                    if (ly >= 0 && ly < bh) {
                        bar_mask[idx(x, ly)] = 1;
                    }
                }
            }
        }
    }
    const int shared_edge_px = std::max(2, static_cast<int>(std::lround(0.75 * deg)));
    for (const Bar& bar : bars) {
        // system 最左起始线/brace 仍计共享结构（mask 内），但不进 measure-grid 列表。
        if (bar.x >= content_x0 + shared_edge_px) {
            out.shared_barlines.push_back(bar.x);
        }
    }
    std::sort(out.shared_barlines.begin(), out.shared_barlines.end());

    // ---- 非结构 ink + 连通分量 -------------------------------------------------
    std::vector<uint8_t> sym(N, 0);
    for (int ly = 0; ly < bh; ++ly) {
        for (int x = 0; x < W; ++x) {
            const std::size_t p = idx(x, ly);
            // 内容窗之外（左侧 brace/header/乐器名、右侧页边装饰）不是乐谱行 ink：
            // 不参与 CC/归属/裁片（否则左侧跨行 brace 会被当成 shared 分量扩两行 y）。
            sym[p] = (x >= content_x0 && x <= content_x1 && dark[p] != 0 && line_owner[p] < 0 &&
                      bar_mask[p] == 0)
                         ? 1
                         : 0;
        }
    }
    std::vector<int32_t> labels(N, -1);
    std::vector<Comp> comps;
    std::vector<int> stack;
    for (int ly = 0; ly < bh; ++ly) {
        for (int x = 0; x < W; ++x) {
            const std::size_t start = idx(x, ly);
            if (sym[start] == 0 || labels[start] >= 0) {
                continue;
            }
            const int id = static_cast<int>(comps.size());
            Comp c;
            stack.clear();
            stack.push_back(static_cast<int>(start));
            labels[start] = id;
            int minx = x, maxx = x, miny = ly, maxy = ly;
            long sumx = 0, sumy = 0;
            while (!stack.empty()) {
                const int p = stack.back();
                stack.pop_back();
                c.pix.push_back(p);
                const int px = p % W;
                const int py = p / W;
                minx = std::min(minx, px);
                maxx = std::max(maxx, px);
                miny = std::min(miny, py);
                maxy = std::max(maxy, py);
                sumx += px;
                sumy += py;
                for (int dy = -1; dy <= 1; ++dy) {
                    for (int dx = -1; dx <= 1; ++dx) {
                        if (dx == 0 && dy == 0) {
                            continue;
                        }
                        const int nx = px + dx;
                        const int ny = py + dy;
                        if (nx < 0 || nx >= W || ny < 0 || ny >= bh) {
                            continue;
                        }
                        const std::size_t q = idx(nx, ny);
                        if (sym[q] != 0 && labels[q] < 0) {
                            labels[q] = id;
                            stack.push_back(static_cast<int>(q));
                        }
                    }
                }
            }
            if (static_cast<int>(c.pix.size()) < kMinComponentArea) {
                for (const int p : c.pix) {
                    labels[static_cast<std::size_t>(p)] = -2; // 噪声：不参与任何归属/裁片
                }
                continue;
            }
            c.area = static_cast<int>(c.pix.size());
            c.x0 = minx;
            c.x1 = maxx;
            c.y0 = miny;
            c.y1 = maxy;
            c.cx = static_cast<double>(sumx) / c.area;
            c.cy = static_cast<double>(sumy) / c.area;
            comps.push_back(std::move(c));
        }
    }
    const int ncomp = static_cast<int>(comps.size());
    std::vector<Feat> feat(static_cast<std::size_t>(ncomp));
    for (int i = 0; i < ncomp; ++i) {
        Comp& c = comps[static_cast<std::size_t>(i)];
        Feat& f = feat[static_cast<std::size_t>(i)];
        f.deg = deg;
        f.core.assign(R.size(), 0);
        f.tcore.assign(R.size(), 0);
        // 3x3 厚墨（notehead/beam 候选）：全部邻域为 sym。
        for (const int p : c.pix) {
            const int px = p % W;
            const int py = p / W;
            bool thick = true;
            for (int dy = -1; dy <= 1 && thick; ++dy) {
                for (int dx = -1; dx <= 1; ++dx) {
                    const int nx = px + dx;
                    const int ny = py + dy;
                    if (nx < 0 || nx >= W || ny < 0 || ny >= bh || sym[idx(nx, ny)] == 0) {
                        thick = false;
                        break;
                    }
                }
            }
            if (thick) {
                ++f.thick;
                c.thick_n += 1;
            }
            for (int ri = 0; ri < static_cast<int>(R.size()); ++ri) {
                if (py >= R[ri].top && py <= R[ri].bottom) {
                    ++f.core[static_cast<std::size_t>(ri)];
                    if (thick) {
                        ++f.tcore[static_cast<std::size_t>(ri)];
                    }
                }
            }
        }
        c.core = f.core;
        c.thick_core = f.tcore;
        // arc：细/低填充曲线（slur/tie/tuplet bracket）；beam 填充更高，text glyph 更小。
        {
            const int w = c.x1 - c.x0 + 1;
            const int h = c.y1 - c.y0 + 1;
            const double fill = static_cast<double>(c.area) / static_cast<double>(w * h);
            c.arc = w >= 1.45 * deg && ((fill < 0.30 && h <= 4.2 * deg) ||
                                        (fill < 0.46 && h <= 0.95 * deg && c.area < 260) ||
                                        (fill < 0.37 && h <= 1.3 * deg && w >= 2.5 * deg));
        }
        // ledger 行：hortizontal short run（0.95..3.2 deg 宽，厚度 <=0.24 deg）。
        {
            const int w = c.x1 - c.x0 + 1;
            const int h = c.y1 - c.y0 + 1;
            std::vector<uint8_t> mask(static_cast<std::size_t>(w) * static_cast<std::size_t>(h), 0);
            for (const int p : c.pix) {
                const int lx = p % W - c.x0;
                const int ly = p / W - c.y0;
                mask[static_cast<std::size_t>(ly * w + lx)] = 1;
            }
            const int max_thick = std::max(2, static_cast<int>(std::lround(0.24 * deg)));
            const int full_w_min = std::max(1, static_cast<int>(std::ceil(0.95 * deg)));
            const int full_w_max = static_cast<int>(std::floor(3.2 * deg));
            std::vector<int> rows_hit;
            for (int yy = 0; yy < h; ++yy) {
                int x = 0;
                while (x < w) {
                    while (x < w && mask[static_cast<std::size_t>(yy * w + x)] == 0) {
                        ++x;
                    }
                    const int a = x;
                    while (x < w && mask[static_cast<std::size_t>(yy * w + x)] != 0) {
                        ++x;
                    }
                    const int run_w = x - a;
                    if (run_w < full_w_min || run_w > full_w_max) {
                        continue;
                    }
                    const int mid = (a + x - 1) / 2;
                    int ylo = yy;
                    while (ylo - 1 >= 0 &&
                           mask[static_cast<std::size_t>((ylo - 1) * w + mid)] != 0) {
                        --ylo;
                    }
                    int yhi = yy;
                    while (yhi + 1 < h &&
                           mask[static_cast<std::size_t>((yhi + 1) * w + mid)] != 0) {
                        ++yhi;
                    }
                    if (yhi - ylo + 1 <= max_thick) {
                        rows_hit.push_back(c.y0 + yy);
                    }
                }
            }
            std::sort(rows_hit.begin(), rows_hit.end());
            rows_hit.erase(std::unique(rows_hit.begin(), rows_hit.end()), rows_hit.end());
            for (const int y : rows_hit) {
                f.led.emplace_back(y, 0);
            }
            for (std::size_t q = 0; q < f.led.size(); ++q) {
                // width 只用于 pure-ledger 判定；重新扫该行最大 run width。
                int best_w = 0;
                const int yy = f.led[q].first - c.y0;
                int x = 0;
                while (x < w) {
                    while (x < w && mask[static_cast<std::size_t>(yy * w + x)] == 0) {
                        ++x;
                    }
                    const int a = x;
                    while (x < w && mask[static_cast<std::size_t>(yy * w + x)] != 0) {
                        ++x;
                    }
                    best_w = std::max(best_w, x - a);
                }
                f.led[q].second = best_w;
            }
            const double fill = static_cast<double>(c.area) / static_cast<double>(w * h);
            int max_w = 0;
            for (const auto& l : f.led) {
                max_w = std::max(max_w, l.second);
            }
            c.pure_ledger = !f.led.empty() && h <= std::max(4.0, 0.45 * deg) && w <= 3.3 * deg &&
                            max_w >= 0.95 * deg && max_w <= 3.2 * deg && fill >= 0.55;
        }
        c.led = f.led;
        f.arc = c.arc;
        f.pure_ledger = c.pure_ledger;
        // arc 与 pure ledger 互斥（弧线优先走 arc 规则）。
        if (c.arc) {
            c.pure_ledger = false;
        }
        f.pure_ledger = c.pure_ledger;
    }

    // 重新计算 core / thick_core（c.core 可能被上面覆盖 ok）——已在循环内填好。
    for (int i = 0; i < ncomp; ++i) {
        comps[static_cast<std::size_t>(i)].core = feat[static_cast<std::size_t>(i)].core;
        comps[static_cast<std::size_t>(i)].thick_core = feat[static_cast<std::size_t>(i)].tcore;
    }

    // ---- 归属规则（staff 锚定；decoration 不进任何行）--------------------------
    std::vector<Lab> labs(static_cast<std::size_t>(ncomp));
    std::vector<uint8_t> anchored(static_cast<std::size_t>(ncomp), 0);
    // 工作窗扩到 band 外后，先把“完全不触原 band”的分量记为 decoration：它们属于相邻系统
    // 的残墨/括线/踏板/印刷号，或与 band 分离的纯装饰，不参与归属、不撑大行裁片。
    // 已知限制（D4）：与 band 无连通的 band 外加线音符（无符干全音符等）也会在这里被当装饰
    // 丢弃；放行需基于特征区分「加线音符 vs 装饰」，本轮只记录限制、不改判定。
    for (int i = 0; i < ncomp; ++i) {
        const Comp& c = comps[static_cast<std::size_t>(i)];
        if (c.y1 < band_local_top || c.y0 >= band_local_bottom) {
            labs[static_cast<std::size_t>(i)] = Lab{kDecor, -1, {}};
            anchored[static_cast<std::size_t>(i)] = 1;
        }
    }

    const auto core_sum = [](const Comp& c) {
        int s = 0;
        for (const int v : c.core) {
            s += v;
        }
        return s;
    };
    const auto gap_index = [&](const Comp& c) -> int {
        // -2 = above first row; -3 = below last row; >=0 = gap between R[g],R[g+1];
        // -1 = doesn't fit cleanly (fallback near-side).
        if (c.y1 <= R.front().top + 1) {
            return -2;
        }
        if (c.y0 >= R.back().bottom - 1) {
            return -3;
        }
        for (int g = 0; g + 1 < static_cast<int>(R.size()); ++g) {
            if (c.y1 <= R[g + 1].top + 1 && c.y0 >= R[g].bottom - 1) {
                return g;
            }
        }
        return -1;
    };
    const auto ledger_residual = [&](const Comp& c, int edge, bool above) -> std::optional<double> {
        if (c.led.empty() || !(deg > 0)) {
            return std::nullopt;
        }
        std::optional<double> best;
        for (const auto& row : c.led) {
            const double delta = above ? static_cast<double>(edge - row.first)
                                       : static_cast<double>(row.first - edge);
            const int k = static_cast<int>(std::lround(delta / deg));
            if (k < 1 || k > kLedgerMaxSpaces) {
                continue;
            }
            const double res = std::fabs(delta - k * deg) / deg;
            if (res <= kLedgerResidualDeg && (!best || res < *best)) {
                best = res;
            }
        }
        return best;
    };
    const auto glyph_like = [&](int i) -> bool {
        const Comp& c = comps[static_cast<std::size_t>(i)];
        if (core_sum(c) > 0 || c.arc || c.pure_ledger) {
            return false;
        }
        const int gi = gap_index(c);
        if (gi < 0) {
            return false;
        }
        const int w = c.x1 - c.x0 + 1;
        const int h = c.y1 - c.y0 + 1;
        if (h > 2.4 * deg || w > 3.4 * deg || c.area < 15 || c.area > 420) {
            return false;
        }
        if (static_cast<double>(R[gi + 1].top - (c.y1 - 1)) <= kTouchBandDeg * deg) {
            return false; // 触下带的低音/符号不是文本
        }
        const double fill = static_cast<double>(c.area) / static_cast<double>(w * h);
        if (fill < 0.30) {
            return false;
        }
        if (w <= 0.45 * deg && h >= 0.7 * deg) {
            return false;
        }
        if (h <= 0.35 * deg && w >= 1.0 * deg) {
            return false;
        }
        return feat[static_cast<std::size_t>(i)].thick <= 145;
    };

    // pass 0：密集基线带歌词（≥6 glyph 且含 ≥3 连链）+ 邻近单字/连字符/延音线。
    {
        std::vector<std::vector<int>> by_gap(R.size() > 1 ? R.size() - 1 : 0);
        for (int i = 0; i < ncomp; ++i) {
            if (!glyph_like(i)) {
                continue;
            }
            const int g = gap_index(comps[static_cast<std::size_t>(i)]);
            if (g >= 0 && g < static_cast<int>(by_gap.size())) {
                by_gap[static_cast<std::size_t>(g)].push_back(i);
            }
        }
        for (int g = 0; g < static_cast<int>(by_gap.size()); ++g) {
            std::vector<int>& cand = by_gap[static_cast<std::size_t>(g)];
            std::sort(cand.begin(), cand.end(), [&](int a, int b) {
                return comps[static_cast<std::size_t>(a)].cy <
                       comps[static_cast<std::size_t>(b)].cy;
            });
            std::vector<std::vector<int>> bands;
            for (const int i : cand) {
                bool placed = false;
                for (std::vector<int>& band : bands) {
                    double sum = 0.0;
                    for (const int j : band) {
                        sum += comps[static_cast<std::size_t>(j)].cy;
                    }
                    const double mcy = sum / static_cast<double>(band.size());
                    if (std::fabs(comps[static_cast<std::size_t>(i)].cy - mcy) <= 0.70 * deg) {
                        band.push_back(i);
                        placed = true;
                        break;
                    }
                }
                if (!placed) {
                    bands.push_back({i});
                }
            }
            for (const std::vector<int>& band : bands) {
                if (band.size() < 6) {
                    continue;
                }
                std::vector<int> bx = band;
                std::sort(bx.begin(), bx.end(), [&](int a, int b) {
                    return comps[static_cast<std::size_t>(a)].x0 <
                           comps[static_cast<std::size_t>(b)].x0;
                });
                std::vector<std::vector<int>> chains;
                for (const int i : bx) {
                    const Comp& c = comps[static_cast<std::size_t>(i)];
                    bool placed = false;
                    for (std::vector<int>& cl : chains) {
                        const Comp& last = comps[static_cast<std::size_t>(cl.back())];
                        double sum = 0.0;
                        for (const int j : cl) {
                            sum += comps[static_cast<std::size_t>(j)].cy;
                        }
                        const double mcy = sum / static_cast<double>(cl.size());
                        if (c.x0 - last.x1 <= 1.8 * deg && std::fabs(c.cy - mcy) <= 0.62 * deg) {
                            cl.push_back(i);
                            placed = true;
                            break;
                        }
                    }
                    if (!placed) {
                        chains.push_back({i});
                    }
                }
                bool any_chain = false;
                for (const auto& cl : chains) {
                    if (cl.size() >= 3) {
                        any_chain = true;
                        break;
                    }
                }
                if (!any_chain) {
                    continue;
                }
                int xs0 = W;
                int xs1 = 0;
                double mcy = 0.0;
                for (const int j : band) {
                    const Comp& cj = comps[static_cast<std::size_t>(j)];
                    xs0 = std::min(xs0, cj.x0);
                    xs1 = std::max(xs1, cj.x1);
                    mcy += cj.cy;
                    labs[static_cast<std::size_t>(j)] = Lab{kDecor, -1, {}};
                    anchored[static_cast<std::size_t>(j)] = 1;
                }
                mcy /= static_cast<double>(band.size());
                for (const int i : cand) {
                    if (anchored[static_cast<std::size_t>(i)]) {
                        continue;
                    }
                    const Comp& c = comps[static_cast<std::size_t>(i)];
                    if (c.x0 >= xs0 - 2.6 * deg && c.x1 <= xs1 + 2.6 * deg &&
                        std::fabs(c.cy - mcy) <= 0.85 * deg) {
                        labs[static_cast<std::size_t>(i)] = Lab{kDecor, -1, {}};
                        anchored[static_cast<std::size_t>(i)] = 1;
                    }
                }
                for (int i = 0; i < ncomp; ++i) {
                    if (anchored[static_cast<std::size_t>(i)]) {
                        continue;
                    }
                    const Comp& c = comps[static_cast<std::size_t>(i)];
                    if (core_sum(c) > 0 || gap_index(c) != g) {
                        continue;
                    }
                    const int w = c.x1 - c.x0 + 1;
                    const int h = c.y1 - c.y0 + 1;
                    if (h <= std::max(4.0, 0.45 * deg) && w >= 0.6 * deg &&
                        c.x0 >= xs0 - 0.5 * deg && c.x1 <= xs1 + 0.5 * deg &&
                        std::fabs(c.cy - mcy) <= 0.9 * deg) {
                        labs[static_cast<std::size_t>(i)] = Lab{kDecor, -1, {}};
                        anchored[static_cast<std::size_t>(i)] = 1;
                    }
                }
            }
        }
    }

    const auto set_row = [&](int i, int r_orig) {
        labs[static_cast<std::size_t>(i)] = Lab{kRow, r_orig, {}};
        anchored[static_cast<std::size_t>(i)] = 1;
    };
    const auto set_shared = [&](int i, std::vector<int> touch) {
        std::sort(touch.begin(), touch.end());
        touch.erase(std::unique(touch.begin(), touch.end()), touch.end());
        labs[static_cast<std::size_t>(i)] = Lab{kShared, -1, std::move(touch)};
        anchored[static_cast<std::size_t>(i)] = 1;
    };
    // pass 1：core / 触带 / ledger 残差锚定。
    for (int i = 0; i < ncomp; ++i) {
        if (anchored[static_cast<std::size_t>(i)]) {
            continue;
        }
        const Comp& c = comps[static_cast<std::size_t>(i)];
        std::vector<int> core_rows;
        for (int k = 0; k < static_cast<int>(R.size()); ++k) {
            if (c.core[static_cast<std::size_t>(k)] > 0) {
                core_rows.push_back(k);
            }
        }
        if (!core_rows.empty()) {
            if (core_rows.size() == 1) {
                set_row(i, R[static_cast<std::size_t>(core_rows[0])].orig);
            } else {
                int tsum = 0;
                for (const int k : core_rows) {
                    tsum += c.thick_core[static_cast<std::size_t>(k)];
                }
                if (tsum >= 6) {
                    int best = core_rows[0];
                    for (const int k : core_rows) {
                        if (c.thick_core[static_cast<std::size_t>(k)] >
                            c.thick_core[static_cast<std::size_t>(best)]) {
                            best = k;
                        }
                    }
                    if (c.thick_core[static_cast<std::size_t>(best)] >= 0.72 * tsum) {
                        set_row(i, R[static_cast<std::size_t>(best)].orig);
                    } else {
                        std::vector<int> touch;
                        for (const int k : core_rows) {
                            touch.push_back(R[static_cast<std::size_t>(k)].orig);
                        }
                        set_shared(i, std::move(touch));
                    }
                } else {
                    std::vector<int> touch;
                    for (const int k : core_rows) {
                        touch.push_back(R[static_cast<std::size_t>(k)].orig);
                    }
                    set_shared(i, std::move(touch));
                }
            }
            continue;
        }
        const int gi = gap_index(c);
        if (gi == -2) {
            const int gap = R.front().top - (c.y1 - 1);
            const auto ru = ledger_residual(c, R.front().top, true);
            if (gap <= kTouchBandDeg * deg || ru.has_value()) {
                set_row(i, R.front().orig);
            }
        } else if (gi == -3) {
            const int gap = c.y0 - R.back().bottom;
            const auto rl = ledger_residual(c, R.back().bottom, false);
            if (gap <= kTouchBandDeg * deg || rl.has_value()) {
                set_row(i, R.back().orig);
            }
        } else if (gi >= 0) {
            const RowG& up = R[static_cast<std::size_t>(gi)];
            const RowG& lo = R[static_cast<std::size_t>(gi + 1)];
            const double up_gap = c.y0 - up.bottom;
            const double lo_gap = lo.top - (c.y1 - 1);
            const bool up_att = up_gap <= kTouchBandDeg * deg;
            const bool lo_att = lo_gap <= kTouchBandDeg * deg;
            if (up_att && !lo_att) {
                set_row(i, up.orig);
            } else if (lo_att && !up_att) {
                set_row(i, lo.orig);
            } else if (up_att && lo_att) {
                int up_px = 0;
                int lo_px = 0;
                for (const int p : c.pix) {
                    const int py = p / W;
                    if (py >= up.bottom - 2 && py <= up.bottom + 3) {
                        ++up_px;
                    }
                    if (py >= lo.top - 3 && py <= lo.top + 2) {
                        ++lo_px;
                    }
                }
                set_row(i, up_px >= lo_px ? up.orig : lo.orig);
            }
        }
    }

    const auto nearest_owned = [&](int i, double pad_deg, double radius_deg, bool skip_ledger,
                                   bool skip_arc) -> int {
        const Comp& c = comps[static_cast<std::size_t>(i)];
        double best = radius_deg * deg;
        int owner = -1;
        for (int j = 0; j < ncomp; ++j) {
            if (j == i || anchored[static_cast<std::size_t>(j)] == 0) {
                continue;
            }
            const Comp& o = comps[static_cast<std::size_t>(j)];
            if (skip_ledger && o.pure_ledger) {
                continue;
            }
            if (skip_arc && o.arc) {
                continue;
            }
            if (labs[static_cast<std::size_t>(j)].kind == kShared) {
                const double d = vert_dist(c, o);
                if (d <= best && x_overlap(c, o, pad_deg * deg) &&
                    !labs[static_cast<std::size_t>(j)].touch.empty()) {
                    best = d;
                    owner = labs[static_cast<std::size_t>(j)].touch.front();
                }
                continue;
            }
            if (labs[static_cast<std::size_t>(j)].kind != kRow) {
                continue;
            }
            if (!x_overlap(c, o, pad_deg * deg)) {
                continue;
            }
            const double d = vert_dist(c, o);
            if (d <= best) {
                best = d;
                owner = labs[static_cast<std::size_t>(j)].owner;
            }
        }
        return owner;
    };

    // pass 1b：纯 ledger 线（残差唯一 → 行；双侧打平/均无 → 留给 pass 2b）。
    for (int i = 0; i < ncomp; ++i) {
        if (anchored[static_cast<std::size_t>(i)]) {
            continue;
        }
        const Comp& c = comps[static_cast<std::size_t>(i)];
        if (!c.pure_ledger) {
            continue;
        }
        const int gi = gap_index(c);
        if (gi == -2) {
            if (ledger_residual(c, R.front().top, true).has_value()) {
                set_row(i, R.front().orig);
            }
            continue;
        }
        if (gi == -3) {
            if (ledger_residual(c, R.back().bottom, false).has_value()) {
                set_row(i, R.back().orig);
            }
            continue;
        }
        if (gi >= 0) {
            const RowG& up = R[static_cast<std::size_t>(gi)];
            const RowG& lo = R[static_cast<std::size_t>(gi + 1)];
            const auto ru = ledger_residual(c, up.bottom, false);
            const auto rl = ledger_residual(c, lo.top, true);
            if (ru.has_value() && !rl.has_value()) {
                set_row(i, up.orig);
            } else if (rl.has_value() && !ru.has_value()) {
                set_row(i, lo.orig);
            }
        }
    }

    // pass 2：detached compact notehead（无 stem 触带）借近邻 ledger/note 锚。
    for (int i = 0; i < ncomp; ++i) {
        if (anchored[static_cast<std::size_t>(i)]) {
            continue;
        }
        const Comp& c = comps[static_cast<std::size_t>(i)];
        if (c.arc || c.pure_ledger) {
            continue;
        }
        const int w = c.x1 - c.x0 + 1;
        const int h = c.y1 - c.y0 + 1;
        if (feat[static_cast<std::size_t>(i)].thick >= 22 && w <= 2.1 * deg && h <= 2.8 * deg) {
            const int owner = nearest_owned(i, 0.4, 2.4, false, false);
            if (owner >= 0) {
                set_row(i, owner);
            }
        }
    }

    // pass 2b：残差打平的 ledger 用近邻锚解决。
    for (int i = 0; i < ncomp; ++i) {
        if (anchored[static_cast<std::size_t>(i)] ||
            labs[static_cast<std::size_t>(i)].kind != kUnset) {
            continue;
        }
        if (!comps[static_cast<std::size_t>(i)].pure_ledger) {
            continue;
        }
        const int owner = nearest_owned(i, 0.5, 2.4, true, false);
        if (owner >= 0) {
            set_row(i, owner);
        }
    }

    // pass 3：arc（tie/slur/tuplet）按最近 notehead 归属；多 owner → shared。
    for (int iter = 0; iter < 5; ++iter) {
        bool changed = false;
        for (int i = 0; i < ncomp; ++i) {
            if (anchored[static_cast<std::size_t>(i)] || !comps[static_cast<std::size_t>(i)].arc) {
                continue;
            }
            const Comp& c = comps[static_cast<std::size_t>(i)];
            double best = 3.2 * deg;
            std::vector<std::pair<double, int>> cand; // (dist, orig owner)
            bool any = false;
            for (int j = 0; j < ncomp; ++j) {
                if (j == i || anchored[static_cast<std::size_t>(j)] == 0) {
                    continue;
                }
                const Comp& o = comps[static_cast<std::size_t>(j)];
                if (o.pure_ledger) {
                    continue;
                }
                const Lab& lo = labs[static_cast<std::size_t>(j)];
                if (lo.kind != kRow && lo.kind != kShared) {
                    continue;
                }
                if (!x_overlap(c, o, 0.25 * deg)) {
                    continue;
                }
                const double d = vert_dist(c, o);
                if (d > 3.2 * deg) {
                    continue;
                }
                if (lo.kind == kRow) {
                    if (lo.owner >= 0) {
                        cand.emplace_back(d, lo.owner);
                        any = true;
                    }
                } else {
                    for (const int t : lo.touch) {
                        cand.emplace_back(d, t);
                        any = true;
                    }
                }
            }
            if (!any) {
                const int gi = gap_index(c);
                if (gi == -2) {
                    set_row(i, R.front().orig);
                    changed = true;
                } else if (gi == -3) {
                    set_row(i, R.back().orig);
                    changed = true;
                }
                continue;
            }
            for (const auto& p : cand) {
                best = std::min(best, p.first);
            }
            std::vector<int> owners;
            for (const auto& p : cand) {
                if (p.first <= best + 0.18 * deg &&
                    std::find(owners.begin(), owners.end(), p.second) == owners.end()) {
                    owners.push_back(p.second);
                }
            }
            if (owners.size() == 1) {
                set_row(i, owners[0]);
                changed = true;
            } else if (owners.size() > 1) {
                set_shared(i, owners);
                changed = true;
            }
        }
        if (!changed) {
            break;
        }
    }

    // pass 4：剩余分量（articulation → near anchor → 近侧 → gap 文本）。
    for (int i = 0; i < ncomp; ++i) {
        if (anchored[static_cast<std::size_t>(i)]) {
            continue;
        }
        const Comp& c = comps[static_cast<std::size_t>(i)];
        const int w = c.x1 - c.x0 + 1;
        const int h = c.y1 - c.y0 + 1;
        const int gi = gap_index(c);
        if (c.pure_ledger) {
            const int owner = nearest_owned(i, 0.5, 2.4, true, false);
            if (owner >= 0) {
                set_row(i, owner);
            } else {
                labs[static_cast<std::size_t>(i)] = Lab{kDecor, -1, {}};
                anchored[static_cast<std::size_t>(i)] = 1;
            }
            continue;
        }
        if (gi == -2 || gi == -3 || gi < 0) {
            labs[static_cast<std::size_t>(i)] = Lab{kDecor, -1, {}};
            anchored[static_cast<std::size_t>(i)] = 1;
            continue;
        }
        const RowG& up = R[static_cast<std::size_t>(gi)];
        const RowG& lo = R[static_cast<std::size_t>(gi + 1)];
        const double up_gap = c.y0 - up.bottom;
        const double lo_gap = lo.top - (c.y1 - 1);
        // 小 articulation 点/短横 → 最近锚定音乐分量。
        const bool small_mark =
            (c.area <= 45 && w <= 0.75 * deg && h <= 0.75 * deg) ||
            (h <= std::max(3.0, 0.40 * deg) && w >= 0.5 * deg && w <= 1.8 * deg && c.area <= 48);
        if (small_mark) {
            const int owner = nearest_owned(i, 0.35, 1.0, true, false);
            if (owner >= 0) {
                set_row(i, owner);
                continue;
            }
        }
        if (!glyph_like(i)) {
            const int owner = nearest_owned(i, 0.35, 0.8, true, true);
            if (owner >= 0) {
                set_row(i, owner);
                continue;
            }
        }
        if (up_gap <= kNearSideDeg * deg && up_gap < lo_gap) {
            set_row(i, up.orig);
            continue;
        }
        if (lo_gap <= kNearSideDeg * deg && lo_gap < up_gap) {
            set_row(i, lo.orig);
            continue;
        }
        if ((h <= 2.8 * deg && w <= 3.6 * deg && c.area <= 560) ||
            (h <= std::max(4.0, 0.45 * deg) && w >= 1.0 * deg)) {
            labs[static_cast<std::size_t>(i)] = Lab{kDecor, -1, {}};
            anchored[static_cast<std::size_t>(i)] = 1;
            continue;
        }
    }

    // 兜底：未决 gap ink 不丢 —— shared 给相邻两行（并计数）；above/below 归首/末行。
    for (int i = 0; i < ncomp; ++i) {
        if (anchored[static_cast<std::size_t>(i)]) {
            continue;
        }
        const int gi = gap_index(comps[static_cast<std::size_t>(i)]);
        if (gi == -2) {
            set_row(i, R.front().orig);
        } else if (gi == -3) {
            set_row(i, R.back().orig);
        } else if (gi >= 0) {
            set_shared(i, {R[static_cast<std::size_t>(gi)].orig,
                           R[static_cast<std::size_t>(gi + 1)].orig});
            labs[static_cast<std::size_t>(i)].band_clip = true;
            out.unresolved_components += 1;
        } else {
            labs[static_cast<std::size_t>(i)] = Lab{kDecor, -1, {}};
            anchored[static_cast<std::size_t>(i)] = 1;
        }
    }

    // ---- 行裁片：仅 kept staff/TAB 行；kDrop 参与归属但无输出 crop -----------------
    std::vector<int> ymin(R.size(), bh);
    std::vector<int> ymax(R.size(), -1);
    for (int ri = 0; ri < static_cast<int>(R.size()); ++ri) {
        ymin[static_cast<std::size_t>(ri)] = R[ri].top - line_half;
        ymax[static_cast<std::size_t>(ri)] = R[ri].bottom + line_half;
    }
    // 未决 gap ink（无 core、未锚定的 shared 兜底）的 y 归属按相邻行中点切分：每个 y 只属于
    // 最近一行，不再把整段 bbox 复制给所有 touch 行（否则两行裁片都扩进 gap 甚至整 system）。
    // 半开边界（上行 hi = mid、下行 lo = mid + 1）：相邻行 crop.box 不重叠，且切分点两行不会
    // 掉进空隙（此前上 -1 / 下 +2 让 mid 与 mid+1 不属于任何行，兜底块像素会丢）；px 仅坐标
    // 机械量。真实跨行音乐符号不走这里（保持整段复制给 touch 行）。
    const auto shared_band = [&](int ri) -> std::pair<int, int> {
        int lo = 0;
        int hi = bh - 1;
        if (ri > 0) {
            const int mid =
                (R[static_cast<std::size_t>(ri - 1)].bottom + R[static_cast<std::size_t>(ri)].top) /
                2;
            lo = mid + 1;
        }
        if (ri + 1 < static_cast<int>(R.size())) {
            const int mid =
                (R[static_cast<std::size_t>(ri)].bottom + R[static_cast<std::size_t>(ri + 1)].top) /
                2;
            hi = mid;
        }
        return {lo, hi};
    };
    const auto grow = [&](int ri, int y0, int y1) {
        ymin[static_cast<std::size_t>(ri)] = std::min(ymin[static_cast<std::size_t>(ri)], y0);
        ymax[static_cast<std::size_t>(ri)] = std::max(ymax[static_cast<std::size_t>(ri)], y1);
    };
    std::vector<std::vector<int>> row_pixels(R.size());
    for (int i = 0; i < ncomp; ++i) {
        const Lab& l = labs[static_cast<std::size_t>(i)];
        const Comp& c = comps[static_cast<std::size_t>(i)];
        if (l.kind == kRow) {
            const int ri = orig_to_r[static_cast<std::size_t>(l.owner)];
            if (ri >= 0) {
                grow(ri, c.y0, c.y1);
                row_pixels[static_cast<std::size_t>(ri)].insert(
                    row_pixels[static_cast<std::size_t>(ri)].end(), c.pix.begin(), c.pix.end());
            }
        } else if (l.kind == kShared) {
            for (const int t : l.touch) {
                const int ri = orig_to_r[static_cast<std::size_t>(t)];
                if (ri < 0) {
                    continue;
                }
                if (!l.band_clip) {
                    grow(ri, c.y0, c.y1);
                    row_pixels[static_cast<std::size_t>(ri)].insert(
                        row_pixels[static_cast<std::size_t>(ri)].end(), c.pix.begin(), c.pix.end());
                    continue;
                }
                const auto band = shared_band(ri);
                const int y0 = std::max(c.y0, band.first);
                const int y1 = std::min(c.y1, band.second);
                if (y0 > y1) {
                    continue;
                }
                grow(ri, y0, y1);
                for (const int p : c.pix) {
                    const int py = p / W;
                    if (py >= band.first && py <= band.second) {
                        row_pixels[static_cast<std::size_t>(ri)].push_back(p);
                    }
                }
            }
        }
    }
    out.crops.assign(system.rows.size(), std::nullopt);
    const int src_channels = image.channels;
    for (int ri = 0; ri < static_cast<int>(R.size()); ++ri) {
        const int oi = R[ri].orig;
        if (system.rows[static_cast<std::size_t>(oi)].disposition ==
            common::RowDisposition::kDrop) {
            continue;
        }
        const int row_ymin = ymin[static_cast<std::size_t>(ri)];
        const int row_ymax = ymax[static_cast<std::size_t>(ri)];
        int y0 = clamp_int(row_ymin - 1, 0, bh - 1);
        int y1 = clamp_int(row_ymax + 2, y0 + 1, bh);
        // 相邻行边界：像素归属已按半开带互斥（每个 y 恰好一行），这里只把 ±余量裁到切分点
        // （mid + 1），相邻 crop 框仍不重叠；本行自身墨迹越过中点时不被裁（保持既有行为）。
        if (ri > 0) {
            const RowG& up = R[static_cast<std::size_t>(ri - 1)];
            const RowG& lo = R[static_cast<std::size_t>(ri)];
            const int mid = (up.bottom + lo.top) / 2;
            y0 = std::max(y0, std::min(mid + 1, row_ymin));
        }
        if (ri + 1 < static_cast<int>(R.size())) {
            const RowG& up = R[static_cast<std::size_t>(ri)];
            const RowG& lo = R[static_cast<std::size_t>(ri + 1)];
            const int mid = (up.bottom + lo.top) / 2;
            y1 = std::min(y1, std::max(mid + 1, row_ymax + 1));
        }
        y1 = std::max(y1, y0 + 1);
        const int box_h = y1 - y0;
        RowCrop rc;
        rc.box = common::Rect{0, wy0 + y0, W, box_h};
        rc.image.width = W;
        rc.image.height = box_h;
        rc.image.channels = src_channels;
        rc.image.pixels.assign(static_cast<std::size_t>(W) * static_cast<std::size_t>(box_h) *
                                   static_cast<std::size_t>(src_channels),
                               255);
        const auto copy_px = [&](const int src_local) {
            const int ly = src_local / W;
            const int x = src_local % W;
            if (ly < y0 || ly >= y1) {
                return;
            }
            const uint8_t* src = image.pixel(x, wy0 + ly);
            uint8_t* dst = rc.image.pixel(x, ly - y0);
            for (int ch = 0; ch < src_channels; ++ch) {
                dst[ch] = src[ch];
            }
        };
        for (int ly = y0; ly < y1; ++ly) {
            for (int x = 0; x < W; ++x) {
                if (line_owner[idx(x, ly)] == ri) {
                    copy_px(ly * W + x);
                }
            }
        }
        for (const Bar& bar : bars) {
            for (const BarRun& run : bar.runs) {
                if (std::find(run.rows.begin(), run.rows.end(), ri) == run.rows.end()) {
                    continue;
                }
                for (int x = bar.x0; x <= bar.x1; ++x) {
                    for (int ly = std::max(y0, run.y0 - 1); ly <= std::min(y1 - 1, run.y1 + 1);
                         ++ly) {
                        copy_px(ly * W + x);
                    }
                }
            }
        }
        for (const int p : row_pixels[static_cast<std::size_t>(ri)]) {
            copy_px(p);
        }
        rc.lines.clear();
        rc.lines.reserve(R[ri].lines.size());
        for (const float line : R[ri].lines) {
            rc.lines.push_back(line - static_cast<float>(rc.box.y));
        }
        out.crops[static_cast<std::size_t>(oi)] = std::move(rc);
    }
    return true;
}

} // namespace aiaomr::purify::detail
