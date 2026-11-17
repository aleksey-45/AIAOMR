#include "options.hpp"

#include <iostream>

#include <CLI/CLI.hpp>

#include "pipeline.hpp"

namespace aiaomr::cli {
namespace {

constexpr const char* kVersion = "0.1.0";

}  // namespace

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

int run_cli(int argc, char** argv) {
    CLI::App app{"aiaomr: bass sheet image -> gp5 pipeline (M1: recognition + purify)"};
    app.set_version_flag("--version", std::string(kVersion));

    RunOptions options;
    CLI::App* run = app.add_subcommand("run", "run the pipeline on one image or a directory");
    run->add_option("--input", options.input, "image file or directory")->required();
    run->add_option("--out", options.out, "output directory")->required();
    run->add_option("--song", options.song, "ascii song name (default: input stem)");
    run->add_option("--strings", options.strings, "string count 4..12");
    run->add_option("--class", options.class_arg, "auto|P|V|S (skips AI when set)");
    run->add_option("--until", options.until, "recognition|purify|skeleton|measure|write");
    run->add_option("--provider", options.provider, "stub|deepseek");
    run->add_option("--config", options.config, "extra TOML config");
    run->add_option("--dump", options.dump_dir, "dump directory (default: <out>/dump)")
        ->expected(0, 1);
    run->add_flag("--review", options.review, "write manual review images");
    run->add_option("--review-root", options.review_root,
                    "review root (default: assessment/review/<timestamp>)");
    run->add_option("--review-group", options.review_group, "single|P|V|S");
    run->add_flag("--json", options.json, "emit JSON events on stdout");
    run->add_flag("--stitch-gaps", options.stitch_gaps,
                    "V: system-band stitch (dedupe overlapping systems, gap-append otherwise)");

    CLI11_PARSE(app, argc, argv);

    if (*run) {
        options.dump = options.dump || run->count("--dump") > 0;
        return run_command(options);
    }
    std::cout << app.help() << "\n";
    return 3;
}

}  // namespace aiaomr::cli
