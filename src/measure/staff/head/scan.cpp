#include "head_scan.hpp"

#include "internal.hpp"

#include "../staff_common.hpp"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <utility>
#include <vector>

#include <opencv2/imgproc.hpp>

namespace aiaomr::measure::detail::headscan {
namespace {

bool candidate_ink_fraction_ok(double ink_fraction) {
    return ink_fraction >= 0.30 && ink_fraction <= 0.88;
}

// 积分图与 cv::mean 的浮点求和次序可能差 ULP；边界留余量，宁可多 refine 一次，
// 也不因舍入跳过原本能过门的候选。
bool candidate_ink_fraction_possible(double mean) {
    return mean >= 0.30 - 1e-9 && mean <= 0.88 + 1e-9;
}

// 候选复核的复用缓冲：按最大模板一次分配，模板循环内只取 ROI 视图。
struct ScanBuffers {
    int window{3};
    cv::Mat response_buf;
    cv::Mat mask_buf;
    cv::Mat filled_buf;
    cv::Mat white_buf;
    cv::Mat white_inside_buf;
    cv::Mat inside_ink_buf;
    std::vector<cv::Point> points;
    std::vector<cv::Point> ink_points;
    double solid_ms{0.0};
    double hollow_small_ms{0.0};
    double hollow_large_ms{0.0};
};

// 只在有墨迹的内容 bbox 上做匹配；外侧按最大模板半宽扩一圈，避免贴边符头被裁掉。
bool prepare_content_rect(const cv::Mat& ink, const cv::Mat& binary,
                          const std::vector<HeadTemplate>& templates, cv::Rect* content) {
    // findNonZero 会为每个墨点建 Point 列表；这里只要 bbox，行列投影扫描更轻且结果相同。
    const common::Rect ink_box = staff::ink_bounding_rect(binary);
    if (ink_box.empty()) {
        return false;
    }
    cv::Rect rect(ink_box.x, ink_box.y, ink_box.width, ink_box.height);
    int pad_x = 0;
    int pad_y = 0;
    for (const HeadTemplate& head_template : templates) {
        pad_x = std::max(pad_x, head_template.image.cols / 2 + 2);
        pad_y = std::max(pad_y, head_template.image.rows / 2 + 2);
    }
    rect.x = std::max(0, rect.x - pad_x);
    rect.y = std::max(0, rect.y - pad_y);
    rect.width = std::min(ink.cols - rect.x, rect.width + 2 * pad_x);
    rect.height = std::min(ink.rows - rect.y, rect.height + 2 * pad_y);
    if (rect.empty()) {
        return false;
    }
    *content = rect;
    return true;
}

// coarse（大裁片）路径只用半分辨率自建响应，不再为整帧分配响应/掩码；非 coarse 才按全帧分配。
bool use_coarse_scan(const cv::Mat& ink_roi) {
    return ink_roi.cols >= 64 && ink_roi.rows >= 48;
}

// 响应/掩码缓冲按“最小模板 → 最大输出”一次分配；候选复用的 ROI 缓冲按 1.25 倍画布分配。
ScanBuffers allocate_scan_buffers(const cv::Mat& ink_roi,
                                  const std::vector<HeadTemplate>& templates, double deg,
                                  bool coarse) {
    ScanBuffers buffers;
    buffers.window = std::max(3, static_cast<int>(std::lround(0.35 * deg)) | 1);
    int min_template_w = ink_roi.cols;
    int min_template_h = ink_roi.rows;
    int max_template_w = 0;
    int max_template_h = 0;
    for (const HeadTemplate& head_template : templates) {
        min_template_w = std::min(min_template_w, head_template.image.cols);
        min_template_h = std::min(min_template_h, head_template.image.rows);
        max_template_w = std::max(max_template_w, head_template.image.cols);
        max_template_h = std::max(max_template_h, head_template.image.rows);
    }
    const int max_out_w = std::max(1, ink_roi.cols - min_template_w + 1);
    const int max_out_h = std::max(1, ink_roi.rows - min_template_h + 1);
    if (!coarse) {
        buffers.response_buf = cv::Mat(max_out_h, max_out_w, CV_32F);
        buffers.mask_buf = cv::Mat(max_out_h, max_out_w, CV_8U);
    }
    const int max_exp_w = std::max(3, static_cast<int>(std::lround(max_template_w * 1.25)));
    const int max_exp_h = std::max(3, static_cast<int>(std::lround(max_template_h * 1.25)));
    buffers.filled_buf = cv::Mat(max_exp_h, max_exp_w, CV_8U);
    buffers.white_buf = cv::Mat(max_exp_h, max_exp_w, CV_8U);
    buffers.white_inside_buf = cv::Mat(max_exp_h, max_exp_w, CV_8U);
    buffers.inside_ink_buf = cv::Mat(max_exp_h, max_exp_w, CV_8U);
    buffers.ink_points.reserve(4096);
    buffers.points.reserve(4096);
    return buffers;
}

// 模板族匹配 → 过阈值点 → 稀疏局部极大/ink_fraction 过滤 → 逐候选复核。
// 大裁片先在 1/2 分辨率上找候选峰，再回全分辨率在峰附近做一次小 ROI 匹配；
// 小裁片保持原来的全分辨率路径。两种路径的候选都走同一套过滤/复核。
struct HeadCandidate {
    cv::Rect patch;
    float ncc{0.0f};
};

// 粗筛结果：primary 是每模板按粗响应取前 kMaxCoarsePeaks 个的既有候选（保持原候选集与顺序）；
// overflow 是其余过阈值局部极大（按粗响应降序）。大裁片粗响应里非符头峰很多（梁/符干/谱线），
// 全局 top-64 截断会把真符头峰挤出去（contrast/JPEG 的光度小扰动就会让排序翻转），所以
// 复核阶段再对 overflow 做一次只在“没有已接受符头覆盖”处生效的补漏候选。
struct CoarseCandidates {
    std::vector<HeadCandidate> primary;
    std::vector<HeadCandidate> overflow;
};

CoarseCandidates collect_coarse_candidates(const CandidateContext& context,
                                           const HeadTemplate& head_template,
                                           const cv::Mat& ink_half, const cv::Rect& content,
                                           int window, double proposal_floor, double* match_ms) {
    CoarseCandidates collected;
    constexpr int kMaxCoarsePeaks = 64;
    cv::Mat templ_half;
    cv::resize(head_template.image, templ_half,
               cv::Size(std::max(3, (head_template.image.cols + 1) / 2),
                        std::max(3, (head_template.image.rows + 1) / 2)),
               0.0, 0.0, cv::INTER_AREA);
    if (templ_half.rows >= ink_half.rows || templ_half.cols >= ink_half.cols) {
        return collected;
    }
    cv::Mat response;
    const auto started = std::chrono::steady_clock::now();
    cv::matchTemplate(ink_half, templ_half, response, cv::TM_CCOEFF_NORMED);
    *match_ms +=
        std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - started)
            .count();

