#include "options.hpp"

#include <iostream>

#include <CLI/CLI.hpp>

#include "events.hpp"
#include "../pipeline/pipeline.hpp"

namespace aiaomr::cli {
namespace {

constexpr const char* kVersion = "0.5.2";

} // namespace

std::optional<recognition::InputClass> parse_input_class(const std::string& text) {
    if (text == "P" || text == "p") {
        return recognition::InputClass::kP;
    }
    if (text == "V" || text == "v") {
        return recognition::InputClass::kV;
    }
    if (text == "S" || text == "s") {
        return recognition::InputClass::kS;
    }
    return std::nullopt;
}

std::optional<std::string> normalized_class_arg(const std::string& text) {
    if (text == "auto") {
        return text;
    }
    const std::optional<recognition::InputClass> parsed = parse_input_class(text);
    if (!parsed.has_value()) {
        return std::nullopt;
    }
    return std::string(recognition::input_class_name(*parsed));
}

const char* dump_level_name(DumpLevel level) {
    switch (level) {
    case DumpLevel::kJson:
        return "json";
    case DumpLevel::kEval:
        return "eval";
    case DumpLevel::kCore:
        return "core";
    case DumpLevel::kCrops:
        return "crops";
    case DumpLevel::kFull:
        return "full";
    }
    return "full";
}

const char* review_level_name(ReviewLevel level) {
    return level == ReviewLevel::kMinimal ? "minimal" : "full";
}

std::optional<DumpLevel> parse_dump_level(const std::string& text) {
    if (text == "json") {
        return DumpLevel::kJson;
    }
    if (text == "eval") {
        return DumpLevel::kEval;
    }
    if (text == "core") {
        return DumpLevel::kCore;
    }
    if (text == "crops") {
        return DumpLevel::kCrops;
    }
    if (text == "full") {
        return DumpLevel::kFull;
    }
    return std::nullopt;
}

std::optional<ReviewLevel> parse_review_level(const std::string& text) {
    if (text == "minimal") {
        return ReviewLevel::kMinimal;
    }
    if (text == "full") {
        return ReviewLevel::kFull;
    }
    return std::nullopt;
}

int run_cli(int argc, char** argv) {
    CLI::App app{"aiaomr: bass sheet image -> gp pipeline (M1: recognition + purify)"};
    app.set_version_flag("--version", std::string(kVersion));

    RunOptions options;
    CLI::App* run = app.add_subcommand("run", "run the pipeline on one image or a directory");
    run->add_option("--input", options.input,
                    "image file(s) or a directory; a list keeps the given order (V 的捕获顺序)")
        ->required()
        ->expected(1, -1);
    run->add_option("--out", options.out, "output directory")->required();
    run->add_option("--song", options.song, "ascii song name (default: input stem)");
    run->add_option("--strings", options.strings, "string count 4..12");
    run->add_option("--measure-index", options.measure_index,
                    "also write one measure staff review image (1-based display index; works with "
                    "--until staff|measure|write)");
    run->add_option("--class", options.class_arg, "auto|P|V|S (skips AI when set)");
    run->add_option("--rows", options.rows_arg,
                    "row plan: flat rows 'staff,tab' (exactly one staff -> bass target; tab/"
                    "number rows kept) or full '[ @page.system: ]row[,row...]' patterns "
                    "';'-separated, row token '[~]kind[:instrument][@track][*]'; whitespace "
                    "allowed around , ; : @ *; max 16 rows/system; skips AI row detection");
    run->add_option("--instruments", options.instruments_arg,
                    "explicit instrument→staves plan (top to bottom): "
                    "'[id=]instrument[:kind,kind...][*]' entries ';'-separated; omitted kinds use "
                    "instrument defaults, listed kinds are written exactly; implies CLI rows "
                    "(combine with --class to skip AI entirely)");
    run->add_option("--write-tracks", options.write_tracks_arg,
                    "tracks to write: target|all|<TrackId,...> (default target; explicit ids "
                    "select exactly those tracks)");
    run->add_option("--until", options.until, "recognition|purify|skeleton|staff|measure|write");
    run->add_flag("--musicxml", options.musicxml,
                  "also write <out>/<song>.musicxml for staff-only notation (--until write)");
    run->add_option("--provider", options.provider,
                    "deepseek|stub (default deepseek; stub requires --stub-path)");
    run->add_option("--stub-path", options.stub_path,
                    "stub replay input: response JSON file or fixture directory "
                    "(default: config [recognition] stub_path)");
    run->add_option("--config", options.configs,
                    "extra TOML config (repeatable; deep-merged in order over configs/*.toml; "
                    "run from the repository root)")
        ->expected(1, -1);
    run->add_option("--dump", options.dump_dir, "dump directory (default: <out>/dump)")
        ->expected(0, 1);
    run->add_option("--dump-training-glyphs", options.training_glyph_dump,
                    "TAB and non-TAB training candidate export directory (default off)");
    run->add_flag("--review", options.review, "write manual review images");
    run->add_option("--dump-level", options.dump_level_arg,
                    "dump granularity: json|eval|core|crops|full (default full)");
    run->add_option("--review-level", options.review_level_arg,
                    "review granularity: minimal|full (default full)");
    run->add_flag("--no-review", options.no_review,
                  "skip review artifacts (deterministic second run)");
    run->add_option("--review-root", options.review_root,
                    "review root (default: assessment/review, flat, overwritten each run)");
    run->add_option("--run-name", options.review_name,
                    "review folder custom name (default: --song or input stem)");
    run->add_option("--review-group", options.review_group, "single|P|V|S");
    run->add_flag("--json", options.json, "emit JSON events on stdout");
    std::string stitch_domain_arg;
    run->add_option("--stitch-domain", stitch_domain_arg,
                    "purify: explicit input domain scan|ordered_sequence|video_row "
                    "(default: config purify.stitch.stitch_domain)")
        ->check(CLI::IsMember({"scan", "ordered_sequence", "video_row"}));
    run->add_flag("--detect-systems", options.detect_systems,
                  "purify: detect score systems (default; compat no-op flag)");
    run->add_flag("--restack", options.restack,
                  "purify: restack pages into score-only systems (implies --detect-systems)");
    run->add_option(
        "--input-max-side-px", options.input_max_side_px,
        "purify: input downscale longest side in px (0=class default: P 8192, V/S 5120)");
    run->add_option("--page-max-side-px", options.page_max_side_px,
                    "purify: output page longest side in px (0=class default: P 8192, V/S 5120)");
    run->add_option("--window-systems", options.window_systems,
                    "skeleton/measure/review window target in systems (1..16, default 8; whole "
                    "pages are atomic, so a window may exceed N systems; --until purify "
                    "processes pages)")
        ->check(CLI::Range(1, 16));
    run->add_flag("--strict", options.strict,
                  "writer: refuse lossy output (--until write fails non-zero, no file)");
    run->add_option("--title", options.title, "writer: score title (default: --song)");
    run->add_option("--artist", options.artist, "writer: artist");
    run->add_option("--tabber", options.tabber, "writer: tabber");
    run->add_option("--tempo", options.tempo, "writer: BPM (0=未提供，assemble 按 120 并 warning)");
    run->add_option("--tuning", options.tuning,
                    "writer: tuning MIDI notes, low string first (e.g. 28 33 38 43)")
        ->expected(0, 7);
    run->add_option("--fret-count", options.fret_count, "writer: fret count (default 24)");
    run->add_option("--clef-transpose", options.clef_transpose,
                    "writer: clef transpose semitones (default -12)");

    // 开发/测试入口：ScoreDocument JSON -> .gp；不读图、不装配。
    // 产品路径是 run --until write（assemble_layout -> native encode）。
    std::string score_doc_path;
    std::filesystem::path write_out;
    std::filesystem::path write_dump;
    int write_repeat = 1;
    bool write_json = false;
    bool write_strict = false;
    CLI::App* write =
        app.add_subcommand("write", "write a .gp from a ScoreDocument JSON (dev/test entry)");
    write->add_option("--score-doc", score_doc_path, "ScoreDocument JSON (schema_version=1)")
        ->required();
    write->add_option("--out", write_out, "output .gp path")->required();
    write->add_option("--dump", write_dump, "dump directory (<dir>/writers/score_doc.json)");
    write->add_option("--repeat", write_repeat, "repeat writes for benchmarking")
        ->check(CLI::Range(1, 100000));
    write->add_flag("--json", write_json, "emit JSON events on stdout");
    write->add_flag("--strict", write_strict, "refuse lossy output (non-zero exit, no file)");

    try {
        app.parse(argc, argv);
    } catch (const CLI::ParseError& error) {
        // help/version 走 CLI11 的 Success(0)；其余解析/校验错误（缺必填 106、未知选项 109 等）
        // 统一映射为参数错误 3，与 outline 退出码契约一致。
        return exit_code_for_cli_parse(app.exit(error));
    }

    if (*run) {
        options.dump = options.dump || run->count("--dump") > 0;
        if (run->count("--review-root") > 0 && options.review_root.empty()) {
            return fail_bad_arguments("--review-root must not be empty", options.json);
        }
        const auto dump_level = parse_dump_level(options.dump_level_arg);
        if (!dump_level.has_value()) {
            return fail_bad_arguments("--dump-level must be json|eval|core|crops|full",
                                      options.json);
        }
        options.dump_level = *dump_level;
        const auto review_level = parse_review_level(options.review_level_arg);
        if (!review_level.has_value()) {
            return fail_bad_arguments("--review-level must be minimal|full", options.json);
        }
        options.review_level = *review_level;
        if (options.no_review) {
            options.review = false;
        }
        if (run->count("--stitch-domain") > 0) {
            options.stitch_domain = stitch_domain_arg;
        }
        // --rows/--write-tracks 语义参数错误统一退出码 3（在进入读图/清理前拒绝）。
        if (run->count("--rows") > 0 && run->count("--instruments") > 0) {
            return fail_bad_arguments("--rows and --instruments are mutually exclusive",
                                      options.json);
        }
        if (run->count("--instruments") > 0) {
            auto row_plan = parse_instruments(options.instruments_arg);
            if (!row_plan) {
                return fail_bad_arguments(row_plan.error().message, options.json);
            }
            options.row_plan = row_plan.take();
        } else if (run->count("--rows") > 0) {
            auto row_plan = parse_row_plan(options.rows_arg);
            if (!row_plan) {
                return fail_bad_arguments(row_plan.error().message, options.json);
            }
            options.row_plan = row_plan.take();
        }
        auto write_tracks = parse_write_tracks(options.write_tracks_arg);
        if (!write_tracks) {
            return fail_bad_arguments(write_tracks.error().message, options.json);
        }
        options.write_tracks = write_tracks.take();
        return run_command(options);
    }
    if (*write) {
        return write_command(score_doc_path, write_out, write_dump, write_repeat, write_json,
                             write_strict);
    }
    std::cout << app.help() << "\n";
    return 3;
}

} // namespace aiaomr::cli
