#pragma once

// 外层并行区内的 OpenCV 线程预算：外层已经把互不依赖的任务（review 页/dump、measure 格/对、
// skeleton 裁片 encode）铺满 worker，worker 内每个 OpenCV 算子再开多线程只会和其他 worker 抢
// 核（measure 12-21 S2 实测：单格 OpenCV 多线程几乎零墙钟收益）。只在这段并行期间把 OpenCV
// 池收到 1，join 后恢复进程预算；串行段仍按调用方预算并行。
#include <opencv2/core.hpp>

namespace aiaomr::common {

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

} // namespace aiaomr::common