    cv::Mat thresholded;
    cv::compare(response, cv::Scalar(proposal_floor), thresholded, cv::CMP_GT);
    const int half = std::max(1, window / 2);
    cv::Mat kernel = cv::getStructuringElement(cv::MORPH_RECT, cv::Size(half | 1, half | 1));
    cv::Mat dilated;
    cv::dilate(response, dilated, kernel, cv::Point(-1, -1), 1, cv::BORDER_CONSTANT,
               cv::Scalar(-1e9f));
    cv::Mat local_max;
    cv::compare(response, dilated, local_max, cv::CMP_GE);
    cv::Mat peaks;
    cv::bitwise_and(thresholded, local_max, peaks);
    std::vector<cv::Point> points;
    cv::findNonZero(peaks, points);
    if (context.stats != nullptr) {
        context.stats->thresholded += static_cast<int>(points.size());
    }
    if (points.empty()) {
        return collected;
    }
    std::sort(points.begin(), points.end(),
              [&response](const cv::Point& left, const cv::Point& right) {
                  return response.at<float>(left) > response.at<float>(right);
              });
    const int w = head_template.image.cols;
    const int h = head_template.image.rows;
    cv::Mat refined; // 复核小窗各 5×5 响应复用同一缓冲（尺寸相同的调用不再分配）
    for (std::size_t point_index = 0; point_index < points.size(); ++point_index) {
        const cv::Point& point = points[point_index];
        if (context.stats != nullptr) {
            ++context.stats->local_max;
        }
        const int anchor_x = content.x + point.x * 2;
        const int anchor_y = content.y + point.y * 2;
        const int sx = std::clamp(anchor_x - 2, 0, std::max(0, context.ink.cols - w));
        const int sy = std::clamp(anchor_y - 2, 0, std::max(0, context.ink.rows - h));
        const int sw = std::min(context.ink.cols - sx, w + 4);
        const int sh = std::min(context.ink.rows - sy, h + 4);
        if (sw < w || sh < h) {
            continue;
        }
        // 细化只会在 search 内跑一个小型 matchTemplate；结果 patch 的 top-left 只可能是
        // 其中 (sw-w+1)*(sh-h+1) 个位置之一。先用积分图检查是否有任一位置可能通过后续
        // ink_fraction 门；全部必然被拒时无需付 full-res matchTemplate 的代价。
        // 只需 search 矩形自己的局部积分图（w×h 模板 + 4px 余量），不占整帧 CV_64F 积分。
        cv::Mat local_sum;
        cv::integral(context.ink(cv::Rect(sx, sy, sw, sh)), local_sum, CV_64F);
        bool ink_window_possible = false;
        for (int dy = 0; dy + h <= sh && !ink_window_possible; ++dy) {
            for (int dx = 0; dx + w <= sw; ++dx) {
                const double sum = local_sum.at<double>(dy + h, dx + w) -
                                   local_sum.at<double>(dy, dx + w) -
                                   local_sum.at<double>(dy + h, dx) + local_sum.at<double>(dy, dx);
                const double mean = sum / static_cast<double>(w * h);
                if (candidate_ink_fraction_possible(mean)) {
                    ink_window_possible = true;
                    break;
                }
            }
        }
        if (!ink_window_possible) {
            continue;
        }
        const cv::Mat search = context.ink(cv::Rect(sx, sy, sw, sh));
        cv::matchTemplate(search, head_template.image, refined, cv::TM_CCOEFF_NORMED);
        double max_score = 0.0;
        cv::Point max_loc;
        cv::minMaxLoc(refined, nullptr, &max_score, nullptr, &max_loc);
        if (max_score < proposal_floor) {
            continue;
        }
        HeadCandidate candidate{cv::Rect(sx + max_loc.x, sy + max_loc.y, w, h),
                                static_cast<float>(max_score)};
        if (point_index < static_cast<std::size_t>(kMaxCoarsePeaks)) {
            collected.primary.push_back(candidate);
        } else {
            collected.overflow.push_back(candidate);
        }
    }
    return collected;
}

// 重核用的暂定邻头椭圆（叠置 >=4 音时两个中间头互相占环、都还没 accepted）。
struct HeadEllipse {
    double cx{0.0};
    double cy{0.0};
    int width{0};
    int height{0};
    double angle_deg{0.0};
};

// 和弦叠置重核：已接受符头（实心+空心）与暂定邻头的框内椭圆是相邻符头本体（上下叠置），
// 不是梁/黑块；并进白环豁免区（与临时记号豁免同一机制），再复核被白环门拒掉的候选。
void add_head_occluder(cv::Mat& exemption, const Hit& accepted) {
    cv::ellipse(exemption,
                cv::Point(static_cast<int>(std::lround(accepted.cx)),
                          static_cast<int>(std::lround(accepted.cy))),
                cv::Size(std::max(1, accepted.width / 2), std::max(1, accepted.height / 2)),
                accepted.angle_deg, 0.0, 360.0, cv::Scalar(255), cv::FILLED);
}

void add_head_occluders(cv::Mat& exemption, const std::vector<Hit>& hits,
                        const std::vector<HeadEllipse>& tentative) {
    for (const Hit& accepted : hits) {
        add_head_occluder(exemption, accepted);
    }
    for (const HeadEllipse& ellipse : tentative) {
        cv::ellipse(exemption,
                    cv::Point(static_cast<int>(std::lround(ellipse.cx)),
                              static_cast<int>(std::lround(ellipse.cy))),
                    cv::Size(std::max(1, ellipse.width / 2), std::max(1, ellipse.height / 2)),
                    ellipse.angle_deg, 0.0, 360.0, cv::Scalar(255), cv::FILLED);
    }
}

// 和弦成员结构证据（只用于放宽 solid_extended 横向侧白门）：候选被至少两个已接受实心邻头
// 上下夹住，且候选框与邻头框在 x/y 方向重叠或相接（错位不超过一个符头宽；M21 (217,217)
// 夹在 (214,251) 与 (251,204) 之间）。只作“侧白被邻头/共享符干占用”的结构证据，不绕过
// raw/interior/shape/ring 门；梁端/无夹心候选没有上下两个邻头 → 不成立。
bool chord_member_between(const std::vector<Hit>& accepted, const cv::Rect& patch_rect) {
    const double cx = patch_rect.x + patch_rect.width / 2.0;
    const double cy = patch_rect.y + patch_rect.height / 2.0;
    bool above = false;
    bool below = false;
    for (const Hit& head : accepted) {
        if (head.hollow) {
            continue;
        }
        if (std::abs(head.cx - cx) > 0.5 * (patch_rect.width + head.width) ||
            std::abs(head.cy - cy) > 0.5 * (patch_rect.height + head.height)) {
            continue;
        }
        if (head.cy < cy) {
            above = true;
        } else if (head.cy > cy) {
            below = true;
        }
    }
    return above && below;
}

// 与已接受符头同和弦列（框相接）：x 方向错位不超过半个头宽之和，y 方向与某个已接受符头
// 上下相接（间隙不超过一个头高）。D3：暂定邻头只允许这类候选进豁免区，避免与和弦无关的
// ring 失败候选让整片剩余候选受益。
bool adjacent_to_accepted(const std::vector<Hit>& accepted, const cv::Rect& patch_rect) {
    const double cx = patch_rect.x + patch_rect.width / 2.0;
    const double cy = patch_rect.y + patch_rect.height / 2.0;
    for (const Hit& head : accepted) {
        if (std::abs(head.cx - cx) > 0.5 * (patch_rect.width + head.width)) {
            continue;
        }
        if (std::abs(head.cy - cy) <= patch_rect.height + head.height) {
            return true;
        }
    }
    return false;
}

std::vector<Hit> scan_templates(const CandidateContext& context,
                                const std::vector<HeadTemplate>& templates, const cv::Mat& ink_roi,
                                const cv::Rect& content, ScanBuffers& buffers) {
    std::vector<Hit> hits;
    CandidateContext candidate_context = context; // 每候选 trace 收集器不同
    const bool use_coarse = use_coarse_scan(ink_roi);
    cv::Mat ink_half;
    if (use_coarse) {
        cv::resize(ink_roi, ink_half,
                   cv::Size(std::max(1, ink_roi.cols / 2), std::max(1, ink_roi.rows / 2)), 0.0, 0.0,
                   cv::INTER_AREA);
    }
    struct PendingCandidate {
        TemplateGroup group{TemplateGroup::kSolid};
        HeadCandidate candidate;
    };
    std::vector<PendingCandidate> primary_candidates;
    std::vector<std::pair<TemplateGroup, HeadCandidate>> overflow_candidates;
    // 初筛只扫每类 1 个 proposal（偶数下标）；verifier 6 原型只在复核时用。
    for (const TemplateGroup group :
         {TemplateGroup::kSolid, TemplateGroup::kHollowSmall, TemplateGroup::kHollowLarge}) {
        const std::size_t template_index = 2 * static_cast<std::size_t>(group);
        const HeadTemplate& head_template = templates[template_index];
        // 初筛按类低门（只召回；接受/拒绝由决策表）：比复核入口低 .05–.10 留跨 verifier 余量。
        const double proposal_floor = group == TemplateGroup::kSolid         ? kProposalSolidNccMin
                                      : group == TemplateGroup::kHollowSmall ? kProposalHalfNccMin
                                                                             : kProposalWholeNccMin;
        if (head_template.image.rows >= ink_roi.rows || head_template.image.cols >= ink_roi.cols) {
            continue;
        }
        std::vector<HeadCandidate> candidates;
        if (use_coarse) {
            double match_ms = 0.0;
            CoarseCandidates coarse =
                collect_coarse_candidates(context, head_template, ink_half, content, buffers.window,
                                          proposal_floor, &match_ms);
            candidates = std::move(coarse.primary);
            for (HeadCandidate& candidate : coarse.overflow) {
                overflow_candidates.emplace_back(group, std::move(candidate));
            }
            if (head_template.group == TemplateGroup::kSolid) {
                buffers.solid_ms += match_ms;
            } else if (head_template.group == TemplateGroup::kHollowSmall) {
                buffers.hollow_small_ms += match_ms;
            } else {
                buffers.hollow_large_ms += match_ms;
            }
        } else {
            const cv::Rect out_rect(0, 0, ink_roi.cols - head_template.image.cols + 1,
                                    ink_roi.rows - head_template.image.rows + 1);
            const auto match_started = std::chrono::steady_clock::now();
            cv::Mat response = buffers.response_buf(out_rect);
            cv::matchTemplate(ink_roi, head_template.image, response, cv::TM_CCOEFF_NORMED);
            const double match_ms = std::chrono::duration<double, std::milli>(
                                        std::chrono::steady_clock::now() - match_started)
                                        .count();
            if (head_template.group == TemplateGroup::kSolid) {
                buffers.solid_ms += match_ms;
            } else if (head_template.group == TemplateGroup::kHollowSmall) {
                buffers.hollow_small_ms += match_ms;
            } else {
                buffers.hollow_large_ms += match_ms;
            }
            cv::Mat mask = buffers.mask_buf(out_rect);
            cv::threshold(response, mask, proposal_floor, 255, cv::THRESH_BINARY);
            buffers.points.clear();
            cv::findNonZero(mask, buffers.points);
            if (context.stats != nullptr) {
                context.stats->thresholded += static_cast<int>(buffers.points.size());
            }
            const int half = buffers.window / 2;
            for (const cv::Point& point : buffers.points) {
                const int x0 = std::max(0, point.x - half);
                const int x1 = std::min(response.cols, point.x + half + 1);
                const int y0 = std::max(0, point.y - half);
                const int y1 = std::min(response.rows, point.y + half + 1);
                float local_max = -1e9f;
                for (int y = y0; y < y1; ++y) {
                    const float* row = response.ptr<float>(y);
                    for (int x = x0; x < x1; ++x) {
                        local_max = std::max(local_max, row[x]);
                    }
                }
                if (response.at<float>(point) < local_max - 1e-6f) {
                    continue;
                }
                if (context.stats != nullptr) {
                    ++context.stats->local_max;
                }
                candidates.push_back(
                    HeadCandidate{cv::Rect(point.x + content.x, point.y + content.y,
                                           head_template.image.cols, head_template.image.rows),
                                  response.at<float>(point)});
            }
        }
        for (HeadCandidate& candidate : candidates) {
            primary_candidates.push_back(PendingCandidate{group, std::move(candidate)});
        }
    }
    // 实心符头数量占绝对多数，先按 proposal NCC 降序复核；空心头保持类顺序。重复候选
    // 统一交给 finalize 按 prototype_score（Hit.ncc）排序后做 0.5·deg 去重。
    std::vector<PendingCandidate> solids;
    std::vector<PendingCandidate> hollows;
    for (PendingCandidate& entry : primary_candidates) {
        if (entry.group == TemplateGroup::kSolid) {
            solids.push_back(std::move(entry));
        } else {
            hollows.push_back(std::move(entry));
        }
    }
    std::stable_sort(solids.begin(), solids.end(),
                     [](const PendingCandidate& left, const PendingCandidate& right) {
                         return left.candidate.ncc > right.candidate.ncc;
                     });
    std::vector<PendingCandidate> ordered;
    ordered.reserve(solids.size() + hollows.size());
    for (PendingCandidate& entry : solids) {
        ordered.push_back(std::move(entry));
    }
    for (PendingCandidate& entry : hollows) {
        ordered.push_back(std::move(entry));
    }
    // 首轮被拒的实心候选：白环可能被紧邻的上下符头占满（紧邻三音和弦的中间头）。等首轮
    // 接受集确定后，用“已接受邻头的椭圆作白环豁免”重核；其余门（raw/interior/shape）不变。
    struct FailedSolid {
        PendingCandidate entry;
        std::size_t trace_begin{0};
        std::size_t trace_count{0};
        // 重核剪枝：possible=false 的候选永不可能因邻头豁免改变结论；possible 时只在
        // occluder 掩码（已接受/暂定邻头椭圆）与 influence 有交集才复核（无交集 ⇒ 读取区域
        // 的 exemption 与首轮相同、结论必同，留待后续轮次 occluder 增长后再判）。
        bool retry_possible{false};
        bool counts_hollow_checked{false};
        cv::Rect influence;
    };
    std::vector<FailedSolid> failed_solids;
    for (const PendingCandidate& entry : ordered) {
        const HeadCandidate& candidate = entry.candidate;
        const cv::Rect& patch_rect = candidate.patch;
        if (patch_rect.x < 0 || patch_rect.y < 0 || patch_rect.br().x > context.ink.cols ||
            patch_rect.br().y > context.ink.rows) {
            continue;
        }
        const cv::Mat patch = context.ink(patch_rect);
        const double ink_fraction = cv::mean(patch)[0];
        if (!candidate_ink_fraction_ok(ink_fraction)) {
            continue;
        }
        if (context.stats != nullptr) {
            ++context.stats->verified;
        }
        std::vector<DecisionTrace> candidate_trace;
        candidate_context.trace = &candidate_trace;
        const std::size_t trace_begin = context.trace != nullptr ? context.trace->size() : 0;
        Hit hit;
        headscan::RetryHint retry_hint;
        if (!verify_candidate(candidate_context, templates, entry.group, patch_rect, &hit, nullptr,
                              nullptr, false, &retry_hint)) {
            if (context.trace != nullptr) {
                // B6：复核被拒的检查尝试保留 accepted=false 负样例。
                for (DecisionTrace& trace : candidate_trace) {
                    trace.accepted = false;
                    if (trace.passed) {
                        trace.reason += ";candidate_not_retained";
                    }
                }
                context.trace->insert(context.trace->end(), candidate_trace.begin(),
                                      candidate_trace.end());
            }
            const std::size_t trace_count =
                context.trace != nullptr ? context.trace->size() - trace_begin : 0;
            failed_solids.push_back(FailedSolid{entry, trace_begin, trace_count,
                                                retry_hint.possible, retry_hint.hollow_checked,
                                                retry_hint.influence});
            continue;
        }
        hit.traces = std::move(candidate_trace);
        hits.push_back(std::move(hit));
    }
    // 补漏：上一轮 top-64 之外的粗峰只在“附近没有已接受符头（0.5·deg 去重框）”时复核，
    // 因此不会改写主候选的胜负/排序，只补主候选漏掉的符头。补漏通过后仍走同一 finalize；
    // 补漏被拒的候选不写 trace（观察预算仍只覆盖主候选），避免改变既有负样例。
    for (const auto& entry : overflow_candidates) {
        const TemplateGroup group = entry.first;
        const HeadCandidate& candidate = entry.second;
        const cv::Rect& patch_rect = candidate.patch;
        if (patch_rect.x < 0 || patch_rect.y < 0 || patch_rect.br().x > context.ink.cols ||
            patch_rect.br().y > context.ink.rows) {
            continue;
        }
        const double ink_fraction = cv::mean(context.ink(patch_rect))[0];
        if (!candidate_ink_fraction_ok(ink_fraction)) {
            continue;
        }
        const double dedup = 0.5 * context.deg;
        const double candidate_cx = patch_rect.x + patch_rect.width / 2.0;
        const double candidate_cy = patch_rect.y + patch_rect.height / 2.0;
        const bool covered = std::any_of(hits.begin(), hits.end(), [&](const Hit& accepted) {
            return std::abs(accepted.cx - candidate_cx) <= dedup &&
                   std::abs(accepted.cy - candidate_cy) <= dedup;
        });
        if (covered) {
            continue;
        }
        if (context.stats != nullptr) {
            ++context.stats->verified;
        }
        std::vector<DecisionTrace> candidate_trace;
        candidate_context.trace = &candidate_trace;
        Hit hit;
        headscan::RetryHint retry_hint;
        if (!verify_candidate(candidate_context, templates, group, patch_rect, &hit, nullptr,
                              nullptr, false, &retry_hint)) {
            failed_solids.push_back(FailedSolid{PendingCandidate{group, candidate}, 0, 0,
                                                retry_hint.possible, retry_hint.hollow_checked,
                                                retry_hint.influence});
            continue;
        }
        hit.traces = std::move(candidate_trace);
        hits.push_back(std::move(hit));
    }
    // 和弦叠置重核：紧邻的上下符头（同一和弦柱一个谱距内）会占满中间头的外圈白环，raw/
    // interior 已过门却因 ring_gate_failed 被拒。已接受符头（实心+空心）的椭圆是符头本体
    // 而非梁/黑块，豁免后重核；新接受的中间头再让下一轮内层候选可过（三/四音叠置逐层向内）。
    // 叠置 >=4 音时两个中间头互相占环、都还没 accepted：上一轮“只差白环”的空心候选先暂作
    // 邻头进下一轮豁免（同列互相阻塞的叠置空心和弦才能一起过）。
    std::vector<HeadEllipse> tentative;
    // 豁免图首轮从 ring_exemption 拷一次；之后只看已接受/暂定邻头单调增长，复用它继续叠加
    // （重画同一批椭圆幂等），省掉每轮一次整帧 clone。
    cv::Mat exemption;
    // 仅“已接受/暂定邻头”的掩码（不含首轮临时记号豁免）：重核剪枝只关心本轮 exemption
    // 相对首轮新增的像素；它单调增长，所以本轮无交集的可留到后续轮次再判。
    cv::Mat occluders;
    while (!failed_solids.empty() && !hits.empty()) {
        if (exemption.empty()) {
            exemption = context.ring_exemption != nullptr && !context.ring_exemption->empty()
                            ? context.ring_exemption->clone()
                            : cv::Mat::zeros(context.ink.size(), CV_8U);
        }
        if (occluders.empty()) {
            occluders = cv::Mat::zeros(context.ink.size(), CV_8U);
        }
        add_head_occluders(exemption, hits, tentative);
        add_head_occluders(occluders, hits, tentative);
        std::vector<FailedSolid> remaining;
        std::vector<std::pair<std::size_t, std::size_t>> erased_traces;
        bool progressed = false;
        for (const FailedSolid& failed : failed_solids) {
            if (!failed.retry_possible) {
                // 保留在 failed_solids 里维持原实现的轮次/退出条件；只跳过 verify，补记原本
                // 每次重核都会计入的 hollow_checked。
                if (failed.counts_hollow_checked && context.stats != nullptr) {
                    ++context.stats->hollow_checked;
                }
                remaining.push_back(failed);
                continue;
            }
            if (failed.influence.empty() || cv::countNonZero(occluders(failed.influence)) == 0) {
                if (failed.counts_hollow_checked && context.stats != nullptr) {
                    ++context.stats->hollow_checked;
                }
                remaining.push_back(failed);
                continue;
            }
            const cv::Rect& patch_rect = failed.entry.candidate.patch;
            std::vector<DecisionTrace> candidate_trace;
            candidate_context.trace = &candidate_trace;
            Hit hit;
            HeadDecision decision;
            const bool chord_member = chord_member_between(hits, patch_rect);
            const bool chord_overlap = adjacent_to_accepted(hits, patch_rect);
            if (!verify_candidate(candidate_context, templates, failed.entry.group, patch_rect,
                                  &hit, &exemption, &decision, chord_member, nullptr,
                                  chord_overlap)) {
                remaining.push_back(failed);
                if (failed.entry.group != TemplateGroup::kSolid &&
                    std::string_view(decision.rule_id) == "head.gate.ring" &&
                    adjacent_to_accepted(hits, patch_rect)) {
                    const HeadEllipse ellipse{
                        patch_rect.x + patch_rect.width / 2.0,
                        patch_rect.y + patch_rect.height / 2.0, patch_rect.width, patch_rect.height,
                        templates[2 * static_cast<std::size_t>(failed.entry.group)]
                            .frame.angle_deg};
                    const bool known = std::any_of(
                        tentative.begin(), tentative.end(), [&](const HeadEllipse& item) {
                            return std::abs(item.cx - ellipse.cx) <= 1.0 &&
                                   std::abs(item.cy - ellipse.cy) <= 1.0;
                        });
                    if (!known) {
                        tentative.push_back(ellipse);
                        progressed = true;
                    }
                }
                continue;
            }
            if (failed.trace_count > 0) {
                erased_traces.emplace_back(failed.trace_begin, failed.trace_count);
            }
            hit.traces = std::move(candidate_trace);
            hits.push_back(std::move(hit));
            // 本轮新接受的头立即并入 occluder 掩码：后续候选的 chord_member_between 读的是
            // 含本轮新头的 hits（原实现如此），若其影响框只覆盖这个新头则不能跳过。
            add_head_occluder(occluders, hits.back());
            progressed = true;
        }
        failed_solids = std::move(remaining);
        std::sort(erased_traces.begin(), erased_traces.end(),
                  [](const std::pair<std::size_t, std::size_t>& left,
                     const std::pair<std::size_t, std::size_t>& right) {
                      return left.first > right.first;
                  });
        for (const auto& [begin, count] : erased_traces) {
            if (context.trace != nullptr && begin + count <= context.trace->size()) {
                context.trace->erase(context.trace->begin() + static_cast<std::ptrdiff_t>(begin),
                                     context.trace->begin() +
                                         static_cast<std::ptrdiff_t>(begin + count));
            }
        }
        // 擦除后全局 trace 变短：同步下调仍存活候选的 trace_begin（只减完全位于其前面的被擦
        // 区间）。否则下一轮按旧下标擦除会擦错记录，或留下与新 accepted 记录矛盾的
        // accepted=false 记录。
        for (FailedSolid& failed : failed_solids) {
            if (failed.trace_count == 0) {
                continue;
            }
            std::size_t shift = 0;
            for (const auto& [begin, count] : erased_traces) {
                if (begin + count <= failed.trace_begin) {
                    shift += count;
                }
            }
            failed.trace_begin -= shift;
        }
        if (!progressed) {
            break;
        }
    }
    return hits;
}

// 候选排序用复核 prototype_score（Hit.ncc）；再按 deg 距离去重成 RawNoteHead。
std::vector<RawNoteHead> finalize_hits(std::vector<Hit>& hits, double deg) {
    // 排序键统一为 prototype_score（max verifier NCC）：实心验收分也是 NCC、空心是
    // coverage；若混用验收分再给空心加 bonus，弱空心候选会压过真实实心头。
    std::sort(hits.begin(), hits.end(), [](const Hit& left, const Hit& right) {
        if (left.ncc != right.ncc) {
            return left.ncc > right.ncc;
        }
        return left.score > right.score;
    });
    std::vector<RawNoteHead> raw;
    const double dedup = 0.5 * deg;
    for (Hit& hit : hits) {
        bool duplicate = false;
        for (const RawNoteHead& existing : raw) {
            if (std::abs(existing.cx - hit.cx) <= dedup &&
                std::abs(existing.cy - hit.cy) <= dedup) {
                duplicate = true;
                break;
            }
        }
        if (duplicate) {
            continue;
        }
        RawNoteHead head;
        head.box = common::Rect{static_cast<int>(std::lround(hit.cx - hit.width / 2.0)),
                                static_cast<int>(std::lround(hit.cy - hit.height / 2.0)), hit.width,
                                hit.height};
        head.cx = hit.cx;
        head.cy = hit.cy;
        head.width_deg = hit.width / deg;
        head.height_deg = hit.height / deg;
        head.angle_deg = hit.angle_deg;
        head.template_width_deg = hit.template_width;
        head.template_height_deg = hit.template_height;
        head.aspect =
            std::max(head.width_deg, head.height_deg) / std::min(head.width_deg, head.height_deg);
        head.fill_kind = hit.hollow ? NoteHeadFill::kHollow : NoteHeadFill::kFilled;
        head.raw_ncc = hit.ncc;
        head.weighted_ncc = hit.weighted_ncc;
        head.extended = hit.extended;
        head.circularity = hit.score;
        head.wz_patch = hit.wz_patch;
        head.wz_template = hit.wz_template;
        head.traces = std::move(hit.traces);
        raw.push_back(head);
    }
    return raw;
}

} // namespace

