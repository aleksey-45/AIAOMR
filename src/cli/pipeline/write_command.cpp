#include "../core/options.hpp"

#include <iostream>
#include <string>
#include <vector>

#include "aiaomr/common/api.hpp"
#include "aiaomr/writers/api.hpp"
#include "../core/events.hpp"

namespace aiaomr::cli {
namespace fs = std::filesystem;
using common::Json;

int write_command(const std::string& score_doc_path, const fs::path& out,
                  const fs::path& dump_dir, int repeat, bool json_mode, bool strict) {
    writers::ScoreDocument document;
    {
        // JSON DOM 与 ScoreDocument 都活着会推高峰值内存；转完立刻释放 DOM。
        auto parsed = common::parse_json_file(score_doc_path);
        if (!parsed) {
            return fail(parsed.error(), json_mode);
        }
        auto converted = writers::from_json(parsed.value());
        if (!converted) {
            return fail(converted.error(), json_mode);
        }
        document = converted.take();
    }

    emit_event(json_mode, "write.started",
               Json{{"score_doc", score_doc_path}, {"out", out.string()}, {"strict", strict}});
    if (!dump_dir.empty()) {
        if (auto dumped = writers::dump(document,
                                        common::DumpOptions{dump_dir / "writers", false, true});
            !dumped) {
            return fail(dumped.error(), json_mode);
        }
    }

    writers::WriteOptions options;
    options.strict = strict;
    auto result = writers::write_gp5(document, out, options);
    if (!result) {
        return fail(result.error(), json_mode);
    }
    writers::WriteResult last = result.take();
    for (int index = 1; index < repeat; ++index) {
        auto again = writers::write_gp5(document, out, options);
        if (!again) {
            return fail(again.error(), json_mode);
        }
        last = again.take();
    }
    Json data{{"out", last.output_path},
              {"bytes", last.bytes},
              {"measures", last.measures},
              {"incomplete_beats", last.incomplete_beats},
              {"lossy", last.lossy}};
    if (repeat > 1) {
        data["repeat"] = repeat;
    }
    if (!last.lossy_reasons.empty()) {
        Json reasons = Json::array();
        for (const writers::LossyReason& reason : last.lossy_reasons) {
            reasons.push_back(Json{{"code", reason.code}, {"message", reason.message}});
        }
        data["lossy_reasons"] = std::move(reasons);
    }
    if (!last.warnings.empty()) {
        data["warnings"] = last.warnings;
    }
    emit_event(json_mode, "write.done", data);

    if (!json_mode) {
        std::cout << "write: out=" << last.output_path
                  << " measures=" << last.measures
                  << " bytes=" << last.bytes
                  << " incomplete_beats=" << last.incomplete_beats
                  << " lossy=" << (last.lossy ? "true" : "false");
        if (repeat > 1) {
            std::cout << " repeat=" << repeat;
        }
        std::cout << "\n";
    }
    for (const std::string& warning : last.warnings) {
        std::cerr << "aiaomr: warning: " << warning << "\n";
    }
    for (const writers::LossyReason& reason : last.lossy_reasons) {
        std::cerr << "aiaomr: lossy: " << reason.code << ": " << reason.message << "\n";
    }
    return 0;
}

}  // namespace aiaomr::cli
