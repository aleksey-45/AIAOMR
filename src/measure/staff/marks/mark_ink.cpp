#include "mark_ink.hpp"

#include <algorithm>
#include <cmath>

#include "geometry.hpp"
#include "../staff_common.hpp"

namespace aiaomr::measure::detail::staff {
namespace {

// 符干框抹除会把横跨符干的弧/长连音线切断（v4 整小节 slur 0→7 被高音符干切成 0→6 与
// 6→7 两段）：在抹除后的符干框两侧，若同一行在该半径内都有墨，就把中间补回。只补
// “两侧都有墨”的行，不凭空造线；横梁/符头已另行抹除/保留，不受影响。
// 半径按 deg 取 0.15deg（deg≈23.5 时≈3.5px），不是固定 px 门限。
constexpr double kStemBridgeDeg = 0.15;

} // namespace

cv::Mat clean_staff_marks(const cv::Mat& ink, const std::vector<float>& staff_lines,
                          const std::vector<Stem>& stems, const std::vector<BeamMark>& beams,
                          const std::vector<FlagMark>& flags, const cv::Mat* line_mask) {
    cv::Mat clean;
    if (line_mask != nullptr) {
        clean = ink.clone();
        clean.setTo(0, *line_mask);
    } else {
        clean = glyph_ink_without_staff_lines(ink, staff_lines);
    }
    for (const Stem& stem : stems) {
        blank_rect(clean, expanded(stem.box, clean.cols, clean.rows));
    }
    for (const BeamMark& beam : beams) {
        blank_rect(clean, beam_box(beam, clean.cols, clean.rows));
    }
    for (const FlagMark& flag : flags) {
        blank_rect(clean, expanded(flag.box, clean.cols, clean.rows));
    }
    return clean;
}

void bridge_stem_gaps(cv::Mat& clean, const std::vector<Stem>& stems, double deg) {
    const int bridge_px = std::max(1, static_cast<int>(std::lround(kStemBridgeDeg * deg)));
    for (const Stem& stem : stems) {
        const common::Rect box = expanded(stem.box, clean.cols, clean.rows);
        for (int y = box.y; y < box.y1(); ++y) {
            int left = -1;
            for (int x = box.x - 1, step = 0; x >= 0 && step <= bridge_px; --x, ++step) {
                if (clean.at<unsigned char>(y, x) != 0) {
                    left = x;
                    break;
                }
            }
            int right = -1;
            for (int x = box.x1(), step = 0; x < clean.cols && step <= bridge_px; ++x, ++step) {
                if (clean.at<unsigned char>(y, x) != 0) {
                    right = x;
                    break;
                }
            }
            if (left >= 0 && right >= 0) {
                for (int x = left; x <= right; ++x) {
                    clean.at<unsigned char>(y, x) = 1;
                }
            }
        }
    }
}

} // namespace aiaomr::measure::detail::staff