std::vector<RawNoteHead> find_template_noteheads(const cv::Mat& ink, const cv::Mat& binary,
                                                 const cv::Mat& line_mask, double deg,
                                                 const std::vector<float>& staff_lines,
                                                 const StaffSymbolOptions::NoteHeads& options,
                                                 HeadScanStats* stats, HeadScanScratch* scratch,
                                                 const cv::Mat* ring_exemption, int cell,
                                                 std::vector<DecisionTrace>* trace) {
    const std::vector<HeadTemplate>& templates = templates_for_deg(deg);
    HeadScanScratch local_scratch;
    HeadScanScratch& masks = scratch != nullptr ? *scratch : local_scratch;
    const auto prefilter_started = std::chrono::steady_clock::now();

    cv::Rect content;
    if (!prepare_content_rect(ink, binary, templates, &content)) {
        return {};
    }
    const cv::Mat ink_roi = ink(content);
    if (stats != nullptr) {
        stats->prefilter_ms += std::chrono::duration<double, std::milli>(
                                   std::chrono::steady_clock::now() - prefilter_started)
                                   .count();
    }

    ScanBuffers buffers = allocate_scan_buffers(ink_roi, templates, deg, use_coarse_scan(ink_roi));
    const auto candidates_started = std::chrono::steady_clock::now();
    CandidateContext context{ink,
                             binary,
                             line_mask,
                             ring_exemption,
                             staff_lines,
                             options,
                             deg,
                             stats,
                             masks,
                             buffers.filled_buf,
                             buffers.white_buf,
                             buffers.white_inside_buf,
                             buffers.inside_ink_buf,
                             buffers.ink_points};
    context.cell = cell;
    context.trace = trace;
    std::vector<Hit> hits = scan_templates(context, templates, ink_roi, content, buffers);
    std::vector<RawNoteHead> raw = finalize_hits(hits, deg);
    if (stats != nullptr) {
        stats->solid_ms += buffers.solid_ms;
        stats->hollow_small_ms += buffers.hollow_small_ms;
        stats->hollow_large_ms += buffers.hollow_large_ms;
        const double loop_ms = std::chrono::duration<double, std::milli>(
                                   std::chrono::steady_clock::now() - candidates_started)
                                   .count();
        stats->candidates_ms += std::max(
            0.0, loop_ms - (buffers.solid_ms + buffers.hollow_small_ms + buffers.hollow_large_ms));
    }
    return raw;
}

} // namespace aiaomr::measure::detail::headscan
