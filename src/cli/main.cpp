// CLI 入口：只解析参数并分发；run 入口在 core/options.cpp，阶段编排在 pipeline/。
#include "core/options.hpp"

int main(int argc, char** argv) { return aiaomr::cli::run_cli(argc, argv); }
