#pragma once

// skeleton 内部行排序（V 视频行序不可靠）：按行首印刷小节号给 system 行计算排序 key。
// 纯数值规则，不依赖图像；声明集中在内部头便于单测直接构造 SystemPlanKey 验证。
// api.cpp 调用；不跨层暴露。

#include <string>
#include <vector>

#include "aiaomr/skeleton/api.hpp"

namespace aiaomr::skeleton::detail {

// 一行（system）的排序输入：该行检测到的第一个 >0 印刷小节号；0=该行缺号。
struct SystemPlanKey {
    int first_printed{0};  // 行首第一个可读印刷号；0=缺号
    int sort_key{0};       // 计算出的排序键（调用方只读，由 sort_system_plans 填）
    int original_index{0}; // 收集顺序（跨页 0 起）；平局按它 stable
};

// 给缺号行插值补 sort_key，再按 sort_key 升序 stable 排序全部行；返回排序后的
// original_index 序列（每个元素是 plans 下标）。规则：
// - 有号行 sort_key = first_printed；
// - 两个有号行之间的缺号行按位置线性插值（整数、非递减/非递增，平局 stable）；
// - 开头缺号 = 最近有号行的号 - 距离；结尾缺号 = 最近有号行的号 + 距离；
// - 全缺号保持原顺序（sort_key = original_index）。纯数值，不依赖图像。
std::vector<int> sort_system_plans(std::vector<SystemPlanKey>& plans);

// V 行排序 key 过滤的 warning（api 层转成 SkeletonWarning，code 稳定供文档/测试引用）。
struct PlanKeyWarning {
    std::string code;
    std::string message;
};

// 过滤 V 行排序 key（阈值在 SkeletonThresholds::Printed）：
// - 行首号 > 已知号中位数 sort_key_median_ratio 倍 → 判误读、丢弃 key（回退插值）并 warning；
// - 同一号出现在多行 → 保留（stable 排序），记 printed_key_duplicate warning 供解释；
// - 排序后相邻已知号跳变 > 中位跳变 sort_key_chain_jump_ratio 倍 → 只记 printed_key_chain_jump
//   warning，不硬丢 key：行序本来不可知，两个已知号之间可能隔着缺号行（已插值补位），
//   硬丢合法大号会把整段排错；离群误读号由中位数闸处理。
void filter_system_plan_keys(std::vector<SystemPlanKey>& plans,
                             const SkeletonThresholds::Printed& printed,
                             std::vector<PlanKeyWarning>& warnings);

} // namespace aiaomr::skeleton::detail
