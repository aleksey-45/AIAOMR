#pragma once

// skeleton 内部：检测用灰度、横线 run、五线/TAB 组、小节框、结构记号、印刷号、review 渲染。
// 坐标均为 purified page 坐标；不跨层暴露。

#include <filesystem>
#include <string>
#include <vector>

#include "aiaomr/common/api.hpp"
#include "aiaomr/purify/api.hpp"
#include "aiaomr/skeleton/api.hpp"

namespace aiaomr::skeleton::detail {

struct Gray {
    int width{0};
    int height{0};
    std::vector<uint8_t> pixels;
    bool empty() const {
        return width <= 0 || height <= 0 ||
               pixels.size() != static_cast<std::size_t>(width) * height;
    }
    uint8_t at(int x, int y) const {
        return pixels[static_cast<std::size_t>(y) * width + static_cast<std::size_t>(x)];
    }
};

struct LineRun {
    float center{0.0f};
    int top{0};
    int bottom{0};
    int extent{0};
    int row() const { return static_cast<int>(center + 0.5f); }
};

Gray to_gray(const common::Image& image);
common::Image crop_image(const common::Image& image, const common::Rect& rect);
double adaptive_cut(const Gray& gray);
std::vector<LineRun> line_runs(const Gray& gray, double cut);
std::vector<int> ink_extents(const Gray& gray, double cut);


// 五线组与 TAB 组配对后的系统核心；白边/裁片在 api 层加。
struct SystemCore {
    int page{0};
    int top{0};
    int bottom{0};
    float deg{0.0f};
    std::vector<float> staff_lines;
    std::vector<float> tab_lines;
};

// thresholds 默认值 = 默认配置；生产路径由 api.cpp 从 SkeletonOptions 传入。
// 小节裁片左右边界装饰（小节线/反复圆点）宽度：从 edge_x 向 direction(+1=向右/-1=向左) 搜索
// max_trim_deg 内的墨迹；只有"装饰墨迹 + 明显空白间隔"才返回需裁掉的像素数（含 2px 线宽余量），
// 否则返回 0（内容紧贴边界，宁可不裁也不切内容）。
// crop/crop.cpp：小节裁片框（横向裁边界装饰、纵向外扩）与 header 裁除。
int snap_to_blank_column(const Gray& gray, int x, int x_min, int y0, int y1, double cut,
                         const std::vector<float>& line_ys);
common::Rect expand_box_to_ink(const Gray& gray, const common::Rect& box,
                               double max_extend_deg, float deg, int page_height, double cut,
                               int y_min, int y_max);
common::Rect expand_box_vertical(const common::Rect& box, double margin_deg, float deg,
                                 int page_height);
bool clip_header(std::vector<common::Rect>& boxes, int header_right, float deg);
int decoration_trim_px(const Gray& gray, double cut, const SystemCore& system, int edge_x,
                       int direction, double max_trim_deg);
std::vector<SystemCore> find_systems(const Gray& gray, int page_index,
                                     std::vector<SkeletonWarning>& warnings,
                                     const SkeletonThresholds& thresholds = {});

// 小节切分：只返回系统内的切分边界（不含 header 裁除/crop，那在 api 层做）。
std::vector<common::Rect> find_measure_boxes(const Gray& gray, const SystemCore& system,
                                             const common::Rect& content, double cut,
                                             std::vector<SkeletonWarning>& warnings,
                                             const SkeletonThresholds& thresholds = {});

// --- S3 结构记号（每个系统的局部 box 索引 0 起；全局编号映射在 api 层） ---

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

struct StructureMarks {
    std::vector<BarlineHit> barlines;
    std::vector<RepeatHit> repeats;
    std::vector<EndingHit> endings;
    std::vector<NavigationHit> navigations;
    std::vector<SkeletonWarning> warnings;
};

// 检出即记录；无把握只 warning，不硬猜。boxes 为本系统内显示格框（已按切分顺序）。
StructureMarks detect_structure_marks(const Gray& gray, const SystemCore& system,
                                      const std::vector<common::Rect>& boxes, double cut,
                                      const SkeletonThresholds& thresholds = {});

// --- api 层结构记号落表规则（声明在内部头，便于单测直接注入脏数据验证） ---

// 系统局部 BarlineHit → 全曲 BarlineMark：left_edge=true→side=start、measure=该格；
// false→side=end、measure=该格。repeat_counts/endings/navigations 映射保持旧语义。
void map_system_marks(SkeletonResult& result, const StructureMarks& marks,
                      const std::vector<int>& box_global);

// 全曲 barline 收尾：按 (measure, side, kind) 稳定排序 + 去重；反复 start/end 配对（栈），
// 不配对给 repeat_unclosed warning（只告警不失败；页面/视频范围截断时会剩 start）。
void normalize_barlines(SkeletonResult& result);

// --- S4 印刷号链 + 多小节休止计数（每个系统的局部 box 索引 0 起） ---

struct BoxPrinted {
    int printed{0};        // 印刷小节号；0=不可读/无
    int count_digit{0};    // 该格上方多小节休止计数字形读数；0=没有/不可读
    float confidence{0.0f};
    std::string reason;    // 空=正常；否则原因码，如 printed_chain_broken
};

struct PrintedChain {
    std::vector<BoxPrinted> boxes;
    std::vector<SkeletonWarning> warnings;
};

// 只读单系统局部证据；跨系统号链与 multi_rest_count 拼装在 api 层。
// video_scale：V 类视频截图尺度（字形/位置带按旧 VIDEO_* 常量处理）。
PrintedChain detect_printed_chain(const Gray& gray, const SystemCore& system,
                                  const std::vector<common::Rect>& boxes, double cut,
                                  bool video_scale,
                                  const SkeletonThresholds& thresholds = {});

// --- S4b 系统 header（谱号/调号/拍号及 header 右缘） ---

struct SystemHeader {
    Clef clef{Clef::kUnknown};
    bool clef_explicit{false};      // 该系统起点重新印了谱号
    int key_fifths{0};              // -7..7；key_explicit=false 时无意义
    bool key_major{true};
    bool key_explicit{false};
    int beats{0};                   // 0=未检出
    int beat_type{0};
    bool time_explicit{false};
    int header_right{0};            // 谱号/调号/拍号区右缘 x（页面坐标）；0=未定位
    std::vector<SkeletonWarning> warnings;
};

// V 视频尺度：拍号区域右缘（header 搜索窗内，竖向穿过多条线间空隙的宽墨列）。
int detect_timesig_region_right(const Gray& gray, double cut, int clef_x, double staff_top,
                                double staff_bottom, const std::vector<float>& staff_lines,
                                double window_px, double deg);

SystemHeader detect_system_header(const Gray& gray, const SystemCore& system, double cut,
                                  const SkeletonThresholds& thresholds = {},
                                  bool video_scale = false);

// --- S7 review 渲染（平铺文件，无 stage 子目录） ---

struct ReviewOptions {
    std::filesystem::path dir;
    bool images{true};
    bool json{true};
};

// pages：purified 页图（与 result.meta.systems/measures 同坐标）；只写 review 图/annotations。
// 直接读 PurifiedSet 避免整页 image 拷贝（P 长图单页 ~70MB）。
void render_review(const purify::PurifiedSet& set, const SkeletonResult& result,
                   const ReviewOptions& options);

}  // namespace aiaomr::skeleton::detail
