#include "aiaomr/skeleton/api.hpp"

#include <algorithm>
#include <atomic>
#include <cstddef>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <string>
#include <thread>
#include <utility>
#include <vector>

#include <opencv2/core/utility.hpp>

// skeleton 结果序列化：只读 model 直出（不重算、不改字段名/顺序/数值）。
// skeleton.json 的字段是对外契约（assessment/review 工具读它），改动先改
// src/skeleton/tests/api/dump_schema_test.cpp 与 docs/spec/skeleton_spec.md §5。
// 整曲结果只含数据：dump 写 skeleton.json；裁片 PNG 由窗口的 dump_crops 输出。

namespace aiaomr::skeleton {
namespace {

// 裁片 PNG 并行 encode 期间把 OpenCV 池收到 1（外层已按文件并行；join 后恢复预算）。
class ScopedOpenCvSingleThread {
  public:
    ScopedOpenCvSingleThread() : previous_(cv::getNumThreads()) {
        if (previous_ != 1) {
            cv::setNumThreads(1);
        }
    }
    ~ScopedOpenCvSingleThread() {
        if (previous_ != 1) {
            cv::setNumThreads(previous_);
        }
    }
    ScopedOpenCvSingleThread(const ScopedOpenCvSingleThread&) = delete;
    ScopedOpenCvSingleThread& operator=(const ScopedOpenCvSingleThread&) = delete;

