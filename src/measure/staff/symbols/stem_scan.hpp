#pragma once

// measure/staff 内部共享：符干扫描（候选竖笔带、逐列追踪、按和弦组选干）。
// 只允许 src/measure/staff/ 内 include。

#include <vector>

#include <opencv2/core.hpp>

#include "aiaomr/measure/api.hpp"

namespace aiaomr::measure::detail::staff {

// 符干起点 = 旋转椭圆沿长轴的顶点：向上干在“右上”顶点，向下干在“左下”顶点。
struct HeadVertex {
    double x{0};
    double y{0};
};

// 返回 double 与 stem_scan 原实现一致；stems_marks 在调用处转 float，保持原舍入位置。
HeadVertex head_stem_vertex(const NoteHead& head, double deg, bool upward);

// 符干候选：长度/中心 x/上下端/方向/宽度（裁片像素）。
struct StemCandidate {
    double length{0};
    double x{0};
    double y_top{0};
    double y_bottom{0};
    bool up{false};
    double width{1};
};

// 为一组同 x 的和弦符头找符干（一个 stem 挂组内所有符头）。
// 找不到返回 length=0 的候选；调用方据此跳过。
StemCandidate find_stem_for_group(const cv::Mat& binary, const std::vector<NoteHead>& heads,
                                  const std::vector<int>& members, double deg,
                                  const StaffSymbolOptions::Stems& options);

}  // namespace aiaomr::measure::detail::staff
