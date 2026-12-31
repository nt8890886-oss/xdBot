#pragma once

#include <cstdint>
#include <string>
#include <vector>

// Ghi MP4 (H.264) bằng AVAssetWriter. Gọi tất cả hàm trên cùng một thread.
// Hàm trả về chuỗi rỗng nếu thành công, ngược lại là mô tả lỗi.
struct IOSClick {
    double time;      // giây trong video
    std::string path; // tệp âm thanh click
    float gain;
};

class IOSRecorder {
public:
    // Trộn các tiếng click thành tệp WAV dài đúng bằng duration giây
    static std::string mixClicks(std::string const& wav, std::vector<IOSClick> const& clicks, double duration);
    IOSRecorder() = default;
    ~IOSRecorder();
    IOSRecorder(IOSRecorder const&) = delete;
    IOSRecorder& operator=(IOSRecorder const&) = delete;

    std::string init(std::string const& path, unsigned width, unsigned height, unsigned fps, int64_t bitrate);
    // rgba: khung đọc từ glReadPixels (dòng dưới cùng nằm trước)
    // repeat: số khung video mà ảnh này chiếm, để thời lượng khớp thời gian trong game
    std::string writeFrame(std::vector<uint8_t> const& rgba, int repeat);
    // Ghép nhạc vào video đã ghi xong. offset: vị trí bắt đầu trong bài (giây)
    static std::string addSong(std::string const& video, std::string const& song, double offset, float volume);
    std::string finish();
    // Thời gian cộng dồn (giây) để chẩn đoán
    double waitTime = 0.0;    // chờ bộ mã hóa sẵn sàng
    double convertTime = 0.0; // lật ảnh, đổi màu
    double appendTime = 0.0;  // đưa khung vào AVAssetWriter
    void cancel();

private:
    struct Impl;
    Impl* m_impl = nullptr;
};
