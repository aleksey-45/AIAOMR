#pragma once

// 跨层 CLI 事件测试辅助：stdout/stderr 捕获、JSON 行事件解析与按名查找。
#include <filesystem>
#include <iostream>
#include <sstream>
#include <string>
#include <utility>
#include <vector>

#include "aiaomr/assemble/api.hpp"
#include "aiaomr/common/api.hpp"
#include "aiaomr/writers/api.hpp"
#include "io.hpp"

namespace aiaomr::test_support {

// 把 stdout/stderr 临时重定向到字符串；析构恢复。
struct StreamCapture {
    std::ostringstream out;
    std::ostringstream err;
    std::streambuf* old_out{nullptr};
    std::streambuf* old_err{nullptr};
    StreamCapture() {
        old_out = std::cout.rdbuf(out.rdbuf());
        old_err = std::cerr.rdbuf(err.rdbuf());
    }
    ~StreamCapture() {
        std::cout.rdbuf(old_out);
        std::cerr.rdbuf(old_err);
    }
    StreamCapture(const StreamCapture&) = delete;
    StreamCapture& operator=(const StreamCapture&) = delete;
};

// 从混有普通日志的 stdout 文本里提取一行一条的 JSON 对象事件（跳过不含 '{' 的行）。
inline std::vector<common::Json> parse_event_lines(const std::string& text) {
    std::vector<common::Json> events;
    std::istringstream stream(text);
    std::string line;
    while (std::getline(stream, line)) {
        if (line.find('{') == std::string::npos) {
            continue;
        }
        auto parsed = common::Json::parse(line);
        if (parsed.is_object()) {
            events.push_back(std::move(parsed));
        }
    }
    return events;
}

inline const common::Json* find_event(const std::vector<common::Json>& events,
                                      const std::string& name) {
    for (const common::Json& event : events) {
        if (event.value("event", "") == name) {
            return &event;
        }
    }
    return nullptr;
}

// 写盘 write 子命令的 score_doc.json 输入（测试侧重放的同一份完整文档）。
inline bool write_score_document(const std::filesystem::path& path,
                                 const assemble::ScoreDocument& document) {
    return write_text(path, common::write_json_string(assemble::to_json(document), true) + "\n");
}

} // namespace aiaomr::test_support
