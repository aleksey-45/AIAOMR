// CLI 入口：只解析参数并分发；编排在 pipeline.cpp，路径/配置/事件/索引各自成文件。
#include "core/options.hpp"

int main(int argc, char** argv) { return aiaomr::cli::run_cli(argc, argv); }
