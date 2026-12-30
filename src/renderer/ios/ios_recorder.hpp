#pragma once

#include <cstdint>
#include <string>
#include <vector>

// Ghi MP4 (H.264) bằng AVAssetWriter. Gọi tất cả hàm trên cùng một thread.
// Hàm trả về chuỗi rỗng nếu thành công, ngược lại là mô tả lỗi.
class IOSRecorder {
public:
    IOSRecorder() = default;
    ~IOSRecorder();
    IOSRecorder(IOSRecorder const&) = delete;
    IOSRecorder& operator=(IOSRecorder const&) = delete;

    std::string init(std::string const& path, unsigned width, unsigned height, unsigned fps, int64_t bitrate);
    // rgba: khung đọc từ glReadPixels (dòng dưới cùng nằm trước)
    std::string writeFrame(std::vector<uint8_t> const& rgba);
    std::string finish();
    void cancel();

private:
    struct Impl;
    Impl* m_impl = nullptr;
};
