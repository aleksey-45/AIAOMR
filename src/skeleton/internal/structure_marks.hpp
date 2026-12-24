#pragma once

// skeleton 内部结构记号（S3）：小节线/反复/ending/导航的系统局部检测结果与 api 层落表规则。
// 结构记号 = 系统内每格左/右缘的记号，box 索引从 0 起是本系统局部值；全局编号映射在 api 层。
// 依赖 system_detect.hpp（SystemCore/Gray）；不依赖印刷号/header。
// 坐标均为 purified page 坐标；不跨层暴露。

#include <vector>

#include "aiaomr/skeleton/api.hpp"

#include "system_detect.hpp"

namespace aiaomr::skeleton::detail {

struct BarlineHit {
    int box{0};
    BarlineKind kind{BarlineKind::kSingle};
    // true=记号在本格左缘（反复段起始 |:，含被 measure_split 当装饰丢掉的系统首 |:），
    // false=本格右缘。api 层映射为 BarlineSide，并据此决定 review 画左边界还是右边界。
    bool left_edge{false};
};

// times=0：看到了 xN 记号但次数不可读。
struct RepeatHit {
    int box{0};
    int times{0};
};

struct EndingHit {
    int from_box{0};
    int to_box{0};
    int pass{0};
};

struct NavigationHit {
    int box{0};
    NavigationKind kind{NavigationKind::kSegno};
};

// 首系统文字带里识别到的 tempo 表达式（如 ♩=132）：bpm 只为诊断；整条文字带 union 的
// 页面矩形用于把 Allegretto 等速度文字排除出符头候选。
struct TempoText {
    int box{0};
    int bpm{0};
    common::Rect area;
};

struct StructureMarks {
    std::vector<BarlineHit> barlines;
    std::vector<RepeatHit> repeats;
    std::vector<EndingHit> endings;
    std::vector<NavigationHit> navigations;
    std::vector<TempoText> tempo_text;
    std::vector<SkeletonWarning> warnings;
};

// 检出即记录；无把握只 warning，不硬猜。boxes 为本系统内显示格框（已按切分顺序）。
StructureMarks detect_structure_marks(const Gray& gray, const SystemCore& system,
                                      const std::vector<common::Rect>& boxes, double cut,
                                      const SkeletonThresholds& thresholds = {},
                                      int system_index = -1);

// --- api 层结构记号落表规则（声明在内部头，便于单测直接注入脏数据验证） ---

// 系统局部 BarlineHit → 全曲 BarlineMark：left_edge=true→side=start、measure=该格；
// false→side=end、measure=该格。repeat_counts/endings/navigations 映射保持旧语义。
void map_system_marks(SkeletonResult& result, const StructureMarks& marks,
                      const std::vector<int>& box_global);

// 全曲 barline 收尾：按 (measure, side, kind) 稳定排序 + 去重；反复 start/end 配对（栈），
// 不配对给 repeat_unclosed warning（只告警不失败；页面/视频范围截断时会剩 start）。
void normalize_barlines(SkeletonResult& result);

} // namespace aiaomr::skeleton::detail
