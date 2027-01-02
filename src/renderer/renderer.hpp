#include "../includes.hpp"
#include "ffmpeg/events.hpp"
#ifdef GEODE_IS_IOS
#include "ios/ios_recorder.hpp"
#include <condition_variable>
#include <chrono>
#include <deque>
#endif

enum AudioMode {
    Off = 0,
    Song = 1,
    Record = 2
};

class MyRenderTexture {
public:
    unsigned width, height;
    int old_fbo, old_rbo;
    unsigned fbo;
    geode::prelude::CCTexture2D* texture = nullptr;
    void begin();
    void capture(std::mutex& lock, std::vector<uint8_t>& data, volatile bool& lul);
};

class Renderer {
public:

    Renderer() : width(1920), height(1080), fps(60) {}

    volatile bool frameHasData;
    bool levelFinished = false;
    bool recording = false;
    bool pause = false;
    int audioMode = 0;
    float ogMusicVol;
    float ogSFXVol;
    float SFXVolume = 1.f;
    float musicVolume = 1.f;

    bool usingApi = false;
    bool dontRender = false;
    bool dontRecordAudio = false;
    bool recordingAudio = false;
    bool startedAudio = false;
    bool isPlatformer = false;
    int finishFrame = 0;
    int levelStartFrame = 0;

    float stopAfter = 3.f;
    float timeAfter = 0.f;
    unsigned width, height;
    unsigned fps;
    double lastFrame_t, extra_t;
    int pauseAttempts = 0;

    MyRenderTexture renderer;
    ffmpeg::events::Recorder ffmpeg;
#ifdef GEODE_IS_IOS
    IOSRecorder iosRecorder;
    int iosRepeat = 1;
    double iosLastTime = -1.0;
    double iosVideoTime = 0.0;
    int64_t iosFrameCount = 0;
    std::vector<IOSClick> iosClicks;
    struct IOSItem {
        std::vector<uint8_t> pixels; // đường cũ (glReadPixels)
        void* buffer = nullptr;      // CVPixelBufferRef, không sao chép
        int repeat = 1;
    };
    std::deque<IOSItem> iosQueue;
    IOSFrameGrabber iosGrabber;
    bool iosGrabberTried = false;
    bool iosZeroCopy = false;
    void* iosReady = nullptr;
    int iosPendingRepeat = 1;
    std::vector<std::vector<uint8_t>> iosFree;
    std::condition_variable iosSignal;
    double iosCaptureTime = 0.0;
    double iosWaitTime = 0.0;
    double iosVisitTime = 0.0;
    double iosReadTime = 0.0;
    double iosLoopTime = 0.0;
    std::chrono::steady_clock::time_point iosStart;
#endif
    std::vector<uint8_t> currentFrame;
    std::mutex lock;
    std::string codec = "", bitrate = "12M", extraArgs = "", videoArgs = "", extraAudioArgs = "", path = "";
    std::string ffmpegPath = (geode::dirs::getGameDir() / "ffmpeg.exe").string();
    std::unordered_set<int> renderedFrames;

    FMODAudioEngine* fmod = nullptr;
    cocos2d::CCSize ogRes = {0, 0};
    float ogScaleX = 1.f;
    float ogScaleY = 1.f;

    void captureFrame();
    void changeRes(bool og);

    void start();
    void startAudio(PlayLayer* pl);

    void stop(int frame = 0);
    void stopAudio();

    void handleRecording(PlayLayer* pl, int frame);
    void handleAudioRecording(PlayLayer* pl, int frame);
    
    static bool toggle();
    static bool shouldUseAPI();
    bool tryPause();
};