  private:
    int previous_{1};
};

// 裁片 PNG 逐文件独立；渲染/编码的线程预算与工程其它并行口径一致：AIAOMR_THREADS 显式时
// min(n, hw)，默认 min(hw, 8)，不超过任务数；调用线程参与取任务。
unsigned output_thread_count(std::size_t tasks) {
    const unsigned hardware = std::max(1u, std::thread::hardware_concurrency());
    unsigned threads = std::min(hardware, 8u);
    if (const char* env = std::getenv("AIAOMR_THREADS")) {
        char* end = nullptr;
        const long value = std::strtol(env, &end, 10);
        if (end != env && *end == '\0' && value > 0) {
            threads = std::min(static_cast<unsigned>(value), hardware);
        }
    }
    return static_cast<unsigned>(std::min<std::size_t>(threads, std::max<std::size_t>(1, tasks)));
}

template <typename Body> void parallel_for_outputs(std::size_t tasks, Body&& body) {
    if (tasks == 0) {
        return;
    }
    const unsigned threads = output_thread_count(tasks);
    if (threads <= 1) {
        for (std::size_t index = 0; index < tasks; ++index) {
            body(index);
        }
        return;
    }
    const ScopedOpenCvSingleThread opencv_scope;
    std::atomic<std::size_t> next{0};
    const auto worker = [&]() {
        for (;;) {
            const std::size_t index = next.fetch_add(1, std::memory_order_relaxed);
            if (index >= tasks) {
                return;
            }
            body(index);
        }
    };
    std::vector<std::thread> pool;
    pool.reserve(threads - 1);
    for (unsigned worker_index = 1; worker_index < threads; ++worker_index) {
        pool.emplace_back(worker);
    }
    worker();
    for (std::thread& thread : pool) {
        thread.join();
    }
}

const char* time_sig_source_name(TimeSigSource source) {
    switch (source) {
    case TimeSigSource::kHeader:
        return "header";
    case TimeSigSource::kChange:
        return "change";
    case TimeSigSource::kCourtesy:
        return "courtesy";
    case TimeSigSource::kInherit:
        return "inherit";
    }
    return "inherit";
}

const char* clef_name(Clef clef) {
    switch (clef) {
    case Clef::kBass:
        return "bass";
    case Clef::kTreble:
        return "treble";
    case Clef::kUnknown:
    default:
        return "unknown";
    }
}

common::Json key_to_json(const std::optional<KeySignature>& key) {
    if (!key.has_value()) {
        return nullptr; // unknown ≠ 0；0 是合法 C/Am
    }
    return common::Json{{"fifths", key->fifths}, {"major", key->major}};
}

const char* signature_kind_name(SignatureKind kind) {
    switch (kind) {
    case SignatureKind::kClef:
        return "clef";
    case SignatureKind::kKey:
        return "key";
    case SignatureKind::kTime:
        return "time";
    }
    return "clef";
}

const char* barline_name(BarlineKind kind) {
    switch (kind) {
    case BarlineKind::kSingle:
        return "single";
    case BarlineKind::kDouble:
        return "double";
    case BarlineKind::kFinal:
        return "final";
    case BarlineKind::kRepeatStart:
        return "repeat_start";
    case BarlineKind::kRepeatEnd:
        return "repeat_end";
    case BarlineKind::kRepeatBoth:
        return "repeat_both";
    }
    return "single";
}

const char* barline_side_name(BarlineSide side) {
    switch (side) {
    case BarlineSide::kStart:
        return "start";
    case BarlineSide::kEnd:
        return "end";
    }
    return "end";
}

const char* navigation_name(NavigationKind kind) {
    switch (kind) {
    case NavigationKind::kSegno:
        return "segno";
    case NavigationKind::kCoda:
        return "coda";
    case NavigationKind::kFine:
        return "fine";
    case NavigationKind::kDc:
        return "dc";
    case NavigationKind::kDs:
        return "ds";
    case NavigationKind::kToCoda:
        return "to_coda";
    }
    return "segno";
}

} // namespace

common::Json to_json(const SkeletonResult& result) {
    common::Json json;
    json["schema_version"] = 1;
    json["layer"] = "skeleton";
    // 只有本次 build 真的消费了 purify systems 时才输出契约字段（旧整页检测已删除，正常
    // build 至少有一条 from_purify=true，因此成功产物都会带契约；空结果与全为 V 行兜底
    // 行的合成结果除外）。所有系统条目都补齐四字段，V 兜底行 from_purify=false、合并证据
    // 按 origin 回填，消费者不必处理“字段时有时无”。
    const bool purify_contract =
        std::any_of(result.meta.systems.begin(), result.meta.systems.end(),
                    [](const SystemLayout& system) { return system.from_purify; });
    if (purify_contract) {
        json["contract"] = "purify_systems_v1";
    }
    json["string_count"] = result.meta.string_count;
    common::Json meta;
    meta["clef"] = clef_name(result.meta.clef);
    if (result.meta.key) {
        meta["key"] =
            common::Json{{"fifths", result.meta.key->fifths}, {"major", result.meta.key->major}};
    } else {
        meta["key"] = nullptr;
    }
    meta["target_track"] = result.meta.target_track.has_value()
                               ? common::Json(*result.meta.target_track)
                               : common::Json(nullptr);
    meta["target_staff"] = result.meta.target_staff.has_value()
                               ? common::Json(*result.meta.target_staff)
                               : common::Json(nullptr);
    common::Json clef_changes = common::Json::array();
    for (const ClefChange& change : result.meta.clef_changes) {
        clef_changes.push_back(
            common::Json{{"measure", change.measure}, {"clef", clef_name(change.clef)}});
    }
    meta["clef_changes"] = std::move(clef_changes);
    common::Json times = common::Json::array();
    for (const TimeSignature& signature : result.meta.time_signatures) {
        times.push_back(common::Json{{"measure", signature.measure},
                                     {"beats", signature.beats},
                                     {"beat_type", signature.beat_type}});
    }
    meta["time_signatures"] = std::move(times);
    common::Json keys = common::Json::array();
    for (const KeySignature& key : result.meta.key_changes) {
        keys.push_back(
            common::Json{{"measure", key.measure}, {"fifths", key.fifths}, {"major", key.major}});
    }
    meta["key_changes"] = std::move(keys);
    // T23：逐轨/逐 staff 有效 meta（T03/T30 对齐口径）；time_signatures 仍是顶层 shared。
    // 旧的全局 clef/key/clef_changes/key_changes 继续保留给 legacy 目标路径与旧消费者。
    common::Json tracks = common::Json::array();
    for (const TrackMeta& track : result.meta.tracks) {
        common::Json staves = common::Json::array();
        for (const StaffMeta& staff : track.staves) {
            common::Json staff_clef_changes = common::Json::array();
            for (const ClefChange& change : staff.clef_changes) {
                staff_clef_changes.push_back(
                    common::Json{{"measure", change.measure}, {"clef", clef_name(change.clef)}});
            }
            common::Json staff_key_changes = common::Json::array();
            for (const KeySignature& change : staff.key_changes) {
                staff_key_changes.push_back(common::Json{{"measure", change.measure},
                                                         {"fifths", change.fifths},
                                                         {"major", change.major}});
            }
            staves.push_back(common::Json{{"staff", staff.staff},
                                          {"clef", clef_name(staff.clef)},
                                          {"key", key_to_json(staff.key)},
                                          {"clef_changes", std::move(staff_clef_changes)},
                                          {"key_changes", std::move(staff_key_changes)}});
        }
        tracks.push_back(common::Json{{"track", track.track}, {"staves", std::move(staves)}});
    }
    meta["tracks"] = std::move(tracks);
    common::Json barlines = common::Json::array();
    for (const BarlineMark& mark : result.meta.barlines) {
        barlines.push_back(common::Json{{"measure", mark.measure},
                                        {"kind", barline_name(mark.kind)},
                                        {"side", barline_side_name(mark.side)}});
    }
    meta["barlines"] = std::move(barlines);
    common::Json repeats = common::Json::array();
    for (const RepeatMark& mark : result.meta.repeat_counts) {
        repeats.push_back(common::Json{{"measure", mark.measure}, {"times", mark.times}});
    }
    meta["repeat_counts"] = std::move(repeats);
    common::Json endings = common::Json::array();
    for (const EndingMark& mark : result.meta.endings) {
        endings.push_back(common::Json{{"from_measure", mark.from_measure},
                                       {"to_measure", mark.to_measure},
                                       {"pass", mark.pass}});
    }
    meta["endings"] = std::move(endings);
    common::Json navigations = common::Json::array();
    for (const NavigationMark& mark : result.meta.navigations) {
        navigations.push_back(
            common::Json{{"measure", mark.measure}, {"kind", navigation_name(mark.kind)}});
    }
    meta["navigations"] = std::move(navigations);
    common::Json multi_rests = common::Json::array();
    for (const MultiRestMark& mark : result.meta.multi_rests) {
        multi_rests.push_back(
            common::Json{{"first_measure", mark.first_measure}, {"count", mark.count}});
    }
    meta["multi_rests"] = std::move(multi_rests);
    common::Json time_sig_events = common::Json::array();
    for (const TimeSigEvent& event : result.meta.time_sig_events) {
        common::Json item{{"measure", event.measure},
                          {"page", event.page},
                          {"system", event.system},
                          {"row_index", event.row_index},
                          {"box", common::rect_to_json(event.box)},
                          {"beats", event.beats},
                          {"beat_type", event.beat_type},
                          {"source", time_sig_source_name(event.source)},
                          {"confidence", event.confidence}};
        time_sig_events.push_back(std::move(item));
    }
    meta["time_sig_events"] = std::move(time_sig_events);
    common::Json signature_glyphs = common::Json::array();
    for (const SignatureGlyph& glyph : result.meta.signature_glyphs) {
        common::Json item{{"measure", glyph.measure},
                          {"page", glyph.page},
                          {"system", glyph.system},
                          {"row_index", glyph.row_index},
                          {"kind", signature_kind_name(glyph.kind)},
                          {"box", common::rect_to_json(glyph.box)},
                          {"confidence", glyph.confidence}};
        switch (glyph.kind) {
        case SignatureKind::kClef:
            item["clef"] = clef_name(glyph.clef);
            break;
        case SignatureKind::kKey:
            item["fifths"] = glyph.fifths;
            break;
        case SignatureKind::kTime:
            item["beats"] = glyph.beats;
            item["beat_type"] = glyph.beat_type;
            break;
        }
        signature_glyphs.push_back(std::move(item));
    }
    meta["signature_glyphs"] = std::move(signature_glyphs);
    json["meta"] = std::move(meta);
    common::Json systems = common::Json::array();
    for (const SystemLayout& system : result.meta.systems) {
        common::Json item;
        item["index"] = system.index;
        item["page"] = system.page;
        item["band"] = common::rect_to_json(system.band);
        item["deg"] = system.deg;
        if (purify_contract) {
            item["from_purify"] = system.from_purify;
            item["deg_estimated"] = system.deg_estimated;
            common::Json merged_from = common::Json::array();
            for (const purify::MergePart& part : system.merged_from) {
                merged_from.push_back(
                    common::Json{{"frame", part.frame}, {"y0", part.y0}, {"y1", part.y1}});
            }
            item["merged_from"] = std::move(merged_from);
            item["merge_confidence"] = system.merge_confidence;
        }
        common::Json rows = common::Json::array();
        for (const SystemRow& row : system.rows) {
            common::Json row_json{{"kind", row_kind_name(row.kind)}, {"lines", row.lines}};
            row_json["track"] = row.track;
            row_json["staff"] = row.staff;
            row_json["instrument"] = std::string(common::instrument_name(row.instrument));
            row_json["transpose_semitones"] = row.transpose_semitones.has_value()
                                                  ? common::Json(*row.transpose_semitones)
                                                  : common::Json(nullptr);
            row_json["target"] = row.target;
            if (row.kind == RowKind::kStaff) {
                row_json["clef"] = clef_name(row.clef);
                row_json["clef_explicit"] = row.clef_explicit;
                row_json["key_fifths"] = row.key_fifths;
                row_json["key_explicit"] = row.key_explicit;
                row_json["beats"] = row.beats;
                row_json["beat_type"] = row.beat_type;
                row_json["time_explicit"] = row.time_explicit;
                row_json["clef_key_right"] = row.clef_key_right;
                row_json["time_right"] = row.time_right;
                row_json["header_right"] = row.header_right;
            }
            rows.push_back(std::move(row_json));
        }
        item["rows"] = std::move(rows);
        systems.push_back(std::move(item));
    }
    json["systems"] = std::move(systems);
    common::Json measures = common::Json::array();
    for (const MeasureCrop& measure : result.measures) {
        common::Json item;
        item["index"] = measure.index;
        item["printed"] = measure.printed;
        item["page"] = measure.page;
        item["system"] = measure.system;
        item["box"] = common::rect_to_json(measure.box);
        item["deg"] = measure.deg;
        if (!measure.tab_box.empty()) {
            item["tab_box"] = common::rect_to_json(measure.tab_box);
        }
        common::Json rows = common::Json::array();
        for (const MeasureRow& row : measure.rows) {
            common::Json row_json{
                {"kind", row_kind_name(row.kind)},
                {"box", common::rect_to_json(row.box)},
                {"lines", row.lines},
                {"track", row.track},
                {"staff", row.staff},
                {"instrument", std::string(common::instrument_name(row.instrument))},
                {"target", row.target},
                {"row_index", row.row_index},
                {"clef", clef_name(row.clef)},
                {"clef_explicit", row.clef_explicit},
                {"key_fifths", row.key_fifths},
                {"key_explicit", row.key_explicit}};
            row_json["transpose_semitones"] = row.transpose_semitones.has_value()
                                                  ? common::Json(*row.transpose_semitones)
                                                  : common::Json(nullptr);
            rows.push_back(std::move(row_json));
        }
        item["rows"] = std::move(rows);
        item["multi_rest_count"] = measure.multi_rest_count;
        if (measure.time_beats > 0 && measure.time_beat_type > 0) {
            item["time"] = common::Json{{"beats", measure.time_beats},
                                        {"beat_type", measure.time_beat_type},
                                        {"source", time_sig_source_name(measure.time_source)}};
        }
        if (!measure.glyph_exclusions.empty()) {
            common::Json exclusions = common::Json::array();
            for (const common::Rect& exclusion : measure.glyph_exclusions) {
                exclusions.push_back(common::rect_to_json(exclusion));
            }
            item["glyph_exclusions"] = std::move(exclusions);
        }
        item["header_clipped"] = measure.header_clipped;
        measures.push_back(std::move(item));
    }
    json["measures"] = std::move(measures);
    common::Json warnings = common::Json::array();
    for (const SkeletonWarning& warning : result.warnings) {
        common::Json item;
        item["code"] = warning.code;
        item["message"] = warning.message;
        warnings.push_back(std::move(item));
    }
    json["warnings"] = std::move(warnings);
    return json;
}

common::Result<void> dump(const SkeletonResult& result, const common::DumpOptions& options) {
    // 整曲结果不含像素：只写 skeleton.json，options.images 由窗口的 dump_crops 承担。
    if (options.json) {
        if (auto written = common::write_json_file(options.dir / "skeleton.json", to_json(result));
            !written) {
            return written;
        }
    }
    return {};
}

common::Result<void> dump_crops(const MeasureCropWindow& window, const std::filesystem::path& dir) {
    // 逐裁片/子图 PNG 互不依赖：按原顺序收集任务后并行 encode_png（输出文件名/压缩参数/字节
    // 不变）；错误按任务序取最早一个（与串行返回的首错一致）。
    struct CropPng {
        const common::Image* image{nullptr};
        std::string name;
    };
    std::vector<CropPng> files;
    for (std::size_t i = 0; i < window.measures.size(); ++i) {
        const MeasureCrop& measure = window.measures[i];
        const MeasureCropImages& images = window.images[i];
        if (images.image.empty()) {
            continue;
        }
        const std::string prefix = "measure_" + std::to_string(measure.index);
        files.push_back(CropPng{&images.image, prefix + ".crop.png"});
        if (!images.staff_image.empty()) {
            files.push_back(CropPng{&images.staff_image, prefix + ".staff.png"});
        }
        if (!images.tab_image.empty()) {
            files.push_back(CropPng{&images.tab_image, prefix + ".tab.png"});
        }
    }
    if (files.empty()) {
        return {};
    }
    std::error_code ec;
    std::filesystem::create_directories(dir, ec);
    if (ec) {
        return common::make_error(common::ErrorCode::kToolError,
                                  "cannot create crop dump dir: " + dir.string());
    }
    std::vector<common::Error> errors(files.size());
    parallel_for_outputs(files.size(), [&](std::size_t index) {
        auto written = common::encode_png(*files[index].image, dir / files[index].name);
        if (!written) {
            errors[index] = written.error();
        }
    });
    for (std::size_t index = 0; index < files.size(); ++index) {
        if (errors[index].code != common::ErrorCode::kNone) {
            return errors[index];
        }
    }
    return {};
}

} // namespace aiaomr::skeleton
